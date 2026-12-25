#include "GraphicDxCacheState.hpp"
#include "HdSprites.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/core/m_log.hpp"
#include "cg/text/Encoding.hpp"
#include "LegacyTextureDrawing.hpp"
#include "PngImageInternal.hpp"
#include "cg/resource/GraphicDecode.hpp"

#include "cg/resource/GraphicInfo.hpp"
#include "cg/resource/GraphicRead.hpp"
#include "cg/resource/RuntimeGraphic.hpp"
#include "cg/render/Palette.hpp"
#include "cg/platform/LegacyWindow.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/render/GraphicDxCache.hpp"
#include "cg/render/GraphicPaletteCache.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/RendererResources.hpp"
#include "cg/render/SceneTextureUploads.hpp"
#include "cg/render/SurfaceState.hpp"
#include "cg/world/SceneState.hpp"

#include <Windows.h>

#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_render.h>

#include <algorithm>
#include <bit>
#include <cstdio> // 原格式化／扫描接口：0x0053B304；直接沿MSVC CRT。
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <new>
#include <tuple>
#include <vector>

namespace cg::render {

// 沿用旧 4096 个 64×48 分块的容量。索引图集也从同一份 GPU 预算扣减。
static constexpr std::uint64_t kGraphicTextureBudgetBytes =
    kTextureNodeCapacity * 64u * 48u * sizeof(std::uint32_t);
static GraphicTextureStats gGraphicTextureStats;
static bool gRebuildingGraphicTextures = false;

GraphicTextureStats GetGraphicTextureStats() noexcept
{
    auto snapshot = gGraphicTextureStats;
    snapshot.budgetBytes = kGraphicTextureBudgetBytes;
    snapshot.frame = platform::gFrameCount;
    if (snapshot.lastUploadFrame == snapshot.frame) {
        snapshot.frameUploads = snapshot.lastFrameUploads;
        snapshot.frameUploadBytes = snapshot.lastFrameUploadBytes;
    }
    return snapshot;
}

struct TextureSurface {
    std::int32_t width = 0;  // 原 DDS 的实际 W32 尺寸，可能大于低 S16 请求值。
    std::int32_t height = 0;
    std::uint32_t colorKey = 0;
    std::uint32_t references {1}; // 创建引用及独立绑定引用；不是原 COM 对外计数。
    std::unique_ptr<std::uint32_t[]> pixels;
    // 借用 pixels；成员逆序析构保证先释放包装，再释放像素。
    std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> blitSurface {
        nullptr, SDL_DestroySurface
    };
    std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> gpuTexture {
        nullptr, SDL_DestroyTexture
    };
    SDL_Renderer* gpuRenderer = nullptr; // 非拥有；销毁 renderer 前清除关联纹理。
    bool gpuDirty = true;
    bool gpuPremultipliedAlpha = false; // 当前GPU像素表示；CPU始终保留普通ARGB。
    bool pngContentDecoded = false; // GRT05：成功解码的 graphic PNG 像素不依赖调色板。
    enum class UploadState { First, Ready, Rebuilding };
    UploadState uploadState = UploadState::First;
    std::uint64_t graphicBytes = 0; // 字体、临时面等由其他模块管理预算。
    std::int32_t graphicImageNo = -1; // 只有正式节点可接收同图号的预上传纹理。
    std::unique_ptr<SpritePalette> hdColors; // 兼容节点保留实际着色时的色表，遵守每帧刷新限制。
    bool hdSource = false;
    std::array<std::int32_t, 4> dirtyRectangle {};
    TextureSurface* nextOwned = nullptr;
    TextureSurface* previousOwned = nullptr;
};

static std::uint64_t PendingGraphicBytes(const TextureSurface& surface) noexcept
{
    if (surface.graphicBytes == 0 || !surface.gpuDirty) { return 0; }
    const auto& rect = surface.dirtyRectangle;
    return static_cast<std::uint64_t>(rect[2] - rect[0]) * (rect[3] - rect[1]) * sizeof(std::uint32_t);
}

static void AddPendingGraphicBytes(const std::uint64_t bytes) noexcept
{
    auto& stats = gGraphicTextureStats;
    stats.pendingBytes += bytes;
    stats.peakPendingBytes = std::max(stats.peakPendingBytes, stats.pendingBytes);
}

static void MarkGpuRangeDirty(TextureSurface* surface, const std::array<std::int32_t, 4>& rectangle) noexcept;

static void DropGpuTexture(TextureSurface& surface) noexcept
{
    if (!surface.gpuTexture) { return; }
    gGraphicTextureStats.gpuBytes -= surface.graphicBytes;
    surface.gpuTexture.reset();
    surface.gpuRenderer = nullptr;
    if (surface.uploadState == TextureSurface::UploadState::Ready) {
        surface.uploadState = TextureSurface::UploadState::Rebuilding;
    }
    // 旧设备可能只留下一个局部脏区，新设备仍须恢复整张图。
    MarkGpuRangeDirty(&surface, {0, 0, surface.width, surface.height});
}

// 原5536B8「確認」；正文4B，字面量隐式追加唯一NUL。
static constexpr wchar_t kSurfaceFailureCaption[] =
    L"确认";

class TextureSurfaceOwner final {
public:
    ~TextureSurfaceOwner()
    {
        while (head_ != nullptr) {
            TextureSurface* next = head_->nextOwned;
            delete head_;
            head_ = next;
        }
    }

    TextureSurface* Create(
        std::int32_t width, std::int32_t height, std::uint32_t colorKey) noexcept
    {
        if (width <= 0 || height <= 0) {
            return nullptr;
        }
        auto* surface = new (std::nothrow) TextureSurface {};
        if (surface == nullptr) {
            return nullptr;
        }
        const std::size_t pixelCount =
            static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
        surface->pixels.reset(new (std::nothrow) std::uint32_t[pixelCount] {});
        if (surface->pixels == nullptr) {
            delete surface;
            return nullptr;
        }
        surface->width = width;
        surface->height = height;
        surface->dirtyRectangle = {0, 0, width, height};
        surface->colorKey = colorKey;
        surface->blitSurface.reset(SDL_CreateSurfaceFrom(
            width, height, SDL_PIXELFORMAT_ARGB8888, surface->pixels.get(),
            static_cast<int>(width) * static_cast<int>(sizeof(std::uint32_t))));
        if (surface->blitSurface == nullptr
            || !SDL_SetSurfaceBlendMode(surface->blitSurface.get(), SDL_BLENDMODE_NONE)
            || !SDL_SetSurfaceColorKey(surface->blitSurface.get(), false, surface->colorKey)) {
            delete surface;
            return nullptr;
        }
        surface->nextOwned = head_;
        if (head_ != nullptr) {
            head_->previousOwned = surface;
        }
        head_ = surface;
        return surface;
    }

    void Release(TextureSurface* surface) noexcept
    {
        if (--surface->references != 0) {
            return;
        }
        if (surface->previousOwned != nullptr) {
            surface->previousOwned->nextOwned = surface->nextOwned;
        } else {
            head_ = surface->nextOwned;
        }
        if (surface->nextOwned != nullptr) {
            surface->nextOwned->previousOwned = surface->previousOwned;
        }
        if (surface->graphicBytes != 0) {
            gGraphicTextureStats.cpuBytes -= surface->graphicBytes;
            gGraphicTextureStats.pendingBytes -= PendingGraphicBytes(*surface);
            if (surface->gpuTexture) { gGraphicTextureStats.gpuBytes -= surface->graphicBytes; }
        }
        delete surface;
    }

    void ReleaseGpuTextures(SDL_Renderer* const renderer) noexcept
    {
        for (TextureSurface* surface = head_; surface != nullptr; surface = surface->nextOwned) {
            if (surface->gpuRenderer == renderer) {
                DropGpuTexture(*surface);
            }
        }
    }

private:
    TextureSurface* head_ = nullptr;
};

static TextureSurfaceOwner gTextureSurfaceOwner;

static TextureSurface* CreateGraphicSurface(const std::int32_t width, const std::int32_t height) noexcept
{
    auto* const surface = gTextureSurfaceOwner.Create(width, height, 0);
    if (!surface) return nullptr;
    const auto bytes = static_cast<std::uint64_t>(width) * height * sizeof(std::uint32_t);
    surface->graphicBytes = bytes;
    auto& stats = gGraphicTextureStats;
    stats.cpuBytes += bytes;
    stats.peakCpuBytes = std::max(stats.peakCpuBytes, stats.cpuBytes);
    AddPendingGraphicBytes(bytes);
    return surface;
}

static void ReleaseGraphicNodeSurface(TextureNode& node) noexcept
{
    if (node.imageNo >= 0 && node.imageNo < resource::gMaxGraphicCount && gGraphicDxCache103CFA4) {
        auto* const previous = gGraphicDxCache103CFA4->Find(node.imageNo);
        if (previous != nullptr && previous->head == &node) { previous->head = nullptr; }
    }
    if (node.surface != nullptr) {
        if (node.surface->graphicBytes != 0) { --gGraphicTextureStats.nodeCount; }
        gTextureSurfaceOwner.Release(node.surface);
        node.surface = nullptr;
    }
    node.imageNo = -1;
    node.next = nullptr;
}

// 原 28B 栈键只拓宽首项地址；未参与比较的原 +0A/+0B 不作为新键。
struct SurfaceTransformKey {
    TextureSurface* surface; // 非拥有引用；数值排序只在比较器内转换。
    std::int32_t imageNo;
    std::int16_t paletteIndex;
    std::array<std::int32_t, 4> rectangle;
};

static_assert(sizeof(std::uintptr_t) == 8);
static_assert(sizeof(TextureSurface*) == 8);
static_assert(sizeof(SurfaceTransformKey) == 0x20);
static_assert(offsetof(SurfaceTransformKey, imageNo) == 0x08);
static_assert(offsetof(SurfaceTransformKey, paletteIndex) == 0x0C);
static_assert(offsetof(SurfaceTransformKey, rectangle) == 0x10);

struct SurfaceTransformKeyLess {
    bool operator()(const SurfaceTransformKey& left, const SurfaceTransformKey& right) const noexcept
    {
        if (left.surface != right.surface) {
            return reinterpret_cast<std::uintptr_t>(left.surface)
                < reinterpret_cast<std::uintptr_t>(right.surface);
        }
        // 原 44D3F0：矩形比较顺序为 left、right、top、bottom，不是内存顺序。
        return std::tie(left.imageNo, left.paletteIndex,
                   left.rectangle[0], left.rectangle[2], left.rectangle[1], left.rectangle[3])
            < std::tie(right.imageNo, right.paletteIndex,
                   right.rectangle[0], right.rectangle[2], right.rectangle[1], right.rectangle[3]);
    }
};

using SurfaceTransformCache =
    std::map<SurfaceTransformKey, TextureSurface*, SurfaceTransformKeyLess>;

// 唯一活动路径是下方两个原相邻槽；实际静态对象自动构析，指针只供访问。
// std::map 只拥有私有节点，surface 键和值均沿原业务清理借用。
static SurfaceTransformCache* gSurfaceTransforms629300 = nullptr; // 原全局：0x629300；仅指向原入口的唯一静态对象。
static SurfaceTransformCache* gSurfaceTransforms62A630 = nullptr; // 原全局：0x62A630；仅指向原入口的唯一静态对象。

// 原函数：0x0044CC20。
void InitializeSurfaceTransformCache629300_44CC20()
{
    // 原0x0044CC30／0x0044CC60：同一类型按原入口创建，退出由MSVC原生析构承接。
    // 原0x0044CC70共用析构：仅销毁map节点，不释放借用的surface。
    static SurfaceTransformCache storage{};
    gSurfaceTransforms629300 = &storage;
}

// 原函数：0x0044CD30。
void InitializeSurfaceTransformCache62A630_44CD30()
{
    // 原0x0044CD40／0x0044CD70：同一类型按原入口创建，退出由MSVC原生析构承接。
    // 原0x0044CC70共用析构：仅销毁map节点，不释放借用的surface。
    static SurfaceTransformCache storage{};
    gSurfaceTransforms62A630 = &storage;
}

GraphicDxCache* gGraphicDxCache103CFA4 = nullptr; // 原全局：0x0103CFA4；RMO01分页拥有者。

GraphicDxCache::GraphicDxCache(const std::int32_t capacity) noexcept
    : pageCount_((static_cast<std::size_t>(capacity) + kEntriesPerPage - 1) / kEntriesPerPage),
      pages_(new (std::nothrow) std::unique_ptr<DxGraphicEntry[]>[pageCount_] {})
{
}

GraphicDxCache::~GraphicDxCache()
{
    // 资源表销毁属于图档换代，即使图号相同也不能沿用旧节点。
    if (this == gGraphicDxCache103CFA4) {
        ClearSceneTextureUploads();
        ClearIndexedSprites();
        for (auto& node : gTextureNodes) {
            if (node.surface) { ReleaseGraphicNodeSurface(node); }
        }
    }
}

const DxGraphicEntry& GraphicDxCache::Read(const std::uint32_t imageNo) const noexcept
{
    static const DxGraphicEntry empty {};
    const auto& page = pages_[imageNo / kEntriesPerPage];
    return page ? page[imageNo % kEntriesPerPage] : empty;
}

DxGraphicEntry* GraphicDxCache::Find(const std::uint32_t imageNo) noexcept
{
    auto& page = pages_[imageNo / kEntriesPerPage];
    return page ? &page[imageNo % kEntriesPerPage] : nullptr;
}

DxGraphicEntry* GraphicDxCache::Ensure(const std::uint32_t imageNo) noexcept
{
    auto& page = pages_[imageNo / kEntriesPerPage];
    if (!page) {
        page.reset(new (std::nothrow) DxGraphicEntry[kEntriesPerPage] {});
        if (!page) {
            m_logw(L"[render] DX cache page allocation failed: graphic=%u\n", imageNo);
            return nullptr;
        }
    }
    return &page[imageNo % kEntriesPerPage];
}

void GraphicDxCache::InvalidateReferences(const std::int32_t count) noexcept
{
    const auto limit = static_cast<std::size_t>(count);
    for (std::size_t pageIndex = 0; pageIndex < pageCount_ && pageIndex * kEntriesPerPage < limit; ++pageIndex) {
        if (!pages_[pageIndex]) { continue; }
        const auto entries = std::min(kEntriesPerPage, limit - pageIndex * kEntriesPerPage);
        for (std::size_t index = 0; index < entries; ++index) {
            pages_[pageIndex][index].head = nullptr;
            pages_[pageIndex][index].palette = nullptr;
        }
    }
}
std::array<TextureNode, kTextureNodeCapacity> gTextureNodes {}; // 原全局：0x01020F08。
std::int32_t gTextureNodeCount = 0; // 原全局：0x0103CF24。
std::int32_t gTextureScanIndex = 0; // 原全局：0x0103CF20。
std::int32_t gTexturePreferredCount = 0; // 原全局：0x0103CF9C。
std::int32_t gTextureFallbackCount = 0; // 原全局：0x0103CF98。
std::int32_t gTextureSizeW = 0; // 原全局：0x0103CF2C。
std::int32_t gTextureSizeH = 0; // 原全局：0x0103CF28。

// 原函数：0x0044C6D0。
TextureSurface* CreateTextureSurface_44C6D0(
    const std::int16_t requestedWidth, const std::int16_t requestedHeight,
    const std::uint32_t colorKey, std::uint32_t /*unusedMemoryCaps*/)
{
    std::uint32_t width = static_cast<std::uint32_t>(requestedWidth);
    std::uint32_t height = static_cast<std::uint32_t>(requestedHeight);
    if (HasLegacy3DDevice_44B610() != 0) {
        width = static_cast<std::uint32_t>(static_cast<std::int16_t>(requestedWidth + 2));
        height = static_cast<std::uint32_t>(static_cast<std::int16_t>(requestedHeight + 2));
    }
    if (HasLegacy3DDevice_44B610() != 0) {
        if ((GetLegacyTextureState().textureCaps & 2u) != 0) {
            const std::uint32_t requiredWidth = width;
            const std::uint32_t requiredHeight = height;
            width = 1;
            while (width < requiredWidth) {
                width += width;
            }
            height = 1;
            while (height < requiredHeight) {
                height += height;
            }
        }
        if ((GetLegacyTextureState().textureCaps & 0x20u) != 0) {
            if (width <= height) {
                width = height;
            } else {
                height = width;
            }
        }
        if (GetLegacyTextureState().pixelBitCount == 0) {
            return nullptr;
        }
    }
    return gTextureSurfaceOwner.Create(
        std::bit_cast<std::int32_t>(width), std::bit_cast<std::int32_t>(height), colorKey);
}

// 原函数：0x0044C8B0。
TextureSurface* CreatePlainTextureSurface_44C8B0(
    const std::int16_t width, const std::int16_t height,
    const std::uint32_t colorKey, std::uint32_t /*unusedMemoryCaps*/)
{
    return gTextureSurfaceOwner.Create(width, height, colorKey);
}

TextureSurface* RetainTextureSurface(TextureSurface* const surface) noexcept
{
    if (surface != nullptr) {
        ++surface->references;
    }
    return surface;
}

void ReleaseTextureSurface(TextureSurface* const surface) noexcept
{
    if (surface != nullptr) {
        gTextureSurfaceOwner.Release(surface);
    }
}

SDL_Surface* GetTextureSdlSurface(TextureSurface* const surface) noexcept
{
    return surface == nullptr ? nullptr : surface->blitSurface.get();
}

void MarkTextureSurfaceModified(TextureSurface* const surface) noexcept
{
    MarkTextureSurfaceModified(surface, {0, 0, surface->width, surface->height});
}

void MarkTextureSurfaceModified(
    TextureSurface* const surface, const std::array<std::int32_t, 4>& rectangle) noexcept
{
    surface->hdSource = false;
    MarkGpuRangeDirty(surface, rectangle);
}

// 设备重建和预乘模式变化只影响 GPU 副本，CPU 像素仍来自原图。
static void MarkGpuRangeDirty(
    TextureSurface* const surface, const std::array<std::int32_t, 4>& rectangle) noexcept
{
    const auto previous = PendingGraphicBytes(*surface);
    auto& dirty = surface->dirtyRectangle;
    if (surface->gpuDirty) {
        dirty = {std::min(dirty[0], rectangle[0]), std::min(dirty[1], rectangle[1]),
            std::max(dirty[2], rectangle[2]), std::max(dirty[3], rectangle[3])};
    } else {
        dirty = rectangle;
    }
    surface->gpuDirty = true;
    if (surface->graphicBytes != 0) {
        AddPendingGraphicBytes(PendingGraphicBytes(*surface) - previous);
    }
}

void AccountAtlasPage(const std::uint64_t bytes, const bool created) noexcept
{
    auto& stats = gGraphicTextureStats;
    if (created) {
        ++stats.gpuCreates;
        stats.gpuBytes += bytes;
        stats.peakGpuBytes = std::max(stats.peakGpuBytes, stats.gpuBytes);
    } else {
        stats.gpuBytes -= bytes;
    }
}

void RecordGraphicTransfer(const std::uint64_t bytes) noexcept
{
    auto& stats = gGraphicTextureStats;
    stats.uploadBytes += bytes;
    ++stats.uploads;
    if (stats.lastUploadFrame != platform::gFrameCount) {
        stats.lastUploadFrame = platform::gFrameCount;
        stats.lastFrameUploadBytes = 0;
        stats.lastFrameUploads = 0;
    }
    const bool withinBudget = stats.lastFrameUploads <= kSceneFrameUploads
        && stats.lastFrameUploadBytes <= kSceneFrameUploadBytes;
    stats.lastFrameUploadBytes += bytes;
    ++stats.lastFrameUploads;
    if (withinBudget && (stats.lastFrameUploads > kSceneFrameUploads
        || stats.lastFrameUploadBytes > kSceneFrameUploadBytes)) {
        ++stats.overBudgetFrames;
    }
}

static void RecordGraphicUpload(TextureSurface& surface) noexcept
{
    const auto bytes = PendingGraphicBytes(surface);
    gGraphicTextureStats.pendingBytes -= bytes;
    RecordGraphicTransfer(bytes);
    if (surface.uploadState == TextureSurface::UploadState::Rebuilding) {
        ++gGraphicTextureStats.gpuRebuilds;
    }
    surface.uploadState = TextureSurface::UploadState::Ready;
}

bool TransferSceneTexture(TextureSurface& destination, TextureSurface& prepared,
    SDL_Renderer* const renderer, const bool premultiplyAlpha) noexcept
{
    if (destination.gpuTexture || destination.uploadState != TextureSurface::UploadState::First
        || !prepared.gpuTexture || prepared.gpuRenderer != renderer || prepared.gpuDirty
        || prepared.gpuPremultipliedAlpha != premultiplyAlpha
        || prepared.width != destination.width || prepared.height != destination.height
        || std::memcmp(prepared.pixels.get(), destination.pixels.get(), destination.graphicBytes) != 0) {
        return false;
    }
    // 正式路径已按实际混合位、色表和行序生成 CPU 像素。只转移同一设备上的纹理所有权。
    gGraphicTextureStats.pendingBytes -= PendingGraphicBytes(destination);
    destination.gpuTexture = std::move(prepared.gpuTexture);
    destination.gpuRenderer = renderer;
    destination.gpuPremultipliedAlpha = premultiplyAlpha;
    destination.gpuDirty = false;
    destination.uploadState = TextureSurface::UploadState::Ready;
    return true;
}

void RefreshHdSurfaceBindings() noexcept
{
    for (std::int32_t i = 0; i < gTextureNodeCount; ++i) {
        auto& node = gTextureNodes[static_cast<std::size_t>(i)];
        if (node.imageNo < 0 || !node.surface || !FindHdRegion(node.imageNo)) continue;
        DropGpuTexture(*node.surface);
        if (!node.surface->hdSource && !node.surface->pngContentDecoded) {
            // 在原画设备上着色的旧节点没有高清色表快照，下一次绘制必须重新核色。
            node.paletteChoice = -1;
            node.paletteVersion = -1;
        }
    }
}

SDL_Texture* GetHdSurfaceTexture(TextureSurface* const surface, std::array<float, 4>& source) noexcept
{
    if (!surface->hdSource || surface->graphicImageNo < 0) return nullptr;
    const auto* hd = FindHdRegion(surface->graphicImageNo);
    if (!hd || hd->width != surface->width * 2 || hd->height != surface->height * 2
        || (hd->indexed && !surface->hdColors)) return nullptr;
    for (std::size_t i = 0; i < source.size(); ++i) {
        if (source[i] < 0 || source[i] > (i % 2 ? surface->height : surface->width)) return nullptr;
    }
    auto* texture = hd->indexed ? HdIndexedTexture(*surface->hdColors) : HdTrueColorTexture();
    if (!texture) return nullptr;
    for (const auto i : {0, 2}) {
        source[i] = hd->x + (hd->flipX ? hd->width - 2.f * source[i] : 2.f * source[i]);
        source[i + 1] = hd->y + 2.f * source[i + 1];
    }
    if (!surface->gpuTexture && surface->gpuDirty) {
        gGraphicTextureStats.pendingBytes -= PendingGraphicBytes(*surface);
        surface->gpuDirty = false;
    }
    return texture;
}

SDL_Texture* GetTextureGpuTexture(
    TextureSurface* const surface, SDL_Renderer* const renderer, const bool premultiplyAlpha) noexcept
{
    const auto failed = [surface]() -> SDL_Texture* {
        if (surface->graphicBytes != 0) { ++gGraphicTextureStats.uploadFailures; }
        return nullptr;
    };
    if (!surface->gpuTexture && surface->graphicImageNo >= 0) {
        TryUseSceneTexture(surface->graphicImageNo, *surface, renderer, premultiplyAlpha);
    }
    if (surface->gpuTexture == nullptr || surface->gpuRenderer != renderer) {
        // GRT02：只在首次使用／设备重建时创建；所有生产者已经写出 ARGB8888。
        DropGpuTexture(*surface);
        if (gGraphicTextureStats.gpuBytes + surface->graphicBytes > kGraphicTextureBudgetBytes) {
            // 兼容路径的完整工作集优先。原节点 GPU 字节上限由其 CPU 表面预算保证。
            ClearIndexedSprites();
        }
        surface->gpuTexture.reset(SDL_CreateTexture(
            renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, surface->width, surface->height));
        if (surface->gpuTexture == nullptr
            || !SDL_SetTextureScaleMode(surface->gpuTexture.get(), SDL_SCALEMODE_NEAREST)) {
            surface->gpuTexture.reset();
            return failed();
        }
        surface->gpuRenderer = renderer;
        if (surface->graphicBytes != 0) {
            auto& stats = gGraphicTextureStats;
            ++stats.gpuCreates;
            stats.gpuBytes += surface->graphicBytes;
            stats.peakGpuBytes = std::max(stats.peakGpuBytes, stats.gpuBytes);
        }
        MarkGpuRangeDirty(surface, {0, 0, surface->width, surface->height});
    }
    if (surface->gpuPremultipliedAlpha != premultiplyAlpha) {
        MarkGpuRangeDirty(surface, {0, 0, surface->width, surface->height});
    }
    if (surface->gpuDirty) {
        const auto& dirty = surface->dirtyRectangle;
        const SDL_Rect rectangle {dirty[0], dirty[1], dirty[2] - dirty[0], dirty[3] - dirty[1]};
        const SDL_Surface* const input = surface->blitSurface.get();
        const auto* const pixels = static_cast<const std::uint8_t*>(input->pixels)
            + static_cast<std::size_t>(rectangle.y) * input->pitch
            + static_cast<std::size_t>(rectangle.x) * sizeof(std::uint32_t);
        const void* uploadPixels = pixels;
        int uploadPitch = input->pitch;
        std::unique_ptr<std::uint32_t[]> premultipliedPixels;
        if (premultiplyAlpha) {
            premultipliedPixels.reset(new (std::nothrow) std::uint32_t[
                static_cast<std::size_t>(rectangle.w) * rectangle.h]);
            if (premultipliedPixels == nullptr) {
                SDL_OutOfMemory();
                return failed();
            }
            uploadPitch = rectangle.w * static_cast<int>(sizeof(std::uint32_t));
            if (!SDL_PremultiplyAlpha(rectangle.w, rectangle.h, SDL_PIXELFORMAT_ARGB8888,
                    pixels, input->pitch, SDL_PIXELFORMAT_ARGB8888,
                    premultipliedPixels.get(), uploadPitch, false)) {
                return failed();
            }
            uploadPixels = premultipliedPixels.get();
        }
        if (!SDL_UpdateTexture(surface->gpuTexture.get(), &rectangle, uploadPixels, uploadPitch)) {
            return failed();
        }
        if (surface->graphicBytes != 0) { RecordGraphicUpload(*surface); }
        surface->gpuPremultipliedAlpha = premultiplyAlpha;
        surface->gpuDirty = false;
    }
    return surface->gpuTexture.get();
}

void ReleaseRendererGpuTextures(SDL_Renderer* const renderer) noexcept
{
    ClearSceneTextureUploads();
    gTextureSurfaceOwner.ReleaseGpuTextures(renderer);
}

TextureSurfaceBinding::~TextureSurfaceBinding()
{
    ReleaseTextureSurface(surface_);
}

void TextureSurfaceBinding::Bind(TextureSurface* const surface) noexcept
{
    TextureSurface* const retained = RetainTextureSurface(surface);
    ReleaseTextureSurface(surface_);
    surface_ = retained;
}

// 原函数：0x00523310。
void ResetTextureNodes_523310() noexcept
{
    const std::int32_t count = gTextureNodeCount;
    gTextureScanIndex = 0;
    if (count <= 0) {
        return;
    }
    for (std::int32_t index = 0; index < count; ++index) {
        auto& node = gTextureNodes[static_cast<std::size_t>(index)];
        node.imageNo = -1;
        node.reuseState = 0;
        node.next = nullptr;
    }
}

// NSM01：共享色盘切换不重建节点，仅使实际着色结果失效。
void InvalidateGraphicTexturePalettes() noexcept
{
    DiscardPreparedTextures();
    for (std::int32_t index = 0; index < gTextureNodeCount; ++index) {
        auto& node = gTextureNodes[static_cast<std::size_t>(index)];
        node.paletteChoice = -1;
        node.paletteVersion = -1;
    }
}

void InvalidateIndependentGraphicTextures() noexcept
{
    for (std::int32_t index = 0; index < gTextureNodeCount; ++index) {
        auto& node = gTextureNodes[static_cast<std::size_t>(index)];
        if (node.paletteIndex != 0) {
            node.paletteChoice = -1;
            node.paletteVersion = -1;
        }
    }
}

// 原函数：0x00523350。
std::int32_t InvalidateGraphicRefs_523350() noexcept
{
    const std::int32_t count = resource::gMaxGraphicCount;
    if (count <= 0) {
        return count;
    }

    gGraphicDxCache103CFA4->InvalidateReferences(count);
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(count) * 0x10u);
}

bool HasGraphicTexture(const std::uint32_t imageNo) noexcept
{
    if (!gGraphicDxCache103CFA4 || imageNo >= static_cast<std::uint32_t>(resource::gMaxGraphicCount)) {
        return false;
    }
    const auto* const head = gGraphicDxCache103CFA4->Read(imageNo).head;
    return head && head->surface && head->imageNo == static_cast<std::int32_t>(imageNo);
}

// 原函数：0x00522570。
std::int32_t LoadGraphic_522570(const std::int32_t imageNo)
{
    if (imageNo < 0 || imageNo >= resource::gMaxGraphicCount) {
        return 0;
    }
    if (HasGraphicTexture(imageNo)) {
        return 1;
    }
    DxGraphicEntry* const entry = gGraphicDxCache103CFA4->Ensure(imageNo);
    if (entry == nullptr) { return 0; }
    if (resource::ReadGraphicDataByIndex(
            imageNo,
            &resource::gGraphicDataPtr,
            &resource::gCurrentGraphicWidth,
            &resource::gCurrentGraphicHeight,
            &resource::gCurrentGraphicPaletteSize) == 0) {
        resource::gGraphicDataBuffer = -1;
        resource::gGraphicDataPtr = nullptr;
        resource::gCurrentGraphicHeight = 0;
        resource::gCurrentGraphicWidth = 0;
        resource::gCurrentGraphicPaletteSize = 0;
        return 0;
    }

    const auto width = static_cast<std::uint16_t>(resource::gCurrentGraphicWidth);
    resource::gGraphicDataBuffer = imageNo;
    entry->width = width;

    const auto height = static_cast<std::uint16_t>(resource::gCurrentGraphicHeight);
    entry->height = height;
    TakeGraphicDxCache_5222D0(imageNo, nullptr);
    return entry->head != nullptr ? 1 : 0;
}

std::uint16_t ReadGraphicAnimeActionFlags(const std::int32_t imageNo) noexcept
{
    return imageNo >= 0 && imageNo < resource::gMaxGraphicCount
        ? gGraphicDxCache103CFA4->Read(imageNo).animeActionFlags : 0;
}

bool SetGraphicAnimeActionFlags(const std::uint32_t imageNo, const std::uint16_t flags) noexcept
{
    if (imageNo < static_cast<std::uint32_t>(resource::gMaxGraphicCount)) {
        auto* entry = gGraphicDxCache103CFA4->Find(imageNo);
        if (entry == nullptr && flags == 0) { return true; }
        if (entry == nullptr) { entry = gGraphicDxCache103CFA4->Ensure(imageNo); }
        if (entry == nullptr) { return false; }
        entry->animeActionFlags = flags;
    }
    return true;
}

void ReadGraphicCoordinate(
    const std::int32_t imageNo, std::int16_t& x, std::int16_t& y) noexcept
{
    x = 0;
    y = 0;
    if (imageNo >= 0 && imageNo < resource::gMaxGraphicCount) {
        const auto& entry = gGraphicDxCache103CFA4->Read(imageNo);
        x = entry.coordinateX;
        y = entry.coordinateY;
    }
}

bool SetGraphicCoordinate(
    const std::uint32_t imageNo, const std::int16_t x, const std::int16_t y) noexcept
{
    if (imageNo < static_cast<std::uint32_t>(resource::gMaxGraphicCount)) {
        auto* entry = gGraphicDxCache103CFA4->Find(imageNo);
        if (entry == nullptr && x == 0 && y == 0) { return true; }
        if (entry == nullptr) { entry = gGraphicDxCache103CFA4->Ensure(imageNo); }
        if (entry == nullptr) { return false; }
        entry->coordinateX = x;
        entry->coordinateY = y;
    }
    return true;
}

std::int16_t ReadGraphicDxWidth(const std::int32_t imageNo) noexcept
{
    return static_cast<std::int16_t>(gGraphicDxCache103CFA4->Read(imageNo).width);
}

std::int16_t ReadGraphicDxHeight(const std::int32_t imageNo) noexcept
{
    return static_cast<std::int16_t>(gGraphicDxCache103CFA4->Read(imageNo).height);
}

std::int16_t ReadGraphicDxHeightFromEntries(
    const GraphicDxCache* const entries, const std::int32_t imageNo) noexcept
{
    return static_cast<std::int16_t>(entries->Read(imageNo).height);
}

std::int16_t ReadGraphicDxWidthFromEntries(
    const GraphicDxCache* const entries, const std::int32_t imageNo) noexcept
{
    return static_cast<std::int16_t>(entries->Read(imageNo).width);
}

std::int16_t ReadGraphicDxHeightFromField(const std::int32_t& imageNo) noexcept
{
    const GraphicDxCache* const entries = gGraphicDxCache103CFA4;
    const std::int32_t image = imageNo;
    return static_cast<std::int16_t>(entries->Read(image).height);
}

static std::int32_t NextTextureSlot(std::int32_t& cursor) noexcept
{
    const auto index = cursor;
    if (++cursor == gTextureNodeCount) { cursor = 0; }
    return index;
}

static TextureNode* AcquireGraphicNode(const std::uint64_t bytes) noexcept
{
    auto& stats = gGraphicTextureStats;
    if (bytes > kGraphicTextureBudgetBytes - stats.cpuBytes) {
        DiscardPreparedTextures();
    }
    auto available = kGraphicTextureBudgetBytes - stats.cpuBytes;
    if (bytes <= available && stats.nodeCount < static_cast<std::uint32_t>(gTextureNodeCount)) {
        // 还有空槽时不因扫描位置碰巧指向冷图而将它逐出。
        for (std::int32_t checked = 0; checked < gTextureNodeCount; ++checked) {
            auto& node = gTextureNodes[NextTextureSlot(gTextureScanIndex)];
            if (!node.surface) { return &node; }
        }
    }

    // 沿用环形扫描，先确认可以腾出足够字节。设备和绘制队列独立持有的面无法回收。
    std::array<std::uint16_t, kTextureNodeCapacity> candidates;
    std::size_t count = 0;
    auto cursor = gTextureScanIndex;
    for (std::int32_t checked = 0; checked < gTextureNodeCount; ++checked) {
        const auto index = NextTextureSlot(cursor);
        const auto& node = gTextureNodes[index];
        if (!node.surface || node.surface->references != 1) { continue; }
        // 取无符号帧差，跨越 UINT32_MAX 时仍保护当前帧及前两帧。
        if (node.imageNo != -1 && platform::gFrameCount - node.reuseState <= 2u) { continue; }
        candidates[count++] = static_cast<std::uint16_t>(index);
        available += node.surface->graphicBytes;
        if (available >= bytes) { break; }
    }
    if (count == 0 || available < bytes) { return nullptr; }
    for (std::size_t index = 0; index < count; ++index) {
        auto& node = gTextureNodes[candidates[index]];
        if (node.imageNo != -1) { ++stats.evictions; }
        ReleaseGraphicNodeSurface(node);
    }
    gTextureScanIndex = cursor;
    return &gTextureNodes[candidates[0]];
}

// 原函数：0x005222D0。
void TakeGraphicDxCache_5222D0(const std::int32_t imageNo, void* /*unusedSource*/)
{
    const auto width = static_cast<std::int32_t>(resource::gCurrentGraphicWidth);
    const auto height = static_cast<std::int32_t>(resource::gCurrentGraphicHeight);
    DxGraphicEntry* const entry = gGraphicDxCache103CFA4->Ensure(imageNo);
    if (entry == nullptr || HasGraphicTexture(imageNo)) { return; }
    entry->head = nullptr;
    if (width <= 0 || height <= 0) {
        const auto& info = resource::gGraphicInfo[imageNo];
        m_logw(L"[render] graphic %d has invalid resource dimensions: %dx%d (mapNo=%d, fileIndex=%d, offset=%u, length=%u)\n",
            imageNo, width, height, info.mapNo, static_cast<int>(info.fileIndex),
            static_cast<unsigned int>(info.offset), static_cast<unsigned int>(info.length));
        return;
    }
    const auto bytes = static_cast<std::uint64_t>(width) * height * sizeof(std::uint32_t);
    auto& stats = gGraphicTextureStats;
    if (bytes > kGraphicTextureBudgetBytes) {
        ++stats.budgetMisses;
        m_logw(L"[render] graphic %d exceeds texture cache capacity: %dx%d\n", imageNo, width, height);
        return;
    }
    TextureNode* const selected = AcquireGraphicNode(bytes);
    if (selected == nullptr) {
        ++stats.budgetMisses;
        m_logw(L"[render] graphic %d cannot fit while textures are in use: requested=%llu resident=%llu nodes=%u\n",
            imageNo, bytes, stats.cpuBytes, stats.nodeCount);
        return;
    }
    selected->surface = CreateGraphicSurface(width, height);
    if (selected->surface == nullptr) {
        ++stats.allocationFailures;
        m_logw(L"[render] graphic %d surface allocation failed: %dx%d\n", imageNo, width, height);
        return;
    }
    selected->surface->graphicImageNo = imageNo;
    ++stats.nodeCount;
    selected->imageNo = imageNo;
    selected->reuseState = platform::gFrameCount;
    selected->blockX = 0;
    selected->blockY = 0;
    selected->paletteChoice = -1;
    selected->paletteVersion = -1;
    selected->paletteIndex = 0;
    selected->next = nullptr;
    entry->head = selected;
}

const std::uint32_t* ResolveGraphicColors(DxGraphicEntry& entry, const std::int32_t imageNo,
    const bool original, const std::uint8_t* embeddedBgr, const bool loadEmbedded)
{
    const int choice = original ? 0 : gActivePalette;
    const auto version = static_cast<std::uint32_t>(original ? 0 : gPaletteFrameVersion);
    // 静态原色表也可能命中当前 0 号场景色和版本，沿用原 520B10 的引用判定。
    if (entry.palette && (entry.palette->activePalIndex != choice || entry.palette->frameIndex != version)) {
        entry.palette->imageNo = -1;
        entry.palette = nullptr;
    }
    if (!entry.palette) {
        resource::RuntimePaletteSource source;
        if (loadEmbedded) {
            if (!resource::ReadRuntimeGraphicPalette(imageNo, source)) return nullptr;
            embeddedBgr = source.data();
        }
        if (embeddedBgr) {
            entry.palette = LoadGraphicPalette32_44E290(imageNo, 2, original ? 0 : 1, embeddedBgr, nullptr);
        } else if (original) {
            entry.palette = LoadGraphicPalette32_44E290(imageNo, 0, 0, nullptr, nullptr);
        }
    }
    entry.flag = (loadEmbedded || embeddedBgr) ? 1 : 0;
    return entry.palette ? entry.palette->colors.data() : gPaletteAutoMap;
}

// 原函数：0x00520B10。
std::int32_t LoadGraphicTexture_520B10(
    const GraphicCacheItem32* const graphic, TextureNode* const texture)
{
    std::int32_t paletteChoice = gActivePalette;
    std::int32_t paletteVersion = gPaletteFrameVersion;
    const std::int32_t initialImageNo = graphic->imageNo;
    const std::uint8_t initialMixFlags = graphic->descriptor.mixFlags;
    DxGraphicEntry* const existingEntry = gGraphicDxCache103CFA4->Find(initialImageNo);
    if (existingEntry == nullptr) { return 0; }
    DxGraphicEntry& entry = *existingEntry;
    if ((initialMixFlags & GraphicMixFlag_OriginalPalette) != 0) {
        paletteChoice = 0;
        paletteVersion = 0;
    }

    if (texture->surface->pngContentDecoded) {
        // PNG 像素未变；同步元数据供 CompositeGraphicPixels 校验，不触发重读或上传。
        texture->paletteChoice = static_cast<std::int16_t>(paletteChoice);
        texture->paletteVersion = static_cast<std::int16_t>(paletteVersion);
        texture->paletteIndex = graphic->descriptor.paletteIndex;
        return 1;
    }

    const std::int16_t oldPaletteChoice = texture->paletteChoice;
    if (oldPaletteChoice == paletteChoice
        && texture->paletteVersion == paletteVersion) {
        const std::int16_t oldPaletteIndex = texture->paletteIndex;
        std::int16_t paletteIndex;
        paletteIndex = graphic->descriptor.paletteIndex;
        if (oldPaletteIndex == paletteIndex) {
            return 1;
        }
    }
    if (gRenderQueueMode103CF10 != 0 && entry.flag != 0 && oldPaletteChoice >= 0) {
        const std::int32_t uploadCount = gGraphicPaletteUploadCount;
        if (uploadCount >= 10) {
            return 1;
        }
        gGraphicPaletteUploadCount = uploadCount + 1;
    }

    // 原 520B9F：限流分支后重新核三字段，索引只在前两项相同时读取。
    if (texture->paletteChoice == paletteChoice
        && texture->paletteVersion == paletteVersion) {
        const std::int16_t oldPaletteIndex = texture->paletteIndex;
        std::int16_t paletteIndex;
        paletteIndex = graphic->descriptor.paletteIndex;
        if (oldPaletteIndex == paletteIndex) {
            return 1;
        }
    }

    const std::int32_t requestedImageNo = graphic->imageNo;
    const std::int32_t bufferedImageNo = resource::gGraphicDataBuffer;
    if (bufferedImageNo != requestedImageNo) {
        if (resource::ReadGraphicDataByIndex(
                requestedImageNo, &resource::gGraphicDataPtr,
                &resource::gCurrentGraphicWidth, &resource::gCurrentGraphicHeight,
                &resource::gCurrentGraphicPaletteSize) == 0) {
            resource::gGraphicDataPtr = nullptr;
            resource::gCurrentGraphicHeight = 0;
            resource::gCurrentGraphicWidth = 0;
            resource::gCurrentGraphicPaletteSize = 0;
            resource::gGraphicDataBuffer = -1;
            return 0;
        }
        resource::gGraphicDataBuffer = graphic->imageNo;
    }

    // GRT01：每图只有一个实际尺寸表面，不上传小块或边缘 padding。
    const std::int32_t width = std::bit_cast<std::int16_t>(entry.width);
    const std::int32_t height = std::bit_cast<std::int16_t>(entry.height);

    std::int16_t paletteIndex;
    paletteIndex = graphic->descriptor.paletteIndex;
    if (paletteIndex != 0) {
        const std::uint32_t* originalColors;
        const std::uint32_t* tonedColors;
        resource::GetIndependentPaletteColors32(paletteIndex, originalColors, tonedColors);
        if (originalColors != nullptr) {
            const std::uint8_t mixFlags = graphic->descriptor.mixFlags;
            const std::uint32_t* const colors =
                (mixFlags & GraphicMixFlag_OriginalPalette) == 0 ? tonedColors : originalColors;
            const std::int32_t sourceHeight = std::bit_cast<std::int16_t>(entry.height);
            const std::int32_t sourceBlockY = texture->blockY;
            const std::int32_t sourceBlockX = texture->blockX;
            TextureSurface* const surface = texture->surface;
            LoadTextureFromBuffer32_450400(
                surface, sourceBlockX, sourceHeight - sourceBlockY - 1,
                width, height, resource::gGraphicDataPtr,
                static_cast<std::int32_t>(resource::gCurrentGraphicWidth),
                colors);
        }
    } else {
        const auto* embedded = static_cast<std::int32_t>(resource::gCurrentGraphicPaletteSize) > 0
            ? resource::gGraphicDataPtr + resource::gCurrentGraphicWidth * resource::gCurrentGraphicHeight : nullptr;
        const auto* colors = ResolveGraphicColors(entry, requestedImageNo,
            (initialMixFlags & GraphicMixFlag_OriginalPalette) != 0, embedded);
        const std::int32_t sourceHeight = std::bit_cast<std::int16_t>(entry.height);
        const std::int32_t sourceBlockY = texture->blockY;
        const std::int32_t sourceBlockX = texture->blockX;
        TextureSurface* const surface = texture->surface;
        LoadTextureFromBuffer32_450400(
            surface, sourceBlockX, sourceHeight - sourceBlockY - 1,
            width, height, resource::gGraphicDataPtr,
            static_cast<std::int32_t>(resource::gCurrentGraphicWidth), colors);
    }
    texture->paletteChoice = static_cast<std::int16_t>(paletteChoice);
    texture->paletteVersion = static_cast<std::int16_t>(paletteVersion);
    texture->paletteIndex = graphic->descriptor.paletteIndex;
    return 1;
}

void BeginGraphicTextureRebuild() noexcept
{
    ClearSceneTextureUploads();
    ClearIndexedSprites();
    gRebuildingGraphicTextures = true;
}

void EndGraphicTextureRebuild() noexcept
{
    gRebuildingGraphicTextures = false;
}

// 原函数：0x005231A0。
std::int32_t BuildSurfaceCache_5231A0()
{
    const bool reuseNodes = gRebuildingGraphicTextures && gTextureNodeCount > 0;
    if (!reuseNodes) {
        ReleaseTextureNodeSurfaces_44C408();
        gTextureNodeCount = 0;
    }
    gTexturePreferredCount = 0;
    gTextureFallbackCount = 0;

    if (!CreateCpuAutoMapSurface()) {
        platform::ShowWideMessage(L"AutoMap作业用Surface产生失败。" /* 原58D398「AutoMap作業用Surface產生失敗。」；正文30B，字面量隐式追加唯一NUL。 */, kSurfaceFailureCaption, 0x10);
        return 0;
    }

    if (!CreateCpuTempSurface() && !CreateCpuTempSurfaceFallback()) {
        platform::ShowWideMessage(L"建立战斗画面错误" /* 原58D384「建立戰鬥畫面錯誤」；正文16B，字面量隐式追加唯一NUL。 */, kSurfaceFailureCaption, 0x10);
        return 0;
    }

    // 同资源设备重建时 GPU 已失效，CPU 表面和图号映射仍可按原绘制顺序使用。
    if (reuseNodes) { return 1; }
    // GRT01：只初始化索引槽；真实尺寸的整图表面在首次加载时分配。
    gTextureNodeCount = static_cast<std::int32_t>(kTextureNodeCapacity);
    ResetTextureNodes_523310();
    static_cast<void>(InvalidateGraphicRefs_523350());
    return 1;
}

// 原函数：0x00451310。
void FillTextureBlack_451310(TextureSurface* const surface) noexcept
{
    surface->pngContentDecoded = false;
    MarkTextureSurfaceModified(surface);
    const std::size_t pixelCount =
        static_cast<std::size_t>(surface->width) * static_cast<std::size_t>(surface->height);
    std::fill_n(surface->pixels.get(), pixelCount, 0u);
}

std::int32_t BlitTextureToBack(
    TextureSurface* const surface, const TextureRectangle& source,
    const TextureRectangle& destination, const bool alphaBlend)
{
    constexpr auto failure = std::bit_cast<std::int32_t>(0x80004005u);
    constexpr auto surfaceBusy = std::bit_cast<std::int32_t>(0x887601AEu);
    SDL_Surface* const back = GetCpuBackSdlSurface();
    if (surface == nullptr || back == nullptr) {
        return failure;
    }
    SDL_Surface* const input = surface->blitSurface.get();
    if (((input->flags | back->flags) & SDL_SURFACE_LOCKED) != 0) {
        return surfaceBusy;
    }
    const bool blend = alphaBlend || SDL_SurfaceHasColorKey(input);
    return DrawGpuTexture(surface,
        {static_cast<float>(source[0]), static_cast<float>(source[1]),
         static_cast<float>(source[2]), static_cast<float>(source[3])},
        {static_cast<float>(destination[0]), static_cast<float>(destination[1]),
         static_cast<float>(destination[2]), static_cast<float>(destination[3])}, 0xFFFFFFFFu,
        blend ? LegacyTextureBlend::SourceAlpha : LegacyTextureBlend::One,
        blend ? LegacyTextureBlend::InverseSourceAlpha : LegacyTextureBlend::Zero) ? 0 : failure;
}

static void CopyTexturePixels(
    TextureSurface* const surface, const std::int32_t x, const std::int32_t y,
    const std::int32_t width, const std::int32_t height,
    const std::uint8_t* const source, const std::int32_t sourceWidth,
    const std::uint32_t* const palette, const resource::GraphicBufferFormat format,
    const std::int32_t sourceHeight) noexcept
{
    surface->pngContentDecoded = false;
    MarkTextureSurfaceModified(surface);
    const bool whole = surface->graphicImageNo >= 0 && x == 0 && y == sourceHeight - 1
        && width == sourceWidth && height == sourceHeight && width == surface->width && height == surface->height;
    if (format == resource::GraphicBufferFormat::Rgba8) {
        // 运行包已还原存储镜像。沿用原 PNG 的矩形原点，只转换通道，不预乘 Alpha。
        const auto sourceY = sourceHeight - y - 1;
        if (x < 0 || sourceY < 0 || width <= 0 || height <= 0
            || width > sourceWidth - x || height > sourceHeight - sourceY
            || width > surface->width || height > surface->height) {
            return;
        }
        for (std::int32_t row = 0; row < height; ++row) {
            const auto* rgba = source + ((sourceY + row) * sourceWidth + x) * 4;
            auto* target = surface->pixels.get() + row * surface->width;
            for (std::int32_t column = 0; column < width; ++column, rgba += 4) {
                target[column] = (static_cast<std::uint32_t>(rgba[3]) << 24)
                    | (static_cast<std::uint32_t>(rgba[0]) << 16)
                    | (static_cast<std::uint32_t>(rgba[1]) << 8) | rgba[2];
            }
        }
        surface->pngContentDecoded = true;
        surface->hdSource = whole;
        return;
    }
    if (format == resource::GraphicBufferFormat::Legacy && resource::IsPngGraphicData(source)) {
        const auto readBe = [](const std::uint8_t* bytes) {
            return (static_cast<std::uint32_t>(bytes[0]) << 24)
                | (static_cast<std::uint32_t>(bytes[1]) << 16)
                | (static_cast<std::uint32_t>(bytes[2]) << 8)
                | static_cast<std::uint32_t>(bytes[3]);
        };
        std::int32_t pngWidth = 0;
        std::int32_t pngHeight = 0;
        if (std::memcmp(source + 12, "IHDR", 4) == 0) {
            pngWidth = static_cast<std::int32_t>(readBe(source + 16));
            pngHeight = static_cast<std::int32_t>(readBe(source + 20));
        }
        const std::int32_t sourceY = pngHeight - y - 1;
        const std::int32_t copyWidth = std::min(width, pngWidth - x);
        const std::int32_t copyHeight = std::min(height, pngHeight - sourceY);
        if (copyWidth <= 0 || copyHeight <= 0) {
            return;
        }
        std::vector<std::uint32_t> pixels(
            static_cast<std::size_t>(copyWidth) * static_cast<std::size_t>(copyHeight));
        const std::size_t length = resource::gGraphicInfo[resource::gGraphicDataBuffer].length;
        const bool decoded = ReadPngRectangle({source, length}, x, sourceY, copyWidth, copyHeight, pixels)
            == pixels.size() * sizeof(std::uint32_t);
        // 参考不以解码返回值改变上传标记；失败区域仍为清零像素。
        FillTextureBlack_451310(surface);
        for (std::int32_t row = 0; row < copyHeight; ++row) {
            std::memcpy(surface->pixels.get() + row * surface->width, pixels.data() + row * copyWidth,
                static_cast<std::size_t>(copyWidth) * sizeof(std::uint32_t));
        }
        surface->pngContentDecoded = decoded;
        return;
    }
    if (height <= 0) {
        return;
    }

    // GRT04：原 0x523278／0x44C896 使用零色色键，与 GraphicInfo.flag 无关。
    // 查表后的 RGB 零色转透明 Alpha；调色板已将普通黑色映射为非零值。
    if (whole && format == resource::GraphicBufferFormat::Indexed8 && FindHdRegion(surface->graphicImageNo)) {
        if (!surface->hdColors) surface->hdColors.reset(new (std::nothrow) SpritePalette);
        if (surface->hdColors) {
            std::copy_n(palette ? palette : gPaletteAutoMap, 256, surface->hdColors->begin());
            surface->hdSource = true;
        }
    }
    const std::uint8_t* row = source + y * sourceWidth + x;
    std::uint32_t* target = surface->pixels.get();
    for (std::int32_t rowIndex = 0; rowIndex < height; ++rowIndex) {
        for (std::int32_t column = 0; column < width; ++column) {
            const std::uint8_t index = row[column];
            target[column] = palette != nullptr ? palette[index] : gPaletteAutoMap[index];
            const std::uint32_t color = target[column] & 0x00FFFFFFu;
            target[column] = color | (color != 0 ? 0xFF000000u : 0u);
        }
        if (rowIndex + 1 < height) {
            row -= sourceWidth;
        }
        target += surface->width;
    }
}

// 原函数：0x00450400。
void LoadTextureFromBuffer32_450400(
    TextureSurface* const surface, const std::int32_t x, const std::int32_t y,
    const std::int32_t width, const std::int32_t height,
    const std::uint8_t* const source, const std::int32_t sourceWidth,
    const std::uint32_t* const palette) noexcept
{
    CopyTexturePixels(surface, x, y, width, height, source, sourceWidth, palette,
        resource::BufferedGraphicFormat(), static_cast<std::int32_t>(resource::gCurrentGraphicHeight));
}

TextureSurface* CreateSceneTexture(const resource::CachedRuntimeGraphic& graphic,
    const std::uint32_t* colors) noexcept
{
    const auto bytes = static_cast<std::uint64_t>(graphic.width) * graphic.height * sizeof(std::uint32_t);
    if (gRebuildingGraphicTextures || !gGraphicDxCache103CFA4 || gTextureNodeCount <= 0
        || bytes > kGraphicTextureBudgetBytes - gGraphicTextureStats.cpuBytes) return nullptr;
    auto* const surface = CreateGraphicSurface(graphic.width, graphic.height);
    if (!surface) return nullptr;
    PaletteCacheItem embedded;
    if (!colors && graphic.palette) {
        ExpandGraphicPalette(embedded, graphic.palette, 3, true);
        colors = embedded.colors.data();
    }
    CopyTexturePixels(surface, 0, graphic.height - 1, graphic.width, graphic.height,
        graphic.pixels, graphic.width, colors, graphic.format, graphic.height);
    return surface;
}

void ReleaseTextureNodeSurfaces_44C408() noexcept
{
    // 销毁呈现器时会在释放 SDL_Renderer 前撤掉该设备的所有 GPU 纹理。
    ClearSceneTextureUploads();
    ClearIndexedSprites();
    if (gRebuildingGraphicTextures) { return; }
    const std::int32_t initialCount = gTextureNodeCount;
    if (initialCount <= 0) {
        return;
    }

    std::int32_t index = 0;
    TextureNode* node = gTextureNodes.data();
    for (;;) {
        TextureSurface* const surface = node->surface;
        if (surface != nullptr) {
            ReleaseGraphicNodeSurface(*node);
        }
        const std::int32_t currentCount = gTextureNodeCount;
        ++index;
        ++node;
        if (index >= currentCount) {
            break;
        }
    }
}

// 原函数：0x0044CD80。
TextureSurface* TransformTextureSurface_44CD80(
    session::ClientSession& session,
    TextureSurface* const source, const std::int32_t imageNo, const std::int16_t paletteIndex,
    const std::uint8_t flipX, const std::uint8_t flipY,
    const std::int32_t* const sourceRectangle, const std::int32_t* const keyRectangle)
{
    if (source == nullptr) {
        return nullptr;
    }
    const SurfaceTransformKey key {
        source, imageNo, paletteIndex,
        {keyRectangle[0], keyRectangle[1], keyRectangle[2], keyRectangle[3]}
    };
    auto& cache = session.WorldScene().sceneType == 10
        ? (*gSurfaceTransforms62A630) : (*gSurfaceTransforms629300);
    const auto found = cache.find(key);
    if (found != cache.end()) {
        if (found->second != nullptr) {
            return found->second;
        }
        found->second = nullptr;
    }

    const std::int32_t surfaceWidth = source->width;
    std::int32_t sourceX = sourceRectangle[0];
    if (sourceX < 0) {
        sourceX = 0;
    }
    const std::int32_t width = sourceRectangle[2];
    const std::int32_t height = sourceRectangle[3];
    TextureSurface* const transformed = CreateTextureSurface_44C6D0(
        static_cast<std::int16_t>(source->width),
        static_cast<std::int16_t>(source->height), 0, 0x4000);
    if (transformed == nullptr) {
        return source;
    }
    for (std::int32_t y = 0; y < height; ++y) {
        const std::int32_t sourceY = flipY != 0 ? height - 1 - y : y;
        const std::uint32_t* const sourceRow = source->pixels.get() + sourceY * surfaceWidth;
        std::uint32_t* const targetRow = transformed->pixels.get() + y * transformed->width;
        for (std::int32_t x = 0; x < width; ++x) {
            std::int32_t sourceColumn = flipX != 0 ? width - 1 - x : x;
            // 原 44D1F7–44D205：仅在和小于面宽时加起点，否则仍取未加起点的列。
            if (sourceX + sourceColumn < surfaceWidth) {
                sourceColumn += sourceX;
            }
            targetRow[x] = sourceRow[sourceColumn];
        }
    }

    // 原尾部重新读取矩形与场景后插入；翻转位本身不进入缓存键。
    const SurfaceTransformKey publishedKey {
        source, imageNo, paletteIndex,
        {keyRectangle[0], keyRectangle[1], keyRectangle[2], keyRectangle[3]}
    };
    auto& publishedCache = session.WorldScene().sceneType == 10
        ? (*gSurfaceTransforms62A630) : (*gSurfaceTransforms629300);
    publishedCache[publishedKey] = transformed;
    return publishedCache[publishedKey];
}

static void ReleaseTransforms(SurfaceTransformCache& cache) noexcept
{
    auto current = cache.begin();
    while (current != cache.end()) {
        gTextureSurfaceOwner.Release(current->second);
        current->second = nullptr;
        current = cache.erase(current);
    }
}

// 原函数：0x0044D490。
void ClearSurfaceTransformCache_44D490(session::ClientSession& session)
{
    ReleaseTransforms(session.WorldScene().sceneType == 10
        ? *gSurfaceTransforms62A630 : *gSurfaceTransforms629300);
}

void ClearBinTextureCaches() noexcept
{
    if (gSurfaceTransforms62A630) ReleaseTransforms(*gSurfaceTransforms62A630);
    if (gSurfaceTransforms629300) ReleaseTransforms(*gSurfaceTransforms629300);
    ReleaseTextureNodeSurfaces_44C408();
    ResetTextureNodes_523310();
}

} // namespace cg::render

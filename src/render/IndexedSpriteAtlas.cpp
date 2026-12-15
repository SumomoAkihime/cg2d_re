#include "IndexedSpriteAtlas.hpp"

#include "GraphicDxCacheState.hpp"
#include "HdSprites.hpp"
#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/render/GraphicDxCache.hpp"
#include "cg/render/GraphicPaletteCache.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/Palette.hpp"
#include "cg/render/RendererResources.hpp"
#include "cg/render/SceneTextureUploads.hpp"
#include "cg/render/SdlPresenter.hpp"
#include "cg/render/SurfaceState.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/resource/GraphicRead.hpp"

#include <d3d11.h>

#include <algorithm>
#include <cstring>
#include <new>

namespace cg::render {
namespace {

IndexedSpriteAtlas* activeAtlas{}; // 借用当前呈现器中的实例。
IndexedSpriteStats stats;
constexpr std::size_t kEntriesPerPage = 256;

const std::uint32_t* SpriteColors(const GraphicCacheItem32& graphic,
    const resource::RuntimeSprite& sprite, DxGraphicEntry& entry)
{
    const bool original = (graphic.descriptor.mixFlags & GraphicMixFlag_OriginalPalette) != 0;
    // 点击、地图合成等入口可为同一图号保留 CPU 表面。换色后禁止再命中先前的快照。
    if (auto* node = entry.head; node && (node->paletteChoice != (original ? 0 : gActivePalette)
            || node->paletteVersion != (original ? 0 : gPaletteFrameVersion)
            || node->paletteIndex != graphic.descriptor.paletteIndex)) {
        node->paletteChoice = -1;
        node->paletteVersion = -1;
    }
    if (graphic.descriptor.paletteIndex != 0) {
        const std::uint32_t* base{};
        const std::uint32_t* toned{};
        resource::GetIndependentPaletteColors32(graphic.descriptor.paletteIndex, base, toned);
        return original ? base : toned;
    }
    return ResolveGraphicColors(entry, graphic.imageNo, original, nullptr, sprite.embedded);
}

// 在同一工作区内从后向前扩展，每边复制一个边缘像素。原始行序由 UV 处理。
void PadIndices(std::uint8_t* data, const int width, const int height) noexcept
{
    const int pitch = width + 2;
    for (int y = height - 1; y >= 0; --y) {
        auto* row = data + (y + 1) * pitch;
        std::memmove(row + 1, data + y * width, width);
        row[0] = row[1];
        row[width + 1] = row[width];
    }
    std::memcpy(data, data + pitch, pitch);
    std::memcpy(data + (height + 1) * pitch, data + height * pitch, pitch);
}

ID3D11Texture2D* IndexPlane(SDL_Texture* texture) noexcept
{
    return static_cast<ID3D11Texture2D*>(SDL_GetPointerProperty(
        SDL_GetTextureProperties(texture), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
}

bool UploadIndices(SDL_Renderer* renderer, SDL_Texture* texture, const SDL_Rect& rect,
    const std::uint8_t* indices) noexcept
{
    auto* plane = IndexPlane(texture);
    D3D11_TEXTURE2D_DESC desc{};
    if (plane) plane->GetDesc(&desc);
    if (desc.Format != DXGI_FORMAT_R8_UNORM || desc.Usage != D3D11_USAGE_DEFAULT) {
        return SDL_UpdateTexture(texture, &rect, indices, rect.w);
    }
    // SDL 的逐矩形更新会为每张小图创建暂存纹理。先提交 SDL 队列，再写入页内新区域。
    if (!SDL_FlushRenderer(renderer)) return false;
    const D3D11_BOX box{static_cast<UINT>(rect.x), static_cast<UINT>(rect.y), 0,
        static_cast<UINT>(rect.x + rect.w), static_cast<UINT>(rect.y + rect.h), 1};
    ID3D11Device* device{};
    plane->GetDevice(&device);
    ID3D11DeviceContext* context{};
    device->GetImmediateContext(&context);
    context->UpdateSubresource(plane, 0, &box, indices, rect.w, 0);
    context->Release();
    const bool ready = SUCCEEDED(device->GetDeviceRemovedReason());
    device->Release();
    return ready;
}

} // namespace

IndexedSpriteStats GetIndexedSpriteStats() noexcept
{
    return stats;
}

void IndexedSpriteAtlas::Attach(SDL_Renderer* renderer, SdlPresenter& presenter) noexcept
{
    const auto* name = SDL_GetRendererName(renderer);
    if (activeAtlas || !name || std::strcmp(name, "direct3d11") != 0) return;
    const auto props = SDL_GetRendererProperties(renderer);
    if (SDL_GetNumberProperty(props, SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0) < kSide) return;
    // SDL 也能通过 CPU 模拟 INDEX8。只在设备声明原生支持时启用。
    auto* formats = static_cast<const SDL_PixelFormat*>(
        SDL_GetPointerProperty(props, SDL_PROP_RENDERER_TEXTURE_FORMATS_POINTER, nullptr));
    if (!formats) return;
    while (*formats != SDL_PIXELFORMAT_UNKNOWN && *formats != SDL_PIXELFORMAT_INDEX8) ++formats;
    if (*formats != SDL_PIXELFORMAT_INDEX8) return;
    presenter_ = &presenter;
    renderer_ = renderer;
    activeAtlas = this;
    stats.available = true;
}

void IndexedSpriteAtlas::Detach() noexcept
{
    if (activeAtlas != this) return;
    ClearIndexedSprites();
    activeAtlas = nullptr;
    presenter_ = nullptr;
    renderer_ = nullptr;
    stats.available = false;
}

void ClearIndexedSprites() noexcept
{
    if (!activeAtlas) return;
    DiscardPreparedTextures();
    activeAtlas->Clear();
}

void IndexedSpriteAtlas::Clear() noexcept
{
    entries_.clear();
    for (std::size_t i = 0; i < pages_.size(); ++i) {
        if (pages_[i].views[0].texture) DropPage(i);
    }
}

void IndexedSpriteAtlas::DropPage(const std::size_t index) noexcept
{
    auto& page = pages_[index];
    std::erase_if(entries_, [index](const auto& entry) { return entry.second.page == index; });
    std::uint64_t bytes = kSide * kSide;
    for (auto& view : page.views) {
        if (!view.texture) break;
        SDL_DestroyTexture(view.texture);
        bytes += kPaletteBytes;
    }
    page = {};
    --stats.pages;
    stats.entries = static_cast<std::uint32_t>(entries_.size());
    stats.gpuBytes -= bytes;
    AccountAtlasPage(bytes, false);
}

SDL_Texture* CreateIndexView(SDL_Renderer* renderer, SDL_Texture* base, const int width, const int height) noexcept
{
    SDL_Texture* texture{};
    if (base) {
        // 每个 SDL 纹理有独立的着色器资源视图。D3D11 只为底层 R8 像素分配一次存储。
        auto* const indices = IndexPlane(base);
        if (!indices) return nullptr;
        const auto props = SDL_CreateProperties();
        if (!props) return nullptr;
        if (SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_INDEX8)
            && SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, width)
            && SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, height)
            && SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_D3D11_TEXTURE_POINTER, indices)) {
            texture = SDL_CreateTextureWithProperties(renderer, props);
        }
        SDL_DestroyProperties(props);
        if (texture && IndexPlane(texture) != indices) {
            SDL_DestroyTexture(texture);
            return nullptr;
        }
    } else {
        texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_INDEX8, SDL_TEXTUREACCESS_STATIC, width, height);
    }
    if (!texture) return nullptr;
    auto* palette = SDL_CreatePalette(256);
    const bool ready = palette && SDL_SetTexturePalette(texture, palette)
        && SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
    if (palette) SDL_DestroyPalette(palette); // 纹理持有自己的引用。
    if (!ready) {
        SDL_DestroyTexture(texture);
        return nullptr;
    }
    return texture;
}

bool IndexedSpriteAtlas::CreateView(Page& page, PaletteView& view) noexcept
{
    auto* const base = page.views[0].texture;
    view.texture = CreateIndexView(renderer_, base, kSide, kSide);
    if (!view.texture) return false;
    const auto bytes = base ? kPaletteBytes : kPageBytes;
    if (!base) ++stats.pages;
    stats.gpuBytes += bytes;
    stats.peakGpuBytes = std::max(stats.peakGpuBytes, stats.gpuBytes);
    AccountAtlasPage(bytes, true);
    return true;
}

IndexedSpriteAtlas::PaletteView& IndexedSpriteAtlas::FindView(Page& page,
    const std::array<std::uint32_t, 256>& colors) noexcept
{
    auto* oldest = &page.views[0];
    for (auto& view : page.views) {
        if (!view.texture) {
            const auto budget = GetGraphicTextureStats();
            if (!page.singleView && budget.gpuBytes + kPaletteBytes <= budget.budgetBytes) {
                if (CreateView(page, view)) return view;
                page.singleView = true;
            }
            break;
        }
        if (!view.lastUse || view.colors == colors) return view;
        if (view.lastUse < oldest->lastUse) oldest = &view;
    }
    return *oldest;
}

IndexedSpriteAtlas::Result IndexedSpriteAtlas::FindSpace(const int width, const int height,
    const bool cachedOnly, Location& location) noexcept
{
    std::size_t empty = kPageCount;
    std::size_t cold = kPageCount;
    std::uint32_t oldest = 2;
    for (std::size_t i = 0; i < pages_.size(); ++i) {
        const auto& page = pages_[i];
        if (!page.views[0].texture) {
            if (empty == kPageCount) empty = i;
            continue;
        }
        const auto age = platform::gFrameCount - page.lastFrame;
        if (!page.prepared && age > oldest) {
            cold = i;
            oldest = age;
        }
        const bool newline = page.nextX + width > kSide;
        const int y = newline ? page.nextY + page.rowHeight : page.nextY;
        if (page.entries < kEntriesPerPage && y + height <= kSide) {
            location = {i, newline ? 0 : page.nextX, y, cachedOnly};
            return Result::Ready;
        }
    }
    const auto budget = GetGraphicTextureStats();
    if (empty == kPageCount || budget.gpuBytes + kPageBytes > budget.budgetBytes) {
        // 预上传只用空闲空间。当前及前两帧、尚待领取的页都受保护。
        if (cachedOnly || cold == kPageCount) return Result::Unavailable;
        empty = cold;
        DropPage(cold);
        ++stats.evictions;
    }
    if (!CreateView(pages_[empty], pages_[empty].views[0])) return Result::Failed;
    location = {empty, 0, 0, cachedOnly};
    return Result::Ready;
}

bool IndexedSpriteAtlas::Contains(const std::uint32_t pixel) const noexcept
{
    return entries_.contains(pixel);
}

IndexedSpriteAtlas::Result IndexedSpriteAtlas::Upload(
    const resource::RuntimeSprite& sprite, const bool cachedOnly) noexcept
{
    if (Contains(sprite.pixel)) return Result::Ready;
    const int width = sprite.width + kPadding;
    const int height = sprite.height + kPadding;
    if (width > kSide || height > kSide || sprite.width <= 0 || sprite.height <= 0) return Result::Unavailable;
    static std::array<std::uint8_t, kSide * kSide> scratch;
    const auto size = static_cast<std::size_t>(sprite.width) * sprite.height;
    if (!resource::CopySpriteIndices(sprite.pixel, std::span(scratch).first(size), cachedOnly)) {
        return cachedOnly ? Result::Pending : Result::Failed;
    }
    Location location{};
    const auto result = FindSpace(width, height, cachedOnly, location);
    if (result != Result::Ready) return result;
    auto& page = pages_[location.page];
    const SDL_Rect rect{location.x, location.y, width, height};
    PadIndices(scratch.data(), sprite.width, sprite.height);
    try {
        entries_.emplace(sprite.pixel, location);
    } catch (const std::bad_alloc&) {
        return Result::Failed;
    }
    if (!UploadIndices(renderer_, page.views[0].texture, rect, scratch.data())) {
        entries_.erase(sprite.pixel);
        return Result::Failed;
    }
    if (page.nextY != rect.y) page.rowHeight = 0;
    page.nextX = rect.x + width;
    page.nextY = rect.y;
    page.rowHeight = std::max(page.rowHeight, height);
    page.lastFrame = platform::gFrameCount;
    ++page.entries;
    if (cachedOnly) ++page.prepared;
    ++stats.entries;
    ++stats.indexUploads;
    const auto bytes = static_cast<std::uint64_t>(width) * height;
    stats.indexBytes += bytes;
    RecordGraphicTransfer(bytes);
    return Result::Ready;
}

void IndexedSpriteAtlas::FinishPreparation(const std::uint32_t pixel, const bool used) noexcept
{
    const auto it = entries_.find(pixel);
    if (it == entries_.end() || !it->second.prepared) return;
    auto& page = pages_[it->second.page];
    --page.prepared;
    if (used) {
        it->second.prepared = false;
    } else {
        // 已提交的其他位置保持稳定，洞随整页淘汰回收。
        entries_.erase(it);
        --stats.entries;
    }
}

bool GetAtlasSprite(const std::uint32_t imageNo, resource::RuntimeSprite& sprite) noexcept
{
    if (!activeAtlas || !gRenderer || !GetLegacyTextureState().textureDrawingEnabled
        || !resource::DescribeRuntimeSprite(imageNo, sprite)) return false;
    constexpr int limit = IndexedSpriteAtlas::kSide - IndexedSpriteAtlas::kPadding;
    // 保留旧队列每帧至多刷新 10 张内嵌表图的行为。
    return sprite.width <= limit && sprite.height <= limit && (!sprite.embedded || !gRenderQueueMode103CF10);
}

bool HasAtlasSprite(const std::uint32_t imageNo) noexcept
{
    if (FindHdRegion(imageNo)) return true;
    resource::RuntimeSprite sprite;
    return GetAtlasSprite(imageNo, sprite) && activeAtlas->Contains(sprite.pixel);
}

IndexedSpriteAtlas::Result PrepareAtlasSprite(SDL_Renderer* renderer,
    const resource::RuntimeSprite& sprite) noexcept
{
    if (!activeAtlas || !activeAtlas->Owns(renderer) || activeAtlas->Contains(sprite.pixel)) {
        return IndexedSpriteAtlas::Result::Unavailable;
    }
    const auto result = activeAtlas->Upload(sprite, true);
    if (result == IndexedSpriteAtlas::Result::Failed) ++stats.failures;
    return result;
}

void DiscardAtlasSprite(const std::uint32_t pixel) noexcept
{
    if (activeAtlas) activeAtlas->FinishPreparation(pixel, false);
}

bool IndexedSpriteAtlas::Submit(const std::size_t index,
    const std::array<std::uint32_t, 256>& colors, const SDL_BlendMode blend,
    const std::span<const SDL_Vertex> vertices) noexcept
{
    if (index == kPageCount) {
        auto* texture = HdIndexedTexture(colors);
        return texture && SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST)
            && SDL_SetTextureBlendMode(texture, blend) && presenter_->DrawIndexedGeometry(texture, vertices);
    }
    auto& page = pages_[index];
    if (!page.views[0].texture) return false;
    auto& view = FindView(page, colors);
    if (!SDL_SetTextureBlendMode(view.texture, blend)) return false;
    const bool changed = !view.lastUse || view.colors != colors;
    if (changed) {
        // 同一个 SDL_Palette 只改版本。SDL 在更新其 GPU 表之前提交仍引用旧版本的命令。
        if (!SetSpritePalette(view.texture, colors)) return false;
        view.lastUse = 0;
    }
    if (!presenter_->DrawIndexedGeometry(view.texture, vertices)) return false;
    view.lastUse = stats.batches + 1;
    if (changed) {
        view.colors = colors;
        ++stats.paletteUploads;
        stats.paletteBytes += kPaletteBytes;
        RecordGraphicTransfer(kPaletteBytes);
    }
    return true;
}

bool IndexedSpriteBatch::Flush()
{
    if (!count_) return true;
    const auto size = count_;
    count_ = 0;
    if (activeAtlas && activeAtlas->Submit(page_, colors_, blend_, std::span(vertices_).first(6 * size))) {
        stats.sprites += size;
        ++stats.batches;
        return true;
    }
    ++stats.failures;
    stats.fallbacks += size;
    for (std::size_t i = 0; i < size; ++i) fallback_(commands_[i]);
    return false;
}

void IndexedSpriteBatch::AddQuad(GraphicCacheItem32& graphic, TextureRectangle source,
    const TextureRectangle& destination, const resource::RuntimeSprite& sprite,
    const IndexedSpriteAtlas::Location& location, const HdRegion* hd) noexcept
{
    const auto flags = graphic.descriptor.mixFlags;
    if (flags & GraphicMixFlag_FlipX) std::swap(source[0], source[2]);
    if (flags & GraphicMixFlag_FlipY) std::swap(source[1], source[3]);
    const auto color = graphic.descriptor.color;
    const SDL_FColor modulation{((color >> 16) & 255) / 255.f, ((color >> 8) & 255) / 255.f,
        (color & 255) / 255.f, (color >> 24) / 255.f};
    const auto vertex = [&](const int x, const int y) {
        const int u = sprite.flipX ? sprite.width - source[x] : source[x];
        const int v = hd ? source[y] : sprite.height - source[y];
        const int scale = hd ? 2 : 1;
        const int width = hd ? hd->atlasWidth : IndexedSpriteAtlas::kSide;
        const int height = hd ? hd->atlasHeight : IndexedSpriteAtlas::kSide;
        return SDL_Vertex{{static_cast<float>(destination[x]), static_cast<float>(destination[y])},
            modulation, {static_cast<float>(location.x + 1 + u * scale) / width,
                static_cast<float>(location.y + 1 + v * scale) / height}};
    };
    auto* quad = vertices_.data() + count_ * 6;
    quad[0] = vertex(0, 1);
    quad[1] = vertex(2, 1);
    quad[2] = vertex(2, 3);
    quad[3] = quad[0];
    quad[4] = quad[2];
    quad[5] = vertex(0, 3);
    commands_[count_++] = &graphic;
}

bool IndexedSpriteBatch::Queue(GraphicCacheItem32& graphic, const resource::RuntimeSprite& sprite)
{
    const auto* action = graphic.reference.action;
    if (action && (yobi::GetYobiActionScaleX(action) != 1.f || yobi::GetYobiActionScaleY(action) != 1.f)) {
        return false;
    }
    auto& desc = graphic.descriptor;
    if (graphic.batchType == 0) {
        desc.sourceX = desc.sourceY = 0;
        desc.sourceWidth = static_cast<std::int16_t>(sprite.width);
        desc.sourceHeight = static_cast<std::int16_t>(sprite.height);
    }
    // 对源画布之外的裁剪仍由原入口修改队列坐标，避免回放时重复移动。
    TextureRectangle source{desc.sourceX, desc.sourceY,
        desc.sourceX + desc.sourceWidth, desc.sourceY + desc.sourceHeight};
    if (source[0] < 0 || source[1] < 0 || source[2] > sprite.width || source[3] > sprite.height
        || desc.sourceWidth <= 0 || desc.sourceHeight <= 0) return false;
    auto* entry = gGraphicDxCache103CFA4->Ensure(graphic.imageNo);
    if (!entry) return false;
    entry->width = static_cast<std::uint16_t>(sprite.width);
    entry->height = static_cast<std::uint16_t>(sprite.height);
    // 旧队列先处理色表再进行屏幕裁剪。画面外的原色请求也会影响接下来的同图绘制。
    const auto* colors = SpriteColors(graphic, sprite, *entry);
    if (!colors) return false;
    if (entry->palette) entry->palette->dirtyCount = 0;
    const int dx = (desc.mixFlags & GraphicMixFlag_FlipX) ? sprite.width - desc.sourceWidth : 0;
    const int dy = (desc.mixFlags & GraphicMixFlag_FlipY) ? sprite.height - desc.sourceHeight : 0;
    TextureRectangle destination;
    if (!ClipIntegerTexture(graphic.x + dx, graphic.y + dy, source, desc.mixFlags, destination)) return true;

    auto& atlas = *activeAtlas;
    const auto* hd = FindHdRegion(graphic.imageNo);
    IndexedSpriteAtlas::Location location{};
    if (hd) {
        location = {IndexedSpriteAtlas::kPageCount, hd->x - 1, hd->y - 1, false};
    } else {
        const auto result = atlas.Upload(sprite, false);
        if (result != IndexedSpriteAtlas::Result::Ready) {
            if (result == IndexedSpriteAtlas::Result::Failed) ++stats.failures;
            return false;
        }
        location = atlas.entries_.find(sprite.pixel)->second;
    }
    const auto blend = (desc.mixFlags & GraphicMixFlag_Additive) ? SDL_BLENDMODE_ADD_PREMULTIPLIED : SDL_BLENDMODE_BLEND;
    if (count_ && (count_ == kMaxSprites || page_ != location.page || blend_ != blend
        || std::memcmp(colors_.data(), colors, sizeof(colors_)) != 0)) {
        if (!Flush()) return false;
    }
    if (!count_) {
        page_ = location.page;
        blend_ = blend;
        std::memcpy(colors_.data(), colors, sizeof(colors_));
    }
    if (location.prepared) {
        atlas.FinishPreparation(sprite.pixel, true);
        ClaimPreparedIndices(sprite.pixel);
    }
    if (!hd) atlas.pages_[page_].lastFrame = platform::gFrameCount;
    AddQuad(graphic, source, destination, sprite, location, hd);
    return true;
}

void IndexedSpriteBatch::Draw(GraphicCacheItem32& graphic)
{
    resource::RuntimeSprite sprite;
    if (GetAtlasSprite(graphic.imageNo, sprite)) {
        if (!(GetCpuBackSdlSurface()->flags & SDL_SURFACE_LOCKED) && Queue(graphic, sprite)) return;
        ++stats.fallbacks;
    }
    Flush();
    fallback_(&graphic);
}

} // namespace cg::render

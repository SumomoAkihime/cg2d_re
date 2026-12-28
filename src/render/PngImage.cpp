#include "cg/render/PngImage.hpp"

#include "PngImageInternal.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/RendererResources.hpp"
#include "cg/resource/GraphicDecode.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/render/GraphicDxCache.hpp"
#include "cg/render/Palette.hpp"
#include "cg/world/PlayerItemRecord.hpp"
#include "cg/tactical/ArcaneVariants.hpp"

#include <Windows.h>
#include <wincodec.h>
#include <propvarutil.h>
#include <shlwapi.h>
#include <SDL3/SDL_surface.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <format>
#include <iterator>
#include <list>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace cg::render {
std::int32_t DrawArcaneCrystalIcon(std::int32_t itemTemplate, std::int32_t x, std::int32_t y,
    std::int32_t size, std::uint8_t layer, std::uint32_t color, bool smooth) {
    // 任务变异沿用原型的主属性和物品等级，背包、拖动和晶孔使用同一图档。
    if (const auto* variant = arcane::FindQuestVariant(itemTemplate)) itemTemplate = variant->prototype;
    // 物品模板、七属性索引、图档档位。1/2级、3/4级、5级分别用0/1/2行。
    static constexpr std::array<std::array<int, 3>, 107> schools{{
        {20213000, 0, 0},
        {20213001, 1, 0},
        {20213002, 2, 0},
        {20213003, 3, 0},
        {20213004, 4, 0},
        {20213005, 5, 0},
        {20213006, 6, 0},
        {20213007, 0, 0},
        {20213008, 1, 0},
        {20213009, 2, 0},
        {20213010, 3, 0},
        {20213011, 4, 0},
        {20213012, 5, 0},
        {20213013, 6, 0},
        {20213100, 1, 1},
        {20213101, 1, 1},
        {20213102, 1, 2},
        {20213103, 6, 1},
        {20213104, 6, 1},
        {20213105, 6, 2},
        {20213106, 2, 1},
        {20213107, 2, 1},
        {20213108, 2, 2},
        {20213109, 0, 1},
        {20213110, 0, 1},
        {20213111, 0, 2},
        {20213112, 1, 0},
        {20213113, 1, 0},
        {20213114, 1, 1},
        {20213115, 1, 1},
        {20213116, 1, 2},
        {20213117, 3, 1},
        {20213118, 3, 1},
        {20213119, 3, 2},
        {20213120, 4, 1},
        {20213121, 4, 1},
        {20213122, 4, 2},
        {20213123, 5, 1},
        {20213124, 6, 0},
        {20213125, 6, 0},
        {20213126, 6, 1},
        {20213127, 6, 1},
        {20213128, 6, 2},
        {20213129, 3, 0},
        {20213130, 3, 0},
        {20213131, 3, 1},
        {20213132, 3, 1},
        {20213133, 3, 2},
        {20213134, 5, 0},
        {20213135, 5, 0},
        {20213136, 5, 1},
        {20213137, 5, 1},
        {20213138, 5, 2},
        {20213139, 0, 1},
        {20213140, 2, 1},
        {20213141, 1, 1},
        {20213200, 5, 0},
        {20213201, 5, 1},
        {20213202, 0, 0},
        {20213203, 1, 0},
        {20213204, 0, 0},
        {20213205, 3, 0},
        {20213206, 0, 0},
        {20213207, 4, 0},
        {20213208, 2, 0},
        {20213209, 6, 0},
        {20213210, 5, 0},
        {20213211, 4, 0},
        {20213212, 4, 1},
        {20213213, 6, 0},
        {20213214, 3, 0},
        {20213215, 3, 0},
        {20213216, 3, 1},
        {20213217, 3, 1},
        {20213218, 3, 2},
        {20213219, 4, 0},
        {20213220, 4, 1},
        {20213221, 5, 0},
        {20213222, 6, 0},
        {20213223, 4, 1},
        {20213224, 3, 0},
        {20213225, 5, 0},
        {20213226, 6, 0},
        {20213227, 6, 1},
        {20213228, 1, 1},
        {20213229, 0, 1},
        {20213230, 5, 1},
        {20213231, 1, 1},
        {20213232, 3, 1},
        {20213233, 4, 1},
        {20213234, 2, 1},
        {20213235, 0, 1},
        {20213236, 3, 1},
        {20213237, 0, 1},
        {20213238, 4, 1},
        {20213239, 6, 1},
        {20213240, 5, 1},
        {20213241, 4, 1},
        {20213242, 2, 1},
        {20213243, 1, 1},
        {20213244, 0, 2},
        {20213245, 6, 2},
        {20213246, 3, 2},
        {20213247, 2, 2},
        {20213248, 6, 2},
        {20213249, 2, 2},
        {20213250, 3, 2},
    }};
    const auto found = std::lower_bound(schools.begin(), schools.end(), itemTemplate,
        [](const auto& item, int id) { return item[0] < id; });
    if (found == schools.end() || (*found)[0] != itemTemplate) return -1;
    const int school = (*found)[1], tier = (*found)[2];
    // 星盘列表、外孔、中枢按 24/44/56 原尺寸取图，避免运行时缩小 128 格造成闪点。
    if (smooth && (size == 24 || size == 44 || size == 56)) {
        const int top = (size == 24 ? 0 : size == 44 ? 96 : 228) + tier * size;
        const PngRectangle cell{school * size, top, (school + 1) * size, top + size};
        const auto hd = DrawPngImage(L"effects/arcane-ui/quartz-items-hd.png", &cell, x, y, size, size, color, layer);
        if (hd >= 0) return hd;
    }
    const PngRectangle source{school * 128, tier * 128, school * 128 + 128, tier * 128 + 128};
    constexpr PngImageStyle linearSampling{};
    const auto result = DrawPngImage(L"effects/arcane-ui/quartz-items-v3.png", &source,
        x, y, size, size, color, layer, nullptr, smooth ? &linearSampling : nullptr);
    if (result >= 0) return result;
    const PngRectangle original{school * 16, 0, school * 16 + 16, 16};
    return DrawPngImage(L"effects/arcane-ui/quartz-icons-original.png", &original,
        x, y, size, size, color, layer);
}

std::int32_t DrawArcaneFragmentIcon(std::int32_t school, std::int32_t x, std::int32_t y,
    std::int32_t size, std::uint8_t layer, std::uint32_t color, bool smooth) {
    if (school < 0 || school >= 7) return -1;
    if (smooth && size == 24) {
        const PngRectangle cell{school * size, 72, (school + 1) * size, 96};
        const auto hd = DrawPngImage(L"effects/arcane-ui/quartz-items-hd.png", &cell, x, y, size, size, color, layer);
        if (hd >= 0) return hd;
    }
    const PngRectangle source{school * 128, 384, school * 128 + 128, 512};
    constexpr PngImageStyle linearSampling{};
    const auto result = DrawPngImage(L"effects/arcane-ui/quartz-items-v3.png", &source,
        x, y, size, size, color, layer, nullptr, smooth ? &linearSampling : nullptr);
    if (result >= 0) return result;
    const PngRectangle original{school * 16, 0, school * 16 + 16, 16};
    return DrawPngImage(L"effects/arcane-ui/quartz-fragments-original.png", &original,
        x, y, size, size, color, layer);
}
std::int32_t DrawItemIcon(const world::PlayerItemRecord& item,std::int32_t x,std::int32_t y,
    std::uint8_t layer,const GraphicDescriptor16* descriptor) {
    if (item.itemType == 240) {
        const auto result = DrawArcaneCrystalIcon(item.itemId, x - 24, y - 24, 48, layer,
            descriptor ? descriptor->color : 0xFFFFFFFFu);
        if (result >= 0) return result;
    }
    if (item.itemType == 26) {
        const int school = item.itemId >= 18310 && item.itemId <= 18313 ? item.itemId - 18310 :
            item.itemId >= 20213014 && item.itemId <= 20213016 ? item.itemId - 20213010 : -1;
        const auto result = DrawArcaneFragmentIcon(school, x - 24, y - 24, 48, layer,
            descriptor ? descriptor->color : 0xFFFFFFFFu);
        if (result >= 0) return result;
    }
    return DrawGraphic(x,y,layer,item.imageNo,0,descriptor);
}

struct PixelImage {
    TextureSurfaceBinding surface;
    std::int32_t width = 0;
    std::int32_t height = 0;
};

// 本机 SDK COM 接口仅在解码边界内持有，所有失败分支按逆序释放。
struct ReleaseCom {
    void operator()(IUnknown* object) const noexcept { object->Release(); }
};
template <typename T>
using ComOwner = std::unique_ptr<T, ReleaseCom>;

class WicContext final {
public:
    WicContext()
    {
        initialized_ = SUCCEEDED(::CoInitialize(nullptr));
        if (initialized_) {
            IWICImagingFactory* factory = nullptr;
            const HRESULT result = ::CoCreateInstance(
                CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
            factory_.reset(factory);
            if (FAILED(result)) {
                factory_.reset();
            }
        }
    }
    ~WicContext()
    {
        factory_.reset();
        if (initialized_) {
            ::CoUninitialize();
        }
    }
    IWICImagingFactory* Get() const noexcept { return factory_.get(); }

private:
    bool initialized_ = false;
    ComOwner<IWICImagingFactory> factory_;
};

struct PngFrame {
    TextureSurfaceBinding surface;
    std::uint32_t delayMs = 0;
};

struct PngCacheEntry {
    std::wstring key;
    std::vector<std::unique_ptr<PngFrame>> frames; // 静态图 1 帧；GIF 为逐帧纹理
    std::int32_t width = 0;
    std::int32_t height = 0;
    std::uint64_t lastAccess = 0;
    std::uint64_t startTick = 0; // GIF 播放起点
};

struct PngRuntime {
    std::list<PngCacheEntry> entries; // 首项最近使用，尾项首先淘汰。
    std::unordered_map<std::wstring, std::list<PngCacheEntry>::iterator> index;
    std::array<PngImageBatch, MAX_QUEUE_SIZE> batches;
    std::uint32_t frame = 0;
    std::uint64_t lastClean = 0;
};

static PngRuntime& GetPngRuntime()
{
    // 首次业务调用后构造；析构先于启动前创建的 TextureSurfaceOwner。
    static PngRuntime runtime;
    return runtime;
}

static std::uint32_t ReadPngUint32Be(const std::uint8_t* bytes) noexcept
{
    return (static_cast<std::uint32_t>(bytes[0]) << 24)
        | (static_cast<std::uint32_t>(bytes[1]) << 16)
        | (static_cast<std::uint32_t>(bytes[2]) << 8)
        | static_cast<std::uint32_t>(bytes[3]);
}

static bool ReadPngImageSize(
    const std::vector<std::uint8_t>& data, std::int32_t& width, std::int32_t& height)
{
    if (data.size() < 24 || !resource::IsPngGraphicData(data.data())
        || std::memcmp(data.data() + 12, "IHDR", 4) != 0) {
        return false;
    }
    const std::uint32_t sourceWidth = ReadPngUint32Be(data.data() + 16);
    const std::uint32_t sourceHeight = ReadPngUint32Be(data.data() + 20);
    if (sourceWidth == 0 || sourceHeight == 0 || sourceWidth > 0x7FFF || sourceHeight > 0x7FFF) {
        return false;
    }
    width = static_cast<std::int32_t>(sourceWidth);
    height = static_cast<std::int32_t>(sourceHeight);
    return true;
}

// 文件身份 = 写入时间 + 大小；改动过的图片会生成新缓存键，reload 时自然重读。
static bool ReadPngFileIdentity(const wchar_t* const path, std::uint64_t& written, std::uint64_t& size)
{
    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    if (::GetFileAttributesExW(path, GetFileExInfoStandard, &attributes) == 0) {
        return false;
    }
    size = (static_cast<std::uint64_t>(attributes.nFileSizeHigh) << 32) | attributes.nFileSizeLow;
    written = (static_cast<std::uint64_t>(attributes.ftLastWriteTime.dwHighDateTime) << 32)
        | attributes.ftLastWriteTime.dwLowDateTime;
    return true;
}

static bool IsGifImageData(const std::vector<std::uint8_t>& data)
{
    if (data.size() < 6) {
        return false;
    }
    return std::memcmp(data.data(), "GIF87a", 6) == 0 || std::memcmp(data.data(), "GIF89a", 6) == 0;
}

struct PngFramePixels {
    std::vector<std::uint32_t> pixels; // 裁切后的 BGRA
    std::uint32_t delayMs = 0;
};

// GIF 帧可能小于画布：按裁切窗口写目标像素，源面覆盖不到的位置保留透明。
static void WriteCroppedFrame(const std::uint32_t* const source,
    const std::int32_t sourceWidth, const std::int32_t sourceHeight,
    const std::int32_t cropX, const std::int32_t cropY,
    const std::int32_t width, const std::int32_t height, std::vector<std::uint32_t>& pixels)
{
    pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0);
    for (std::int32_t row = 0; row < height; ++row) {
        const std::int32_t sourceY = cropY + row;
        if (sourceY < 0 || sourceY >= sourceHeight) {
            continue;
        }
        auto* const destination = pixels.data() + static_cast<std::size_t>(row) * static_cast<std::size_t>(width);
        for (std::int32_t column = 0; column < width; ++column) {
            const std::int32_t sourceX = cropX + column;
            if (sourceX < 0 || sourceX >= sourceWidth) {
                continue;
            }
            destination[column] = source[static_cast<std::size_t>(sourceY) * static_cast<std::size_t>(sourceWidth)
                + static_cast<std::size_t>(sourceX)];
        }
    }
}

// GIF 帧延迟写在其 GraphicControlExtension 的 Delay 字段，单位 1/100 秒。
static std::uint32_t ReadGifFrameDelayMs(IWICBitmapFrameDecode* const frame)
{
    IWICMetadataQueryReader* readerPointer = nullptr;
    if (FAILED(frame->GetMetadataQueryReader(&readerPointer)) || readerPointer == nullptr) {
        return 100;
    }
    ComOwner<IWICMetadataQueryReader> reader(readerPointer);
    PROPVARIANT value;
    ::PropVariantInit(&value);
    std::uint32_t hundredths = 0;
    if (SUCCEEDED(reader->GetMetadataByName(L"/grctlext/Delay", &value))) {
        if (value.vt == VT_UI2) {
            hundredths = value.uiVal;
        } else if (value.vt == VT_UI4) {
            hundredths = value.ulVal;
        }
    }
    ::PropVariantClear(&value);
    // 0 按浏览器惯例取 100ms，避免导出器写 0 时高速闪烁。
    return hundredths == 0 ? 100 : hundredths * 10;
}

static bool DecodeGifFrames(const std::vector<std::uint8_t>& data,
    const std::int32_t cropX, const std::int32_t cropY,
    const std::int32_t cropWidth, const std::int32_t cropHeight,
    std::vector<PngFramePixels>& frames, std::int32_t& width, std::int32_t& height)
{
    thread_local WicContext context;
    IWICImagingFactory* const factory = context.Get();
    if (factory == nullptr) {
        return false;
    }
    ComOwner<IStream> stream(::SHCreateMemStream(data.data(), static_cast<UINT>(data.size())));
    if (stream == nullptr) {
        return false;
    }
    IWICBitmapDecoder* decoderPointer = nullptr;
    if (FAILED(factory->CreateDecoderFromStream(
            stream.get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoderPointer))) {
        return false;
    }
    ComOwner<IWICBitmapDecoder> decoder(decoderPointer);
    UINT frameCount = 0;
    if (FAILED(decoder->GetFrameCount(&frameCount)) || frameCount == 0) {
        return false;
    }
    if (data.size() < 10) return false;
    const UINT fullW = data[6] + 256u * data[7], fullH = data[8] + 256u * data[9];
    width = cropWidth > 0 ? cropWidth : static_cast<int>(fullW);
    height = cropHeight > 0 ? cropHeight : static_cast<int>(fullH);
    constexpr std::size_t limit = 64u * 1024 * 1024;
    if (!fullW || !fullH || width <= 0 || height <= 0 || width > 32767 || height > 32767
        || std::size_t(fullW) * fullH > limit || std::size_t(width) * height > limit / frameCount) return false;
    std::vector<std::uint32_t> composed(std::size_t(fullW) * fullH);
    for (UINT index = 0; index < frameCount; ++index) {
        IWICBitmapFrameDecode* framePointer = nullptr;
        if (FAILED(decoder->GetFrame(index, &framePointer))) {
            return false;
        }
        ComOwner<IWICBitmapFrameDecode> frame(framePointer);
        IWICFormatConverter* converterPointer = nullptr;
        if (FAILED(factory->CreateFormatConverter(&converterPointer))) {
            return false;
        }
        ComOwner<IWICFormatConverter> converter(converterPointer);
        if (FAILED(converter->Initialize(frame.get(), GUID_WICPixelFormat32bppBGRA,
                WICBitmapDitherTypeNone, nullptr, 0.0f, WICBitmapPaletteTypeMedianCut))) {
            return false;
        }
        UINT canvasWidth = 0;
        UINT canvasHeight = 0;
        if (FAILED(converter->GetSize(&canvasWidth, &canvasHeight))) return false;
        IWICMetadataQueryReader* raw = nullptr;
        if (FAILED(frame->GetMetadataQueryReader(&raw)) || !raw) return false;
        ComOwner<IWICMetadataQueryReader> reader(raw);
        const auto metadata = [&](const wchar_t* key) -> UINT {
            PROPVARIANT value {};
            UINT result = 0;
            if (SUCCEEDED(reader->GetMetadataByName(key, &value))) {
                if (value.vt == VT_UI2) result = value.uiVal;
                else if (value.vt == VT_UI1) result = value.bVal;
            }
            ::PropVariantClear(&value);
            return result;
        };
        const auto left = metadata(L"/imgdesc/Left"), top = metadata(L"/imgdesc/Top");
        const auto disposal = metadata(L"/grctlext/Disposal");
        if (left >= fullW || top >= fullH || canvasWidth > fullW - left || canvasHeight > fullH - top) return false;
        std::vector<std::uint32_t> canvas(
            static_cast<std::size_t>(canvasWidth) * static_cast<std::size_t>(canvasHeight));
        if (FAILED(converter->CopyPixels(nullptr, canvasWidth * 4,
                static_cast<UINT>(canvas.size() * sizeof(std::uint32_t)),
                reinterpret_cast<BYTE*>(canvas.data())))) {
            return false;
        }
        PngFramePixels decoded;
        // 差分帧按偏移叠加，透明像素保留下层，播完再执行处置方式。
        std::vector<std::uint32_t> saved;
        if (disposal == 3) saved = composed;
        for (UINT y = 0; y < canvasHeight; ++y) {
            for (UINT x = 0; x < canvasWidth; ++x) {
                const auto pixel = canvas[std::size_t(y) * canvasWidth + x];
                if (pixel >> 24) composed[std::size_t(top + y) * fullW + left + x] = pixel;
            }
        }
        WriteCroppedFrame(composed.data(), static_cast<int>(fullW), static_cast<int>(fullH),
            cropX, cropY, width, height, decoded.pixels);
        if (disposal == 3) composed.swap(saved);
        else if (disposal == 2) {
            for (UINT y = 0; y < canvasHeight; ++y)
                std::fill_n(composed.data() + std::size_t(top + y) * fullW + left, canvasWidth, 0u);
        }
        decoded.delayMs = ReadGifFrameDelayMs(frame.get());
        frames.push_back(std::move(decoded));
    }
    return !frames.empty();
}

static bool DecodePngFrame(const std::vector<std::uint8_t>& data,
    const std::int32_t x, const std::int32_t y,
    const std::int32_t width, const std::int32_t height, std::vector<std::uint32_t>& pixels)
{
    pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    return ReadPngRectangle(data, x, y, width, height, pixels) == pixels.size() * sizeof(std::uint32_t);
}

static bool BuildPngFrameSurfaces(PngCacheEntry& entry, const std::vector<PngFramePixels>& frames)
{
    entry.frames.reserve(frames.size());
    for (const auto& decoded : frames) {
        TextureSurface* const surface = CreatePlainTextureSurface_44C8B0(
            static_cast<std::int16_t>(entry.width), static_cast<std::int16_t>(entry.height), 0, 0x4000);
        if (surface == nullptr) {
            return false;
        }
        SDL_Surface* const output = GetTextureSdlSurface(surface);
        if (output == nullptr) {
            ReleaseTextureSurface(surface);
            return false;
        }
        for (std::int32_t row = 0; row < entry.height; ++row) {
            std::memcpy(static_cast<std::uint8_t*>(output->pixels) + row * output->pitch,
                decoded.pixels.data() + static_cast<std::size_t>(row) * static_cast<std::size_t>(entry.width),
                static_cast<std::size_t>(entry.width) * sizeof(std::uint32_t));
        }
        auto frame = std::make_unique<PngFrame>();
        frame->surface.Bind(surface);
        ReleaseTextureSurface(surface);
        frame->delayMs = decoded.delayMs;
        entry.frames.push_back(std::move(frame));
    }
    return !entry.frames.empty();
}

// 返回 -1 表示本帧不绘制（standFrame = -1 播完隐藏）。
static std::int32_t PickPngFrame(const PngCacheEntry& entry, const std::uint64_t now,
    const std::int32_t loopTimes, const std::int32_t standFrame, const std::uint64_t animStartTick)
{
    if (entry.frames.size() <= 1) {
        return 0;
    }
    std::uint64_t total = 0;
    for (const auto& frame : entry.frames) {
        total += frame->delayMs;
    }
    if (total == 0) {
        return 0;
    }
    const std::uint64_t startTick = animStartTick != 0 ? animStartTick : entry.startTick;
    std::uint64_t elapsed = now > startTick ? now - startTick : 0;
    // loopTimes > 0：播满指定次数后停止；standFrame -1 隐藏、0 回首帧、1 停尾帧。0 次为无限循环。
    if (loopTimes > 0 && elapsed / total >= static_cast<std::uint64_t>(loopTimes)) {
        if (standFrame < 0) {
            return -1;
        }
        return standFrame == 0 ? 0 : static_cast<std::int32_t>(entry.frames.size()) - 1;
    }
    elapsed %= total;
    for (std::int32_t index = 0; index < static_cast<std::int32_t>(entry.frames.size()); ++index) {
        if (elapsed < entry.frames[static_cast<std::size_t>(index)]->delayMs) {
            return index;
        }
        elapsed -= entry.frames[static_cast<std::size_t>(index)]->delayMs;
    }
    return 0;
}

static bool ClipPngDestination(
    TextureRectangle& destination, TextureRectangle& source, const PngRectangle* clip)
{
    if (clip == nullptr) {
        return true;
    }
    const TextureRectangle previous = destination;
    destination = {
        std::max(previous[0], (*clip)[0]), std::max(previous[1], (*clip)[1]),
        std::min(previous[2], (*clip)[2]), std::min(previous[3], (*clip)[3])
    };
    if (destination[2] <= destination[0] || destination[3] <= destination[1]) {
        return false;
    }
    const std::int32_t sourceWidth = source[2] - source[0];
    const std::int32_t sourceHeight = source[3] - source[1];
    const std::int32_t width = previous[2] - previous[0];
    const std::int32_t height = previous[3] - previous[1];
    source[0] += (destination[0] - previous[0]) * sourceWidth / width;
    source[1] += (destination[1] - previous[1]) * sourceHeight / height;
    source[2] -= (previous[2] - destination[2]) * sourceWidth / width;
    source[3] -= (previous[3] - destination[3]) * sourceHeight / height;
    return source[2] > source[0] && source[3] > source[1];
}

PixelImage* CreatePixelImage(const std::int32_t width, const std::int32_t height)
{
    if (width <= 0 || height <= 0 || width > 0x7FFF || height > 0x7FFF) return nullptr;
    auto image = std::make_unique<PixelImage>();
    TextureSurface* const surface = CreatePlainTextureSurface_44C8B0(
        static_cast<std::int16_t>(width), static_cast<std::int16_t>(height), 0, 0x4000);
    if (!surface) return nullptr;
    image->surface.Bind(surface);
    ReleaseTextureSurface(surface);
    image->width = width;
    image->height = height;
    return image.release();
}

bool UpdatePixelImage(PixelImage* const image, const std::uint32_t* const pixels,
    const std::int32_t width, const std::int32_t height)
{
    if (!image || !pixels || width != image->width || height != image->height) return false;
    SDL_Surface* const output = GetTextureSdlSurface(image->surface.Get());
    if (!output) return false;
    for (int row = 0; row < height; ++row) {
        std::memcpy(static_cast<std::uint8_t*>(output->pixels) + row * output->pitch,
            pixels + row * width, static_cast<std::size_t>(width) * sizeof(*pixels));
    }
    MarkTextureSurfaceModified(image->surface.Get());
    return true;
}

void ReleasePixelImage(PixelImage* const image) { delete image; }

PixelImage* CreateGrayscaleGraphic(const std::int32_t imageNo, const GraphicDescriptor16& descriptor)
{
    if (imageNo <= 0 || imageNo >= resource::gMaxGraphicCount || !gGraphicDxCache103CFA4) return nullptr;
    GraphicCacheItem32 graphic{};
    graphic.imageNo = imageNo;
    graphic.descriptor = descriptor;
    static_cast<void>(LoadGraphicIndependentPalette_523140(&graphic));
    if (!LoadGraphic_522570(imageNo)) return nullptr;
    const int width = ReadGraphicDxWidth(imageNo);
    const int height = ReadGraphicDxHeight(imageNo);
    auto* node = gGraphicDxCache103CFA4->Read(imageNo).head;
    if (!node || width <= 0 || height <= 0) return nullptr;
    const bool original = (descriptor.mixFlags & GraphicMixFlag_OriginalPalette) != 0;
    const bool flipX = (descriptor.mixFlags & GraphicMixFlag_FlipX) != 0;
    const bool flipY = (descriptor.mixFlags & GraphicMixFlag_FlipY) != 0;
    std::vector<std::uint32_t> pixels(static_cast<std::size_t>(width) * height);
    for (; node; node = node->next) {
        // 原调色板上传可能被当帧限流，等下一帧重试，避免给同图不同色的单位固化错误的外观。
        if (!LoadGraphicTexture_520B10(&graphic, node)
            || node->paletteChoice != (original ? 0 : gActivePalette)
            || node->paletteVersion != static_cast<std::int16_t>(original ? 0 : gPaletteFrameVersion)
            || node->paletteIndex != graphic.descriptor.paletteIndex) return nullptr;
        node->reuseState = platform::gFrameCount;
        const auto* surface = GetTextureSdlSurface(node->surface);
        if (!surface || node->blockX < 0 || node->blockY < 0) return nullptr;
        const int rows = std::min(surface->h, height - node->blockY);
        const int columns = std::min(surface->w, width - node->blockX);
        for (int y = 0; y < rows; ++y) {
            const auto* src = reinterpret_cast<const std::uint32_t*>(
                static_cast<const std::uint8_t*>(surface->pixels) + y * surface->pitch);
            const int row = flipY ? height - 1 - node->blockY - y : node->blockY + y;
            auto* dst = pixels.data() + row * width;
            for (int x = 0; x < columns; ++x) {
                const auto c = src[x];
                const unsigned luma = (77 * ((c >> 16) & 255) + 150 * ((c >> 8) & 255)
                    + 29 * (c & 255) + 128) >> 8;
                const unsigned gray = 24 + luma * 207 / 255;
                dst[flipX ? width - 1 - node->blockX - x : node->blockX + x] =
                    (c & 0xff000000u) | (gray * 0x010101u);
            }
        }
    }
    std::unique_ptr<PixelImage> image(CreatePixelImage(width, height));
    return UpdatePixelImage(image.get(), pixels.data(), width, height) ? image.release() : nullptr;
}

std::int32_t DrawGraphicImage(const std::int32_t imageNo,
    const std::int32_t x, const std::int32_t y, const std::int32_t width, const std::int32_t height,
    const std::uint8_t layer, const PngRectangle* const clipRectangle, const std::uint32_t color)
{
    if (imageNo < 0 || imageNo >= resource::gMaxGraphicCount || !gGraphicDxCache103CFA4) return -1;
    if (LoadGraphic_522570(imageNo) == 0) return -1;
    const auto& entry = gGraphicDxCache103CFA4->Read(imageNo);
    if (!entry.head) return -1;
    PixelImage image;
    image.width = static_cast<std::int16_t>(entry.width);
    image.height = static_cast<std::int16_t>(entry.height);
    image.surface.Bind(entry.head->surface);
    const auto index = DrawPixelImage(&image, x, y, width, height, color, layer, clipRectangle);
    if (index >= 0) GetPngRuntime().batches[index].graphicIndex = imageNo;
    return index;
}

bool IsGraphicImageTransparent(const std::int32_t imageNo, const std::int32_t x, const std::int32_t y)
{
    if (imageNo < 0 || imageNo >= resource::gMaxGraphicCount || !gGraphicDxCache103CFA4) return false;
    GraphicCacheItem32 graphic{};
    graphic.imageNo = imageNo;
    graphic.descriptor.mixFlags = GraphicMixFlag_OriginalPalette;
    static_cast<void>(LoadGraphicIndependentPalette_523140(&graphic));
    if (!LoadGraphic_522570(imageNo)) return false;
    auto* node = gGraphicDxCache103CFA4->Read(imageNo).head;
    if (!node || !LoadGraphicTexture_520B10(&graphic, node)) return false;
    node->reuseState = platform::gFrameCount;
    const SDL_Surface* surface = GetTextureSdlSurface(node->surface);
    if (x < 0 || y < 0 || x >= surface->w || y >= surface->h) return false;
    const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(surface->pixels) + y * surface->pitch);
    return (row[x] & 0xFF000000u) == 0;
}

bool CompositeGraphicPixels(const std::int32_t imageNo, const PngRectangle& source,
    const std::int32_t x, const std::int32_t y, std::uint32_t* const pixels,
    const std::int32_t width, const std::int32_t height)
{
    if (!pixels || imageNo < 0 || imageNo >= resource::gMaxGraphicCount || !gGraphicDxCache103CFA4)
        return false;
    GraphicCacheItem32 graphic{};
    graphic.imageNo = imageNo;
    graphic.descriptor.color = 0xFFFFFFFFu;
    static_cast<void>(LoadGraphicIndependentPalette_523140(&graphic));
    if (!LoadGraphic_522570(imageNo)) return false;
    auto* node = gGraphicDxCache103CFA4->Read(imageNo).head;
    if (!node) return false;
    for (; node; node = node->next) {
        if (!LoadGraphicTexture_520B10(&graphic, node)) return false;
        // 上传限流会返回成功但继续用旧色；不能把旧色烘焙进持久化地图。
        if (node->paletteChoice != gActivePalette
            || node->paletteVersion != static_cast<std::int16_t>(gPaletteFrameVersion)
            || node->paletteIndex != graphic.descriptor.paletteIndex) return false;
        node->reuseState = platform::gFrameCount;
        const auto* surface = GetTextureSdlSurface(node->surface);
        if (!surface) return false;
        const int left = std::max({source[0], static_cast<int>(node->blockX), source[0] - x});
        const int top = std::max({source[1], static_cast<int>(node->blockY), source[1] - y});
        const int right = std::min({source[2], node->blockX + surface->w, source[0] + width - x});
        const int bottom = std::min({source[3], node->blockY + surface->h, source[1] + height - y});
        for (int sy = top; sy < bottom; ++sy) {
            const auto* input = reinterpret_cast<const std::uint32_t*>(
                static_cast<const std::uint8_t*>(surface->pixels) + (sy - node->blockY) * surface->pitch);
            auto* output = pixels + (y + sy - source[1]) * width;
            for (int sx = left; sx < right; ++sx) {
                const auto color = input[sx - node->blockX];
                const unsigned alpha = color >> 24;
                auto& dest = output[x + sx - source[0]];
                if (alpha == 255) dest = color;
                else if (alpha != 0) {
                    const unsigned inverse = 255 - alpha;
                    const unsigned red = (((color >> 16) & 255) * alpha + ((dest >> 16) & 255) * inverse + 127) / 255;
                    const unsigned green = (((color >> 8) & 255) * alpha + ((dest >> 8) & 255) * inverse + 127) / 255;
                    const unsigned blue = ((color & 255) * alpha + (dest & 255) * inverse + 127) / 255;
                    dest = 0xFF000000u | (red << 16) | (green << 8) | blue;
                }
            }
        }
    }
    return true;
}

std::int32_t DrawPixelImage(PixelImage* const image,
    const std::int32_t x, const std::int32_t y, const std::int32_t width, const std::int32_t height,
    const std::uint32_t color, const std::uint8_t layer, const PngRectangle* const clipRectangle)
{
    if (!image || !image->surface.Get() || width <= 0 || height <= 0) return -1;
    PngRuntime& runtime = GetPngRuntime();
    if (runtime.frame != platform::gFrameCount) {
        for (auto& batch : runtime.batches) batch.surface.Bind(nullptr);
        runtime.frame = platform::gFrameCount;
    }
    TextureRectangle source {0, 0, image->width, image->height};
    TextureRectangle destination {x, y, x + width, y + height};
    if (!ClipPngDestination(destination, source, clipRectangle)) return -1;
    const auto index = DrawGraphic(0, 0, layer, -2, 0, nullptr);
    if (index < 0) return index;
    auto& batch = runtime.batches[index];
    batch.surface.Bind(image->surface.Get());
    batch.graphicIndex = -1;
    batch.styled = false;
    batch.clipActive = false;
    batch.source = source;
    batch.destination = destination;
    batch.color = color;
    auto& record = cg::render::gGraphicQueue.pending.records[index];
    record.reference.pngImage = &batch;
    record.batchType = GraphicBatch_PngImage;
    return index;
}

std::size_t ReadPngRectangle(
    const std::span<const std::uint8_t> data, const std::int32_t x, const std::int32_t y,
    const std::int32_t width, const std::int32_t height, const std::span<std::uint32_t> pixels)
{
    if (data.empty() || pixels.empty() || width <= 0 || height <= 0) {
        return 0;
    }
    const std::size_t requiredSize =
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * sizeof(std::uint32_t);
    if (pixels.size_bytes() < requiredSize) {
        return 0;
    }
    thread_local WicContext context;
    IWICImagingFactory* const factory = context.Get();
    if (factory == nullptr) {
        return 0;
    }
    ComOwner<IStream> stream(::SHCreateMemStream(data.data(), static_cast<UINT>(data.size())));
    if (stream == nullptr) {
        return 0;
    }
    IWICBitmapDecoder* decoderPointer = nullptr;
    HRESULT result = factory->CreateDecoderFromStream(
        stream.get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoderPointer);
    ComOwner<IWICBitmapDecoder> decoder(decoderPointer);
    if (FAILED(result)) {
        return 0;
    }
    IWICBitmapFrameDecode* framePointer = nullptr;
    result = decoder->GetFrame(0, &framePointer);
    ComOwner<IWICBitmapFrameDecode> frame(framePointer);
    if (FAILED(result)) {
        return 0;
    }
    IWICFormatConverter* converterPointer = nullptr;
    result = factory->CreateFormatConverter(&converterPointer);
    ComOwner<IWICFormatConverter> converter(converterPointer);
    if (FAILED(result)) {
        return 0;
    }
    result = converter->Initialize(frame.get(), GUID_WICPixelFormat32bppBGRA,
        WICBitmapDitherTypeNone, nullptr, 0.0f, WICBitmapPaletteTypeMedianCut);
    if (FAILED(result)) {
        return 0;
    }
    UINT imageWidth = 0;
    UINT imageHeight = 0;
    converter->GetSize(&imageWidth, &imageHeight);
    if (x < 0 || y < 0 || x + width > static_cast<std::int32_t>(imageWidth)
        || y + height > static_cast<std::int32_t>(imageHeight)) {
        return 0;
    }
    const WICRect rectangle {x, y, width, height};
    result = converter->CopyPixels(&rectangle, static_cast<UINT>(width * 4),
        static_cast<UINT>(requiredSize), reinterpret_cast<BYTE*>(pixels.data()));
    return SUCCEEDED(result) ? requiredSize : 0;
}

std::int32_t DrawPngImage(
    const wchar_t* const path, const PngRectangle* const sourceRectangle,
    const std::int32_t x, const std::int32_t y, const std::int32_t width, const std::int32_t height,
    const std::uint32_t color, const std::uint8_t layer, const PngRectangle* const clipRectangle,
    const PngImageStyle* const style,
    const std::int32_t loopTimes, const std::int32_t standFrame, const std::uint64_t animStartTick)
{
    if (style && (!std::isfinite(style->angle)
        || (style->blend != PngImageBlend::Alpha && style->blend != PngImageBlend::Additive && style->blend != PngImageBlend::Multiply))) return -1;
    if (path == nullptr || gRenderer == nullptr || width <= 0 || height <= 0) {
        return -1;
    }
    std::int32_t sourceX = 0;
    std::int32_t sourceY = 0;
    std::int32_t loadWidth = 0;
    std::int32_t loadHeight = 0;
    if (sourceRectangle != nullptr) {
        sourceX = (*sourceRectangle)[0];
        sourceY = (*sourceRectangle)[1];
        loadWidth = (*sourceRectangle)[2] - sourceX;
        loadHeight = (*sourceRectangle)[3] - sourceY;
        if (sourceX < 0 || sourceY < 0 || loadWidth <= 0 || loadHeight <= 0
            || loadWidth > 0x7FFF || loadHeight > 0x7FFF) {
            return -1;
        }
    }
    std::uint64_t written = 0;
    std::uint64_t stampSize = 0;
    if (!ReadPngFileIdentity(path, written, stampSize)) {
        return -1;
    }
    const std::wstring key = sourceRectangle == nullptr
        ? std::format(L"{}:full:{}:{}", path, written, stampSize)
        : std::format(L"{}:rect:{}:{}:{}:{}:{}:{}",
            path, sourceX, sourceY, loadWidth, loadHeight, written, stampSize);
    PngRuntime& runtime = GetPngRuntime();
    if (runtime.frame != platform::gFrameCount) {
        for (auto& batch : runtime.batches) {
            batch.surface.Bind(nullptr);
        }
        runtime.frame = platform::gFrameCount;
    }
    auto found = runtime.index.find(key);
    if (found == runtime.index.end()) {
        std::FILE* file = nullptr;
        if (::_wfopen_s(&file, path, L"rb") != 0 || file == nullptr) {
            return -1;
        }
        if (::_fseeki64(file, 0, SEEK_END) != 0) {
            std::fclose(file);
            return -1;
        }
        const std::int64_t fileSize = ::_ftelli64(file);
        if (fileSize <= 0) {
            std::fclose(file);
            return -1;
        }
        std::rewind(file);
        std::vector<std::uint8_t> data(static_cast<std::size_t>(fileSize));
        const std::size_t readSize = std::fread(data.data(), 1, data.size(), file);
        std::fclose(file);
        if (readSize != data.size()) {
            return -1;
        }
        std::vector<PngFramePixels> frames;
        if (IsGifImageData(data)) {
            if (!DecodeGifFrames(data, sourceX, sourceY, loadWidth, loadHeight, frames, loadWidth, loadHeight)) {
                return -1;
            }
        } else {
            if (sourceRectangle == nullptr && !ReadPngImageSize(data, loadWidth, loadHeight)) {
                return -1;
            }
            if (loadWidth <= 0 || loadHeight <= 0 || loadWidth > 0x7FFF || loadHeight > 0x7FFF) {
                return -1;
            }
            frames.resize(1);
            if (!DecodePngFrame(data, sourceX, sourceY, loadWidth, loadHeight, frames[0].pixels)) {
                return -1;
            }
        }
        PngCacheEntry entry;
        entry.key = key;
        entry.width = loadWidth;
        entry.height = loadHeight;
        entry.startTick = platform::ReadTickCount64();
        if (!BuildPngFrameSurfaces(entry, frames)) {
            return -1;
        }
        runtime.entries.push_front(std::move(entry));
        runtime.index.emplace(key, runtime.entries.begin());
        if (runtime.index.size() > 2048) {
            const auto last = std::prev(runtime.entries.end());
            runtime.index.erase(last->key);
            runtime.entries.erase(last);
        }
        found = runtime.index.find(key);
    }
    runtime.entries.splice(runtime.entries.begin(), runtime.entries, found->second);
    PngCacheEntry& image = *found->second;
    image.lastAccess = platform::ReadTickCount64();
    // GIF 按累计延迟选当前帧；静态图恒为第 0 帧；-1 表示播完隐藏。
    const std::int32_t pickedFrame =
        PickPngFrame(image, image.lastAccess, loopTimes, standFrame, animStartTick);
    if (pickedFrame < 0) {
        return -1;
    }
    TextureSurface* const frameSurface = image.frames[static_cast<std::size_t>(pickedFrame)]->surface.Get();
    if (frameSurface == nullptr) {
        return -1;
    }
    TextureRectangle source {0, 0, image.width, image.height};
    TextureRectangle destination {x, y, x + width, y + height};
    if (!style && !ClipPngDestination(destination, source, clipRectangle)) {
        return -1;
    }
    const std::int32_t index = DrawGraphic(0, 0, layer, -2, 0, nullptr);
    if (index < 0) {
        return index;
    }
    PngImageBatch& batch = runtime.batches[index];
    batch.surface.Bind(frameSurface);
    batch.source = source;
    const auto drawX = static_cast<std::int16_t>(destination[0]);
    const auto drawY = static_cast<std::int16_t>(destination[1]);
    const auto drawWidth = static_cast<std::int16_t>(destination[2] - destination[0]);
    const auto drawHeight = static_cast<std::int16_t>(destination[3] - destination[1]);
    batch.destination = {drawX, drawY, drawX + drawWidth, drawY + drawHeight};
    batch.color = color;
    batch.graphicIndex = -1;
    batch.styled = style != nullptr;
    batch.style = style ? *style : PngImageStyle{};
    batch.clipActive = style && clipRectangle;
    if (batch.clipActive) batch.clip = *clipRectangle;
    auto& record = cg::render::gGraphicQueue.pending.records[index];
    record.reference.pngImage = &batch;
    record.batchType = GraphicBatch_PngImage;
    return index;
}

void DrawPngImageBatch(const PngImageBatch& batch)
{
    if (batch.graphicIndex >= 0) {
        // 同图可能先按场景色调绘制：到本批消费时再选择原色，避免共享缓存串色。
        GraphicCacheItem32 graphic{};
        graphic.imageNo = batch.graphicIndex;
        graphic.descriptor.color = batch.color;
        graphic.descriptor.mixFlags = GraphicMixFlag_OriginalPalette;
        static_cast<void>(LoadGraphicIndependentPalette_523140(&graphic));
        if (LoadGraphic_522570(graphic.imageNo) == 0) return;
        TextureNode* const node = gGraphicDxCache103CFA4->Read(graphic.imageNo).head;
        if (!node || LoadGraphicTexture_520B10(&graphic, node) == 0) return;
        node->reuseState = platform::gFrameCount;
        static_cast<void>(RenderImageTexture(
            node->surface, batch.source, batch.destination, GraphicMixFlag_None, batch.color));
        return;
    }
    if (batch.styled) {
        std::array<float, 4> source {static_cast<float>(batch.source[0]), static_cast<float>(batch.source[1]),
            static_cast<float>(batch.source[2]), static_cast<float>(batch.source[3])};
        if (batch.style.flipX) std::swap(source[0], source[2]);
        if (batch.style.flipY) std::swap(source[1], source[3]);
        const auto sourceBlend = batch.style.blend == PngImageBlend::Multiply ? LegacyTextureBlend::DestinationColor :
            batch.style.blend == PngImageBlend::Additive ? LegacyTextureBlend::One : LegacyTextureBlend::SourceAlpha;
        const auto destinationBlend = batch.style.blend == PngImageBlend::Multiply ? LegacyTextureBlend::Zero :
            batch.style.blend == PngImageBlend::Additive ? LegacyTextureBlend::One : LegacyTextureBlend::InverseSourceAlpha;
        static_cast<void>(DrawGpuTexture(batch.surface.Get(), source,
            {static_cast<float>(batch.destination[0]), static_cast<float>(batch.destination[1]),
             static_cast<float>(batch.destination[2]), static_cast<float>(batch.destination[3])},
            batch.color, sourceBlend, destinationBlend,
            true, TexturePass::Scene, batch.style.angle, batch.clipActive ? &batch.clip : nullptr));
        return;
    }
    static_cast<void>(RenderImageTexture(
        batch.surface.Get(), batch.source, batch.destination, GraphicMixFlag_None, batch.color));
}

void CleanupPngImageCache()
{
    PngRuntime& runtime = GetPngRuntime();
    const std::uint64_t now = platform::ReadTickCount64();
    if (runtime.lastClean != 0 && now - runtime.lastClean < 10000u) {
        return;
    }
    runtime.lastClean = now;
    for (auto entry = runtime.entries.begin(); entry != runtime.entries.end();) {
        if (now - entry->lastAccess >= 60000u) {
            runtime.index.erase(entry->key);
            entry = runtime.entries.erase(entry);
        } else {
            ++entry;
        }
    }
}

void ReleasePngImageResources() noexcept
{
    PngRuntime& runtime = GetPngRuntime();
    for (auto& batch : runtime.batches) {
        batch.surface.Bind(nullptr);
    }
    runtime.index.clear();
    runtime.entries.clear();
}

} // namespace cg::render

#include "cg/resource/RuntimeGraphic.hpp"

#include "cg/render/GraphicDxCache.hpp"
#include "cg/render/SceneTextureUploads.hpp"
#include "cg/resource/BinInput.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/resource/GraphicRead.hpp"
#include "cg/resource/HdOverlay.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cg::resource {
namespace {

constexpr std::uint32_t NoPalette = 0xFFFFFFFFu;
constexpr std::uint32_t MaxGraphicCount = 1u << 24;
constexpr std::uint32_t MaxTexturePixels = 4096u * 64u * 48u;
constexpr std::size_t PaletteBytes = 256 * 3;

// 与工具的 images、pixels、palettes、mapNos 对应。数据偏移相对于各自数据段。
struct ImageRow {
    std::uint32_t imageNo;
    std::uint32_t sourceRow;
    std::uint32_t pixel;
    std::uint32_t palette;
    std::int32_t mapNo;
    std::int16_t x, y, w, h;
    std::uint8_t sx, sy;
    std::uint16_t flag;
    std::uint16_t slot;
    std::uint8_t flipX;
    std::uint8_t reserved;
    std::uint32_t localSeq;
    std::uint32_t sourceOffset;
    std::uint32_t sourceLength;
};

struct PixelRow {
    std::uint64_t offset;
    std::uint32_t length;
    std::uint32_t width;
    std::uint32_t height;
    GraphicBufferFormat format;
};

#pragma pack(push, 1)
struct PaletteRow {
    std::uint64_t offset;
    std::uint32_t length;
};
#pragma pack(pop)

struct MapRow {
    std::uint32_t mapNo;
    std::uint32_t imageNo;
};

struct BindingRow {
    std::uint32_t animeNo;
    std::uint32_t globalId;
    std::uint32_t privateId;
    std::uint16_t sourceSlot;
    std::int16_t pal;
};

static_assert(std::endian::native == std::endian::little);
static_assert(sizeof(ImageRow) == 48 && offsetof(ImageRow, localSeq) == 36);
static_assert(sizeof(PixelRow) == 24 && offsetof(PixelRow, format) == 20);
static_assert(sizeof(PaletteRow) == 12 && sizeof(MapRow) == 8);
static_assert(sizeof(BindingRow) == 16 && offsetof(BindingRow, pal) == 14);

struct ImageBinding {
    std::uint32_t pixel;
    std::uint32_t palette;
    bool flipX;
};

struct BoundAnimation {
    std::size_t firstFrame;
    std::size_t paletteRow;
    std::int16_t paletteIndex;
};

struct GraphicResources {
    std::vector<ImageBinding> images;
    std::vector<PixelRow> pixels;
    std::vector<PaletteRow> palettes;
    std::vector<std::int32_t> queue;
    std::uint32_t privateBase = 0;
    std::vector<BindingRow> bindings;
    std::unordered_map<std::uint32_t, BoundAnimation> animations;
    std::vector<RuntimePaletteSource> boundPalettes;
    std::vector<std::uint8_t> buffer;
    GraphicBufferFormat format = GraphicBufferFormat::Legacy;
};

GraphicResources graphics;

template<class Row>
bool ReadTable(const std::string_view name, const std::size_t limit, std::vector<Row>& rows)
{
    const auto size = RuntimeSectionSize(name);
    if (size % sizeof(Row) != 0 || size / sizeof(Row) > limit) {
        return false;
    }
    rows.resize(static_cast<std::size_t>(size / sizeof(Row)));
    return rows.empty() || ReadRuntimeSection(name, 0, rows.data(), static_cast<std::size_t>(size));
}

// 图片和 MapNo 记录只在建索引时使用，分批转换，避免启动时多驻留整份磁盘表。
template<class Row, class Visitor>
bool VisitRows(const std::string_view name, const std::size_t count, const Visitor& visit)
{
    std::array<Row, 1024> batch;
    for (std::size_t first = 0; first < count; first += batch.size()) {
        const auto length = std::min(count - first, batch.size());
        if (!ReadRuntimeSection(name, first * sizeof(Row), batch.data(), length * sizeof(Row))) {
            return false;
        }
        for (std::size_t i = 0; i < length; ++i) {
            if (!visit(batch[i])) {
                return false;
            }
        }
    }
    return true;
}

bool LoadContentIndices(GraphicResources& resources, const std::size_t imageCount)
{
    if (!ReadTable("pixels", imageCount, resources.pixels)
        || !ReadTable("palettes", imageCount, resources.palettes)
        || !ReadTable("palQueue", 32768, resources.queue)) {
        return false;
    }
    const auto base = BuiltInPaletteQueue();
    if (resources.queue.size() < base.size()
        || !std::equal(base.begin(), base.end(), resources.queue.begin())) {
        return false;
    }

    std::uint64_t pixelBytes = 0;
    for (const auto& pixel : resources.pixels) {
        if (pixel.offset != pixelBytes || pixel.width > 32767 || pixel.height > 32767) {
            return false;
        }
        const auto count = pixel.width * pixel.height;
        if (pixel.format == GraphicBufferFormat::Indexed8) {
            if (pixel.length != count || count > GraphicScratchCapacity
                || (pixel.width == 0) != (pixel.height == 0)) {
                return false;
            }
        } else if (pixel.format == GraphicBufferFormat::Rgba8) {
            if (count == 0 || count > MaxTexturePixels || pixel.length != count * 4) {
                return false;
            }
        } else {
            return false;
        }
        pixelBytes += pixel.length;
    }
    std::uint64_t paletteBytes = 0;
    for (const auto& palette : resources.palettes) {
        if (palette.offset != paletteBytes || palette.length == 0
            || palette.length > PaletteBytes || palette.length % 3 != 0) {
            return false;
        }
        paletteBytes += palette.length;
    }
    return pixelBytes == RuntimeSectionSize("pixelData")
        && paletteBytes == RuntimeSectionSize("paletteData");
}

bool LoadBindings(GraphicResources& resources, const std::uint32_t capacity,
    const std::size_t imageCount)
{
    resources.privateBase = capacity;
    if (RuntimeSectionSize("bindings") == UINT64_MAX) {
        return true; // CGRUNP01 只有公共图号。
    }
    auto& rows = resources.bindings;
    if (!ReadTable("bindings", imageCount, rows) || rows.empty()) {
        return false;
    }
    resources.privateBase -= static_cast<std::uint32_t>(rows.size());
    std::uint64_t minimum = std::max<std::size_t>(10, gBinLoaderGroupCount);
    for (std::size_t slot = 0; slot < gBinLoaderGroupCount; ++slot) {
        minimum += RuntimeSlotCount(slot);
    }
    if (resources.privateBase < minimum) {
        return false;
    }

    // 每组的原图号严格递增，末行是该动画唯一的正 pal 色表，独立于帧排序。
    std::size_t first = 0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        if (row.animeNo < 100000 || row.animeNo >= 362144 || row.globalId >= resources.privateBase
            || row.privateId != resources.privateBase + i || row.sourceSlot != rows[first].sourceSlot
            || row.animeNo != rows[first].animeNo || row.pal < 0) {
            return false;
        }
        if (row.pal == 0) {
            if (i != first && row.globalId <= rows[i - 1].globalId) {
                return false;
            }
            continue;
        }
        const auto index = resources.queue.size() + resources.animations.size();
        if (i == first || static_cast<std::size_t>(row.pal) >= resources.queue.size()
            || resources.queue[row.pal] != static_cast<std::int32_t>(row.animeNo)
            || index > INT16_MAX || (i + 1 < rows.size() && rows[i + 1].animeNo <= row.animeNo)) {
            return false;
        }
        resources.animations.emplace(row.animeNo, BoundAnimation{first, i, static_cast<std::int16_t>(index)});
        first = i + 1;
    }
    return first == rows.size();
}

bool AppendImage(const ImageRow& row, const std::uint32_t capacity,
    GraphicResources& resources, std::vector<GraphicInfo>& records)
{
    if (row.imageNo >= capacity || (!records.empty() && records.back().seqNo >= row.imageNo)
        || row.slot >= gBinLoaderGroupCount || !RuntimeSlotEnabled(row.slot)
        || row.sourceRow >= RuntimeSlotCount(row.slot)
        || row.sourceLength == 0 || row.sourceLength > GraphicScratchCapacity
        || row.reserved != 0 || row.flipX > 1 || row.pixel >= resources.pixels.size()
        || row.mapNo >= static_cast<std::int32_t>(MaxGraphicCount)) {
        return false;
    }
    const auto& pixel = resources.pixels[row.pixel];
    if (row.palette != NoPalette) {
        if (row.palette >= resources.palettes.size() || pixel.format != GraphicBufferFormat::Indexed8
            || pixel.length + resources.palettes[row.palette].length > GraphicScratchCapacity) {
            return false;
        }
    } else if (pixel.length == 0) {
        return false; // 仅独立色表载体可无像素。
    }
    if (pixel.format == GraphicBufferFormat::Rgba8
        && (row.w != static_cast<std::int16_t>(pixel.width)
            || row.h != static_cast<std::int16_t>(pixel.height))) {
        return false;
    }
    const auto original = static_cast<std::uint64_t>(RuntimeSlotBase(row.slot)) + row.localSeq;
    if (row.imageNo < resources.privateBase) {
        if (original != row.imageNo) {
            return false;
        }
    } else {
        const auto& binding = resources.bindings[row.imageNo - resources.privateBase];
        if (binding.sourceSlot != row.slot || binding.globalId != original) {
            return false;
        }
        if (binding.pal > 0) {
            if (row.mapNo != static_cast<std::int32_t>(binding.animeNo) || row.palette == NoPalette) {
                return false;
            }
            const auto& palette = resources.palettes[row.palette];
            auto& source = resources.boundPalettes.emplace_back();
            if (palette.length != source.size()
                || !ReadRuntimeSection("paletteData", palette.offset, source.data(), source.size())) {
                return false;
            }
        } else if (pixel.length == 0 || pixel.format != GraphicBufferFormat::Indexed8
            || row.palette != NoPalette || row.mapNo != 0) {
            return false; // 绑定帧必须使用动作的独立色表。
        }
    }

    GraphicInfo& info = records.emplace_back();
    info.seqNo = row.imageNo;
    // 脚本仍可读取原 Info 的位置和长度，像素寻址只使用同序的图片绑定表。
    info.offset = std::bit_cast<std::int32_t>(row.sourceOffset);
    info.length = row.sourceLength;
    info.x = row.x;
    info.y = row.y;
    info.w = row.w;
    info.h = row.h;
    info.fileIndex = static_cast<std::int16_t>(row.slot);
    info.sx = row.sx;
    info.sy = row.sy;
    info.flag = row.flag;
    info.mapNo = row.mapNo;
    if (row.mapNo >= static_cast<std::int32_t>(AutoMapColorCapacity)
        && row.slot != 0 && row.slot != 1 && row.slot != 6 && row.slot != 8) {
        info.mapNo = 0;
    }
    resources.images.push_back({row.pixel, row.palette, row.flipX != 0});
    return true;
}

bool LoadMapIndex(const GraphicInfoTable& info, const GraphicResources& resources)
{
    const auto bytes = RuntimeSectionSize("mapNos");
    if (bytes % sizeof(MapRow) != 0 || bytes / sizeof(MapRow) >= MaxGraphicCount) {
        return false;
    }
    MapRow last {};
    if (bytes != 0 && (!ReadRuntimeSection("mapNos", bytes - sizeof(last), &last, sizeof(last))
        || last.mapNo >= MaxGraphicCount)) {
        return false;
    }
    const auto capacity = last.mapNo + 1;
    std::unique_ptr<std::int32_t, decltype(&std::free)> index(
        static_cast<std::int32_t*>(std::calloc(capacity, sizeof(std::int32_t))), &std::free);
    if (!index) {
        return false;
    }

    // MapNo 可能来自已被覆盖的行，不能从最终图片记录的 mapNo 倒推。
    std::uint32_t previous = 0;
    const auto add = [&](const MapRow& row) {
        const auto position = info.IndexOf(row.imageNo);
        if (position < 0 || row.imageNo >= resources.privateBase
            || row.mapNo <= previous || row.mapNo >= capacity) {
            return false;
        }
        const auto imageIndex = static_cast<std::size_t>(position);
        const auto& record = info.Records()[imageIndex];
        const bool autoMap = (row.mapNo >= 1000 && row.mapNo <= 19999)
            || (row.mapNo >= 220000 && row.mapNo <= 265535);
        if (autoMap && record.mapNo == static_cast<std::int32_t>(row.mapNo)
            && resources.pixels[resources.images[imageIndex].pixel].format
                != GraphicBufferFormat::Indexed8) {
            return false; // 旧地图取色只定义了索引图的等价行为。
        }
        index.get()[row.mapNo] = static_cast<std::int32_t>(row.imageNo);
        previous = row.mapNo;
        return true;
    };
    if (!VisitRows<MapRow>("mapNos", static_cast<std::size_t>(bytes / sizeof(MapRow)), add)) {
        return false;
    }
    gGraphicMapNoIndex = index.release();
    gGraphicMapNoCapacity = static_cast<std::int32_t>(capacity);
    return true;
}

void RestoreHorizontalFlip(std::uint8_t* data, const PixelRow& pixel)
{
    const std::size_t stride = pixel.format == GraphicBufferFormat::Indexed8 ? 1 : 4;
    const std::size_t rowBytes = pixel.width * stride;
    for (std::uint32_t y = 0; y < pixel.height; ++y, data += rowBytes) {
        if (stride == 1) {
            std::reverse(data, data + rowBytes);
        } else {
            for (std::size_t x = 0; x < pixel.width / 2; ++x) {
                std::swap_ranges(data + x * 4, data + x * 4 + 4, data + rowBytes - (x + 1) * 4);
            }
        }
    }
}

} // namespace

bool LoadRuntimeGraphics()
{
    const auto capacity = RuntimeGraphicCapacity();
    const auto bytes = RuntimeSectionSize("images");
    if (capacity == 0 || capacity > MaxGraphicCount
        || bytes % sizeof(ImageRow) != 0 || bytes / sizeof(ImageRow) > capacity) {
        return false;
    }
    const auto count = static_cast<std::size_t>(bytes / sizeof(ImageRow));
    GraphicResources resources;
    if (!LoadContentIndices(resources, count) || !LoadBindings(resources, capacity, count)) {
        return false;
    }
    std::vector<GraphicInfo> records;
    records.reserve(count);
    resources.images.reserve(count);
    const auto publicCount = count - resources.bindings.size();
    if (!VisitRows<ImageRow>("images", count, [&](const ImageRow& row) {
            // 私有区逐行对应，不能以公共图片替代缺失的绑定图片。
            if (records.size() >= publicCount
                && row.imageNo != resources.bindings[records.size() - publicCount].privateId) {
                return false;
            }
            return AppendImage(row, capacity, resources, records);
        })) {
        return false;
    }
    GraphicInfoTable info;
    info.Assign(std::move(records), capacity, true);
    if (!LoadMapIndex(info, resources)) {
        return false;
    }
    render::ClearIndexedSprites();
    graphics = std::move(resources);
    gGraphicInfo = std::move(info);
    gMaxGraphicCount = static_cast<std::int32_t>(capacity);
    gGraphicDataBuffer = -1;
    render::RefreshHdOverlay();
    return true;
}

void PrefetchRuntimeGraphic(const std::uint32_t imageNo, const PrefetchPriority priority) noexcept
{
    // 主线程只提示尚未分配纹理的图。已入缓存图的换色由绘制路径按实际需要取数。
    if (graphics.images.empty() || render::HasGraphicTexture(imageNo) || render::HasAtlasSprite(imageNo)) return;
    const auto position = static_cast<std::size_t>(gGraphicInfo.IndexOf(imageNo));
    if (position >= graphics.images.size()) return;
    const auto& image = graphics.images[position];
    const auto& pixel = graphics.pixels[image.pixel];
    PrefetchRuntimeSection("pixelData", pixel.offset, pixel.length, priority);
    if (image.palette != NoPalette) {
        const auto& palette = graphics.palettes[image.palette];
        PrefetchRuntimeSection("paletteData", palette.offset, palette.length, priority);
    }
}

void CloseRuntimeGraphics() noexcept
{
    render::ClearSceneTextureUploads();
    render::ClearIndexedSprites();
    StopRuntimePrefetch();
    if (graphics.format != GraphicBufferFormat::Legacy) {
        gGraphicDataPtr = nullptr;
        gGraphicDataBuffer = -1;
        gCurrentGraphicWidth = gCurrentGraphicHeight = gCurrentGraphicPaletteSize = 0;
    }
    graphics = {};
    render::RefreshHdOverlay();
}

bool RuntimeGraphicsReady() noexcept
{
    return !graphics.images.empty();
}

bool MatchHdImage(const std::uint32_t imageNo, const std::uint32_t pixel, const std::uint32_t format,
    const std::uint32_t width, const std::uint32_t height, bool& flipX) noexcept
{
    if (imageNo >= static_cast<std::uint32_t>(gMaxGraphicCount)) return false;
    const auto position = static_cast<std::size_t>(gGraphicInfo.IndexOf(imageNo));
    if (position >= graphics.images.size() || graphics.images[position].pixel != pixel) return false;
    const auto& source = graphics.pixels[pixel];
    flipX = graphics.images[position].flipX;
    return source.length && static_cast<std::uint32_t>(source.format) == format
        && source.width * 2 == width && source.height * 2 == height;
}

std::span<const std::int32_t> RuntimePaletteQueue() noexcept
{
    return graphics.queue;
}

bool HasRuntimeBindings(const std::uint32_t animeNo) noexcept
{
    return graphics.animations.contains(animeNo);
}

bool ValidateRuntimeBindings(const std::uint32_t animeNo, const std::uint16_t slot,
    std::size_t& matched) noexcept
{
    const auto it = graphics.animations.find(animeNo);
    if (it == graphics.animations.end()) {
        return true;
    }
    const auto& group = it->second;
    if (graphics.bindings[group.firstFrame].sourceSlot != slot) {
        return false;
    }
    matched += group.paletteRow - group.firstFrame + 1;
    return true;
}

std::uint32_t RuntimeBoundGraphic(const std::uint32_t animeNo, const std::uint32_t graphicIndex) noexcept
{
    const auto it = graphics.animations.find(animeNo);
    if (it == graphics.animations.end()) {
        return graphicIndex;
    }
    const auto first = graphics.bindings.begin() + it->second.firstFrame;
    const auto last = graphics.bindings.begin() + it->second.paletteRow;
    const auto match = std::lower_bound(first, last, graphicIndex,
        [](const BindingRow& row, std::uint32_t id) { return row.globalId < id; });
    return match != last && match->globalId == graphicIndex ? match->privateId : graphicIndex;
}

std::uint32_t RuntimeOriginalGraphic(const std::uint32_t graphicIndex) noexcept
{
    if (graphicIndex >= graphics.privateBase) {
        const auto offset = graphicIndex - graphics.privateBase;
        if (offset < graphics.bindings.size()) {
            return graphics.bindings[offset].globalId;
        }
    }
    return graphicIndex;
}

bool RuntimeBindingPaletteMatches(const std::uint32_t animeNo, const std::int16_t pal) noexcept
{
    const auto it = graphics.animations.find(animeNo);
    return it == graphics.animations.end() || graphics.bindings[it->second.paletteRow].pal == pal;
}

std::span<const RuntimePaletteSource> RuntimeBoundPalettes() noexcept
{
    return graphics.boundPalettes;
}

std::int16_t RuntimeBoundPaletteIndex(const std::uint32_t animeNo, const std::int16_t pal) noexcept
{
    const auto it = graphics.animations.find(animeNo);
    if (it == graphics.animations.end() || graphics.bindings[it->second.paletteRow].pal != pal) {
        return 0;
    }
    return it->second.paletteIndex;
}

GraphicBufferFormat BufferedGraphicFormat() noexcept
{
    return graphics.format;
}

bool DescribeRuntimeSprite(const std::uint32_t imageNo, RuntimeSprite& sprite) noexcept
{
    if (graphics.images.empty() || imageNo >= static_cast<std::uint32_t>(gMaxGraphicCount)) return false;
    const auto position = static_cast<std::size_t>(gGraphicInfo.IndexOf(imageNo));
    if (position >= graphics.images.size()) return false;
    const auto& image = graphics.images[position];
    const auto& pixel = graphics.pixels[image.pixel];
    if (pixel.format != GraphicBufferFormat::Indexed8 || !pixel.length) return false;
    sprite = {image.pixel, static_cast<int>(pixel.width), static_cast<int>(pixel.height),
        image.flipX, image.palette != NoPalette};
    return true;
}

bool CopySpriteIndices(const std::uint32_t index, const std::span<std::uint8_t> output,
    const bool cachedOnly) noexcept
{
    if (index >= graphics.pixels.size()) return false;
    const auto& pixel = graphics.pixels[index];
    if (pixel.format != GraphicBufferFormat::Indexed8 || !pixel.length || output.size() != pixel.length) {
        return false;
    }
    if (cachedOnly) return TryCopyCachedRuntimeSection("pixelData", pixel.offset, output.data(), pixel.length);
    return ReadRuntimeSection("pixelData", pixel.offset, output.data(), pixel.length);
}

bool ReadRuntimeGraphicPalette(const std::int32_t imageNo, std::span<std::uint8_t, 768> output)
{
    const auto position = static_cast<std::size_t>(gGraphicInfo.IndexOf(static_cast<std::uint32_t>(imageNo)));
    if (position < graphics.images.size()) {
        const auto palette = graphics.images[position].palette;
        if (palette != NoPalette) {
            const auto& row = graphics.palettes[palette];
            if (ReadRuntimeSection("paletteData", row.offset, output.data(), row.length)) {
                std::fill(output.begin() + row.length, output.end(), std::uint8_t{});
                return true;
            }
        }
    }
    std::fill(output.begin(), output.end(), std::uint8_t{});
    return false;
}

static bool CopyRuntimeGraphic(const ImageBinding& image, const PixelRow& pixel,
    const PaletteRow* const palette, std::uint8_t* const data, const auto readSection)
{
    if (pixel.length && !readSection("pixelData", pixel.offset, data, pixel.length)) return false;
    if (palette) {
        auto* const bgr = data + pixel.length;
        if (!readSection("paletteData", palette->offset, bgr, palette->length)) return false;
        std::memset(bgr + palette->length, 0, PaletteBytes - palette->length);
    }
    if (image.flipX) RestoreHorizontalFlip(data, pixel);
    return true;
}

CachedGraphicResult TryReadCachedGraphic(const std::uint32_t imageNo, std::span<std::uint8_t> scratch,
    const std::size_t maxPixels, CachedRuntimeGraphic& result) noexcept
{
    result = {};
    if (graphics.images.empty()) return CachedGraphicResult::Skip;
    const auto position = static_cast<std::size_t>(gGraphicInfo.IndexOf(imageNo));
    if (position >= graphics.images.size()) return CachedGraphicResult::Skip;
    const auto& image = graphics.images[position];
    const auto& pixel = graphics.pixels[image.pixel];
    const auto* palette = image.palette == NoPalette ? nullptr : &graphics.palettes[image.palette];
    if (!pixel.length || pixel.width * pixel.height > maxPixels
        || pixel.length + (palette ? PaletteBytes : 0) > scratch.size()) {
        return CachedGraphicResult::Skip;
    }
    if (!CopyRuntimeGraphic(image, pixel, palette, scratch.data(), TryCopyCachedRuntimeSection)) {
        return CachedGraphicResult::Pending;
    }
    result = {pixel.width, pixel.height, pixel.format, scratch.data(),
        palette ? scratch.data() + pixel.length : nullptr};
    return CachedGraphicResult::Ready;
}

bool ReadRuntimeGraphic(const std::int32_t imageNo, std::uint8_t** destination,
    std::uint32_t* width, std::uint32_t* height, std::uint32_t* paletteLength)
{
    const auto position = static_cast<std::size_t>(gGraphicInfo.IndexOf(static_cast<std::uint32_t>(imageNo)));
    if (position >= graphics.images.size()) {
        return false;
    }
    const auto& image = graphics.images[position];
    const auto& pixel = graphics.pixels[image.pixel];
    const auto* const palette = image.palette == NoPalette ? nullptr : &graphics.palettes[image.palette];
    // 原上传器读取完整的 256 项，短表尾部在独立空间补零，不越过旧 4 MiB 解码区。
    const std::size_t bytes = pixel.length + (palette == nullptr ? 0 : PaletteBytes);
    gGraphicDataBuffer = -1;
    gGraphicDataPtr = nullptr;
    try {
        if (graphics.buffer.size() < bytes) {
            graphics.buffer.resize(bytes);
        }
    } catch (const std::bad_alloc&) {
        return false;
    }
    auto* const data = graphics.buffer.data();
    if (!CopyRuntimeGraphic(image, pixel, palette, data, ReadRuntimeSection)) return false;
    graphics.format = pixel.format;
    *destination = data;
    *width = pixel.width;
    *height = pixel.height;
    gCurrentGraphicPaletteSize = palette == nullptr ? 0 : palette->length;
    if (paletteLength != nullptr) {
        *paletteLength = gCurrentGraphicPaletteSize;
    }
    return true;
}

} // namespace cg::resource

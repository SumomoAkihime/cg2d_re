#include <cstdio> // 原CRT：0x0053B1D0、0x0053B2F1；直接沿MSVC文件流。
#include "cg/resource/GraphicAlloc.hpp"
#include "BinReload.hpp"
#include "cg/session/ClientHost.hpp"
#include "cg/session/ClientSession.hpp"
#include "../Yobi/base.hpp"
#include <cstring>
#include "AnimationRuntimeState.hpp"
#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/resource/GraphicRead.hpp"
#include "cg/resource/GraphicDecode.hpp"
#include "cg/render/GraphicPaletteCache.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include <algorithm>
#include <utility>


#include "cg/resource/AnimationRuntime.hpp"
#include "cg/resource/BinInput.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/resource/ResourcePaths.hpp"
#include "../render/GraphicDxCacheState.hpp"

#include <cstdlib>
#include <memory>
#include <new>

namespace cg::resource {

std::uint32_t gAlbumEntryLimit_D2D5FC = 0; // 原全局：0x00D2D5FC。

// 原函数：0x004574E0；RAC01在索引覆盖完成后整理引用，再按实际容量发布缓存。
std::int32_t GraphicAlloc_4574E0()
{
    gAlbumEntryLimit_D2D5FC = 0x3C0;
    try {
        // 运行包已按最终命中、场景图号、动画和挂点编译为同序保留集合。
        if (!RuntimePackMounted()) {
            gGraphicInfo.Retain(0);
            for (std::int32_t mapNo = 1; mapNo < gGraphicMapNoCapacity; ++mapNo) {
                if (gGraphicMapNoIndex[mapNo] != 0) {
                    gGraphicInfo.Retain(static_cast<std::uint32_t>(gGraphicMapNoIndex[mapNo]));
                }
            }
            if (!animation::RetainAnimationGraphicReferences()) {
                return 0;
            }
            gGraphicInfo.Compact();
        }
        std::unique_ptr<render::GraphicDxCache> dxCache(
            new (std::nothrow) render::GraphicDxCache(gMaxGraphicCount));
        if (!dxCache || !dxCache->IsAllocated()) {
            return 0;
        }
        auto* const animeCache = static_cast<animation::AnimeCacheRecord*>(std::calloc(
            static_cast<std::size_t>(animation::gMaxAnimateCount9A4A4C),
            sizeof(animation::AnimeCacheRecord)));
        if (animeCache == nullptr) {
            return 0;
        }
        render::gGraphicDxCache103CFA4 = dxCache.release();
        animation::gAnimateCache9A4A5C = animeCache;
        return 1;
    } catch (const std::bad_alloc&) {
        return 0;
    }
}

// 原457670；RAC01在活动槽清理后释放四块真实owner并撤销借用。
void FreePrimaryGraphicResourceTables_457670()
{
    std::free(animation::gAnimateRecords9A4A58);
    animation::gAnimateRecords9A4A58 = nullptr;
    animation::gAnimateCount9A4A60 = 0;
    animation::gMaxAnimateCount9A4A4C = 0;
    std::free(animation::gAnimateCache9A4A5C);
    animation::gAnimateCache9A4A5C = nullptr;
    delete render::gGraphicDxCache103CFA4;
    render::gGraphicDxCache103CFA4 = nullptr;
    gGraphicInfo.Clear();
    gMaxGraphicCount = 0;
}

BinReload::~BinReload()
{
    for (auto* file : graphicFiles) if (file) CloseBin(file);
    for (auto* file : animeFiles) if (file) CloseBin(file);
    // 每次成功的坐标加载都将全部槽指向同一个文件。
    if (coordinates[0]) CloseBin(coordinates[0]);
    std::free(mapIndices);
    std::free(records);
    std::free(cache);
    delete dx;
}

bool BinReload::ReadPixels(const GraphicInfo& info, std::uint32_t& width, std::uint32_t& height,
    std::uint32_t& paletteLength)
{
    auto* file = graphicFiles[info.fileIndex];
    if (!file || info.length > GraphicScratchCapacity
        || SeekBin(file, static_cast<std::uint32_t>(info.offset), SEEK_SET) != 0
        || ReadBin(encoded.data(), info.length, 1, file) != 1) return false;
    auto* output = pixels.data();
    auto length = info.seqNo;
    bool oversize = false;
    return ReadGraphicData(encoded.data(), &output, &width, &height, &length, &paletteLength,
        pixels.size(), oversize, &info) != nullptr;
}

BinReload::Result BinReload::Advance()
{
    // 每帧只执行一阶段。大量离散文件定位和逐像素取色按批次让出主循环。
    switch (stage) {
    case Stage::Graphics:
        if (LoadGraphicTables(paths.graphic, paths.graphicInfo, this)) return Result::Failed;
        stage = Stage::Anime;
        break;
    case Stage::Anime:
        if (animation::LoadAnimeTables(paths.anime, paths.animeInfo, this)) return Result::Failed;
        stage = Stage::Coordinates;
        break;
    case Stage::Coordinates:
        if (!animation::LoadCoordinates(paths.coordinate, paths.coordinateInfo, this)) return Result::Failed;
        yobi::RetainSceneEffectGraphicReferences(&graphics);
        graphics.Retain(0);
        for (int i = 1; i < mapCapacity; ++i) {
            if (mapIndices[i]) graphics.Retain(mapIndices[i]);
        }
        stage = Stage::References;
        break;
    case Stage::References: {
        const auto end = std::min<std::size_t>(count, cursor + 256);
        if (!animation::ScanGraphicReferences(this, cursor, end)) return Result::Failed;
        cursor = end;
        if (end == static_cast<std::size_t>(count)) stage = Stage::Compact;
        break;
    }
    case Stage::Compact:
        graphics.Compact();
        dx = new render::GraphicDxCache(graphicCount);
        cache = static_cast<animation::AnimeCacheRecord*>(std::calloc(capacity, sizeof(*cache)));
        if (!dx->IsAllocated() || !cache || !render::ReadPalette(0, palette)) return Result::Failed;
        encoded.resize(GraphicScratchCapacity);
        pixels.resize(GraphicScratchCapacity);
        colors.resize(AutoMapColorCapacity);
        cursor = 0;
        stage = Stage::Colors;
        break;
    case Stage::Colors: {
        const auto entries = graphics.Records();
        int remaining = 128;
        while (cursor < entries.size() && remaining > 0) {
            const auto& info = entries[cursor++];
            const int id = info.mapNo;
            if (id <= 0 || id >= mapCapacity || mapIndices[id] != static_cast<int>(info.seqNo)) continue;
            if (!((id >= 1000 && id <= 19999) || (id >= 220000 && id <= 265535))) continue;
            --remaining;
            std::uint32_t width, height, length;
            if (!ReadPixels(info, width, height, length)) return Result::Failed;
            colors[id >= 220000 ? id - 200000 : id] = static_cast<std::uint8_t>(
                AverageMapColor(pixels.data(), width, height, palette));
        }
        if (cursor < entries.size()) break;
        stage = Stage::Complete;
        return Result::Ready;
    }
    case Stage::Complete:
        return Result::Ready;
    }
    return Result::Pending;
}

// 从已通过引用扫描的磁盘记录重取正在显示的帧，不调用播放入口，不重复触发帧事件。
static bool BindFrame(BinReload& next, yobi::YobiAction& action)
{
    using Source = yobi::YobiAction::DisplaySource;
    const auto& source = action.displaySource;
    if (action.graphicIndex < 0 || source.kind == Source::None) return true;
    std::uint32_t seq = source.number;
    int offsetX = 0, offsetY = 0, frameX = 0, frameY = 0;
    std::uint16_t flags = 0;
    if (source.kind == Source::Map) {
        if (seq >= static_cast<std::uint32_t>(next.mapCapacity) || !next.mapIndices[seq]) {
            return action.graphicIndex == 0;
        }
        seq = next.mapIndices[seq];
    } else if (source.kind == Source::Anime) {
        const auto key = source.number - 100000u;
        const auto* end = next.records + next.count;
        const auto* record = std::lower_bound(static_cast<const animation::AnimateRecord*>(next.records),
            end, key, [](const auto& item, auto id) { return item.animeNo < id; });
        if (record == end || record->animeNo != key) return false;
        auto* file = next.animeFiles[record->fileIndex];
        if (SeekBin(file, record->offset, SEEK_SET)) return false;
        const auto base = next.bases[record->fileIndex];
        const bool extended = (record->flag & 1u) != 0;
        bool found = false;
        for (int i = 0; i < record->count; ++i) {
            std::uint16_t header[10] {};
            if (ReadBin(header, extended ? 20 : 12, 1, file) != 1) return false;
            const auto frames = header[4] | (static_cast<std::uint32_t>(header[5]) << 16);
            if (header[0] != source.direction || header[1] != source.action) {
                if (SeekBin(file, 10LL * frames, SEEK_CUR)) return false;
                continue;
            }
            if (frames != source.count || source.frame >= frames
                || SeekBin(file, 10LL * source.frame, SEEK_CUR)) return false;
            animation::detail::FrameEntry frame {};
            if (ReadBin(&frame, 10, 1, file) != 1) return false;
            seq = base + frame.graphicIndex;
            offsetX = frameX = frame.x;
            offsetY = frameY = frame.y;
            flags = header[7];
            // 运行期可能覆盖颜色与翻转，当前帧沿实际混合标志计算，下一帧再按新动作头发布。
            next.palettes.push_back({&action.drawMode.paletteIndex,
                next.ResolvePalette(static_cast<std::int16_t>(header[6]), source.number)});
            found = true;
            break;
        }
        if (!found || !next.graphics.Find(seq)) return false;
        auto* entry = next.dx->Ensure(seq);
        if (!entry) return false;
        entry->animeActionFlags = flags;
        auto* coords = next.coordinates[record->fileIndex];
        if (coords && record->coordinateCount) {
            if (SeekBin(coords, record->coordinateOffset, SEEK_SET)) return false;
            for (int i = 0; i < record->coordinateCount; ++i) {
                animation::detail::CoordinateEntry point {};
                if (ReadBin(&point, sizeof(point), 1, coords) != 1) return false;
                if (base + point.graphicIndex != seq) continue;
                frameX += point.x;
                frameY += point.y;
                entry->coordinateX = point.x;
                entry->coordinateY = point.y;
                break;
            }
        }
    }
    const auto* info = next.graphics.Find(seq);
    std::uint32_t w, h, length;
    if (!info || !next.ReadPixels(*info, w, h, length)) return false;
    offsetX += info->x;
    offsetY += info->y;
    if (action.drawMode.mixFlags & render::GraphicMixFlag_FlipX) {
        offsetX = -(offsetX + static_cast<int>(w));
        frameX = -frameX;
    }
    if (action.drawMode.mixFlags & render::GraphicMixFlag_FlipY) {
        offsetY = -(offsetY + static_cast<int>(h));
        frameY = -frameY;
    }
    next.bindings.push_back({&action.graphicIndex, static_cast<int>(seq)});
    next.bindings.push_back({&action.graphicOffsetX, offsetX});
    next.bindings.push_back({&action.graphicOffsetY, offsetY});
    if (source.kind == Source::Anime) {
        next.bindings.push_back({&action.frameX, frameX});
        next.bindings.push_back({&action.frameY, frameY});
    }
    return true;
}

bool BinReload::PrepareBindings(session::ClientHost& host)
{
    bindings.clear();
    palettes.clear();
    // 即使当前没有动画，也要持有可交换的空缓存，保留旧色表以便直接回退。
    PreparePaletteCache();
    for (auto& item : host.Sessions()) {
        if (!item.initialized) continue;
        auto& list = item.session.Yobi();
        for (auto& preview : list.selectorPreviews.actions) {
            if (preview && !BindFrame(*this, *preview)) return false;
        }
        for (auto* node = list.start->next; node != list.end; node = node->next) {
            if (!node->deathFlag && !BindFrame(*this, *node)) return false;
        }
    }
    return true;
}

// 回退时首帧可能已销毁旧动作并创建新动作，逐个重取当前节点，不能再使用提交时的裸指针。
bool BinReload::RestoreBindings(session::ClientHost& host) noexcept
{
    bindings.clear();
    palettes.clear();
    bool restored = true;
    const auto restore = [&](yobi::YobiAction& action) {
        try {
            if (BindFrame(*this, action)) {
                for (auto binding : bindings) *binding.field = binding.value;
                for (auto binding : palettes) *binding.field = binding.value;
                bindings.clear();
                palettes.clear();
                return;
            }
        } catch (const std::bad_alloc&) {
            // 继续恢复其余节点，避免新表序号泄漏到旧资源。
        }
        bindings.clear();
        palettes.clear();
        action.graphicIndex = -1;
        action.drawMode.paletteIndex = 0;
        restored = false;
    };
    for (auto& item : host.Sessions()) {
        if (!item.initialized) continue;
        auto& list = item.session.Yobi();
        for (auto& preview : list.selectorPreviews.actions) if (preview) restore(*preview);
        for (auto* node = list.start->next; node != list.end; node = node->next) {
            if (!node->deathFlag) restore(*node);
        }
    }
    return restored;
}

// 最后一次可失败的工作在提交前完成。队列已排空，旧活动槽须在旧主表仍有效时释放。
void BinReload::Publish() noexcept
{
    animation::ReleaseAnimationSlotsForReload();
    static_cast<void>(render::InvalidateGraphicRefs_523350());
    render::ClearBinTextureCaches();
    for (std::size_t i = 0; i < render::kGraphicPaletteDynamicCount; ++i) {
        render::gGraphicDataCacheList[i].imageNo = -1;
    }
    std::swap(graphics, gGraphicInfo);
    std::swap(graphicFiles, gGraphicFiles);
    std::swap(bases, gGraphicStartIndices);
    std::swap(mapIndices, gGraphicMapNoIndex);
    std::swap(mapCapacity, gGraphicMapNoCapacity);
    std::swap(graphicCount, gMaxGraphicCount);
    std::swap(records, animation::gAnimateRecords9A4A58);
    std::swap(cache, animation::gAnimateCache9A4A5C);
    std::swap(count, animation::gAnimateCount9A4A60);
    std::swap(capacity, animation::gMaxAnimateCount9A4A4C);
    animeFiles.swap(animation::detail::gAnimateFiles9A3A20);
    coordinates.swap(animation::detail::gCoordinateFiles9A2988);
    std::swap(dx, render::gGraphicDxCache103CFA4);
    std::swap_ranges(colors.begin(), colors.end(), gAutoMapColors927F48);
    const auto previous = ActiveBins();
    PublishBins(selection);
    selection = previous;
    RefreshBinPalettes(*this);
    render::InvalidatePaletteColorCaches();
    // 业务推进前可按原地址逆向交换。推进以后由 RestoreBindings 重新枚举存活动作。
    for (auto& binding : palettes) std::swap(*binding.field, binding.value);
    for (auto& binding : bindings) std::swap(*binding.field, binding.value);
}

} // namespace cg::resource

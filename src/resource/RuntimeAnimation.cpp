#include "cg/resource/AnimationRuntime.hpp"

#include "AnimationRuntimeState.hpp"
#include "cg/render/GraphicDxCache.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/resource/HdOverlay.hpp"
#include "cg/resource/RuntimeGraphic.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <memory>
#include <new>
#include <vector>

namespace cg::resource::animation {
namespace {

// 对应 app/services/runtimeAnimation.js。段内引用以行为单位，读段时再扩宽为 64 位字节偏移。
struct AnimationRow {
    std::uint32_t animeNo;
    std::uint32_t firstAction;
    std::uint32_t firstCoordinate;
    std::uint32_t sourceRow;
    std::uint32_t segmentRow;
    std::uint16_t flag;
    std::uint16_t count;
    std::uint16_t coordinateCount;
    std::uint16_t sourceSlot;
    std::uint16_t segmentSlot;
    std::uint16_t dataSlot;
};
static_assert(sizeof(AnimationRow) == 32);
static_assert(offsetof(AnimationRow, flag) == 20);

struct ActionRow {
    std::uint16_t direction;
    std::uint16_t action;
    std::uint32_t duration;
    std::uint32_t firstFrame;
    std::uint16_t frameCount;
    std::int16_t paletteIndex;
    std::uint16_t revert;
    std::uint16_t lookup;
    std::uint32_t color;

    std::uint32_t key() const noexcept
    {
        return (static_cast<std::uint32_t>(direction) << 16) | action;
    }
};
static_assert(sizeof(ActionRow) == 24);
static_assert(offsetof(ActionRow, lookup) == 18);

struct CoordinateRow {
    std::uint16_t graphicLow;
    std::uint16_t graphicHigh;
    std::int16_t x;
    std::int16_t y;
    std::uint16_t lookup;
};
static_assert(sizeof(CoordinateRow) == 10);

struct Lookup {
    std::vector<ActionRow> actions;
    std::vector<std::uint16_t> coordinates;
};

// 索引和帧同属一个主缓存槽，换出时一并释放。动作表、挂点表仍按原序对外提供。
std::array<Lookup, detail::gAnimationSlots_9A29F8.size()> lookups;

Lookup& LookupFor(const detail::MainSlot* slot)
{
    return lookups[static_cast<std::size_t>(slot - detail::gAnimationSlots_9A29F8.data())];
}

bool IsSourceSlot(const std::uint16_t slot)
{
    return slot < gBinLoaderGroupCount && RuntimeSlotEnabled(slot);
}

bool ValidSegment(const AnimationRow& row)
{
    if (row.segmentRow == UINT32_MAX) {
        return row.segmentSlot == UINT16_MAX && row.dataSlot == UINT16_MAX && row.coordinateCount == 0;
    }
    return IsSourceSlot(row.segmentSlot) && IsSourceSlot(row.dataSlot)
        && row.segmentSlot <= row.dataSlot && row.coordinateCount <= 1000;
}

bool ReadActions(AnimateRecord& record, Lookup& lookup)
{
    auto& rows = lookup.actions;
    rows.resize(record.count);
    if (!ReadRuntimeSection("actions", std::uint64_t{record.offset} * sizeof(ActionRow),
            rows.data(), rows.size() * sizeof(ActionRow))) {
        return false;
    }
    const auto frameCount = RuntimeSectionSize("frames") / sizeof(detail::FrameEntry);
    std::uint64_t previous = 0;
    std::uint64_t nextFrame = rows.front().firstFrame;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        if (row.lookup >= rows.size() || row.frameCount >= 10000 || row.firstFrame != nextFrame
            || nextFrame + row.frameCount > frameCount
            || !RuntimeBindingPaletteMatches(record.animeNo + 100000u, row.paletteIndex)) {
            return false;
        }
        nextFrame += row.frameCount;
        // 严格递增的 (方向、动作、原行号) 同时保证下标不重不漏。
        const auto ordered = (std::uint64_t{rows[row.lookup].key()} << 16) | row.lookup;
        if (i > 0 && ordered <= previous) {
            return false;
        }
        previous = ordered;
        auto& action = record.actionList[i];
        action.direction = static_cast<std::int16_t>(row.direction);
        action.action = static_cast<std::int16_t>(row.action);
        action.duration = row.frameCount == 0 ? row.duration
            : std::max(1u, row.duration / (16u * row.frameCount));
        action.durationLowWord = row.duration & 0xffffu;
        action.frameCount = row.frameCount;
        action.paletteIndex = row.paletteIndex;
        action.revert = row.revert;
        action.value14 = row.color;
    }
    return true;
}

bool ReadCoordinates(AnimateRecord& record, Lookup& lookup)
{
    const auto count = record.coordinateCount;
    if (!count) {
        return true;
    }
    std::array<CoordinateRow, 1000> rows;
    if (!ReadRuntimeSection("coordinates", std::uint64_t{record.coordinateOffset} * sizeof(CoordinateRow),
            rows.data(), count * sizeof(CoordinateRow))) {
        return false;
    }
    record.coordinates = static_cast<detail::CoordinateEntry*>(
        std::malloc(count * sizeof(detail::CoordinateEntry)));
    if (!record.coordinates) {
        return false;
    }
    lookup.coordinates.resize(count);
    std::uint64_t previous = 0;
    for (std::uint16_t i = 0; i < count; ++i) {
        const auto& row = rows[i];
        if (row.lookup >= count) {
            return false;
        }
        const auto& sorted = rows[row.lookup];
        const auto ordered = (std::uint64_t{sorted.graphicHigh} << 32)
            | (std::uint64_t{sorted.graphicLow} << 16) | row.lookup;
        if (i > 0 && ordered <= previous) {
            return false;
        }
        previous = ordered;
        lookup.coordinates[i] = row.lookup;
        const auto original = (std::uint32_t{row.graphicHigh} << 16) | row.graphicLow;
        if (RuntimeOriginalGraphic(original) != original) {
            return false;
        }
        record.coordinates[i] = {original, row.x, row.y};
    }
    return true;
}

bool ReadFrames(AnimateRecord& record, const std::size_t index, const bool fresh)
{
    auto& action = record.actionList[index];
    if (action.frames || !action.frameCount) {
        return true;
    }
    const auto firstFrame = LookupFor(record.listNode).actions[index].firstFrame;
    const auto bytes = sizeof(detail::FrameEntry) * action.frameCount;
    std::unique_ptr<detail::FrameEntry, decltype(&std::free)> frames(
        static_cast<detail::FrameEntry*>(std::malloc(bytes)), &std::free);
    if (!frames || !ReadRuntimeSection("frames", std::uint64_t{firstFrame} * sizeof(detail::FrameEntry),
            frames.get(), bytes)) {
        return false;
    }
    const auto animeNo = record.animeNo + 100000u;
    const bool bound = HasRuntimeBindings(animeNo);
    for (std::size_t i = 0; i < action.frameCount; ++i) {
        auto& frame = frames.get()[i];
        const auto original = frame.graphicIndex;
        if (RuntimeOriginalGraphic(original) != original) {
            return false;
        }
        if (bound) {
            frame.graphicIndex = RuntimeBoundGraphic(animeNo, original);
            if (frame.graphicIndex == original) {
                return false;
            }
        }
        if (!gGraphicInfo.Find(frame.graphicIndex)
            || frame.coordinateIndex != RuntimeCoordinateIndex(record.listNode, record.coordinates, frame.graphicIndex)) {
            return false;
        }
    }
    action.frames = frames.release();
    record.listNode->accountedBytes_04 += static_cast<std::uint32_t>(bytes);
    if (!fresh) {
        detail::gLoadedAnimationAccountedBytes_9A4A6C += static_cast<std::uint32_t>(bytes);
    }
    return true;
}

bool SelectFrames(AnimateRecord& record, const std::int32_t direction, const std::int32_t action,
    const detail::ActionEntry*& selected, const bool loadAll, const bool fresh)
{
    if (loadAll) {
        for (std::size_t i = 0; i < record.count; ++i) {
            if (!ReadFrames(record, i, fresh)) {
                return false;
            }
        }
        return true;
    }
    if (direction < 0 || direction > UINT16_MAX || action < 0 || action > UINT16_MAX) {
        return true;
    }
    const auto key = (static_cast<std::uint32_t>(direction) << 16) | static_cast<std::uint32_t>(action);
    const auto& rows = LookupFor(record.listNode).actions;
    const auto found = std::lower_bound(rows.begin(), rows.end(), key,
        [&rows](const ActionRow& row, std::uint32_t target) { return rows[row.lookup].key() < target; });
    if (found == rows.end() || rows[found->lookup].key() != key) {
        return true;
    }
    const bool newFrames = !record.actionList[found->lookup].frames;
    if (!ReadFrames(record, found->lookup, fresh)) {
        return false;
    }
    selected = &record.actionList[found->lookup];
    if (newFrames && selected->frameCount) {
        PrefetchRuntimeGraphic(selected->frames[0].graphicIndex);
    }
    return true;
}

} // namespace

// 校验声明的完整动画，不改变动作缓存、事件进度或挂点。先界定范围，避免坏附加包触发基础包越界。
bool CheckHdAnimations(const std::span<const std::uint32_t> rows,
    const std::unordered_set<std::uint32_t>& images)
{
    const auto animationCount = RuntimeSectionSize("animations") / sizeof(AnimationRow);
    const auto actionCount = RuntimeSectionSize("actions") / sizeof(ActionRow);
    const auto frameCount = RuntimeSectionSize("frames") / sizeof(detail::FrameEntry);
    std::vector<ActionRow> actions;
    std::vector<detail::FrameEntry> frames;
    std::uint64_t totalFrames = 0;
    std::uint64_t totalActions = 0;
    for (const auto index : rows) {
        AnimationRow animation;
        if (index >= animationCount || !ReadRuntimeSection("animations", index * sizeof(AnimationRow),
                &animation, sizeof(animation)) || !animation.count || animation.count > 10000
            || std::uint64_t{animation.firstAction} + animation.count > actionCount) return false;
        totalActions += animation.count;
        if (totalActions > 1048576) return false;
        actions.resize(animation.count);
        if (!ReadRuntimeSection("actions", animation.firstAction * sizeof(ActionRow), actions.data(),
                actions.size() * sizeof(ActionRow))) return false;
        const auto start = actions.front().firstFrame;
        std::uint64_t end = start;
        for (const auto& action : actions) {
            if (action.firstFrame != end || action.frameCount >= 10000) return false;
            end += action.frameCount;
        }
        totalFrames += end - start;
        if (end == start || end > frameCount || totalFrames > 1048576) return false;
        frames.resize(static_cast<std::size_t>(end - start));
        if (!ReadRuntimeSection("frames", start * sizeof(detail::FrameEntry), frames.data(),
                frames.size() * sizeof(detail::FrameEntry))) return false;
        for (const auto& frame : frames) {
            if (!images.contains(RuntimeBoundGraphic(animation.animeNo, frame.graphicIndex))) return false;
        }
    }
    return true;
}

bool InitializeRuntimeAnimations()
{
    const auto animationBytes = RuntimeSectionSize("animations");
    const auto actionBytes = RuntimeSectionSize("actions");
    const auto coordinateBytes = RuntimeSectionSize("coordinates");
    const auto frameBytes = RuntimeSectionSize("frames");
    if (animationBytes % sizeof(AnimationRow) || animationBytes / sizeof(AnimationRow) > 0x40000u
        || actionBytes % sizeof(ActionRow) || actionBytes / sizeof(ActionRow) > UINT32_MAX
        || coordinateBytes % sizeof(CoordinateRow) || coordinateBytes / sizeof(CoordinateRow) > UINT32_MAX
        || frameBytes % sizeof(detail::FrameEntry) || frameBytes / sizeof(detail::FrameEntry) > UINT32_MAX) {
        return false;
    }
    const auto count = static_cast<std::size_t>(animationBytes / sizeof(AnimationRow));
    std::unique_ptr<AnimateRecord, decltype(&std::free)> records(
        static_cast<AnimateRecord*>(std::calloc(count + 1, sizeof(AnimateRecord))), &std::free);
    if (!records) {
        return false;
    }
    std::size_t matchedBindings = 0;
    std::uint64_t actions = 0;
    std::uint64_t coordinates = 0;
    std::uint32_t previous = 0;
    std::array<AnimationRow, 256> rows;
    for (std::size_t first = 0; first < count; first += rows.size()) {
        const auto batch = std::min(rows.size(), count - first);
        if (!ReadRuntimeSection("animations", first * sizeof(AnimationRow), rows.data(), batch * sizeof(AnimationRow))) {
            return false;
        }
        for (std::size_t i = 0; i < batch; ++i) {
            const auto& row = rows[i];
            if (row.animeNo < 100000u || row.animeNo >= 362144u || row.animeNo <= previous
                || row.count > 10000 || row.firstAction != actions || row.firstCoordinate != coordinates
                || !IsSourceSlot(row.sourceSlot) || !ValidSegment(row)
                || !ValidateRuntimeBindings(row.animeNo, row.sourceSlot, matchedBindings)) {
                return false;
            }
            previous = row.animeNo;
            actions += row.count;
            coordinates += row.coordinateCount;
            auto& record = records.get()[first + i];
            record.animeNo = row.animeNo - 100000u;
            record.count = row.count;
            record.coordinateCount = row.coordinateCount;
            record.fileIndex = static_cast<std::int16_t>(row.sourceSlot);
            record.offset = row.firstAction;
            record.coordinateOffset = row.segmentRow == UINT32_MAX ? UINT32_MAX : row.firstCoordinate;
            record.flag = row.flag;
        }
    }
    const auto bindingBytes = RuntimeSectionSize("bindings");
    if ((bindingBytes != UINT64_MAX && bindingBytes / 16 != matchedBindings)
        || actions != actionBytes / sizeof(ActionRow) || coordinates != coordinateBytes / sizeof(CoordinateRow)) {
        return false;
    }
    std::free(gAnimateRecords9A4A58);
    gAnimateRecords9A4A58 = records.release();
    gAnimateCount9A4A60 = static_cast<std::int32_t>(count);
    gMaxAnimateCount9A4A4C = gAnimateCount9A4A60 + 1;
    return true;
}

std::uint16_t RuntimeCoordinateIndex(const detail::MainSlot* slot, const detail::CoordinateEntry* coordinates,
    const std::uint32_t graphicIndex)
{
    const auto& order = LookupFor(slot).coordinates;
    const auto original = RuntimeOriginalGraphic(graphicIndex);
    const auto found = std::lower_bound(order.begin(), order.end(), original,
        [coordinates](std::uint16_t index, std::uint32_t target) { return coordinates[index].graphicIndex < target; });
    return found != order.end() && coordinates[*found].graphicIndex == original
        ? *found : static_cast<std::uint16_t>(order.size());
}

void ReleaseRuntimeLookup(const detail::MainSlot* slot)
{
    LookupFor(slot) = {};
}

bool LoadRuntimeAnimation(const std::int32_t index, const std::int32_t direction, const std::int32_t action,
    const detail::ActionEntry*& selected, const bool loadAll)
{
    selected = nullptr;
    if (index < 0 || index >= gAnimateCount9A4A60) {
        return false;
    }
    auto& record = gAnimateRecords9A4A58[index];
    if (record.count == 0) {
        return false;
    }
    if (record.actionList) {
        MoveAnimationSlotToTail_45B5B0(record.listNode);
        return SelectFrames(record, direction, action, selected, loadAll, false);
    }
    auto* slot = AcquireOldestAnimationSlot_45B530();
    if (!slot) {
        return false;
    }
    AppendAnimationSlotToTail_45B590(slot);
    record.actionList = static_cast<detail::ActionEntry*>(std::calloc(record.count, sizeof(detail::ActionEntry)));
    if (!record.actionList) {
        return false;
    }
    record.listNode = slot;
    slot->index = index;
    slot->accountedBytes_04 = 28u * record.count + 8u * record.coordinateCount;
    const auto fail = [&]() {
        selected = nullptr;
        ReleaseAnimationSlotResources_45B440(&slot->index);
        return false;
    };
    try {
        auto& lookup = LookupFor(slot);
        if (!ReadActions(record, lookup) || !ReadCoordinates(record, lookup)
            || !SelectFrames(record, direction, action, selected, loadAll, true)) {
            return fail();
        }
    } catch (const std::bad_alloc&) {
        return fail();
    }
    // 装备走全局图形缓存，仍按原段顺序逐行发布，保留同图后写覆盖。
    for (std::uint16_t i = 0; i < record.coordinateCount; ++i) {
        const auto& entry = record.coordinates[i];
        // 其他动画的装备仍按原图号查询。绑定动画的私有图也需要同一挂点。
        const auto image = RuntimeBoundGraphic(record.animeNo + 100000u, entry.graphicIndex);
        if (!render::SetGraphicCoordinate(entry.graphicIndex, entry.x, entry.y)
            || (image != entry.graphicIndex && !render::SetGraphicCoordinate(image, entry.x, entry.y))) {
            return fail();
        }
    }
    ++detail::gLoadedAnimationCount_9A4A68;
    detail::gLoadedAnimationAccountedBytes_9A4A6C += slot->accountedBytes_04;
    return true;
}

} // namespace cg::resource::animation

#include "cg/resource/AnimationRuntime.hpp"
#include "cg/text/Encoding.hpp"
#include <string>

#include "AnimationRuntimeState.hpp"
#include "BinReload.hpp"

#include "cg/resource/GraphicAlloc.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/render/GraphicDxCache.hpp"
#include "cg/platform/LegacyWindow.hpp"

#include <cstdio> // 原CRT：0x0053B1D0、0x0053B2F1、0x0053BC41、0x0053BCCD；直接沿MSVC文件流。 // 原格式化／扫描接口：0x0053B304；直接沿MSVC CRT。
#include <cstdlib>
#include <cstring> // 原CRT接口：0x0053CF50；原参数／返回合同由直接调用承接。
#include <cstdint>
#include <algorithm>
#include <format>
#include <memory>
#include <new>
#include <vector>

namespace cg::resource::animation::detail {

std::array<std::uint32_t, BinLoaderMaxGroups> gFileCloseFlags9A29D0 {}; // 原全局：0x009A29D0。
std::array<MainSlot, 256> gAnimationSlots_9A29F8 {}; // 原全局：0x009A29F8。
MainSlot gAnimationSlotListTail_9A3A00 {}; // 原全局：0x009A3A00。
MainSlot gAnimationSlotListHead_9A3A10 {}; // 原全局：0x009A3A10。
std::array<BinInput*, BinLoaderMaxGroups> gAnimateFiles9A3A20 {}; // 原全局：0x009A3A20。
std::array<BinInput*, BinLoaderMaxGroups> gCoordinateFiles9A2988 {}; // 原全局：0x009A2988。
std::array<CacheSlot, 256> gCacheSlots9A3A48 {}; // 原全局：0x009A3A48。
std::uint32_t gLoadedAnimationCount_9A4A68 = 0; // 原全局：0x009A4A68。
std::uint32_t gLoadedAnimationAccountedBytes_9A4A6C = 0; // 原全局：0x009A4A6C。
void* gCleanupAllocation9A4A54 = nullptr; // 原全局：0x009A4A54。

} // namespace cg::resource::animation::detail

namespace cg::resource::animation {

AnimateRecord* gAnimateRecords9A4A58 = nullptr; // 原全局：0x009A4A58。
AnimeCacheRecord* gAnimateCache9A4A5C = nullptr; // 原全局：0x009A4A5C。
std::int32_t gAnimateCount9A4A60 = 0; // 原全局：0x009A4A60。
std::int32_t gMaxAnimateCount9A4A4C = 0; // 原全局：0x009A4A4C。

// 原AnimeInit磁盘记录和临时配对项；RAC01按实际唯一数量增长，磁盘字段宽度保持。
struct AnimeInfoDiskRecord {
    std::uint32_t animeNo; // 原成员偏移：+0x00。
    std::uint32_t offset; // 原成员偏移：+0x04。
    std::uint16_t count; // 原成员偏移：+0x08。
    std::uint16_t flag; // 原成员偏移：+0x0A。
};
static_assert(sizeof(AnimeInfoDiskRecord) == 0x0C);
static_assert(offsetof(AnimeInfoDiskRecord, count) == 0x08);
static_assert(offsetof(AnimeInfoDiskRecord, flag) == 0x0A);

struct AnimeInfoPair {
    std::uint32_t animeNo; // 原成员偏移：+0x00。
    std::uint32_t offset; // 原成员偏移：+0x04。
    std::uint16_t count; // 原成员偏移：+0x08。
    std::uint16_t flag; // 原成员偏移：+0x0A。
    std::int16_t fileIndex; // 原成员偏移：+0x0C。
    std::uint16_t remaining; // 原成员偏移：+0x0E。
};
static_assert(sizeof(AnimeInfoPair) == 0x10);
static_assert(offsetof(AnimeInfoPair, count) == 0x08);
static_assert(offsetof(AnimeInfoPair, flag) == 0x0A);
static_assert(offsetof(AnimeInfoPair, fileIndex) == 0x0C);

// 原函数：0x0045BB20。
// RAC01：完整12B记录批读，后组覆盖同号动画，主表按实际唯一数量分配。
std::int32_t AnimeInit_45BB20(
    wchar_t* const* const dataPaths, wchar_t* const* const infoPaths)
{
    if (RuntimePackMounted()) {
        // 同一进程重新初始化运行包时，先按旧链释放帧和查询索引，再重建槽链。
        if (gAnimateRecords9A4A58 != nullptr) {
            AnimeUnload_45BEF0();
        }
        detail::gLoadedAnimationCount_9A4A68 = 0;
        detail::gLoadedAnimationAccountedBytes_9A4A6C = 0;
    }
    InitializeAnimationSlotList_45B5D0();
    detail::gFileCloseFlags9A29D0.fill(0);
    return LoadAnimeTables(dataPaths, infoPaths, nullptr);
}

int LoadAnimeTables(wchar_t* const* dataPaths, wchar_t* const* infoPaths, BinReload* const pending)
{
    auto& files = pending ? pending->animeFiles : detail::gAnimateFiles9A3A20;
    auto& records = pending ? pending->records : gAnimateRecords9A4A58;
    auto& recordCount = pending ? pending->count : gAnimateCount9A4A60;
    auto& capacity = pending ? pending->capacity : gMaxAnimateCount9A4A4C;
    for (BinInput*& file : files) {
        if (file != nullptr) {
            CloseBin(file);
            file = nullptr;
        }
    }
    recordCount = 0;
    if (RuntimePackMounted()) return !pending && InitializeRuntimeAnimations() ? 0 : 3;
    const auto cleanupFailure = [&files](const std::int32_t error) {
        for (BinInput*& file : files) {
            if (file != nullptr) {
                CloseBin(file);
                file = nullptr;
            }
        }
        return error;
    };
    try {
        std::vector<AnimeInfoPair> pairs;
        constexpr std::size_t kAnimeIndexCount = 0x10000u * 4u;
        std::vector<std::int32_t> indices(kAnimeIndexCount, -1);
        std::vector<AnimeInfoDiskRecord> diskRecords;
        for (std::size_t slot = 0; slot < gBinLoaderGroupCount; ++slot) {
            if (dataPaths[slot][0] == '\0' || infoPaths[slot][0] == '\0') {
                continue;
            }
            std::unique_ptr<BinInput, decltype(&CloseBin)> infoFile(
                OpenBin(infoPaths[slot]), &CloseBin);
            if (!infoFile) {
                if (pending && ActiveBins()[slot] && !detail::gAnimateFiles9A3A20[slot]) continue;
                if (pending || !BinPackStamp().empty()) return cleanupFailure(3);
                platform::ShowWideMessage(
                    L"动画索引文件开启失败：" + std::wstring(infoPaths[slot]),
                    L"资源加载", 0);
                continue;
            }
            files[slot] = OpenBin(dataPaths[slot]);
            if (files[slot] == nullptr) {
                if (pending && ActiveBins()[slot] && !detail::gAnimateFiles9A3A20[slot]) continue;
                if (pending || !BinPackStamp().empty()) return cleanupFailure(3);
                platform::ShowWideMessage(
                    L"动画文件开启失败：" + std::wstring(dataPaths[slot]),
                    L"资源加载", 0);
                continue;
            }
            if (SeekBin(infoFile.get(), 0, SEEK_END) != 0) {
                return cleanupFailure(3);
            }
            const std::int64_t length = TellBin(infoFile.get());
            if (length < 0 || SeekBin(infoFile.get(), 0, SEEK_SET) != 0) {
                return cleanupFailure(3);
            }
            diskRecords.resize(static_cast<std::size_t>(length) / sizeof(AnimeInfoDiskRecord));
            const std::size_t count = ReadBin(
                diskRecords.data(), sizeof(AnimeInfoDiskRecord), diskRecords.size(), infoFile.get());
            if (count != diskRecords.size()) {
                return cleanupFailure(3);
            }
            for (std::size_t item = 0; item < count; ++item) {
                const AnimeInfoDiskRecord& info = diskRecords[item];
                const std::uint32_t key = info.animeNo - 100000u;
                if (key >= indices.size()) {
                    return cleanupFailure(3);
                }
                std::int32_t index = indices[key];
                if (index == -1) {
                    index = static_cast<std::int32_t>(pairs.size());
                    pairs.emplace_back();
                    indices[key] = index;
                }
                pairs[index].animeNo = key;
                pairs[index].offset = info.offset;
                pairs[index].count = info.count;
                pairs[index].flag = info.flag; // AF406：完整保存格式值，只用bit0决定动作头长度。
                pairs[index].fileIndex = static_cast<std::int16_t>(slot);
                if (info.count > 10000u) {
                    if (pending) return cleanupFailure(5);
                    platform::ShowWideMessage(
                        std::format(L"i={},animsize={}", slot, info.count), L"动画资料损坏", 0);
                    return cleanupFailure(5);
                }
            }
        }
        const std::int32_t uniqueCount = static_cast<std::int32_t>(pairs.size());
        auto* const allocated = static_cast<AnimateRecord*>(
            std::calloc(pairs.size() + 1, sizeof(AnimateRecord)));
        if (allocated == nullptr) {
            return cleanupFailure(3);
        }
        std::free(records);
        records = allocated;
        capacity = uniqueCount + 1;
        for (std::int32_t index = 0; index < uniqueCount; ++index) {
            AnimateRecord& record = records[index];
            record.offset = pairs[index].offset;
            record.fileIndex = pairs[index].fileIndex;
            record.animeNo = pairs[index].animeNo;
            record.count = pairs[index].count;
            record.flag = pairs[index].flag;
            record.coordinateOffset = 0xFFFFFFFFu;
            record.coordinateCount = 0;
            record.actionList = nullptr;
            record.listNode = nullptr;
            record.coordinates = nullptr;
        }
        recordCount = uniqueCount;
        std::qsort(records, static_cast<std::size_t>(uniqueCount),
            sizeof(AnimateRecord), Compare_45B420);
        return 0;
    } catch (const std::bad_alloc&) {
        return cleanupFailure(3);
    }
}

bool RetainAnimationGraphicReferences()
{
    if (RuntimePackMounted()) return true;
    return ScanGraphicReferences(nullptr, 0, gAnimateCount9A4A60);
}

bool ScanGraphicReferences(BinReload* const pending, const std::size_t begin, const std::size_t end)
{
    auto& files = pending ? pending->animeFiles : detail::gAnimateFiles9A3A20;
    auto& coordinates = pending ? pending->coordinates : detail::gCoordinateFiles9A2988;
    auto& bases = pending ? pending->bases : gGraphicStartIndices;
    auto& table = pending ? pending->graphics : gGraphicInfo;
    const auto* records = pending ? pending->records : gAnimateRecords9A4A58;
    try {
        std::vector<std::uint8_t> frames;
        for (std::size_t index = begin; index < end; ++index) {
            const AnimateRecord& record = records[index];
            BinInput* const file = files[record.fileIndex];
            const auto base = static_cast<std::uint32_t>(bases[record.fileIndex]);
            if (SeekBin(file, static_cast<std::int64_t>(record.offset), SEEK_SET) != 0) {
                return false;
            }
            for (std::uint16_t action = 0; action < record.count; ++action) {
                std::uint8_t header[20];
                const std::size_t headerLength = (record.flag & 1u) != 0 ? 20 : 12;
                if (ReadBin(header, headerLength, 1, file) != 1) {
                    return false;
                }
                std::uint32_t frameCount;
                std::memcpy(&frameCount, header + 8, sizeof(frameCount));
                if (frameCount >= 10000) {
                    return false; // 沿AnimeLoadAction已有门禁，不将未扫描载荷当成零引用。
                }
                frames.resize(static_cast<std::size_t>(frameCount) * 10);
                if (ReadBin(frames.data(), 1, frames.size(), file) != frames.size()) {
                    return false;
                }
                for (std::uint32_t frame = 0; frame < frameCount; ++frame) {
                    std::uint32_t graphic;
                    std::memcpy(&graphic, frames.data() + frame * 10, sizeof(graphic));
                    table.Retain(base + graphic);
                }
            }
            BinInput* const coordinateFile = coordinates[record.fileIndex];
            if (coordinateFile == nullptr || record.coordinateCount == 0) {
                continue;
            }
            if (record.coordinateCount > 1000
                || SeekBin(coordinateFile,
                    static_cast<std::int64_t>(record.coordinateOffset), SEEK_SET) != 0) {
                return false;
            }
            frames.resize(static_cast<std::size_t>(record.coordinateCount) * 8);
            if (ReadBin(frames.data(), 1, frames.size(), coordinateFile) != frames.size()) {
                return false;
            }
            for (std::uint16_t coordinate = 0; coordinate < record.coordinateCount; ++coordinate) {
                std::uint32_t graphic;
                std::memcpy(&graphic, frames.data() + coordinate * 8, sizeof(graphic));
                table.Retain(base + graphic);
            }
        }
        return true;
    } catch (const std::bad_alloc&) {
        return false;
    }
}

// 原函数：0x0045B420。
std::int32_t __cdecl Compare_45B420(
    const void* const left, const void* const right)
{
    const auto* const a = static_cast<const AnimateRecord*>(left);
    const auto* const b = static_cast<const AnimateRecord*>(right);
    if (a->animeNo < b->animeNo) {
        return -1;
    }
    return a->animeNo > b->animeNo ? 1 : 0;
}

// 原函数：0x0045B390。
std::int32_t __cdecl BinarySearch_45B390(
    const std::uint32_t animeNo, std::int32_t min, std::int32_t max)
{
    if (min > max) {
        return -1;
    }
    while (max - min >= 10) {
        const std::int32_t middle = min + (max - min) / 2;
        const std::uint32_t current =
            gAnimateRecords9A4A58[middle].animeNo;
        if (current == animeNo) {
            return middle;
        }
        if (current > animeNo) {
            max = middle - 1;
        } else {
            min = middle + 1;
        }
        if (min > max) {
            return -1;
        }
    }
    for (std::int32_t index = min; index <= max; ++index) {
        if (gAnimateRecords9A4A58[index].animeNo == animeNo) {
            return index;
        }
    }
    return -1;
}

// 原函数：0x0045B400。
std::int32_t __cdecl GetIndex_45B400(const std::uint32_t animeNo)
{
    const std::int32_t result =
        BinarySearch_45B390(animeNo, 0, gAnimateCount9A4A60);
    return result < 0 ? -1 : result;
}

bool ResolveAnimationAction(const std::int32_t index, const std::int32_t direction,
    const std::int32_t action, const detail::ActionEntry*& selected)
{
    selected = nullptr;
    if (RuntimePackMounted()) {
        return LoadRuntimeAnimation(index, direction, action, selected, false);
    }
    if (AnimeLoadAction_45B760(index) == 0) {
        return false;
    }
    const auto& record = gAnimateRecords9A4A58[index];
    for (std::uint16_t i = 0; i < record.count; ++i) {
        const auto& candidate = record.actionList[i];
        if (direction == static_cast<std::uint16_t>(candidate.direction)
            && action == static_cast<std::uint16_t>(candidate.action)) {
            selected = &candidate;
            break;
        }
    }
    return true;
}

const detail::CoordinateEntry* FindAnimationCoordinate(
    const std::int32_t index, const std::uint32_t graphicIndex)
{
    if (index < 0 || index >= gAnimateCount9A4A60) {
        return nullptr;
    }
    const auto& record = gAnimateRecords9A4A58[index];
    if (!record.coordinates) {
        return nullptr;
    }
    if (RuntimePackMounted()) {
        const auto row = RuntimeCoordinateIndex(record.listNode, record.coordinates, graphicIndex);
        return row < record.coordinateCount ? &record.coordinates[row] : nullptr;
    }
    for (std::uint16_t row = 0; row < record.coordinateCount; ++row) {
        if (record.coordinates[row].graphicIndex == graphicIndex) {
            return &record.coordinates[row];
        }
    }
    return nullptr;
}

// 原函数：0x0045B760。
std::int32_t AnimeLoadAction_45B760(const std::int32_t index)
{
    if (index < 0 || index >= gAnimateCount9A4A60) {
        return 0;
    }
    if (RuntimePackMounted()) {
        const detail::ActionEntry* selected = nullptr;
        return LoadRuntimeAnimation(index, 0, 0, selected, true) ? 1 : 0;
    }
    const auto fileIndex = static_cast<std::uint16_t>(gAnimateRecords9A4A58[index].fileIndex);
    if (gAnimateRecords9A4A58[index].actionList != nullptr) {
        MoveAnimationSlotToTail_45B5B0(static_cast<detail::MainSlot*>(gAnimateRecords9A4A58[index].listNode));
        return 1;
    }
    BinInput* const file = detail::gAnimateFiles9A3A20[fileIndex];
    if (file == nullptr || gAnimateRecords9A4A58[index].count == 0
        || SeekBin(file, gAnimateRecords9A4A58[index].offset, SEEK_SET) != 0) {
        return 0;
    }
    detail::MainSlot* const slot = AcquireOldestAnimationSlot_45B530();
    if (slot == nullptr) {
        return 0;
    }
    const std::int32_t graphicBase = gGraphicStartIndices[fileIndex];
    gAnimateRecords9A4A58[index].actionList = static_cast<detail::ActionEntry*>(
        std::malloc(sizeof(detail::ActionEntry) * gAnimateRecords9A4A58[index].count));
    if (gAnimateRecords9A4A58[index].actionList == nullptr) {
        AppendAnimationSlotToTail_45B590(slot);
        return 0;
    }
    slot->index = index;
    gAnimateRecords9A4A58[index].listNode = slot;
    AppendAnimationSlotToTail_45B590(slot);
    slot->accountedBytes_04 = 28u * gAnimateRecords9A4A58[index].count;
    std::memset(gAnimateRecords9A4A58[index].actionList, 0,
        sizeof(detail::ActionEntry) * gAnimateRecords9A4A58[index].count);
    if (gAnimateRecords9A4A58[index].count > 10000) {
        ReleaseAnimationSlotResources_45B440(&slot->index);
        return 0;
    }

    // 共用原 2000 字节栈区，每个磁盘帧 10 字节，长动作按批读取。
    constexpr std::uint32_t framesPerRead = 200;
    std::uint16_t buffer[framesPerRead * 5];
    const std::size_t headerLength = (gAnimateRecords9A4A58[index].flag & 1u) != 0 ? 20 : 12;
    for (std::int32_t actionIndex = 0;
         actionIndex < gAnimateRecords9A4A58[index].count; ++actionIndex) {
        if (ReadBin(buffer, headerLength, 1, file) != 1) {
            ReleaseAnimationSlotResources_45B440(&slot->index);
            return 0;
        }
        auto* const action = static_cast<detail::ActionEntry*>(
            gAnimateRecords9A4A58[index].actionList) + actionIndex;
        action->frames = nullptr;
        action->direction = static_cast<std::int16_t>(buffer[0]);
        action->action = static_cast<std::int16_t>(buffer[1]);
        action->duration = buffer[2];
        action->durationLowWord = buffer[2];
        action->duration |= static_cast<std::uint32_t>(buffer[3]) << 16;
        action->frameCount = buffer[4];
        action->frameCount |= static_cast<std::uint32_t>(buffer[5]) << 16;
        if (action->frameCount >= 10000) {
            ReleaseAnimationSlotResources_45B440(&slot->index);
            return 0;
        }
        if (action->frameCount != 0) {
            action->duration /= 16u * action->frameCount;
            if (action->duration == 0) {
                action->duration = 1;
            }
        }
        if ((gAnimateRecords9A4A58[index].flag & 1u) != 0) {
            action->paletteIndex = static_cast<std::int16_t>(buffer[6]);
            action->revert = buffer[7];
            action->value14 = buffer[8];
            action->value14 |= static_cast<std::uint32_t>(buffer[9]) << 16;
        } else {
            action->paletteIndex = 0;
            action->revert = 0;
            action->value14 = 0xFFFFFFFFu;
        }
        if (action->frameCount == 0) {
            continue;
        }
        action->frames = static_cast<detail::FrameEntry*>(
            std::malloc(sizeof(detail::FrameEntry) * action->frameCount));
        if (action->frames == nullptr) {
            ReleaseAnimationSlotResources_45B440(&slot->index);
            return 0;
        }
        slot->accountedBytes_04 += 12u * action->frameCount;
        for (std::uint32_t first = 0; first < action->frameCount; first += framesPerRead) {
            const auto count = std::min(framesPerRead, action->frameCount - first);
            if (ReadBin(buffer, 10, count, file) != count) {
                ReleaseAnimationSlotResources_45B440(&slot->index);
                return 0;
            }
            for (std::uint32_t frame = 0; frame < count; ++frame) {
                const std::uint16_t* const source = buffer + frame * 5;
                auto& target = action->frames[first + frame];
                target.graphicIndex = source[0] | (static_cast<std::uint32_t>(source[1]) << 16);
                target.graphicIndex += static_cast<std::uint32_t>(graphicBase);
                target.x = static_cast<std::int16_t>(source[2]);
                target.y = static_cast<std::int16_t>(source[3]);
                target.flag = source[4];
                target.coordinateIndex = detail::FrameEntry::CoordinateUnknown;
            }
        }
    }
    if (CoordInit_45C150(index) == 0) {
        ReleaseAnimationSlotResources_45B440(&slot->index);
        return 0;
    }
    slot->accountedBytes_04 += 8u * gAnimateRecords9A4A58[index].coordinateCount;
    ++detail::gLoadedAnimationCount_9A4A68;
    detail::gLoadedAnimationAccountedBytes_9A4A6C += slot->accountedBytes_04;
    return 1;
}

// 原函数：0x0045C150。
std::int32_t CoordInit_45C150(const std::int32_t index)
{
    const auto fileIndex = static_cast<std::uint16_t>(gAnimateRecords9A4A58[index].fileIndex);
    BinInput*& file = detail::gCoordinateFiles9A2988[fileIndex];
    if (file == nullptr || gAnimateRecords9A4A58[index].actionList == nullptr
        || gAnimateRecords9A4A58[index].coordinates != nullptr
        || gAnimateRecords9A4A58[index].coordinateCount == 0) {
        return 1;
    }
    if (gAnimateRecords9A4A58[index].coordinateCount > 1000) {
        std::wstring message;
        cg::text::FormatTo(message, L"{} / 1000", gAnimateRecords9A4A58[index].coordinateCount);
        platform::ShowWideMessage(message, L"座标资料数量异常。", 0);
        return 0;
    }
    const std::int32_t graphicBase = gGraphicStartIndices[fileIndex];
    if (SeekBin(file, gAnimateRecords9A4A58[index].coordinateOffset, SEEK_SET) != 0) {
        return 0;
    }
    gAnimateRecords9A4A58[index].coordinates = static_cast<detail::CoordinateEntry*>(
        std::malloc(sizeof(detail::CoordinateEntry) * gAnimateRecords9A4A58[index].coordinateCount));
    if (gAnimateRecords9A4A58[index].coordinates == nullptr) {
        return 0;
    }
    detail::CoordinateEntry buffer[1000];
    const auto count = gAnimateRecords9A4A58[index].coordinateCount;
    if (ReadBin(buffer, sizeof(detail::CoordinateEntry), count, file) != count) {
        return 0;
    }
    for (std::int32_t coordinate = 0;
         coordinate < gAnimateRecords9A4A58[index].coordinateCount; ++coordinate) {
        auto* const destination = static_cast<detail::CoordinateEntry*>(
            gAnimateRecords9A4A58[index].coordinates) + coordinate;
        destination->graphicIndex = buffer[coordinate].graphicIndex
            + static_cast<std::uint32_t>(graphicBase);
        destination->x = buffer[coordinate].x;
        destination->y = buffer[coordinate].y;
        if (!render::SetGraphicCoordinate(destination->graphicIndex, destination->x, destination->y)) {
            return 0; // RMO01：父AnimeLoadAction沿原失败链释放本次槽资源。
        }
    }
    return 1;
}

static int ReadCoordinates(BinInput** output, const wchar_t* dataPath,
    const wchar_t* infoPath, BinReload* pending);

// 原函数：0x0045C040。
// BLM01：成功的后组坐标文件覆盖所有组的共享来源，空路径继承前组。
bool CoordLoadInit_45C040(wchar_t* const* const dataPaths, wchar_t* const* const infoPaths)
{
    return LoadCoordinates(dataPaths, infoPaths, nullptr);
}

bool LoadCoordinates(wchar_t* const* dataPaths, wchar_t* const* infoPaths, BinReload* const pending)
{
    auto& files = pending ? pending->coordinates : detail::gCoordinateFiles9A2988;
    if (!pending) CloseCoordinateFiles();
    if (RuntimePackMounted()) return !pending;
    for (std::size_t slot = 0; slot < gBinLoaderGroupCount; ++slot) {
        if (dataPaths[slot][0] == '\0' || infoPaths[slot][0] == '\0') {
            if (slot > 0) {
                files[slot] = files[slot - 1];
            }
            continue;
        }
        BinInput* loadedFile = nullptr;
        if (ReadCoordinates(&loadedFile, dataPaths[slot], infoPaths[slot], pending) == 0) {
            if (pending) return false;
            if (!BinPackStamp().empty()) {
                CloseCoordinateFiles();
                return false;
            }
            continue;
        }
        if (!pending) CloseCoordinateFiles();
        else if (files[0]) CloseBin(files[0]);
        for (std::size_t group = 0; group < gBinLoaderGroupCount; ++group) {
            files[group] = loadedFile;
        }
    }
    return true;
}

// 原函数：0x0045BF60。
// BLM01：临时Info文件始终关闭，仅成功后向调用方交付数据句柄。
std::int32_t CoordLoad_45BF60(
    BinInput** const outputFile, const wchar_t* const dataPath, const wchar_t* const infoPath)
{
    return ReadCoordinates(outputFile, dataPath, infoPath, nullptr);
}

static int ReadCoordinates(BinInput** const outputFile, const wchar_t* const dataPath,
    const wchar_t* const infoPath, BinReload* const pending)
{
    BinInput* const infoFile = OpenBin(infoPath);
    if (infoFile == nullptr) {
        if (!pending) platform::ShowWideMessage(
            L"坐标索引文件开启失败：" + std::wstring(infoPath), L"资源加载", 0);
        return 0;
    }
    std::uint8_t version;
    if (ReadBin(&version, 1, 1, infoFile) != 1 || version != 1) {
        CloseBin(infoFile);
        return 0;
    }
    BinInput* const dataFile = OpenBin(dataPath);
    if (dataFile == nullptr) {
        if (!pending) platform::ShowWideMessage(
            L"坐标文件开启失败：" + std::wstring(dataPath), L"资源加载", 0);
        CloseBin(infoFile);
        return 0;
    }
    try {
        if (SeekBin(infoFile, 0, SEEK_END) != 0) {
            CloseBin(infoFile);
            CloseBin(dataFile);
            return 0;
        }
        const std::int64_t length = TellBin(infoFile);
        if (length < 1 || SeekBin(infoFile, 1, SEEK_SET) != 0) {
            CloseBin(infoFile);
            CloseBin(dataFile);
            return 0;
        }
        std::vector<std::uint8_t> records(static_cast<std::size_t>(length - 1));
        const std::size_t read = ReadBin(records.data(), 1, records.size(), infoFile);
        if (read != records.size()) {
            CloseBin(infoFile);
            CloseBin(dataFile);
            return 0;
        }
        for (std::size_t offset = 0; offset + 10 <= read; offset += 10) {
            std::uint32_t record[2];
            std::uint16_t count;
            std::memcpy(record, records.data() + offset, sizeof(record));
            std::memcpy(&count, records.data() + offset + 8, sizeof(count));
            auto* table = pending ? pending->records : gAnimateRecords9A4A58;
            const auto key = record[0] - 100000u;
            AnimateRecord* entry = nullptr;
            if (pending) {
                auto* end = table + pending->count;
                auto* found = std::lower_bound(table, end, key,
                    [](const AnimateRecord& item, std::uint32_t value) { return item.animeNo < value; });
                if (found != end && found->animeNo == key) entry = found;
            } else {
                const auto index = GetIndex_45B400(key);
                if (index >= 0) entry = table + index;
            }
            if (entry) {
                entry->coordinateOffset = record[1];
                entry->coordinateCount = count;
            }
        }
        CloseBin(infoFile);
        *outputFile = dataFile;
        return 1;
    } catch (const std::bad_alloc&) {
        CloseBin(infoFile);
        CloseBin(dataFile);
        return 0;
    }
}

} // namespace cg::resource::animation

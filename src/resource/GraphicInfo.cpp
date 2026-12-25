#include "cg/resource/GraphicInfo.hpp"
#include "BinReload.hpp"

#include "cg/resource/GraphicRead.hpp"
#include "cg/resource/RuntimeGraphic.hpp"
#include "cg/platform/LegacyWindow.hpp"
#include "cg/text/Encoding.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <cstdio> // 原CRT：0x0053B1D0、0x0053B2F1、0x0053BC41、0x0053BCCD、0x0053CB78；直接沿MSVC文件流。 // 原格式化／扫描接口：0x0053B304；直接沿MSVC CRT。
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

namespace cg::resource {

std::int32_t gMaxGraphicCount = 0; // 原全局：0x0103CFA0。
GraphicInfoTable gGraphicInfo; // 原全局：0x009A2970；RAC01紧凑记录拥有者。
std::int32_t* gGraphicMapNoIndex = nullptr; // 原全局：0x009A2974。
std::int32_t gGraphicMapNoCapacity = 0;
std::int32_t gGraphicStartIndices[BinLoaderMaxGroups] {}; // 原全局：0x0073F100。

void GraphicInfoTable::Assign(std::vector<GraphicInfo> records, const std::size_t indexCount,
    const bool alreadyRetained)
{
    records_ = std::move(records);
    indices_.assign(indexCount, -1);
    referenced_.assign(alreadyRetained ? 0 : records_.size(), 0);
    for (std::size_t index = 0; index < records_.size(); ++index) {
        indices_[records_[index].seqNo] = static_cast<std::int32_t>(index);
    }
}

std::int32_t GraphicInfoTable::IndexOf(const std::uint32_t index) const noexcept
{
    return index < indices_.size() ? indices_[index] : -1;
}

const GraphicInfo* GraphicInfoTable::Find(const std::uint32_t index) const noexcept
{
    const auto position = IndexOf(index);
    return position < 0 ? nullptr : &records_[static_cast<std::size_t>(position)];
}

const GraphicInfo& GraphicInfoTable::operator[](const std::uint32_t index) const noexcept
{
    static constexpr GraphicInfo empty {};
    const GraphicInfo* const record = Find(index);
    return record != nullptr ? *record : empty;
}

void GraphicInfoTable::Retain(const std::uint32_t index) noexcept
{
    if (!referenced_.empty() && index < indices_.size() && indices_[index] >= 0) {
        referenced_[static_cast<std::size_t>(indices_[index])] = 1;
    }
}

void GraphicInfoTable::Compact()
{
    if (referenced_.empty()) {
        return;
    }
    std::vector<GraphicInfo> retained;
    retained.reserve(static_cast<std::size_t>(
        std::count(referenced_.begin(), referenced_.end(), std::uint8_t{1})));
    // 按原SeqNo遍历，保留取色及公开记录遍历的原顺序。
    for (std::int32_t& position : indices_) {
        if (position >= 0 && referenced_[static_cast<std::size_t>(position)] != 0) {
            retained.push_back(records_[static_cast<std::size_t>(position)]);
            position = static_cast<std::int32_t>(retained.size() - 1);
        } else {
            position = -1;
        }
    }
    records_.swap(retained);
    std::vector<std::uint8_t>().swap(referenced_);
}

void GraphicInfoTable::Clear() noexcept
{
    std::vector<GraphicInfo>().swap(records_);
    std::vector<std::int32_t>().swap(indices_);
    std::vector<std::uint8_t>().swap(referenced_);
}

// 原函数：0x00459960。
// BLM01：按配置组加载完整记录；分配容量、MapNo索引和查询上界分别承接。
std::int32_t GraphicInit_459960(
    const wchar_t* const* graphicPaths, const wchar_t* const* graphicInfoPaths)
{
    return LoadGraphicTables(graphicPaths, graphicInfoPaths, nullptr);
}

int LoadGraphicTables(const wchar_t* const* graphicPaths, const wchar_t* const* graphicInfoPaths,
    BinReload* const pending)
{
    if (!pending) CloseGraphicFiles();
    auto& table = pending ? pending->graphics : gGraphicInfo;
    auto& graphicCount = pending ? pending->graphicCount : gMaxGraphicCount;
    auto& bases = pending ? pending->bases : gGraphicStartIndices;
    auto& files = pending ? pending->graphicFiles : gGraphicFiles;
    auto& mapTable = pending ? pending->mapIndices : gGraphicMapNoIndex;
    auto& mapCapacity = pending ? pending->mapCapacity : gGraphicMapNoCapacity;
    table.Clear();
    graphicCount = 0;
    std::array<BinInput*, BinLoaderMaxGroups> infoFiles {};
    std::array<std::size_t, BinLoaderMaxGroups> infoCounts {};
    const auto closeInfoFiles = [&infoFiles] {
        for (BinInput*& file : infoFiles) {
            if (file != nullptr) {
                CloseBin(file);
                file = nullptr;
            }
        }
    };
    const auto fail = [&](const std::int32_t error) {
        closeInfoFiles();
        if (!pending) CloseGraphicFiles();
        table.Clear();
        graphicCount = 0;
        return error;
    };

    try {
        if (RuntimePackMounted()) {
            return !pending && LoadRuntimeGraphics() ? 0 : fail(3);
        }
        std::uint64_t totalRecords = 0;
        for (std::size_t slot = 0; slot < gBinLoaderGroupCount; ++slot) {
            if (graphicPaths[slot][0] == '\0' || graphicInfoPaths[slot][0] == '\0') {
                continue;
            }
            infoFiles[slot] = OpenBin(graphicInfoPaths[slot]);
            if (infoFiles[slot] == nullptr) {
                // 启动时已按可选缺档略过的同一组，重载其他组时继续沿用该结果。
                if (pending && ActiveBins()[slot] && !gGraphicFiles[slot]) continue;
                if (pending || !BinPackStamp().empty()) return fail(3);
                platform::ShowWideMessage(
                    L"图形索引文件开启失败：" + std::wstring(graphicInfoPaths[slot]),
                    L"资源加载", 0);
                continue;
            }
            files[slot] = OpenBin(graphicPaths[slot]);
            if (files[slot] == nullptr) {
                if (pending && ActiveBins()[slot] && !gGraphicFiles[slot]) {
                    CloseBin(infoFiles[slot]);
                    infoFiles[slot] = nullptr;
                    continue;
                }
                if (pending || !BinPackStamp().empty()) return fail(3);
                platform::ShowWideMessage(
                    L"图形文件开启失败：" + std::wstring(graphicPaths[slot]),
                    L"资源加载", 0);
                CloseBin(infoFiles[slot]);
                infoFiles[slot] = nullptr;
                continue;
            }
            if (SeekBin(infoFiles[slot], 0, SEEK_END) != 0) {
                return fail(3);
            }
            const std::int64_t length = TellBin(infoFiles[slot]);
            if (length < 0 || SeekBin(infoFiles[slot], 0, SEEK_SET) != 0) {
                return fail(3);
            }
            infoCounts[slot] = static_cast<std::size_t>(length) / sizeof(GraphicInfoRecord);
            totalRecords += infoCounts[slot];
        }
        // 参考固定+10预留不足以承接32组间隙；每个配置槽均保留原组间+1。
        std::uint64_t requiredCount = totalRecords
            + std::max<std::size_t>(10, gBinLoaderGroupCount);
        std::memset(bases, 0, sizeof(bases));
        std::vector<GraphicInfo> records;
        records.reserve(static_cast<std::size_t>(totalRecords));
        std::vector<GraphicInfoRecord> diskRecords;
        std::vector<std::int32_t> mapIndices(1, 0);
        std::uint32_t base = 0;
        for (std::size_t slot = 0; slot < gBinLoaderGroupCount; ++slot) {
            bases[slot] = static_cast<std::int32_t>(base);
            std::uint32_t count = 0;
            if (infoFiles[slot] != nullptr) {
                diskRecords.resize(infoCounts[slot]);
                count = static_cast<std::uint32_t>(ReadBin(
                    diskRecords.data(), sizeof(GraphicInfoRecord), diskRecords.size(), infoFiles[slot]));
                if (count != diskRecords.size()) {
                    return fail(3);
                }
                for (std::uint32_t item = 0; item < count; ++item) {
                    const GraphicInfoRecord& record = diskRecords[item];
                    const std::uint32_t index = base + record.seqNo;
                    requiredCount = std::max(requiredCount, static_cast<std::uint64_t>(index) + 1);
                    GraphicInfo& target = records.emplace_back();
                    target.seqNo = index;
                    target.offset = static_cast<std::int32_t>(record.offset);
                    target.length = record.length;
                    target.x = static_cast<std::int16_t>(record.x);
                    target.y = static_cast<std::int16_t>(record.y);
                    target.w = static_cast<std::int16_t>(record.w);
                    target.h = static_cast<std::int16_t>(record.h);
                    target.sx = record.sx;
                    target.sy = record.sy;
                    target.flag = record.flag;
                    target.mapNo = record.mapNo;
                    target.fileIndex = static_cast<std::int16_t>(slot);
                    if (record.mapNo <= 0) {
                        continue;
                    }
                    if (static_cast<std::size_t>(record.mapNo) >= mapIndices.size()) {
                        mapIndices.resize(static_cast<std::size_t>(record.mapNo) + 1, 0);
                    }
                    mapIndices[record.mapNo] = static_cast<std::int32_t>(index);
                    if (record.mapNo >= static_cast<std::int32_t>(AutoMapColorCapacity)
                        && slot != 0 && slot != 1 && slot != 6 && slot != 8) {
                        target.mapNo = 0;
                    }
                }
            }
            base += count + 1;
        }
        table.Assign(std::move(records), static_cast<std::size_t>(requiredCount));
        const std::size_t indexBytes = mapIndices.size() * sizeof(std::int32_t);
        mapTable = static_cast<std::int32_t*>(std::malloc(indexBytes));
        if (mapTable == nullptr) {
            return fail(-1);
        }
        std::memcpy(mapTable, mapIndices.data(), indexBytes);
        mapCapacity = static_cast<std::int32_t>(mapIndices.size());
        closeInfoFiles();
        graphicCount = static_cast<std::int32_t>(requiredCount);
        return 0;
    } catch (const std::bad_alloc&) {
        return fail(-1);
    }
}

// 原函数：0x0045A710。
std::int32_t GetGraphicXY(std::uint32_t index, std::int16_t* x, std::int16_t* y)
{
    if (index < static_cast<std::uint32_t>(gMaxGraphicCount)) {
        *x = gGraphicInfo[index].x;
        // 原 0x45A733：写入第一个输出后再从全局表读取第二个字段。
        *y = gGraphicInfo[index].y;
        return 1;
    }

    *x = 0;
    *y = 0;
    return 0;
}

// 原函数：0x0045A760。
std::int32_t GetGraphicWH(std::uint32_t index, std::int16_t* w, std::int16_t* h)
{
    if (index < static_cast<std::uint32_t>(gMaxGraphicCount)) {
        *w = gGraphicInfo[index].w;
        // 原 0x45A783：保留首个输出写入后的第二次读表。
        *h = gGraphicInfo[index].h;
        return 1;
    }

    *w = 0;
    *h = 0;
    return 0;
}

// 原函数：0x0045A7B0。
std::int32_t GetGraphicSxSy(std::uint32_t index, std::uint16_t* sx, std::uint16_t* sy)
{
    if (index < static_cast<std::uint32_t>(gMaxGraphicCount)) {
        *sx = static_cast<std::uint16_t>(gGraphicInfo[index].sx);
        // 原 0x45A7D4/0x45A7DE：首个输出写入后重新读表，并对 sy 零扩展。
        *sy = static_cast<std::uint16_t>(gGraphicInfo[index].sy);
        return 1;
    }

    *sx = 0;
    *sy = 0;
    return 0;
}

// 原函数：0x0045A810。
std::int32_t GetGraphicFlag1(std::uint32_t index, std::uint16_t* flag)
{
    if (index < static_cast<std::uint32_t>(gMaxGraphicCount)) {
        *flag = static_cast<std::uint16_t>(
            static_cast<std::uint32_t>(gGraphicInfo[index].flag) % 100u);
        return 1;
    }

    *flag = 0;
    return 0;
}

// 原函数：0x0045A860。
std::int32_t GetGraphicFlag2(std::uint32_t index, std::uint16_t* flag)
{
    if (index < static_cast<std::uint32_t>(gMaxGraphicCount)) {
        *flag = static_cast<std::uint16_t>(
            static_cast<std::uint32_t>(gGraphicInfo[index].flag) / 100u);
        return 1;
    }

    *flag = 0;
    return 0;
}

// 原函数：0x0045A8B0。
std::int32_t GetGraphicMapNoIndex(std::int32_t index, std::int32_t* outSeqNo)
{
    *outSeqNo = index >= 0 && index < gGraphicMapNoCapacity
        ? gGraphicMapNoIndex[index] : 0;
    return 1;
}

// PCR01：原45C970完整62条；出参原不预清，两轮同命中index重查，-1/4-index返回保持。
std::int32_t ProbePaletteCapability_45C970()
{
    constexpr std::int32_t kGraphicNos[5] {
        99657,
        245151,
        22311,
        22212,
        22002,
    };

    std::int32_t mappedGraphicNo;
    std::int32_t candidateIndex = 0;
    for (; candidateIndex < 5; ++candidateIndex) {
        GetGraphicMapNoIndex(kGraphicNos[candidateIndex], &mappedGraphicNo);
        if (mappedGraphicNo != 0) {
            break;
        }
    }

    if (candidateIndex >= 5) {
        return -1;
    }

    // 原 0x45C9D2：从首轮命中的同一索引重新读取，不能复用首轮输出。
    for (; candidateIndex < 5; ++candidateIndex) {
        GetGraphicMapNoIndex(kGraphicNos[candidateIndex], &mappedGraphicNo);
        if (mappedGraphicNo != 0) {
            return 4 - candidateIndex;
        }
    }

    return -1;
}

// 原函数：0x0045A8D0。
std::int32_t GetGraphicMapNo(std::int32_t index)
{
    if (index < 0 || index >= gMaxGraphicCount) {
        return -1;
    }

    return gGraphicInfo[index].mapNo;
}

} // namespace cg::resource

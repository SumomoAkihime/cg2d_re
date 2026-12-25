#include "cg/resource/ResourcePaths.hpp"

#include "cg/resource/BinInput.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/resource/GraphicRead.hpp"
#include "cg/render/Font.hpp"
#include "cg/render/Palette.hpp"
#include "cg/platform/Startup.hpp"
#include "cg/platform/WindowResolution.hpp"
#include "cg/platform/LegacyWindow.hpp"
#include "cg/scene/login/LoginScene.hpp"
#include "cg/scene/character_select/CharacterAppearance.hpp"
#include "cg/text/Encoding.hpp"
#include "cg/Yobi/YobiRuntime.hpp"

#include <yaml-cpp/yaml.h>

#include <windows.h>
#include <filesystem>
#include <sys/types.h>
#include <sys/stat.h>
#include <bit>
#include <array>
#include <charconv>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <unordered_set>
#include <vector>
#include <cstring>
#include <cstdio> // 原CRT：0x0053B1D0、0x0053B2F1、0x0053BCCD、0x0053C680；直接沿MSVC文件流。 // 原格式化／扫描接口：0x0053B304；直接沿MSVC CRT。

#include "cg/core/m_log.hpp"
#include "cg/core/vm.h"

namespace cg::character_select {

static CharacterCatalog gCharacterCatalog;

const CharacterCatalog& GetCharacterCatalog()
{
    return gCharacterCatalog;
}

static CharacterCatalog ReadCharacters(const YAML::Node& config)
{
    CharacterCatalog catalog;
    std::unordered_set<std::int32_t> motions;
    for (const auto& section : config) {
        if (!section.first.IsScalar() || section.first.Scalar() != "Characters") continue;
        if (catalog.configured || !section.second.IsSequence()) {
            throw YAML::RepresentationException(section.first.Mark(), "Characters 必须是唯一的列表");
        }
        catalog.configured = true;
        for (const YAML::Node& row : section.second) {
            if (!row.IsMap()) throw YAML::RepresentationException(row.Mark(), "Characters 条目必须是映射");
            const auto name = row["Name"];
            const std::string label = name.IsDefined() && name.IsScalar() ? "Characters " + name.Scalar() : "Characters";
            std::unordered_set<std::string> keys;
            for (const auto& field : row) {
                const auto& key = field.first.Scalar();
                if (!keys.insert(key).second || (key != "Name" && key != "Face" && key != "Base"
                    && key != "ClassicBase" && key != "Creatable")) {
                    throw YAML::RepresentationException(field.first.Mark(), label + " 字段重复或未知 " + key);
                }
            }
            if (name.IsDefined() && !name.IsScalar()) {
                throw YAML::RepresentationException(name.Mark(), "Characters Name 必须是标量");
            }
            const auto readNumber = [&](const YAML::Node& node, const std::string& field) {
                std::int32_t value = 0;
                if (node.IsDefined() && node.IsScalar()) {
                    const auto& number = node.Scalar();
                    const char* end = number.data() + number.size();
                    const auto result = std::from_chars(number.data(), end, value);
                    if (result.ec == std::errc{} && result.ptr == end && value > 0) return value;
                }
                throw YAML::RepresentationException(node.IsDefined() ? node.Mark() : row.Mark(),
                    label + " " + field + " 必须是十进制正整数");
            };
            const auto face = row["Face"];
            const int position = FindCharacterPosition(readNumber(face, "Face"));
            if (position < 0 || catalog.entries[position].base[0] != 0) {
                throw YAML::RepresentationException(face.Mark(), label + " 未知或重复的 Face " + face.Scalar());
            }
            auto& entry = catalog.entries[position];
            const auto readGroup = [&](const std::string& key, auto& group) {
                const auto values = row[key];
                if (!values.IsDefined() || !values.IsSequence() || values.size() != group.size()) {
                    throw YAML::RepresentationException(values.IsDefined() ? values.Mark() : row.Mark(),
                        label + " " + key + " 必须填写四个配色图号");
                }
                for (std::size_t i = 0; i < group.size(); ++i) {
                    group[i] = readNumber(values[i], key);
                    if (!motions.insert(group[i]).second) {
                        throw YAML::RepresentationException(values[i].Mark(),
                            label + " " + key + " 动作号重复 " + std::to_string(group[i]));
                    }
                }
            };
            readGroup("Base", entry.base);
            if (position < 14) {
                readGroup("ClassicBase", entry.classicBase);
            } else if (row["ClassicBase"].IsDefined()) {
                throw YAML::RepresentationException(row["ClassicBase"].Mark(), label + " 仅第一页允许 ClassicBase");
            }
            if (const auto enabled = row["Creatable"]; enabled.IsDefined()) {
                if (!enabled.IsScalar() || !YAML::convert<bool>::decode(enabled, entry.creatable)) {
                    throw YAML::RepresentationException(enabled.Mark(), label + " Creatable 必须是布尔值");
                }
            }
        }
    }
    return catalog;
}

} // namespace cg::character_select

namespace cg::resource {

// 原 [927F48,9A2068)；newMapRes 的已证高下标写入也是本表，不另建影子表。
std::uint8_t gAutoMapColors927F48[AutoMapColorCapacity] {}; // 原全局：0x00927F48。
std::size_t gBinLoaderGroupCount = 0;

// 一份完整配置供所有档位共用，活动路径只借用稳定字符串。
struct BinSet {
    std::string filter;
    std::wstring graphic;
    std::wstring graphicInfo;
    std::wstring anime;
    std::wstring animeInfo;
    std::wstring coordinate;
    std::wstring coordinateInfo;
};
static std::array<BinSet, BinLoaderMaxGroups> gBinSets;
static BinSelection gActiveBins;

static std::optional<bool> MatchesBinSetWindowFilter(
    std::string_view expression, const std::int32_t width, const std::int32_t height)
{
    const auto skipWhitespace = [&expression] {
        constexpr std::string_view whitespace = " \t\r\n";
        const auto start = expression.find_first_not_of(whitespace);
        expression.remove_prefix(start == std::string_view::npos ? expression.size() : start);
    };

    skipWhitespace();
    if (expression.empty()) {
        return true;
    }
    bool matches = true;
    for (;;) {
        if (expression.empty() || (expression.front() != 'w' && expression.front() != 'h')) {
            return std::nullopt;
        }
        const std::int64_t dimension = expression.front() == 'w' ? width : height;
        expression.remove_prefix(1);
        skipWhitespace();
        if (expression.empty() || (expression.front() != '>' && expression.front() != '<')) {
            return std::nullopt;
        }
        const bool greater = expression.front() == '>';
        expression.remove_prefix(1);
        const bool inclusive = expression.starts_with('=');
        if (inclusive) {
            expression.remove_prefix(1);
        }
        skipWhitespace();
        const char* const begin = expression.data();
        std::uint32_t threshold;
        const auto number = std::from_chars(begin, begin + expression.size(), threshold);
        if (number.ec != std::errc{}) {
            return std::nullopt;
        }
        expression.remove_prefix(static_cast<std::size_t>(number.ptr - begin));
        const bool ordered = greater ? dimension > threshold : dimension < threshold;
        matches = matches && (ordered || (inclusive && dimension == threshold));
        skipWhitespace();
        if (expression.empty()) {
            return matches;
        }
        if (!expression.starts_with("and")) {
            return std::nullopt;
        }
        expression.remove_prefix(3);
        skipWhitespace();
    }
}

// 45A290/45A420 的共同采样顺序；只有首文件缺失或查询失败才终止。
static bool ReadAutoMapFileTimes(wchar_t* const* const paths, std::int32_t (&times)[3])
{
    constexpr std::int32_t kSlots[] {0, 1, 6};
    for (std::int32_t index = 0; index < 3; ++index) {
        std::FILE* const file = _wfopen(paths[kSlots[index]], L"rb");
        if (file == nullptr) {
            if (index == 0) {
                return false;
            }
            continue;
        }
        struct _stat64 status;
        const std::int32_t result = ::_fstat64(::_fileno(file), &status);
        if (result == 0) {
            times[index] = static_cast<std::int32_t>(status.st_ctime);
        }
        std::fclose(file);
        if (result < 0 && index == 0) {
            return false;
        }
    }
    return true;
}

} // namespace cg::resource

namespace cg::resource::detail {

static_assert(std::endian::native == std::endian::little);

// 原 45A420：每项读取后才比较，正文直接写共享表，短读保留已写前缀。
[[maybe_unused]] static std::int32_t LoadAutoMapColorCache_45A420(const wchar_t* const fileName, wchar_t* const* const graphicInfoPaths)
{
    std::int32_t times[3] {};
    if (!ReadAutoMapFileTimes(graphicInfoPaths, times)) {
        return 0;
    }
    std::FILE* const file = _wfopen(fileName, L"rb");
    if (file == nullptr) {
        return 0;
    }
    std::uint16_t version;
    if (static_cast<std::uint32_t>(std::fread(&version, 2, 1, file)) != 1 || version != 2) {
        std::fclose(file);
        return 0;
    }
    for (const std::int32_t expected : times) {
        std::int32_t stored;
        if (static_cast<std::uint32_t>(std::fread(&stored, 4, 1, file)) != 1 || stored != expected) {
            std::fclose(file);
            return 0;
        }
    }
    std::uint32_t sentinel;
    if (static_cast<std::uint32_t>(std::fread(&sentinel, 4, 1, file)) != 1 || sentinel != 0
        || static_cast<std::uint32_t>(std::fread(gAutoMapColors927F48, 0x7A120u, 1, file)) != 1) {
        std::fclose(file);
        return 0;
    }
    std::fclose(file);
    return 1;
}

// 原 45A290：成功打开后忽略写入/关闭结果，不把原写回改为事务提交。
[[maybe_unused]] static std::int32_t SaveAutoMapColorCache_45A290(const wchar_t* const fileName, wchar_t* const* const graphicInfoPaths)
{
    std::int32_t times[3] {};
    if (!ReadAutoMapFileTimes(graphicInfoPaths, times)) {
        return 0;
    }
    std::FILE* const file = _wfopen(fileName, L"wb");
    if (file == nullptr) {
        return 0;
    }
    const std::uint16_t version = 2;
    const std::uint32_t sentinel = 0;
    static_cast<std::uint32_t>(std::fwrite(&version, 2, 1, file));
    for (const std::int32_t time : times) {
        static_cast<std::uint32_t>(std::fwrite(&time, 4, 1, file));
    }
    static_cast<std::uint32_t>(std::fwrite(&sentinel, 4, 1, file));
    static_cast<std::uint32_t>(std::fwrite(gAutoMapColors927F48, 0x7A120u, 1, file));
    std::fclose(file);
    return 1;
}

// 原45A190；RAC01仅遍历稳定保留记录的最终MapNo，调色板读取失败不清已有颜色。
static void RebuildAutoMapColors_45A190()
{
    const auto records = gGraphicInfo.Records();
    render::PaletteEntry palette[256] {};
    if (render::ReadPalette(0, palette) == 0) {
        return;
    }
    std::memset(gAutoMapColors927F48, 0, sizeof(gAutoMapColors927F48));
    for (const GraphicInfo& record : records) {
        const std::int32_t mapNo = record.mapNo;
        if (mapNo > 0 && (mapNo >= gGraphicMapNoCapacity
            || gGraphicMapNoIndex[mapNo] != static_cast<std::int32_t>(record.seqNo))) {
            continue; // RAC01：动画保留的旧版本不覆盖最终MapNo取色。
        }
        if (mapNo <= 0) {
            gAutoMapColors927F48[0] = 0;
        } else if (mapNo >= 1000 && mapNo <= 19999) {
            gAutoMapColors927F48[mapNo] = static_cast<std::uint8_t>(
                GetGraphicAutoMapColor_451D80(
                    std::bit_cast<std::int32_t>(record.seqNo), palette));
        } else if (mapNo >= 220000 && mapNo <= 265535) {
            gAutoMapColors927F48[mapNo - 200000] = static_cast<std::uint8_t>(
                GetGraphicAutoMapColor_451D80(
                    std::bit_cast<std::int32_t>(record.seqNo), palette));
        }
    }
}

} // namespace cg::resource::detail

namespace cg::resource {

CursorPathStorage gCursorPathStorage { // 原全局：0x0055CE88。
    {
        {0x6B, 0x0003BE9B, 0xFFE2FFEC},
        {0x6C, 0x0003BE9C, 0x00000000},
        {0x6D, 0x0003C3A8, 0xFFEAFFE9},
        {0x75, 0x0003C3A1, 0xFFE7FFF0},
        {0x6F, 0x0003C3A2, 0xFFEAFFF7},
        {0x70, 0x0003C3A3, 0xFFF0FFF9},
        {0x71, 0x0003C3A4, 0xFFF6FFF7},
        {0x72, 0x0003C3A5, 0xFFF9FFF0},
        {0x73, 0x0003C3A6, 0xFFF6FFE9},
        {0x74, 0x0003C3A7, 0xFFF0FFE7},
    },
    0x6E,
    L"Bin",
};
std::wstring& gBinPath = gCursorPathStorage.binPath; // 原全局：0x0055CF04。

wchar_t* gGraphicPaths[BinLoaderMaxGroups] {}; // 原全局：0x0062D108。
wchar_t* gGraphicInfoPaths[BinLoaderMaxGroups] {}; // 原全局：0x0062DA74。
wchar_t* gAnimePaths[BinLoaderMaxGroups] {}; // 原全局：0x0062BEE4。
wchar_t* gAnimeInfoPaths[BinLoaderMaxGroups] {}; // 原全局：0x0062D150。
wchar_t* gCoordinatePaths[BinLoaderMaxGroups] {}; // 原全局：0x0062B5C0。
wchar_t* gCoordinateInfoPaths[BinLoaderMaxGroups] {}; // 原全局：0x0062D12C。

BinSelection SelectBins(const int width, const int height)
{
    BinSelection result {};
    for (std::size_t slot = 0; slot < gBinLoaderGroupCount; ++slot) {
        const auto& set = gBinSets[slot];
        const auto match = MatchesBinSetWindowFilter(set.filter, width, height);
        if (!match) {
            throw std::runtime_error("BinLoader group " + std::to_string(slot + 1) + ": invalid Filter expression.");
        }
        if (*match && (!set.graphic.empty() || !set.graphicInfo.empty() || !set.anime.empty()
            || !set.animeInfo.empty() || !set.coordinate.empty() || !set.coordinateInfo.empty())) {
            result.set(slot);
        }
    }
    return result;
}

BinSelection ActiveBins() noexcept { return gActiveBins; }

BinPaths PathsForBins(const BinSelection selection) noexcept
{
    static BinSet empty;
    BinPaths paths {};
    for (std::size_t slot = 0; slot < BinLoaderMaxGroups; ++slot) {
        BinSet& set = selection[slot] ? gBinSets[slot] : empty;
        paths.graphic[slot] = set.graphic.data();
        paths.graphicInfo[slot] = set.graphicInfo.data();
        paths.anime[slot] = set.anime.data();
        paths.animeInfo[slot] = set.animeInfo.data();
        paths.coordinate[slot] = set.coordinate.data();
        paths.coordinateInfo[slot] = set.coordinateInfo.data();
    }
    return paths;
}

void PublishBins(const BinSelection selection) noexcept
{
    const auto paths = PathsForBins(selection);
    for (std::size_t slot = 0; slot < BinLoaderMaxGroups; ++slot) {
        gGraphicPaths[slot] = paths.graphic[slot];
        gGraphicInfoPaths[slot] = paths.graphicInfo[slot];
        gAnimePaths[slot] = paths.anime[slot];
        gAnimeInfoPaths[slot] = paths.animeInfo[slot];
        gCoordinatePaths[slot] = paths.coordinate[slot];
        gCoordinateInfoPaths[slot] = paths.coordinateInfo[slot];
    }
    gActiveBins = selection;
}

static std::vector<platform::WindowResolution> ReadResolutions(const YAML::Node& config)
{
    const auto entries = config["Resolution"];
    if (!entries.IsDefined()) {
        const auto scaling = config["DpiScaling"];
        const bool followMonitor = !scaling.IsDefined() || scaling.as<bool>();
        // 旧战棋配置只有 DpiScaling，保留六档并兼容上游 /sz:4 的 1080p。
        const int dpi = followMonitor ? 0 : 96;
        return {{L"640*480", 640, 480, dpi}, {L"800*600", 800, 600, dpi},
            {L"960*720", 960, 720, dpi}, {L"1280*720", 1280, 720, dpi},
            {L"1920*1080", 1920, 1080, dpi}, {L"1280*960", 1280, 960, dpi}};
    }
    if (!entries.IsSequence() || entries.size() == 0) {
        throw std::runtime_error("Resolution requires a non-empty list.");
    }
    std::vector<platform::WindowResolution> result;
    result.reserve(entries.size());
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const YAML::Node entry = entries[i];
        const int width = entry["Width"].as<int>();
        const int height = entry["Height"].as<int>();
        if (width <= 0 || height <= 0 || width > INT16_MAX || height > INT16_MAX) {
            throw std::runtime_error("Resolution[" + std::to_string(i) + "]: invalid Width or Height.");
        }
        const auto dpiNode = entry["DPI"];
        const int dpi = !dpiNode.IsDefined() || dpiNode.IsNull() ? 0 : dpiNode.as<int>();
        const auto label = entry["Name"];
        auto name = !label.IsDefined() || label.IsNull()
            ? std::wstring{} : text::FromUtf8Wide(label.as<std::string>());
        if (name.empty()) name = std::to_wstring(width) + L"*" + std::to_wstring(height);
        result.push_back({std::move(name), width, height, dpi > 0 ? dpi : 0});
    }
    return result;
}

// 原函数：0x00456050。
int BuildResourcePaths()
{
    try {
        VM_HARD2_START
        YAML::Node config;
        if (!MountBinPack(config)) {
            platform::ShowWideMessage(L"资源包无法加载，请核对资源包、cgmsv.yml、调色板及 DBF。", L"资源加载", 0);
            return -1;
        }
        if (BinPackStamp().empty()) {
            config = YAML::LoadFile("cgmsv.yml");
        }
        // 压缩包校验原 cgmsv.yml 的完整摘要，独立文件不改动图档配置。外置设置不参与图档摘要。
        if (std::filesystem::exists("cgmsv-display.yml")) {
            const auto external = YAML::LoadFile("cgmsv-display.yml");
            for (const auto* key : {"DpiScaling", "Resolution", "Anime4K", "ServerGroups", "Fonts", "EffectHook", "Characters"})
                if (external[key].IsDefined()) config[key] = external[key];
        }
        const auto characters = character_select::ReadCharacters(config);
        platform::InitializeWindowResolutions(ReadResolutions(config));
        const YAML::Node anime4K = config["Anime4K"];
        platform::gAnime4K = !anime4K.IsDefined() || anime4K.as<bool>();
        const YAML::Node sets = config["BinLoader"];
        if (!sets.IsSequence() || sets.size() == 0 || sets.size() > BinLoaderMaxGroups) {
            throw std::runtime_error("BinLoader requires 1-32 resource groups.");
        }
        for (std::size_t slot = 0; slot < BinLoaderMaxGroups; ++slot) {
            BinSet& set = gBinSets[slot];
            set = {};
            if (slot < sets.size()) {
                const YAML::Node entry = sets[slot];
                if (const YAML::Node filter = entry["Filter"]; filter.IsDefined() && !filter.IsNull()) {
                    if (!filter.IsScalar()) {
                        throw std::runtime_error("BinLoader group " + std::to_string(slot + 1)
                            + ": invalid Filter expression.");
                    }
                    set.filter = filter.Scalar();
                }
                set.graphic = text::FromUtf8Wide(entry["Graphic"].as<std::string>(""));
                set.graphicInfo = text::FromUtf8Wide(entry["GraphicInfo"].as<std::string>(""));
                set.anime = text::FromUtf8Wide(entry["Anime"].as<std::string>(""));
                set.animeInfo = text::FromUtf8Wide(entry["AnimeInfo"].as<std::string>(""));
                set.coordinate = text::FromUtf8Wide(entry["Coordinate"].as<std::string>(""));
                set.coordinateInfo = text::FromUtf8Wide(entry["CoordinateInfo"].as<std::string>(""));
            }
        }
        gBinLoaderGroupCount = sets.size();
        const auto selection = SelectBins(platform::gWindowWidth, platform::gWindowHeight);
        if (RuntimePackMounted()) {
            for (std::size_t slot = 0; slot < gBinLoaderGroupCount; ++slot) {
                if (selection[slot] != RuntimeSlotEnabled(slot)) {
                    platform::ShowWideMessage(L"当前游戏分辨率选用的资源组与运行包不匹配。\n"
                        L"请使用打包时的资源配置或更换匹配的运行包。", L"资源加载", 0);
                    return -1;
                }
                gGraphicStartIndices[slot] = static_cast<std::int32_t>(RuntimeSlotBase(slot));
            }
        }
        login::LoadLoginServerGroups(config);
        render::SetFontConfiguration(config["Fonts"]);
        yobi::SetBattleEffectConfiguration(config["EffectHook"]);
        PublishBins(selection);
        character_select::gCharacterCatalog = characters;
        VM_HARD2_END
    } catch (const YAML::RepresentationException& error) {
        m_log_iw(L"cgmsv.yml 加载失败：%ls\n", text::FromUtf8Wide(error.what()).c_str());
        return -1;
    } catch (const std::exception& error) {
        m_log_iw(L"cgmsv.yml 加载失败：%ls\n", text::FromLegacyDisplayWide(error.what()).c_str());
        return -1;
    }
    return 0;
}

// 原函数：0x0045A130。
std::int32_t LoadAutoMapColor_45A130(wchar_t* const* const graphicInfoPaths)
{
    // BLM01：旧缓存不记录配置组列表和后组覆盖关系，启动时直接重建共享色表。
    static_cast<void>(graphicInfoPaths);
    detail::RebuildAutoMapColors_45A190();
    return 1;
}

} // namespace cg::resource

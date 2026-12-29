#include "cg/network/CgConnection.hpp"
#include "cg/automation/ClientAutomation.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/platform/CommandOptions.hpp"
#include "cg/platform/WindowResolution.hpp"
#include "cg/core/m_log.hpp"

#include "cg/scene/login/LoginScene.hpp"
#include "cg/scene/login/LoginInput.hpp"
#include "cg/scene/login/LoginRequest.hpp"
#include "../scene/login/LoginSavedState.hpp"
#include "cg/resource/ResourceNames.hpp"
#include "cg/resource/ResourcePaths.hpp"
#include "cg/platform/LegacyWindow.hpp"
#include "cg/world/SceneState.hpp"
#include "StartupNative.hpp"

#include "cg/text/Encoding.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdlib>
#include <cstdio> // 原格式化／扫描接口：0x0053B304、0x0053CADC；直接沿MSVC CRT。
#include <cwchar>
#include <cstring> // 原CRT接口：0x0053BE40、0x0053C2F0；原参数／返回合同由直接调用承接。
#include <string>
#include <string_view>
#include <limits>
#include <optional>
#include <filesystem>
#include <fstream>
#include <yaml-cpp/yaml.h>
#include <utility>

#include "cg/core/vm.h"

namespace cg::platform {

// std::wstring gNewestText = L"/update/newestV2.txt"; // 原全局：0x0058ADA8。
std::wstring gMapPath = L"map"; // 原全局：0x0055DA00。
std::int32_t gDeviceBitsPerPixel = 8; // 原全局：0x00554B70。
std::uint16_t gScanlineSyncMode = 1; // 原全局：0x00554B74。
std::int32_t gNoDelay = 1; // 原全局：0x0055CE68。
std::uint32_t gRendererFlags = 0; // 原全局：0x009A6EC0。
std::int32_t gEnableSound = 1; // 原全局：0x0058D3B8。
std::int32_t gEnableMusic = 1; // 原全局：0x0058D3BC。
std::int32_t gUseStereo = 1; // 原全局：0x0058D3C4。
std::int32_t gEffectVolume = 15; // 原全局：0x0058D3C8。
std::int32_t gMusicVolume = 15; // 原全局：0x0058D3CC。
// 原连续零填充区：前缀、未命名间隔和 W32 运行表不得拆为独立存储。
struct BgmSelectionStorage final {
    std::uint8_t prefix[16]; // 原全局：0x01050840。
    std::uint8_t gap[8]; // 原全局：0x01050850。
    std::uint32_t runtimeWords[200]; // 原全局：0x01050858。
};
static_assert(offsetof(BgmSelectionStorage, runtimeWords) == 0x18);
static_assert(sizeof(BgmSelectionStorage) == 0x338);
static BgmSelectionStorage gBgmSelection1050840 {}; // 原全局：0x01050840。
std::uint8_t (&gBgmFrequencySelectionPrefix)[16] = gBgmSelection1050840.prefix; // 原全局：0x01050840。

std::int8_t ReadBgmFrequencySelectionByte(const std::uint8_t id) noexcept
{
    const auto* bytes =
        reinterpret_cast<const std::uint8_t*>(&gBgmSelection1050840);
    return std::bit_cast<std::int8_t>(bytes[id]);
}

std::int32_t gRendererModeStorage = 0; // 原全局：0x0062A640。
std::uint8_t& gRendererMode = reinterpret_cast<std::uint8_t*>(&gRendererModeStorage)[0]; // 原全局：0x0062A640。

static_assert(sizeof(int) == 4);
static_assert(std::endian::native == std::endian::little);

struct AutoLoginArgument {
    std::uint64_t group;
    std::size_t field; // uu/pw/sv/cv分别对应0/1/2/3。
    std::size_t begin;
    std::size_t end;
    std::wstring_view value; // 借用本次扫描的命令行；消费移动正文后不得继续使用。
};

static std::size_t ArgumentEnd(const std::wstring_view commandLine, std::size_t cursor) noexcept
{
    bool quoted = false;
    while (cursor < commandLine.size()) {
        const wchar_t character = commandLine[cursor];
        if (!quoted && (character == L' ' || character == L'\t')) break;
        if (character == L'"') quoted = !quoted;
        ++cursor;
    }
    return cursor;
}

// NSM01：只识别独立登录参数；其他参数的引号正文不会被扫描成新会话。
static bool NextAutoLoginArgument(
    const std::wstring_view commandLine, std::size_t& cursor, AutoLoginArgument& argument) noexcept
{
    static constexpr std::array<std::wstring_view, 4> keys {L"/uu", L"/pw", L"/sv", L"/cv"};
    while (cursor < commandLine.size()) {
        const auto begin = commandLine.find_first_not_of(L" \t", cursor);
        if (begin == commandLine.npos) break;
        std::size_t field = 0;
        while (field < keys.size() && !commandLine.substr(begin).starts_with(keys[field])) ++field;
        std::size_t position = begin + 3;
        std::uint64_t group = 0;
        bool valid = field < keys.size();
        if (valid) {
            while (position < commandLine.size() && commandLine[position] >= L'0' && commandLine[position] <= L'9') {
                const auto digit = static_cast<std::uint64_t>(commandLine[position] - L'0');
                if (group > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) {
                    valid = false;
                } else if (valid) {
                    group = group * 10 + digit;
                }
                ++position;
            }
            valid = valid && position < commandLine.size() && commandLine[position] == L':';
        }
        if (valid) {
            std::size_t valueBegin = position + 1;
            while (valueBegin < commandLine.size()
                && (commandLine[valueBegin] == L' ' || commandLine[valueBegin] == L'\t')) ++valueBegin;
            if (valueBegin > position + 1 && valueBegin < commandLine.size() && commandLine[valueBegin] == L'/') {
                // 缺值不吞掉下一项，尤其不能将其他编号组作为当前组的正文消费。
                cursor = position + 1;
                argument = {group, field, begin, cursor, {}};
                return true;
            }
            const bool quoted = valueBegin < commandLine.size() && commandLine[valueBegin] == L'"';
            if (quoted) ++valueBegin;
            auto valueEnd = quoted ? commandLine.find(L'"', valueBegin)
                : commandLine.find_first_of(L" \t", valueBegin);
            if (valueEnd == commandLine.npos) valueEnd = commandLine.size();
            cursor = valueEnd + (quoted && valueEnd < commandLine.size() ? 1 : 0);
            argument = {group, field, begin, cursor, commandLine.substr(valueBegin, valueEnd - valueBegin)};
            return true;
        }
        cursor = ArgumentEnd(commandLine, begin);
    }
    cursor = commandLine.size();
    return false;
}

static bool gAcceptUsageNoticeForAutoLogin = false;

bool AutoLoginAcceptsUsageNotice() noexcept
{
    return gAcceptUsageNoticeForAutoLogin;
}

bool ConsumeClientAutomationPipeName(std::wstring& name)
{
    constexpr std::wstring_view prefix = L"--mcp-pipe=";
    const std::wstring_view commandLine(gCommandLine);
    std::size_t loginCursor = 0;
    AutoLoginArgument loginArgument {};
    bool hasLoginArgument = NextAutoLoginArgument(commandLine, loginCursor, loginArgument);
    std::wstring_view found;
    std::size_t optionBegin = 0;
    std::size_t optionLength = 0;
    for (std::size_t cursor = 0; cursor < commandLine.size();) {
        const auto begin = commandLine.find_first_not_of(L" \t", cursor);
        if (begin == commandLine.npos) break;
        while (hasLoginArgument && loginArgument.end <= begin) {
            hasLoginArgument = NextAutoLoginArgument(commandLine, loginCursor, loginArgument);
        }
        if (hasLoginArgument && loginArgument.begin <= begin) {
            cursor = loginArgument.end;
            continue;
        }
        cursor = begin;
        bool quoted = false;
        while (cursor < commandLine.size()) {
            const auto character = commandLine[cursor];
            if (!quoted && (character == L' ' || character == L'\t')) break;
            if (character == L'"') quoted = !quoted;
            ++cursor;
        }
        auto option = commandLine.substr(begin, cursor - begin);
        if (option.size() >= 2 && option.front() == L'"' && option.back() == L'"') {
            option = option.substr(1, option.size() - 2);
        }
        if (option == L"--accept-usage-notice") {
            gAcceptUsageNoticeForAutoLogin = true;
            continue;
        }
        if (option == L"--mcp-pipe") return false;
        if (!option.starts_with(prefix)) continue;
        const auto value = option.substr(prefix.size());
        if (!found.empty() || !automation::ValidPipeName(value)) return false;
        found = value;
        optionBegin = begin;
        optionLength = cursor - begin;
    }
    name.assign(found);
    // 后续仍使用原启动选项解析，避免其子串选项误读管道名。
    if (optionLength != 0) std::fill_n(gCommandLine.data() + optionBegin, optionLength, L' ');
    return true;
}

bool FindNextAutoLoginSessionIndex(std::uint64_t& groupIndex) noexcept
{
    bool found = false;
    std::size_t cursor = 0;
    AutoLoginArgument argument {};
    while (NextAutoLoginArgument(gCommandLine, cursor, argument)) {
        if (argument.group != 0 && (!found || argument.group < groupIndex)) {
            groupIndex = argument.group;
            found = true;
        }
    }
    return found;
}

// NSM01：各组独立沿A08发布；处理后即消费，不等待登录结果或向其他会话继承。
__declspec(noinline)
void ConsumeAutoLoginCommandLine(network::CgConnection& connection, const std::uint64_t groupIndex)
{
    std::array<std::wstring, 4> values;
    std::array<bool, 4> present {};
    std::size_t cursor = 0;
    AutoLoginArgument argument {};
    while (NextAutoLoginArgument(gCommandLine, cursor, argument)) {
        if (argument.group == groupIndex && !present[argument.field]) {
            values[argument.field].assign(argument.value);
            present[argument.field] = true;
        }
    }
    const auto& account = values[0];
    const auto& password = values[1];
    const auto& serverText = values[2];
    const auto& characterSlotText = values[3];
    std::int32_t serverIndex = -1;
    auto& request = connection.LoginRequests();
    VM_LIGHT_START

    if (!account.empty() && !password.empty() && !serverText.empty() && !characterSlotText.empty()) {
        wchar_t* endPtr = nullptr;
        long value = std::wcstol(serverText.c_str(), &endPtr, 10);
        serverIndex = (endPtr != nullptr && *endPtr == '\0')
            ? static_cast<std::int32_t>(value) : -1;
        endPtr = nullptr;
        value = std::wcstol(characterSlotText.c_str(), &endPtr, 10);
        request.autoLoginCharacterSlot = (endPtr != nullptr && *endPtr == '\0')
            ? static_cast<std::int32_t>(value) : -1;
        if (request.autoLoginCharacterSlot > 1) {
            request.autoLoginCharacterSlot = -1;
        }
    }

    if (serverIndex >= 0 && !account.empty() && !password.empty()
        && text::ToGbk(account).size() < login::LoginInputValueCapacity
        && text::ToGbk(password).size() < login::LoginInputValueCapacity) {
        login::detail::CacheAutoLoginInputValues(connection.Owner(), account, password);
        connection.Owner().WorldScene().sceneState = 2;
        connection.Owner().WorldScene().sceneType = 2;
        request.password = password;
        request.account = account;
        request.rememberManualLogin = false;
        request.selectedServerIndex = std::bit_cast<std::int16_t>(
            static_cast<std::uint16_t>(serverIndex));
        if (groupIndex != 0) {
            login::SynchronizeLoginServerSelection(connection);
        }
        request.autoLoginPending = true;
    }
    for (auto& value : values) {
        SecureZeroMemory(value.data(), value.size() * sizeof(wchar_t));
    }
    cursor = 0;
    while (NextAutoLoginArgument(gCommandLine, cursor, argument)) {
        if (argument.group != groupIndex) continue;
        const std::size_t removed = argument.end - argument.begin;
        const std::size_t remaining = gCommandLine.size() - removed;
        // 先在原有效区内移动并清尾，再缩短string，避免向size外写入或留下旧密码尾部。
        std::char_traits<wchar_t>::move(gCommandLine.data() + argument.begin,
            gCommandLine.data() + argument.end, gCommandLine.size() - argument.end);
        SecureZeroMemory(gCommandLine.data() + remaining, removed * sizeof(wchar_t));
        gCommandLine.resize(remaining);
        cursor = argument.begin;
    }
    VM_LIGHT_END
}

__declspec(noinline)
bool ConsumeAutoLoginCharacterSlot(network::CgConnection& connection, const std::uint32_t slot) noexcept
{
    VM_LIGHT_START
    bool ret = false;
    auto& request = connection.LoginRequests();
    if (request.autoLoginPending && request.autoLoginCharacterSlot >= 0
        && slot == static_cast<std::uint32_t>(request.autoLoginCharacterSlot))
    {
        request.autoLoginPending = false;
        ret = true;
    }
    VM_LIGHT_END
    return ret;
}

static std::vector<WindowResolution> gResolutions;
static std::size_t gSelectedResolution = 0;
static std::size_t gRequestedResolution = 0;
static bool gResolutionSavePending = false;

static std::filesystem::path DisplayPreferencesPath()
{
    return std::filesystem::path(gDataPath) / L"display.yml";
}

static std::optional<std::size_t> ResolutionIndex(const std::wstring_view value) noexcept
{
    if (value.empty()) return std::nullopt;
    std::size_t index = 0;
    for (const wchar_t ch : value) {
        if (ch < L'0' || ch > L'9') return std::nullopt;
        const auto digit = static_cast<std::size_t>(ch - L'0');
        if (index > (std::numeric_limits<std::size_t>::max() - digit) / 10) return std::nullopt;
        index = index * 10 + digit;
    }
    if (index >= gResolutions.size()) return std::nullopt;
    return index;
}

static std::wstring_view UnquoteOption(const std::wstring_view option) noexcept
{
    if (option.size() >= 2 && option.front() == L'"' && option.back() == L'"') {
        return option.substr(1, option.size() - 2);
    }
    return option;
}

static std::size_t StartupResolutionIndex(const std::wstring_view commandLine)
{
    // 旧战棋启动脚本按宽高选择档位；显式 /sz 优先，未指定才读取保存值。
    int width = 0, height = 0;
    const auto dimension = [](const std::wstring_view text) {
        int value = 0;
        for (const auto ch : text) {
            if (ch < L'0' || ch > L'9') return 0;
            value = value * 10 + static_cast<int>(ch - L'0');
            if (value > 32767) return 0;
        }
        return value;
    };
    for (std::size_t cursor = 0; cursor < commandLine.size();) {
        const auto begin = commandLine.find_first_not_of(L" \t", cursor);
        if (begin == commandLine.npos) break;
        cursor = ArgumentEnd(commandLine, begin);
        const auto option = UnquoteOption(commandLine.substr(begin, cursor - begin));
        if (option.starts_with(L"/width:") || option.starts_with(L"/w:"))
            width = dimension(option.substr(option.find(L':') + 1));
        if (option.starts_with(L"/height:") || option.starts_with(L"/h:"))
            height = dimension(option.substr(option.find(L':') + 1));
        if (!option.starts_with(L"/sz:")) continue;
        if (const auto index = ResolutionIndex(option.substr(4))) return *index;
        m_log_iw(L"/sz 档位无效，沿用已保存的分辨率。\n");
        break;
    }
    if (width || height) {
        if (!width) width = gWindowWidth;
        if (!height) height = gWindowHeight;
        for (std::size_t i = 0; i < gResolutions.size(); ++i) {
            if (gResolutions[i].width == width && gResolutions[i].height == height) return i;
        }
        const auto dpi = gResolutions.front().dpi;
        gResolutions.push_back({std::to_wstring(width) + L"*" + std::to_wstring(height), width, height, dpi});
        return gResolutions.size() - 1;
    }
    try {
        std::ifstream input(DisplayPreferencesPath(), std::ios::binary);
        if (!input) {
            const auto legacy = std::filesystem::absolute(std::filesystem::path(gDataPath) / L"display.ini");
            wchar_t saved[32] {};
            GetPrivateProfileStringW(L"Display", L"Resolution", L"", saved, 32, legacy.c_str());
            for (std::size_t i = 0; i < gResolutions.size(); ++i) {
                const auto& preset = gResolutions[i];
                if (saved == std::to_wstring(preset.width) + L"x" + std::to_wstring(preset.height)) return i;
            }
        } else {
            const auto config = YAML::Load(input);
            const auto index = config["Resolution"].as<std::size_t>();
            if (index < gResolutions.size()) return index;
            m_log_iw(L"display.yml 档位超出范围，使用第一档。\n");
        }
    } catch (const std::exception&) {
        m_log_iw(L"无法读取 display.yml，使用第一档。\n");
    }
    return 0;
}

void InitializeWindowResolutions(std::vector<WindowResolution> resolutions)
{
    gResolutions = std::move(resolutions);
    gSelectedResolution = StartupResolutionIndex(gCommandLine);
    gRequestedResolution = gSelectedResolution;
    const auto& selected = SelectedResolution();
    gWindowWidth = selected.width;
    gWindowHeight = selected.height;
    gGameDpi = static_cast<std::uint32_t>(selected.dpi);
}

const WindowResolution& SelectedResolution() noexcept
{
    return gResolutions[gSelectedResolution];
}

const WindowResolution& RequestedResolution() noexcept
{
    return gResolutions[gRequestedResolution];
}

bool SelectAdjacentResolution(const bool previous)
{
    if (previous ? gRequestedResolution == 0 : gRequestedResolution + 1 >= gResolutions.size()) return false;
    gRequestedResolution = previous ? gRequestedResolution - 1 : gRequestedResolution + 1;
    return true;
}

void CancelResolutionChange(const WindowResolution& target) noexcept
{
    if (&RequestedResolution() == &target) gRequestedResolution = gSelectedResolution;
}

void RetryResolutionSave() noexcept
{
    if (!gResolutionSavePending) return;
    try {
        const auto path = DisplayPreferencesPath();
        std::filesystem::create_directories(path.parent_path());
        const auto temporary = path.wstring() + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
        // 独立 YAML 只含 ASCII 键名和十进制编号，直接写 UTF-8 无 BOM 字节。
        const auto bytes = "Resolution: " + std::to_string(gSelectedResolution) + "\n";
        std::ofstream output(std::filesystem::path(temporary), std::ios::binary | std::ios::trunc);
        if (output) {
            output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            output.close();
            if (output && MoveFileExW(temporary.c_str(), path.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                gResolutionSavePending = false;
                return;
            }
            DeleteFileW(temporary.c_str());
        }
    } catch (const std::exception&) {
        m_log_iw(L"无法准备分辨率设置文件。\n");
        return;
    }
    m_log_iw(L"无法保存 display.yml。\n");
}

void CompleteResolutionChange(const WindowResolution& target)
{
    // 初始化后档位数组不再移动。首帧中收到的新请求留到下一帧。
    gSelectedResolution = static_cast<std::size_t>(&target - gResolutions.data());
    gResolutionSavePending = true;
    RetryResolutionSave();
    if (gResolutionSavePending) {
        ShowWideMessage(L"分辨率已切换，设置未保存。", L"绘图设定", MB_OK | MB_ICONWARNING);
    }
}

// 原 ParseCmdOpt@0x465F00；原参数见 doc/cg2d_command_options.md，A08扩展见ALM01 SPEC。
__declspec(noinline)
void ParseCommandOptions(network::CgConnection& connection)
{
    VM_LIGHT_START
    wchar_t savedata[128] = L"";
    // if (wchar_t* match = const_cast<wchar_t*>(std::wcsstr(gCommandLine.c_str(), L"newest:"))) {
    //     std::swscanf(match + std::wcslen(L"newest:"), L"%127ls", gNewestText);
    // }
    if (wchar_t* match = const_cast<wchar_t*>(std::wcsstr(gCommandLine.c_str(), L"savedata:"))) {
        std::swscanf(match + std::wcslen(L"savedata:"), L"%127ls", savedata);
    }
    if (wchar_t* match = const_cast<wchar_t*>(std::wcsstr(gCommandLine.c_str(), L"datafolder:"))) {
        wchar_t value[128]{}; // 旧命令行解析边界，存储转为宽路径。
        if (std::swscanf(match + std::wcslen(L"datafolder:"), L"%127ls", value) == 1) gDataPath = value;
    }
    if (wchar_t* match = const_cast<wchar_t*>(std::wcsstr(gCommandLine.c_str(), L"binfolder:"))) {
        wchar_t value[128]{};
        if (std::swscanf(match + std::wcslen(L"binfolder:"), L"%127ls", value) == 1) resource::gBinPath = value;
    }
    if (wchar_t* match = const_cast<wchar_t*>(std::wcsstr(gCommandLine.c_str(), L"mapfolder:"))) {
        wchar_t value[128]{}; // 旧命令行解析边界，存储转为宽路径。
        if (std::swscanf(match + std::wcslen(L"mapfolder:"), L"%127ls", value) == 1) gMapPath = value;
    }

    // 原 0x46605C-0x46606B 不使用 savedata 或 gDataPath，固定拼接该路径。
    cg::render::gGraphicQueue.pending.savedPath = L"data\\0\\save.dat";

    HDC deviceContext = GetDC(gLegacyWindow);
    gDeviceBitsPerPixel = GetDeviceCaps(deviceContext, BITSPIXEL);
    ReleaseDC(gLegacyWindow, deviceContext);

    if (const_cast<wchar_t*>(std::wcsstr(gCommandLine.c_str(), L"nodelay"))) {
        gNoDelay = 0;
    }
    if (wchar_t* match = const_cast<wchar_t*>(std::wcsstr(gCommandLine.c_str(), L"winpos:"))) {
        int x;
        int y;
        std::swscanf(match + std::wcslen(L"winpos:"), L"%d,%d", &x, &y);
        if (x >= 0 && y >= 0) {
            gStartX = x;
            gStartY = y;
        }
    }

    gRendererFlags = 0;
    gRendererMode = 1;
    if (wchar_t* match = const_cast<wchar_t*>(std::wcsstr(gCommandLine.c_str(), L"3Ddevice:"))) {
        std::swscanf(match + std::wcslen(L"3Ddevice:"), L"%d", &gRendererModeStorage);
    }
    if (const_cast<wchar_t*>(std::wcsstr(gCommandLine.c_str(), L"soundoff"))) {
        gEnableSound = 0;
    }
    if (const_cast<wchar_t*>(std::wcsstr(gCommandLine.c_str(), L"musicoff"))) {
        gEnableMusic = 0;
    }
    if (gRequestedRenderMode) {
        gRendererMode = gRequestedRenderMode;
    }
    if (const_cast<wchar_t*>(std::wcsstr(gCommandLine.c_str(), L"onlyactive"))) {
        gRendererFlags |= 0x10;
    }
    connection.Owner().WorldScene().sceneType = 1;
    ConsumeAutoLoginCommandLine(connection, 0);
    // /sz 需等 cgmsv.yml 的 Resolution 列表就绪后再解析。
    VM_LIGHT_END
}

} // namespace cg::platform

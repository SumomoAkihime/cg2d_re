#include "cg/session/ClientSession.hpp"
#include "cg/core/LegacyNoOp.hpp"
#include "LoginSavedState.hpp"
#include "../character_select/CharacterSelectSceneDependencies.hpp"
#include "LoginInputDependencies.hpp"
#include "LoginSceneDependencies.hpp"
#include "../../ui/WindowRuntimeState.hpp"

#include "cg/input/Input.hpp"
#include "cg/audio/LegacyAudio.hpp"
#include "cg/network/CgConnection.hpp"
#include "cg/scene/login/LoginRequest.hpp"
#include "cg/scene/login/LoginInput.hpp"
#include "cg/platform/CommandOptions.hpp"
#include "cg/platform/LegacyWindow.hpp"
#include "cg/platform/Startup.hpp"

#include <bit>
#include <algorithm>
#include <format>
#include <string>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cerrno>
#include <filesystem>
#include <type_traits>

#include <Windows.h>
#include <cstdio> // 原CRT：0x0053B1D0、0x0053B2F1、0x0053BCCD、0x0053C680；直接沿MSVC文件流。 // 原格式化／扫描接口：0x0053B304；直接沿MSVC CRT。

#include "cg/core/m_log.hpp"

namespace cg::login::detail {

struct SavedPath final {
    std::wstring text; // 原成员偏移：+0x00。
};

// 原复位入口只反复发布同一组目录名；各会话共用不可变路径。
static const std::array<SavedPath, 10> kSavedPaths {{
    {L"data\\0"}, {L"data\\1"}, {L"data\\2"}, {L"data\\3"}, {L"data\\4"},
    {L"data\\5"}, {L"data\\6"}, {L"data\\7"}, {L"data\\8"}, {L"data\\9"},
}};

std::wstring EncodeSavedAccountName(const std::wstring_view account)
{
    std::wstring encoded;
    constexpr wchar_t hex[] = L"0123456789ABCDEF";
    for (const unsigned char byte : text::ToGbk(account)) {
        encoded += hex[byte >> 4];
        encoded += hex[byte & 15];
    }
    return encoded;
}

std::wstring MakeSavedAccountDirectory(const std::wstring_view account)
{
    return account.empty() ? std::wstring {}
        : std::format(L"{}\\accounts\\{}", platform::gDataPath, EncodeSavedAccountName(account));
}

// 旧save.dat的0x510字节磁盘格式。未解释区域按原字节保留。
struct SavedDiskRecord final {
    std::int32_t version;
    std::array<std::array<char, 51>, 3> inputs04;
    std::uint8_t stereo9D;
    std::uint8_t effect9E;
    std::uint8_t music9F;
    std::array<std::uint8_t, 16> frequenciesA0;
    std::uint8_t cursorB0;
    std::uint8_t chatSizeB1;
    std::array<std::array<char, 25>, 24> presetsB2;
    std::array<std::uint8_t, 8> display30A;
    std::uint8_t split312;
    std::uint8_t sort313;
    std::uint8_t overhead314;
    std::uint8_t value315;
    std::array<std::uint16_t, 2> bgm316;
    std::uint8_t scanline31A;
    std::uint8_t value31B;
    std::array<std::uint8_t, 0xE4> reserved31C;
    std::array<char, 16> stallName400;
    std::array<char, 113> stallDescription410;
    std::array<std::uint8_t, 0x8F> reserved481;
};
static_assert(sizeof(SavedDiskRecord) == 0x510);
static_assert(offsetof(SavedDiskRecord, inputs04) == 4);
static_assert(offsetof(SavedDiskRecord, frequenciesA0) == 0xA0);
static_assert(offsetof(SavedDiskRecord, presetsB2) == 0xB2);
static_assert(offsetof(SavedDiskRecord, display30A) == 0x30A);
static_assert(offsetof(SavedDiskRecord, bgm316) == 0x316);
static_assert(offsetof(SavedDiskRecord, stallName400) == 0x400);
static_assert(offsetof(SavedDiskRecord, stallDescription410) == 0x410);
static_assert(std::is_trivially_copyable_v<SavedDiskRecord>);

struct SavedPhysicalRecord final {
    std::int32_t version = 0;
    std::array<std::wstring, 3> inputs04;
    std::uint8_t stereo9D = 0;
    std::uint8_t effect9E = 0;
    std::uint8_t music9F = 0;
    std::array<std::uint8_t, 16> frequenciesA0{};
    std::uint8_t cursorB0 = 0;
    std::uint8_t chatSizeB1 = 0;
    std::array<std::wstring, 24> presetsB2;
    std::array<std::uint8_t, 8> display30A{};
    std::uint8_t split312 = 0;
    std::uint8_t sort313 = 0;
    std::uint8_t overhead314 = 0;
    std::uint8_t value315 = 0;
    std::array<std::uint16_t, 2> bgm316{};
    std::uint8_t scanline31A = 0;
    std::uint8_t value31B = 0;
    std::array<std::uint8_t, 0xE4> reserved31C{};
    std::wstring stallName400;
    std::wstring stallDescription410;
    std::array<std::uint8_t, 0x8F> reserved481{};
};

template<std::size_t N>
static std::wstring DecodeSavedText(const std::array<char, N>& bytes)
{
    const auto end = std::find(bytes.begin(), bytes.end(), '\0');
    return cg::text::FromGbkWide(std::string_view(bytes.data(), static_cast<std::size_t>(end - bytes.begin())));
}

struct SavedStateStorage final {
    SavedPhysicalRecord records[10]; // 原成员偏移：+0xA00。
    std::int32_t active[10]; // 原成员偏移：+0x3CA0。
    std::int32_t mappingCount; // 原成员偏移：+0x3CC8。
    std::int32_t newPhysical; // 原成员偏移：+0x3CD0。
    std::int32_t logicalToPhysical[10]; // 原成员偏移：+0x3CD4。
    SavedPhysicalRecord current {}; // 原FF4918，完整当前运行记录。
    std::int32_t autoLoginCachedPhysicalSlot = -1; // ALM02，仅标记所属记录中的内存凭据。
    std::array<bool, 10> credentialsDirty {}; // 只提交本会话实际编辑过的凭据，不能重写浏览快照。
    std::wstring pageAccountKey; // 当前分页最后成功的手工登录，其他分页不覆盖。
    std::wstring boundAccountDirectory; // 只在角色进入时重绑，旧角色收尾不跟随登录草稿。
};

static SavedDiskRecord EncodeSavedRecord(const SavedPhysicalRecord& record, const bool savePassword = true)
{
    SavedDiskRecord disk{};
    disk.version = record.version;
    disk.stereo9D = record.stereo9D;
    disk.effect9E = record.effect9E;
    disk.music9F = record.music9F;
    disk.frequenciesA0 = record.frequenciesA0;
    disk.cursorB0 = record.cursorB0;
    disk.chatSizeB1 = record.chatSizeB1;
    disk.display30A = record.display30A;
    disk.split312 = record.split312;
    disk.sort313 = record.sort313;
    disk.overhead314 = record.overhead314;
    disk.value315 = record.value315;
    disk.bgm316 = record.bgm316;
    disk.scanline31A = record.scanline31A;
    disk.value31B = record.value31B;
    disk.reserved31C = record.reserved31C;
    disk.reserved481 = record.reserved481;
    for (std::size_t i = 0; i < disk.inputs04.size(); ++i) {
        if (i != 1 || savePassword) { cg::text::StoreGbk(disk.inputs04[i].data(), disk.inputs04[i].size(), record.inputs04[i]); }
    }
    for (std::size_t i = 0; i < disk.presetsB2.size(); ++i) {
        cg::text::StoreGbk(disk.presetsB2[i].data(), disk.presetsB2[i].size(), record.presetsB2[i]);
    }
    const std::string name = cg::text::ToGbk(record.stallName400);
    std::size_t length = 0;
    while (length < name.size()) {
        const auto lead = static_cast<unsigned char>(name[length]);
        const std::size_t next = length + (lead >= 0x81 && lead <= 0xFE ? 2 : 1);
        if (next >= disk.stallName400.size() || next > name.size()) { break; }
        length = next;
    }
    std::copy_n(name.data(), length, disk.stallName400.data());
    cg::text::StoreGbk(disk.stallDescription410.data(), disk.stallDescription410.size(), record.stallDescription410);
    return disk;
}

static void DecodeSavedRecord(SavedPhysicalRecord& record, const SavedDiskRecord& disk, const std::size_t bytes)
{
    if (bytes > offsetof(SavedDiskRecord, version)) { record.version = disk.version; }
    if (bytes > offsetof(SavedDiskRecord, stereo9D)) { record.stereo9D = disk.stereo9D; }
    if (bytes > offsetof(SavedDiskRecord, effect9E)) { record.effect9E = disk.effect9E; }
    if (bytes > offsetof(SavedDiskRecord, music9F)) { record.music9F = disk.music9F; }
    if (bytes > offsetof(SavedDiskRecord, frequenciesA0)) { record.frequenciesA0 = disk.frequenciesA0; }
    if (bytes > offsetof(SavedDiskRecord, cursorB0)) { record.cursorB0 = disk.cursorB0; }
    if (bytes > offsetof(SavedDiskRecord, chatSizeB1)) { record.chatSizeB1 = disk.chatSizeB1; }
    if (bytes > offsetof(SavedDiskRecord, display30A)) { record.display30A = disk.display30A; }
    if (bytes > offsetof(SavedDiskRecord, split312)) { record.split312 = disk.split312; }
    if (bytes > offsetof(SavedDiskRecord, sort313)) { record.sort313 = disk.sort313; }
    if (bytes > offsetof(SavedDiskRecord, overhead314)) { record.overhead314 = disk.overhead314; }
    if (bytes > offsetof(SavedDiskRecord, value315)) { record.value315 = disk.value315; }
    if (bytes > offsetof(SavedDiskRecord, bgm316)) { record.bgm316 = disk.bgm316; }
    if (bytes > offsetof(SavedDiskRecord, scanline31A)) { record.scanline31A = disk.scanline31A; }
    if (bytes > offsetof(SavedDiskRecord, value31B)) { record.value31B = disk.value31B; }
    if (bytes > offsetof(SavedDiskRecord, reserved31C)) { record.reserved31C = disk.reserved31C; }
    if (bytes > offsetof(SavedDiskRecord, reserved481)) { record.reserved481 = disk.reserved481; }
    for (std::size_t i = 0; i < disk.inputs04.size(); ++i) {
        if (bytes > offsetof(SavedDiskRecord, inputs04) + i * 51) { record.inputs04[i] = DecodeSavedText(disk.inputs04[i]); }
    }
    for (std::size_t i = 0; i < disk.presetsB2.size(); ++i) {
        if (bytes > offsetof(SavedDiskRecord, presetsB2) + i * 25) { record.presetsB2[i] = DecodeSavedText(disk.presetsB2[i]); }
    }
    if (bytes > offsetof(SavedDiskRecord, stallName400)) { record.stallName400 = DecodeSavedText(disk.stallName400); }
    if (bytes > offsetof(SavedDiskRecord, stallDescription410)) { record.stallDescription410 = DecodeSavedText(disk.stallDescription410); }
}

// 默认值只建立内部对象；文件编码留在写出边界。
static SavedPhysicalRecord MakeDefaultSavedRecord()
{
    SavedPhysicalRecord record{};
    record.version = 0x7002;
    record.effect9E = static_cast<std::uint8_t>(cg::platform::gEffectVolume);
    record.stereo9D = static_cast<std::uint8_t>(cg::platform::gUseStereo);
    record.music9F = static_cast<std::uint8_t>(cg::platform::gMusicVolume);
    std::copy_n(cg::platform::gBgmFrequencySelectionPrefix, record.frequenciesA0.size(), record.frequenciesA0.begin());
    record.scanline31A = static_cast<std::uint8_t>(cg::platform::gScanlineSyncMode);
    for (std::size_t i = 0; i < 2; ++i) {
        record.display30A[2 + i] = 8;
        record.display30A[4 + i] = 5;
        record.display30A[6 + i] = 1;
    }
    return record;
}

static_assert(LoginInputValueCapacity == 0x33);

// 原 sub_52D310@[0x52D310,0x52D457)：编码旧保存数据字节流。
void EncodeLegacyBytes_52D310(
    std::uint8_t* const source,
    const std::int32_t sourceBytes,
    const std::int32_t mode,
    std::uint8_t* const destination,
    std::int32_t* const encodedBytes,
    const std::int32_t destinationCapacity)
{
    const std::int32_t required = sourceBytes + 1;
    std::uint8_t control = 0;

    if (required > destinationCapacity) {
        *encodedBytes = destinationCapacity;
        if (destinationCapacity > 0) {
            std::int32_t index = 0;
            do {
                const std::uint8_t value = source[index];
                destination[index] = value;

                ++index;
                const std::int32_t currentEncodedBytes = *encodedBytes;
                if (index >= currentEncodedBytes) {
                    break;
                }
            } while (true);
        }
        return;
    }

    *encodedBytes = required;
    if (sourceBytes > 0) {
        const std::int32_t modeModulo7 = mode % 7;
        for (std::int32_t index = 0; index < sourceBytes; ++index) {
            const std::uint8_t original = source[index];
            control = static_cast<std::uint8_t>(
                static_cast<std::uint32_t>(control) +
                static_cast<std::uint32_t>(original));

            const std::int32_t indexModulo5 = index % 5;
            bool shouldInvert = modeModulo7 == indexModulo5;
            if (!shouldInvert) {
                const std::int32_t indexModulo2 = index % 2;
                const std::int32_t modeModulo2 = mode % 2;
                shouldInvert = modeModulo2 == indexModulo2;
            }
            if (shouldInvert) {
                source[index] = static_cast<std::uint8_t>(~original);
            }
        }
    }

    const std::int32_t initialEncodedBytes = *encodedBytes;
    if (initialEncodedBytes <= 0) {
        return;
    }

    const std::int32_t remainder = mode % sourceBytes;
    const std::int32_t controlIndex =
        remainder < 0 ? -remainder : remainder;
    std::int32_t index = 0;
    do {
        if (index < controlIndex) {
            const std::int32_t adjustment = control * ((index * index) % 3);
            const std::uint8_t value = source[index];
            destination[index] = static_cast<std::uint8_t>(value + adjustment);
        } else if (index == controlIndex) {
            destination[index] = control;
        } else {
            const std::int32_t adjustment = control * ((index * index) % 7);
            const std::uint8_t value = source[index - 1];
            destination[index] = static_cast<std::uint8_t>(value + adjustment);
        }

        ++index;
        const std::int32_t currentEncodedBytes = *encodedBytes;
        if (index >= currentEncodedBytes) {
            break;
        }
    } while (true);
}

// 原 sub_52D460@[0x52D460,0x52D569)：解码旧保存数据字节流。
void DecodeLegacyBytes_52D460(
    const std::uint8_t* const source,
    const std::int32_t sourceBytes,
    const std::int32_t mode,
    std::uint8_t* const destination,
    std::int32_t* const decodedBytes)
{
    const std::int32_t outputBytes = sourceBytes - 1;
    const std::int32_t remainder = mode % outputBytes;
    *decodedBytes = outputBytes;

    const std::int32_t controlIndex =
        remainder < 0 ? -remainder : remainder;
    const std::uint8_t control = source[controlIndex];

    for (std::int32_t index = 0; index < sourceBytes; ++index) {
        const std::int32_t firstRemainder = mode % *decodedBytes;
        const std::int32_t firstControlIndex =
            firstRemainder < 0 ? -firstRemainder : firstRemainder;
        if (index < firstControlIndex) {
            destination[index] = static_cast<std::uint8_t>(
                source[index] -
                control * ((index * index) % 3));
        }

        const std::int32_t secondRemainder = mode % *decodedBytes;
        const std::int32_t secondControlIndex =
            secondRemainder < 0 ? -secondRemainder : secondRemainder;
        if (index > secondControlIndex) {
            destination[index - 1] = static_cast<std::uint8_t>(
                source[index] -
                control * ((index * index) % 7));
        }
    }

    std::int32_t lastDecodedBytes = *decodedBytes;
    std::int32_t index = 0;
    if (lastDecodedBytes <= 0) {
        return;
    }

    const std::int32_t modeModulo7 = mode % 7;
    do {
        const std::int32_t indexModulo5 = index % 5;
        bool shouldInvert = modeModulo7 == indexModulo5;
        if (!shouldInvert) {
            const std::int32_t indexModulo2 = index % 2;
            const std::int32_t modeModulo2 = mode % 2;
            shouldInvert = modeModulo2 == indexModulo2;
        }
        if (shouldInvert) {
            destination[index] =
                static_cast<std::uint8_t>(~destination[index]);
        }

        lastDecodedBytes = *decodedBytes;
        ++index;
    } while (index < lastDecodedBytes);
}

// 原532ED0的文件/编解码正文；实际记录作为参数，不借会话挑选临时存储。
static std::int32_t LoadSavedRecordFile(
    const std::wstring& path, SavedPhysicalRecord& record)
{
    std::uint8_t encoded[0xA20];
    std::int32_t decodedBytes;

    std::FILE* const file =
        _wfopen(path.c_str(), L"rb+");
    if (file == nullptr) {
        return 0;
    }

    const std::uint32_t bytesRead =
        static_cast<std::uint32_t>(std::fread(encoded, 1, 0xA20, file));
    // 原532F3F/532F45只读取flags低U8并测试20H错误位。
    if (std::ferror(file) != 0) {
        std::fclose(file);
        return 0;
    }

    std::fclose(file);
    if (bytesRead <= 1 || bytesRead > sizeof(SavedDiskRecord) + 1) { return 0; }
    auto disk = EncodeSavedRecord(record);
    cg::login::detail::DecodeLegacyBytes_52D460(
        encoded,
        static_cast<std::int32_t>(bytesRead),
        0,
        reinterpret_cast<std::uint8_t*>(&disk),
        &decodedBytes);
    DecodeSavedRecord(record, disk, static_cast<std::size_t>(decodedBytes));
    if (decodedBytes != 0x510) {
        return 0;
    }
    return record.version == 0x7002
        ? 1
        : 0;
}

// 原 sub_532ED0@[0x532ED0,0x532FB9)：历史身份沿旧文件，实际偏好优先取账号文件。
static std::int32_t LoadSavedPhysicalRecord_532ED0(
    session::ClientSession& session, const std::int32_t physicalSlot)
{
    session.SavedLogin().loadErrorCode = 0;
    auto& record = session.SavedLogin().data->records[physicalSlot];
    const auto path = std::format(L"{}\\save.dat", kSavedPaths[physicalSlot].text);
    const auto result = LoadSavedRecordFile(path, record);
    if (result != 0 && !record.inputs04[2].empty()) {
        auto current = record;
        const auto accountPath = std::format(L"{}\\save.dat", MakeSavedAccountDirectory(record.inputs04[2]));
        if (LoadSavedRecordFile(accountPath, current) != 0) {
            current.inputs04 = record.inputs04;
            record = std::move(current);
        }
    }
    return result;
}

static std::int32_t WriteSavedRecordFile(const std::wstring& path, const SavedPhysicalRecord& record)
{
    auto disk = EncodeSavedRecord(record, false);
    std::array<std::uint8_t, sizeof(SavedDiskRecord) + 1> encoded {};
    std::int32_t count = 0;
    EncodeLegacyBytes_52D310(reinterpret_cast<std::uint8_t*>(&disk), static_cast<std::int32_t>(sizeof(disk)),
        0, encoded.data(), &count, static_cast<std::int32_t>(encoded.size()));
    std::FILE* const file = _wfopen(path.c_str(), L"wb+");
    if (file == nullptr) {
        m_log_iw(L"无法打开账号记录保存文件，错误 %d。", errno);
        return 0;
    }
    const auto written = std::fwrite(encoded.data(), 1, static_cast<std::size_t>(count), file);
    const int closed = std::fclose(file);
    if (written != static_cast<std::size_t>(count) || closed != 0) {
        m_log_iw(L"账号记录写入失败。");
        return 0;
    }
    return 1;
}

static std::int32_t FindSavedAccountHistory(const std::wstring_view account)
{
    for (std::int32_t index = 0; index < 10; ++index) {
        SavedPhysicalRecord record;
        if (LoadSavedRecordFile(std::format(L"{}\\save.dat", kSavedPaths[index].text), record) != 0
            && record.inputs04[2] == account) {
            return index;
        }
    }
    return -1;
}

bool PrepareSavedAccountDirectory(const std::wstring_view account, const std::wstring& directory)
{
    std::error_code error;
    const bool created = std::filesystem::create_directories(std::filesystem::path(directory), error);
    if (error) {
        m_log_iw(L"无法创建账号保存目录，错误 %d。", error.value());
        return false;
    }
    if (!created) return true;
    const auto copy = [&](const std::wstring& source, const wchar_t* const name) {
        const auto target = std::format(L"{}\\{}", directory, name);
        if (!CopyFileW(source.c_str(), target.c_str(), TRUE)) {
            const DWORD code = GetLastError();
            if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND
                && code != ERROR_FILE_EXISTS && code != ERROR_ALREADY_EXISTS) {
                m_log_iw(L"旧账号数据复制失败，错误 %lu。", code);
            }
        }
    };
    const std::int32_t legacySlot = FindSavedAccountHistory(account);
    if (legacySlot != -1) {
        for (const auto* const name : {L"mail.dat", L"guildmail.dat", L"profile.dat"}) {
            copy(std::format(L"{}\\{}", kSavedPaths[legacySlot].text, name), name);
        }
    }
    copy(std::format(L"{}\\album.dat", platform::gDataPath), L"album.dat");
    copy(std::format(L"{}\\chathis.dat", platform::gDataPath), L"chathis.dat");
    copy(L"bin\\category.dat", L"category.dat");
    return true;
}

// 十槽只保存可合并的历史；满槽不阻止账号目录保存。
static std::int32_t UpdateSavedAccountHistory(const SavedPhysicalRecord& record)
{
    std::int32_t target = -1;
    std::int32_t empty = -1;
    for (std::int32_t index = 0; index < 10; ++index) {
        const auto path = std::format(L"{}\\save.dat", kSavedPaths[index].text);
        SavedPhysicalRecord existing;
        if (LoadSavedRecordFile(path, existing) != 0) {
            if (existing.inputs04[2] == record.inputs04[2]) {
                target = index;
                break;
            }
            if (existing.inputs04[2].empty() && empty == -1) empty = index;
        } else {
            std::error_code error;
            const bool exists = std::filesystem::exists(std::filesystem::path(path), error);
            if (!exists && !error && empty == -1) empty = index;
        }
    }
    if (target == -1) target = empty;
    if (target == -1) {
        m_log_iw(L"登录历史十槽已满，账号数据仍按账号目录保存。");
        return 2;
    }
    std::error_code error;
    static_cast<void>(std::filesystem::create_directories(std::filesystem::path(kSavedPaths[target].text), error));
    if (error) {
        m_log_iw(L"无法创建登录历史目录，错误 %d。", error.value());
        return 0;
    }
    return WriteSavedRecordFile(std::format(L"{}\\save.dat", kSavedPaths[target].text), record);
}

static std::int32_t SaveAccountRecord(const SavedPhysicalRecord& record, const bool credentialsOnly)
{
    const auto& account = record.inputs04[2];
    const auto directory = MakeSavedAccountDirectory(account);
    if (directory.empty() || !PrepareSavedAccountDirectory(account, directory)) return 0;
    const auto path = std::format(L"{}\\save.dat", directory);
    auto output = record;
    if (credentialsOnly) {
        auto existing = record;
        if (LoadSavedRecordFile(path, existing) != 0) {
            output = std::move(existing);
            output.inputs04 = record.inputs04;
        }
    }
    if (WriteSavedRecordFile(path, output) == 0) return 0;
    return UpdateSavedAccountHistory(output) != 0 ? 1 : 0;
}

// 原 sub_532FC0@[0x532FC0,0x53319A)：写出一份默认保存记录。
static std::int32_t WriteDefaultSavedFile_532FC0(
    const wchar_t* const fileName)
{
    auto raw = EncodeSavedRecord(MakeDefaultSavedRecord());
    auto* const rawBytes = reinterpret_cast<std::uint8_t*>(&raw);

    std::uint8_t encoded[0xA20];
    std::int32_t encodedBytes;
    cg::login::detail::EncodeLegacyBytes_52D310(
        rawBytes,
        0x510,
        0,
        encoded,
        &encodedBytes,
        0xA20);

    std::FILE* const file =
        _wfopen(fileName, L"wb+");
    if (file == nullptr) {
        return 0;
    }

    const std::uint32_t bytesWritten = static_cast<std::uint32_t>(std::fwrite(
        encoded,
        1,
        static_cast<std::uint32_t>(encodedBytes),
        file));
    if (bytesWritten < static_cast<std::uint32_t>(encodedBytes)) {
        return 0;
    }

    std::fclose(file);
    return 1;
}

// 原 sub_5331A0@[0x5331A0,0x5332F6)：初始化一条物理保存记录。
static void InitializeSavedPhysicalRecord_5331A0(
    session::ClientSession& session, const std::int32_t physicalSlot)
{
    session.SavedLogin().data->records[physicalSlot] = MakeDefaultSavedRecord();
}

// 原 sub_533360@[0x533360,0x5333CF)：复位保存状态。
static void ResetSavedState_533360(session::ClientSession& session)
{
    auto& saved = *session.SavedLogin().data;
    saved.newPhysical = -1;
    session.SavedLogin().visibleSlotCount = 0;
    session.SavedLogin().selectedSlot = 0;
    saved.mappingCount = 0;
    saved.credentialsDirty.fill(false);

    for (std::int32_t index = 0; index < 10; ++index) {
        saved.active[index] = 0;
        saved.logicalToPhysical[index] = -1;
        saved.records[0] = {};
    }
}

// 原 sub_5333D0@[0x5333D0,0x533461)：探测当前与旧版保存位置。
static std::int32_t ProbeSavedStateLocation_5333D0()
{
    std::wstring path;
    for (std::int32_t index = 0; index < 10; ++index) {
        path = std::format(L"{}\\save.dat", kSavedPaths[index].text);
        std::FILE* const file =
            _wfopen(path.c_str(), L"rb+");
        if (file != nullptr) {
            std::fclose(file);
            return 0;
        }
    }

    std::FILE* const legacyFile =
        _wfopen(L"data\\save.dat", L"rb+");
    if (legacyFile != nullptr) {
        std::fclose(legacyFile);
        return 1;
    }
    return 2;
}

// 原 sub_5338F0@[0x5338F0,0x53390C)：查找首个未占用物理槽。
static std::int32_t
FindFreeSavedPhysicalSlot_5338F0(session::ClientSession& session) noexcept
{
    for (std::int32_t index = 0; index < 10; ++index) {
        if (session.SavedLogin().data->active[index] == 0) {
            return index;
        }
    }
    return -1;
}

// 原 sub_533470@[0x533470,0x533528)：重建逻辑槽到物理槽映射。
static std::int32_t RebuildSavedSlotMap_533470(session::ClientSession& session)
{
    auto& saved = *session.SavedLogin().data;
    for (std::int32_t physicalSlot = 0;
         physicalSlot < 10;
         ++physicalSlot) {
        if (LoadSavedPhysicalRecord_532ED0(session, physicalSlot) != 0) {
            const std::int32_t mappingIndex = saved.mappingCount;
            saved.logicalToPhysical[mappingIndex] = physicalSlot;
            saved.active[physicalSlot] = 1;

            const std::int32_t currentMappingCount =
                saved.mappingCount;
            const std::int32_t currentVisibleCount =
                session.SavedLogin().visibleSlotCount;
            const std::int32_t nextMappingCount = currentMappingCount + 1;
            const std::int32_t nextVisibleCount = currentVisibleCount + 1;
            saved.mappingCount = nextMappingCount;
            session.SavedLogin().visibleSlotCount = nextVisibleCount;
        } else {
            saved.active[physicalSlot] = 0;
        }
    }

    const bool skipAllocation = saved.mappingCount > 10;
    if (!skipAllocation) {
        const std::int32_t freePhysicalSlot =
            FindFreeSavedPhysicalSlot_5338F0(session);
        if (freePhysicalSlot != -1) {
            const std::int32_t mappingIndex = saved.mappingCount;
            saved.logicalToPhysical[mappingIndex] = freePhysicalSlot;
            saved.active[freePhysicalSlot] = 1;
            (void)InitializeSavedPhysicalRecord_5331A0(session, freePhysicalSlot);

            const std::int32_t currentMappingCount =
                saved.mappingCount;
            const std::int32_t currentVisibleCount =
                session.SavedLogin().visibleSlotCount;
            const std::int32_t nextMappingCount = currentMappingCount + 1;
            const std::int32_t nextVisibleCount = currentVisibleCount + 1;
            saved.newPhysical = freePhysicalSlot;
            saved.mappingCount = nextMappingCount;
            session.SavedLogin().visibleSlotCount = nextVisibleCount;
        }
    }

    const std::int32_t finalMappingCount = saved.mappingCount;
    return finalMappingCount > 0 ? 1 : 0;
}

// 原 sub_533530@[0x533530,0x533563)：迁移三份旧保存文件。
static void MigrateLegacySavedFiles_533530()
{
    (void)::CopyFileW(
        L"data\\save.dat",
        L"data\\0\\save.dat",
        FALSE);
    (void)::CopyFileW(
        L"data\\mail.dat",
        L"data\\0\\mail.dat",
        FALSE);
    (void)::CopyFileW(
        L"data\\guildmail.dat",
        L"data\\0\\guildmail.dat",
        FALSE);
}

// 原 sub_5336D0@[0x5336D0,0x5336F5)：载入当前选中物理记录。
static void LoadSelectedPhysicalRecord_5336D0(session::ClientSession& session)
{
    auto& saved = *session.SavedLogin().data;
    const std::int32_t selected = session.SavedLogin().selectedSlot;
    if (selected < 0 || selected >= 10) { return; }
    const auto physicalSlot = saved.logicalToPhysical[selected];
    if (physicalSlot < 0 || physicalSlot >= 10) { return; }
    saved.current = saved.records[physicalSlot];
}

// 原 sub_533700@[0x533700,0x533725)：把当前记录写回选中物理记录。
static void StoreCurrentRecordToSelectedPhysical_533700(session::ClientSession& session)
{
    auto& saved = *session.SavedLogin().data;
    const std::int32_t selected = session.SavedLogin().selectedSlot;
    if (selected < 0 || selected >= 10) { return; }
    const auto physicalSlot = saved.logicalToPhysical[selected];
    if (physicalSlot < 0 || physicalSlot >= 10) { return; }
    saved.records[physicalSlot] = saved.current;
}

// 原 sub_520200@[0x520200,0x5202DE)：持久化当前保存记录。
static std::int32_t PersistCurrentSavedRecord_520200(session::ClientSession& session)
{
    auto& saved = *session.SavedLogin().data;
    const std::int32_t selected = session.SavedLogin().selectedSlot;
    if (selected < 0 || selected >= 10) { return 0; }
    const std::int32_t physicalSlot =
        saved.logicalToPhysical[selected];
    if (physicalSlot < 0 || physicalSlot >= 10) { return 0; }
    const auto directory = MakeSavedAccountDirectory(saved.current.inputs04[2]);
    const bool credentialsOnly = directory.empty() || directory != saved.boundAccountDirectory;
    if (credentialsOnly && !saved.credentialsDirty[physicalSlot]
        && saved.current.inputs04 == saved.records[physicalSlot].inputs04) return 0;
    const auto result = SaveAccountRecord(saved.current, credentialsOnly);
    StoreCurrentRecordToSelectedPhysical_533700(session);
    if (result != 0) saved.credentialsDirty[physicalSlot] = false;
    return result;
}

// 只保存已有账号目录的十六进制键，不另存口令或复制角色设置。
static std::wstring RecentAccountPath()
{
    return std::format(L"{}\\accounts\\last-login.txt", platform::gDataPath);
}

static std::wstring ReadRecentAccountKey()
{
    auto* file = _wfopen(RecentAccountPath().c_str(), L"rb");
    if (!file) return {};
    std::array<char, 101> bytes{};
    const auto count = std::fread(bytes.data(), 1, bytes.size(), file);
    const bool valid = !std::ferror(file) && count > 0 && count <= 100 && count % 2 == 0;
    std::fclose(file);
    if (!valid) return {};
    const std::string_view key(bytes.data(), count);
    if (key.find_first_not_of("0123456789ABCDEF") != std::string_view::npos) return {};
    return std::wstring(key.begin(), key.end());
}

static bool StoreRecentAccountKey(const std::wstring& key)
{
    const auto path = RecentAccountPath();
    const auto stage = std::format(L"{}.{}.tmp", path, ::GetCurrentProcessId());
    std::string bytes;
    for (const wchar_t ch : key) bytes.push_back(static_cast<char>(ch));
    auto* file = _wfopen(stage.c_str(), L"wb");
    if (!file) return false;
    const bool written = std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
    const int closed = std::fclose(file);
    if (written && closed == 0 && ::MoveFileExW(stage.c_str(), path.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    static_cast<void>(::DeleteFileW(stage.c_str()));
    return false;
}

void RememberSuccessfulAccount(session::ClientSession& session, const std::wstring_view account)
try {
    if (account.empty()) return;
    auto& saved = *session.SavedLogin().data;
    saved.autoLoginCachedPhysicalSlot = -1;
    saved.pageAccountKey = EncodeSavedAccountName(account);
    auto record = saved.current;
    record.inputs04[1].clear();
    record.inputs04[2] = account;
    if (SaveAccountRecord(record, true) == 0 || !StoreRecentAccountKey(saved.pageAccountKey)) {
        m_log_iw(L"无法更新最近登录记录，请检查客户端数据目录的写入权限。");
    }
} catch (const std::exception&) {
    m_log_iw(L"最近登录记录保存失败，本次登录继续。");
}

static void SelectRecentAccount(session::ClientSession& session)
try {
    auto& saved = *session.SavedLogin().data;
    const auto key = saved.pageAccountKey.empty() ? ReadRecentAccountKey() : saved.pageAccountKey;
    if (key.empty()) return;
    for (std::int32_t index = 0; index < saved.mappingCount; ++index) {
        const auto physical = saved.logicalToPhysical[index];
        if (EncodeSavedAccountName(saved.records[physical].inputs04[2]) == key) {
            session.SavedLogin().selectedSlot = index;
            return;
        }
    }
    // 十槽已满时账号仍有独立存档。仅在内存中回显，不替换磁盘上的旧槽。
    SavedPhysicalRecord recent;
    const auto path = std::format(L"{}\\accounts\\{}\\save.dat", platform::gDataPath, key);
    if (LoadSavedRecordFile(path, recent) != 0 && EncodeSavedAccountName(recent.inputs04[2]) == key) {
        recent.inputs04[1].clear();
        const auto index = saved.newPhysical >= 0 ? saved.mappingCount - 1 : 0;
        if (index < 0 || index >= saved.mappingCount) return;
        saved.records[saved.logicalToPhysical[index]] = std::move(recent);
        session.SavedLogin().selectedSlot = index;
    }
} catch (const std::exception&) {
    m_log_iw(L"最近登录记录不可用，沿用原登录历史。");
}

// 原 sub_533860@[0x533860,0x5338E1)：删除一组物理槽保存文件。
static void DeleteSavedFiles_533860(
    session::ClientSession& session,
    const std::int32_t physicalSlot)
{
    auto& saved = *session.SavedLogin().data;
    if (physicalSlot < 0 || physicalSlot >= 10) { return; }
    const auto account = saved.records[physicalSlot].inputs04[2];
    if (account.empty()) return;
    const auto key = EncodeSavedAccountName(account);
    if (saved.pageAccountKey == key) saved.pageAccountKey.clear();
    if (ReadRecentAccountKey() == key) static_cast<void>(::DeleteFileW(RecentAccountPath().c_str()));
    if (saved.autoLoginCachedPhysicalSlot == physicalSlot) {
        saved.autoLoginCachedPhysicalSlot = -1;
    }
    for (std::int32_t index = 0; index < 10; ++index) {
        SavedPhysicalRecord record;
        if (LoadSavedRecordFile(std::format(L"{}\\save.dat", kSavedPaths[index].text), record) == 0
            || record.inputs04[2] != account) continue;
        for (const auto* const name : {L"save.dat", L"mail.dat", L"guildmail.dat"}) {
            const auto path = std::format(L"{}\\{}", kSavedPaths[index].text, name);
            static_cast<void>(::DeleteFileW(path.c_str()));
        }
    }
    const auto directory = MakeSavedAccountDirectory(account);
    for (const auto* const name : {L"save.dat", L"mail.dat", L"guildmail.dat"}) {
        const auto path = std::format(L"{}\\{}", directory, name);
        static_cast<void>(::DeleteFileW(path.c_str()));
    }
    saved.credentialsDirty[physicalSlot] = false;
}

// 存档无参调用适配；原4A4210不读取参数，共用窗口侧真实实现。
static std::int32_t ReturnOne_4A4210() noexcept
{
    return cg::ui::detail::WindowRuntime_ReturnOne(0);
}

// 原 sub_5204C0@[0x5204C0,0x520502)：从记录恢复音频设置。
static void RestoreAudioSettings_5204C0(
    const SavedPhysicalRecord& current)
{
    cg::platform::gUseStereo =
        static_cast<std::int32_t>(current.stereo9D);
    cg::platform::gEffectVolume =
        static_cast<std::int32_t>(current.effect9E);
    cg::platform::gMusicVolume =
        static_cast<std::int32_t>(current.music9F);

    for (std::int32_t index = 0; index < 16; ++index) {
        const std::uint8_t value = current.frequenciesA0[index];
        cg::platform::gBgmFrequencySelectionPrefix[index] = value;
    }
}

// 原 sub_5205E0@[0x5205E0,0x52063B)：从记录恢复六项标量设置。
static void RestoreSavedScalarSettings_5205E0(
    const SavedPhysicalRecord& current)
{
    cg::platform::gNativeCursorEnabled_D67AE4 =
        static_cast<std::uint32_t>(current.cursorB0);
    cg::platform::gChatTextSizeMode_73ECBC =
        static_cast<std::int32_t>(current.chatSizeB1);
    cg::platform::gInvertItemSplitModifier_D67AE8 =
        static_cast<std::uint32_t>(current.split312);
    cg::platform::gActorOverheadTextMode_5F974C =
        static_cast<std::int16_t>(current.overhead314);
    cg::platform::gScanlineSyncMode =
        static_cast<std::uint16_t>(current.scanline31A);
    cg::platform::gValueD68858 =
        static_cast<std::uint32_t>(current.value31B);
}

// 原 sub_520690@[0x520690,0x5206EE)：恢复 24 项保存输入文本。
static std::int32_t RestoreSavedInputContexts_520690(session::ClientSession& session, const SavedPhysicalRecord& current)
{
    auto& inputs = session.UiFrame().native.inputs;
    for (std::size_t i = 0; i < current.presetsB2.size(); ++i) {
        auto& context = inputs.hotkeys[i];
        context.setText(current.presetsB2[i]);
        context.totalByteLength = static_cast<std::int32_t>(context.text.size());
        context.caretByteOffset = context.totalByteLength;
    }
    return 0;
}

std::int32_t RestoreSessionSavedInputContexts(session::ClientSession& session)
{
    return RestoreSavedInputContexts_520690(session, session.SavedLogin().data->current);
}

// 原 sub_520700@[0x520700,0x520712)：从记录恢复单字节状态。
static void RestoreSavedByteState_520700(
    const SavedPhysicalRecord& current)
{
    const std::uint32_t value =
        static_cast<std::uint32_t>(current.sort313);
    cg::platform::gContactSortMode_D67CD0 = value;
}

// 原 sub_520730@[0x520730,0x520744)：从当前记录恢复条件式单字节值。
static void RestoreCurrentSavedValue_520730(const SavedPhysicalRecord& current)
{
    const std::uint8_t value = current.value315;
    if (value != 0) {
        cg::platform::gValue553438 = static_cast<std::int32_t>(value);
    }
}

static bool gSharedPreferencesRestored = false;

// 只有本客户端生成的共享记录使用此字节。旧共享文件为零，沿用原头顶文字模式。
enum SharedMapNameFlag : std::uint8_t {
    SharedMapName_Player = 1, SharedMapName_Npc = 2, SharedMapName_Other = 4,
    SharedMapName_OtherConfigured = 0x40, SharedMapName_Configured = 0x80
};

static void LoadSharedClientPreferences(SavedPhysicalRecord& current)
{
    const auto path = std::format(L"{}\\shared-settings.dat", platform::gDataPath);
    std::FILE* const file = _wfopen(path.c_str(), L"rb");
    if (file == nullptr) {
        if (errno != ENOENT) m_log_iw(L"无法读取进程共享设置，沿用启动记录，错误 %d。", errno);
        return;
    }
    std::array<std::uint8_t, sizeof(SavedDiskRecord) + 2> encoded {};
    const std::size_t bytes = std::fread(encoded.data(), 1, encoded.size(), file);
    const bool failed = std::ferror(file) != 0;
    std::fclose(file);
    if (failed || bytes != sizeof(SavedDiskRecord) + 1) {
        m_log_iw(L"进程共享设置读取失败或长度不符，沿用启动记录。");
        return;
    }
    SavedDiskRecord disk {};
    std::int32_t decodedBytes = 0;
    DecodeLegacyBytes_52D460(encoded.data(), static_cast<std::int32_t>(bytes),
        0, reinterpret_cast<std::uint8_t*>(&disk), &decodedBytes);
    if (decodedBytes != static_cast<std::int32_t>(sizeof(SavedDiskRecord)) || disk.version != 0x7002) {
        m_log_iw(L"进程共享设置版本不符，沿用启动记录。");
        return;
    }
    DecodeSavedRecord(current, disk, sizeof(disk));
}

static void SaveSharedClientPreferences()
{
    // 不从会话当前记录复制，避免把凭据、快捷正文或角色内容写进共享文件。
    auto record = MakeDefaultSavedRecord();
    record.cursorB0 = static_cast<std::uint8_t>(platform::gNativeCursorEnabled_D67AE4);
    record.chatSizeB1 = static_cast<std::uint8_t>(platform::gChatTextSizeMode_73ECBC);
    record.split312 = static_cast<std::uint8_t>(platform::gInvertItemSplitModifier_D67AE8);
    record.overhead314 = static_cast<std::uint8_t>(platform::gActorOverheadTextMode_5F974C);
    record.value31B = static_cast<std::uint8_t>(platform::gValueD68858);
    record.sort313 = static_cast<std::uint8_t>(platform::gContactSortMode_D67CD0);
    record.value315 = static_cast<std::uint8_t>(platform::gValue553438);
    record.display30A[2] = static_cast<std::uint8_t>(platform::gValue55463C);
    record.display30A[6] = static_cast<std::uint8_t>(platform::gChatNotificationSoundEnabled_554644);
    auto disk = EncodeSavedRecord(record, false);
    disk.reserved31C[0] = SharedMapName_Configured | SharedMapName_OtherConfigured
        | (platform::gShowMapPlayerNames ? SharedMapName_Player : 0)
        | (platform::gShowMapNpcNames ? SharedMapName_Npc : 0)
        | (platform::gShowMapOtherNames ? SharedMapName_Other : 0);
    std::array<std::uint8_t, sizeof(SavedDiskRecord) + 1> encoded {};
    std::int32_t encodedBytes = 0;
    EncodeLegacyBytes_52D310(reinterpret_cast<std::uint8_t*>(&disk), static_cast<std::int32_t>(sizeof(disk)), 0,
        encoded.data(), &encodedBytes, static_cast<std::int32_t>(encoded.size()));
    std::error_code error;
    static_cast<void>(std::filesystem::create_directories(std::filesystem::path(platform::gDataPath), error));
    if (error) {
        m_log_iw(L"无法创建进程共享设置目录，错误 %d。", error.value());
        return;
    }
    const auto path = std::format(L"{}\\shared-settings.dat", platform::gDataPath);
    std::FILE* const file = _wfopen(path.c_str(), L"wb");
    if (file == nullptr) {
        m_log_iw(L"无法保存进程共享设置，错误 %d。", errno);
        return;
    }
    const std::size_t written = std::fwrite(encoded.data(), 1, static_cast<std::size_t>(encodedBytes), file);
    const int closed = std::fclose(file);
    if (written != static_cast<std::size_t>(encodedBytes) || closed != 0) {
        m_log_iw(L"进程共享设置写入失败。");
    }
}

// 原函数：0x005201B0。
std::int32_t RestoreCurrentSavedState_5201B0(session::ClientSession& session)
{
    if (ReturnOne_4A4210() == 0) {
        return 0;
    }

    auto& current = session.SavedLogin().data->current;
    if (!gSharedPreferencesRestored) {
        auto shared = current;
        shared.reserved31C[0] = 0; // 角色存档同偏移为原始字节，仅共享文件可提供扩展开关。
        LoadSharedClientPreferences(shared);
        const auto names = shared.reserved31C[0];
        const bool configured = (names & SharedMapName_Configured) != 0;
        platform::gShowMapPlayerNames = configured ? (names & SharedMapName_Player) != 0 : shared.overhead314 == 1;
        platform::gShowMapNpcNames = configured ? (names & SharedMapName_Npc) != 0 : shared.overhead314 > 0;
        platform::gShowMapOtherNames = (names & SharedMapName_OtherConfigured) != 0
            ? (names & SharedMapName_Other) != 0 : shared.overhead314 > 0;
        RestoreAudioSettings_5204C0(shared);
        (void)RestoreSavedScalarSettings_5205E0(shared);
        RestoreSavedByteState_520700(shared);
        RestoreCurrentSavedValue_520730(shared);
        platform::gValue55463C = shared.display30A[2];
        platform::gChatNotificationSoundEnabled_554644 = shared.display30A[6];
        gSharedPreferencesRestored = true;
    }
    (void)RestoreSavedInputContexts_520690(session, current);
    return 1;
}

// 原函数：0x00533300。
std::int32_t InitializeSavedState_533300(session::ClientSession& session)
{
    auto& saved = *session.SavedLogin().data;
    // 返回入口会重读磁盘；仅保留自动登录槽的两个内存字段，不将密码写入存档。
    const std::int32_t cachedPhysicalSlot = saved.autoLoginCachedPhysicalSlot;
    std::array<std::wstring, 2> cachedCredentials;
    if (cachedPhysicalSlot != -1) {
        cachedCredentials[0] = saved.records[cachedPhysicalSlot].inputs04[1];
        cachedCredentials[1] = saved.records[cachedPhysicalSlot].inputs04[2];
    }
    ResetSavedState_533360(session);
    const std::int32_t location = ProbeSavedStateLocation_5333D0();
    if (location == 0) {
        (void)RebuildSavedSlotMap_533470(session);
    } else if (location == 1) {
        MigrateLegacySavedFiles_533530();
        (void)RebuildSavedSlotMap_533470(session);
    } else if (location == 2) {
        (void)WriteDefaultSavedFile_532FC0(L"data\\0\\save.dat");
        (void)RebuildSavedSlotMap_533470(session);
    }

    if (cachedPhysicalSlot != -1) {
        saved.records[cachedPhysicalSlot].inputs04[1] = cachedCredentials[0];
        saved.records[cachedPhysicalSlot].inputs04[2] = cachedCredentials[1];
    }
    if (cachedPhysicalSlot == -1) SelectRecentAccount(session);
    const std::int32_t physicalSlot =
        saved.logicalToPhysical[session.SavedLogin().selectedSlot];
    if (physicalSlot < 0 || physicalSlot >= 10) { return 0; }
    saved.current = saved.records[physicalSlot];
    return 1;
}

// 原 [0x520510,0x520545)：四项显示状态交错读写当前保存记录。
void CaptureCharacterDisplaySettings_520510(session::ClientSession& session, const std::int32_t selected)
{
    auto& chatDisplay = session.WorldScene().chatDisplay;
    auto& inputs = session.UiFrame().native.inputs;
    if (selected < 0 || selected >= 2) { return; }
    auto& current = session.SavedLogin().data->current;
    const volatile std::int32_t& color =
        inputs.chat.color;
    const volatile std::int32_t& first = cg::platform::gValue55463C;
    const volatile std::int32_t& second = chatDisplay.range;
    const volatile std::int32_t& third = cg::platform::gChatNotificationSoundEnabled_554644;
    const std::uint8_t colorByte = static_cast<std::uint8_t>(color);
    const std::uint8_t firstByte = static_cast<std::uint8_t>(first);
    current.display30A[0 + selected] = colorByte;
    const std::uint8_t secondByte = static_cast<std::uint8_t>(second);
    current.display30A[2 + selected] = firstByte;
    const std::uint8_t thirdByte = static_cast<std::uint8_t>(third);
    current.display30A[4 + selected] = secondByte;
    current.display30A[6 + selected] = thirdByte;
}

// 原 [0x520550,0x52058D)：按两组读取、零扩展并发布四项显示状态。
void RestoreCharacterDisplaySettings_520550(session::ClientSession& session, const std::int32_t selected)
{
    auto& chatDisplay = session.WorldScene().chatDisplay;
    auto& inputs = session.UiFrame().native.inputs;
    if (selected < 0 || selected >= 2) { return; }
    auto& current = session.SavedLogin().data->current;
    const std::int32_t color = current.display30A[0 + selected];
    inputs.chat.color = color;
    const std::int32_t second = current.display30A[4 + selected];
    chatDisplay.range = second;
}

// 原 [0x520750,0x520764)：只存 BGM 目标低 W16。
void CaptureCharacterBgmTarget_520750(session::ClientSession& session, const std::int32_t selected)
{
    if (selected < 0 || selected >= 2) { return; }
    auto& current = session.SavedLogin().data->current;
    const std::uint16_t target =
        static_cast<std::uint16_t>(session.Audio().bgmTarget);
    current.bgm316[selected] = target;
}

// 原 [0x520770,0x520784)：从当前记录的 W16 零扩展恢复同一 BGM 目标。
void RestoreCharacterBgmTarget_520770(session::ClientSession& session, const std::int32_t selected)
{
    if (selected < 0 || selected >= 2) { return; }
    auto& current = session.SavedLogin().data->current;
    std::uint16_t target;
    target = current.bgm316[selected];
    session.Audio().bgmTarget = target;
}

// 原 sub_520470@[0x520470,0x5204BF)：将音频设置写入当前保存记录。
void CaptureAudioPreferences_520470(session::ClientSession& session)
{
    auto& current = session.SavedLogin().data->current;
    const std::uint8_t stereo =
        static_cast<std::uint8_t>(cg::platform::gUseStereo);
    const std::uint8_t effect =
        static_cast<std::uint8_t>(cg::platform::gEffectVolume);
    const std::uint8_t music =
        static_cast<std::uint8_t>(cg::platform::gMusicVolume);
    current.stereo9D = stereo;
    current.effect9E = effect;
    current.music9F = music;
    current.frequenciesA0 = std::to_array(cg::platform::gBgmFrequencySelectionPrefix);
}

// 原 sub_520590@[0x520590,0x5205D5)：将六项标量低字节写入当前记录。
void CaptureClientPreferenceBytes_520590(session::ClientSession& session)
{
    auto& current = session.SavedLogin().data->current;
    const std::uint8_t show =
        static_cast<std::uint8_t>(cg::platform::gNativeCursorEnabled_D67AE4);
    const std::uint8_t value73ECBC =
        static_cast<std::uint8_t>(cg::platform::gChatTextSizeMode_73ECBC);
    const std::uint8_t valueD67AE8 =
        static_cast<std::uint8_t>(cg::platform::gInvertItemSplitModifier_D67AE8);
    current.cursorB0 = show;
    const std::uint8_t value5F974C =
        static_cast<std::uint8_t>(cg::platform::gActorOverheadTextMode_5F974C);
    current.chatSizeB1 = value73ECBC;
    const std::uint8_t scanlineSyncMode =
        static_cast<std::uint8_t>(cg::platform::gScanlineSyncMode);
    current.split312 = valueD67AE8;
    const std::uint8_t valueD68858 =
        static_cast<std::uint8_t>(cg::platform::gValueD68858);
    current.overhead314 = value5F974C;
    current.scanline31A = scanlineSyncMode;
    current.value31B = valueD68858;
}

// 原 sub_520640@[0x520640,0x520681)：保存 24 个输入上下文的零结尾文本。
void CapturePresetChatTexts_520640(session::ClientSession& session)
{
    auto& inputs = session.UiFrame().native.inputs;
    std::array<std::wstring, 24> texts;
    for (std::size_t i = 0; i < texts.size(); ++i) {
        texts[i] = cg::input::ContextText(inputs.hotkeys[i]);
        const auto bytes = cg::text::ToGbk(texts[i]).size();
        if (bytes >= 0x19) {
            throw cg::text::GbkStorageError(122, std::system_category(), "快捷文字超过原存档字段容量");
        }
    }
    session.SavedLogin().data->current.presetsB2 = std::move(texts);
}

// 原 sub_5206F0@[0x5206F0,0x5206FB)：保存单字节状态。
void CaptureContactSortMode_5206F0(session::ClientSession& session)
{
    const std::uint8_t value =
        static_cast<std::uint8_t>(cg::platform::gContactSortMode_D67CD0);
    auto& current = session.SavedLogin().data->current;
    current.sort313 = value;
}

// 原 sub_520720@[0x520720,0x52072B)：保存 +0x315 的低字节。
void Sub_520720(session::ClientSession& session)
{
    const std::uint8_t value =
        static_cast<std::uint8_t>(cg::platform::gValue553438);
    auto& current = session.SavedLogin().data->current;
    current.value315 = value;
}

// 原 [0x520160,0x5201A8)：各保存叶按序执行，末尾透传持久化返回。
std::int32_t SaveCurrentClientPreferences_520160(network::CgConnection& connection)
try {
    const volatile std::int16_t& selectedCharacter =
        connection.LoginRequests().selectedCharacterIndex;
    CaptureAudioPreferences_520470(connection.Owner());
    CaptureClientPreferenceBytes_520590(connection.Owner());

    const std::int32_t ignoredSelected = selectedCharacter;
    static_cast<void>(ignoredSelected);
    cg::core::NullSub_509080();

    const std::int32_t selectedForDisplay = selectedCharacter;
    CaptureCharacterDisplaySettings_520510(connection.Owner(), selectedForDisplay);
    CapturePresetChatTexts_520640(connection.Owner());
    CaptureContactSortMode_5206F0(connection.Owner());

    const std::int32_t selectedForAudio = selectedCharacter;
    CaptureCharacterBgmTarget_520750(connection.Owner(), selectedForAudio);
    Sub_520720(connection.Owner());
    return SaveCurrentLoginRecord_520200(connection.Owner());
}
catch (const cg::text::GbkStorageError&) {
    m_log_iw(L"快捷文字无法按GBK保存，或已超出存档容量。");
    return -1;
}

// 原函数：0x00520200。
std::int32_t SaveCurrentLoginRecord_520200(session::ClientSession& session)
{
    SaveSharedClientPreferences();
    return PersistCurrentSavedRecord_520200(session);
}

std::int32_t ReadNewSavedPhysicalSlot105C368(session::ClientSession& session)
{
    return session.SavedLogin().data->newPhysical;
}

std::int32_t ReadMappedSavedPhysicalSlot105C36C(
    session::ClientSession& session,
    const std::int32_t index)
{
    if (index < 0 || index >= 10) { return -1; }
    return session.SavedLogin().data->logicalToPhysical[index];
}

const wchar_t* ReadSelectedSavedDirectory(session::ClientSession& session)
{
    return session.SavedLogin().data->boundAccountDirectory.c_str();
}

bool BindSessionSavedAccount(session::ClientSession& session)
{
    auto& saved = *session.SavedLogin().data;
    const auto& request = session.Connection().LoginRequests();
    const auto directory = MakeSavedAccountDirectory(request.account);
    const bool changed = directory != saved.boundAccountDirectory;
    saved.boundAccountDirectory = directory;
    if (saved.boundAccountDirectory.empty()) return changed;
    static_cast<void>(PrepareSavedAccountDirectory(request.account, saved.boundAccountDirectory));
    auto current = saved.current;
    const auto path = std::format(L"{}\\save.dat", saved.boundAccountDirectory);
    if (LoadSavedRecordFile(path, current) != 0) {
        current.inputs04 = saved.current.inputs04;
        saved.current = std::move(current);
    }
    saved.current.inputs04[1] = request.password;
    saved.current.inputs04[2] = request.account;
    StoreCurrentRecordToSelectedPhysical_533700(session);
    static_cast<void>(RestoreSessionSavedInputContexts(session));
    return changed;
}

// 原函数：0x005336D0。
void LoadSelectedLoginRecord_5336D0(session::ClientSession& session)
{
    LoadSelectedPhysicalRecord_5336D0(session);
}

// 原函数：0x00533860。
void DeleteSavedAccountFiles_533860(
    session::ClientSession& session, const std::int32_t physicalSlot)
{
    DeleteSavedFiles_533860(session, physicalSlot);
}

void RestoreCapability4CurrentSavedRecord(session::ClientSession& session)
{
    auto& current = session.SavedLogin().data->current;
    (void)RestoreSavedInputContexts_520690(session, current);
}

void CacheAutoLoginInputValues(
    session::ClientSession& session, const std::wstring_view account, const std::wstring_view password)
{
    const std::int32_t selected = session.SavedLogin().selectedSlot;
    if (selected < 0 || selected >= 10) { return; }
    WriteSavedPassword_5335B0(session, password, selected);
    WriteSavedAccount_533640(session, account, selected);
    GetCurrentSavedInputValueFF494F(session) = password;
    GetCurrentSavedInputValueFF4982(session) = account;
    session.SavedLogin().data->autoLoginCachedPhysicalSlot = session.SavedLogin().data->logicalToPhysical[selected];
}

std::wstring& GetCurrentSavedInputValueFF494F(session::ClientSession& session)
{
    return session.SavedLogin().data->current.inputs04[1];
}

std::wstring& GetCurrentSavedInputValueFF4982(session::ClientSession& session)
{
    return session.SavedLogin().data->current.inputs04[2];
}

std::wstring& GetCurrentSavedStallNameFF4D18(session::ClientSession& session)
{
    return session.SavedLogin().data->current.stallName400;
}

std::wstring& GetCurrentSavedStallDescriptionFF4D28(session::ClientSession& session)
{
    return session.SavedLogin().data->current.stallDescription410;
}

// 原函数：0x00533570。
void Sub_533570(
    session::ClientSession& session, const std::wstring_view source, const std::int32_t logicalSlot)
{
    if (logicalSlot < 0 || logicalSlot >= 10) { return; }
    const std::int32_t physicalSlot = session.SavedLogin().data->logicalToPhysical[logicalSlot];
    if (physicalSlot < 0 || physicalSlot >= 10) { return; }
    if (cg::text::ToGbk(source).size() >= 51) {
        throw cg::text::GbkStorageError(122, std::system_category(), "文字超过登录GBK字段容量");
    }
    auto& saved = *session.SavedLogin().data;
    if (saved.records[physicalSlot].inputs04[0] != source) saved.credentialsDirty[physicalSlot] = true;
    saved.records[physicalSlot].inputs04[0] = source;
}

// 原函数：0x005335B0。
void WriteSavedPassword_5335B0(
    session::ClientSession& session, const std::wstring_view source, const std::int32_t logicalSlot)
{
    if (logicalSlot < 0 || logicalSlot >= 10) { return; }
    const std::int32_t physicalSlot = session.SavedLogin().data->logicalToPhysical[logicalSlot];
    if (physicalSlot < 0 || physicalSlot >= 10) { return; }
    if (cg::text::ToGbk(source).size() >= 51) {
        throw cg::text::GbkStorageError(122, std::system_category(), "文字超过登录GBK字段容量");
    }
    auto& saved = *session.SavedLogin().data;
    if (saved.records[physicalSlot].inputs04[1] != source) saved.credentialsDirty[physicalSlot] = true;
    saved.records[physicalSlot].inputs04[1] = source;
}

// 原函数：0x00533640。
void WriteSavedAccount_533640(
    session::ClientSession& session, const std::wstring_view source, const std::int32_t logicalSlot)
{
    if (logicalSlot < 0 || logicalSlot >= 10) { return; }
    const std::int32_t physicalSlot = session.SavedLogin().data->logicalToPhysical[logicalSlot];
    if (physicalSlot < 0 || physicalSlot >= 10) { return; }
    if (cg::text::ToGbk(source).size() >= 51) {
        throw cg::text::GbkStorageError(122, std::system_category(), "文字超过登录GBK字段容量");
    }
    auto& saved = *session.SavedLogin().data;
    if (saved.records[physicalSlot].inputs04[2] != source) saved.credentialsDirty[physicalSlot] = true;
    saved.records[physicalSlot].inputs04[2] = source;
}

// 原函数：0x005335F0。
std::wstring& ReadSavedPassword_5335F0(
    session::ClientSession& session, std::wstring& output, const std::int32_t logicalSlot)
{
    output.clear();
    if (logicalSlot < 0 || logicalSlot >= 10) { return output; }
    const std::int32_t physicalSlot = session.SavedLogin().data->logicalToPhysical[logicalSlot];
    if (physicalSlot < 0 || physicalSlot >= 10) { return output; }
    output = session.SavedLogin().data->records[physicalSlot].inputs04[1];
    return output;
}

// 原函数：0x00533680。
std::wstring& ReadSavedAccount_533680(
    session::ClientSession& session, std::wstring& output, const std::int32_t logicalSlot)
{
    output.clear();
    if (logicalSlot < 0 || logicalSlot >= 10) { return output; }
    const std::int32_t physicalSlot = session.SavedLogin().data->logicalToPhysical[logicalSlot];
    if (physicalSlot < 0 || physicalSlot >= 10) { return output; }
    output = session.SavedLogin().data->records[physicalSlot].inputs04[2];
    return output;
}

} // namespace cg::login::detail

namespace cg::login {

SavedLoginRuntimeState::SavedLoginRuntimeState()
    : data(std::make_unique<detail::SavedStateStorage>()) {}

SavedLoginRuntimeState::~SavedLoginRuntimeState() = default;

} // namespace cg::login

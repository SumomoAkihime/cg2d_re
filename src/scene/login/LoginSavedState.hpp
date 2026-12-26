#pragma once
#include <string>
#include <string_view>

#include <cstdint>

namespace cg::network { class CgConnection; }
namespace cg::session { class ClientSession; }

namespace cg::login::detail {

// 原 sub_52D310@[0x52D310,0x52D457)：编码旧保存数据字节流。
void EncodeLegacyBytes_52D310(
    std::uint8_t* const source,
    const std::int32_t sourceBytes,
    const std::int32_t mode,
    std::uint8_t* const destination,
    std::int32_t* const encodedBytes,
    const std::int32_t destinationCapacity);

// 原 sub_52D460@[0x52D460,0x52D569)：解码旧保存数据字节流。
void DecodeLegacyBytes_52D460(
    const std::uint8_t* const source,
    const std::int32_t sourceBytes,
    const std::int32_t mode,
    std::uint8_t* const destination,
    std::int32_t* const decodedBytes);

// 原函数：0x005201B0。
std::int32_t RestoreCurrentSavedState_5201B0(session::ClientSession& session);
// NSM01：后建会话只恢复自身快捷正文，不覆盖进程共享音量或其他偏好。
std::int32_t RestoreSessionSavedInputContexts(session::ClientSession& session);

// 原函数：0x00533300。
std::int32_t InitializeSavedState_533300(session::ClientSession& session);

// 原 [0x520510,0x520545)：四项显示状态交错读写当前保存记录。
void CaptureCharacterDisplaySettings_520510(session::ClientSession& session, const std::int32_t selected);

// 原 [0x520550,0x52058D)：按两组读取、零扩展并发布四项显示状态。
void RestoreCharacterDisplaySettings_520550(session::ClientSession& session, const std::int32_t selected);

// 原 [0x520750,0x520764)：只存 BGM 目标低 W16。
void CaptureCharacterBgmTarget_520750(session::ClientSession& session, const std::int32_t selected);

// 原 [0x520770,0x520784)：从当前记录的 W16 零扩展恢复同一 BGM 目标。
void RestoreCharacterBgmTarget_520770(session::ClientSession& session, const std::int32_t selected);

// 原 sub_520470@[0x520470,0x5204BF)：将音频设置写入当前保存记录。
void CaptureAudioPreferences_520470(session::ClientSession& session);

// 原 sub_520590@[0x520590,0x5205D5)：将六项标量低字节写入当前记录。
void CaptureClientPreferenceBytes_520590(session::ClientSession& session);

// 原 sub_520640@[0x520640,0x520681)：保存 24 个输入上下文的零结尾文本。
void CapturePresetChatTexts_520640(session::ClientSession& session);

// 原 sub_5206F0@[0x5206F0,0x5206FB)：保存单字节状态。
void CaptureContactSortMode_5206F0(session::ClientSession& session);

// 原 sub_520720@[0x520720,0x52072B)：保存 +0x315 的低字节。
void Sub_520720(session::ClientSession& session);

// 原 [0x520160,0x5201A8)：各保存叶按序执行，末尾透传持久化返回。
std::int32_t SaveCurrentClientPreferences_520160(network::CgConnection& connection);

// 原函数：0x00520200。
std::int32_t SaveCurrentLoginRecord_520200(session::ClientSession& session);

std::int32_t ReadNewSavedPhysicalSlot105C368(session::ClientSession& session);

std::int32_t ReadMappedSavedPhysicalSlot105C36C(
    session::ClientSession& session,
    const std::int32_t index);

// 已绑定角色所属账号的稳定目录；尚未进入角色为空，不随登录选择槽改变。
const wchar_t* ReadSelectedSavedDirectory(session::ClientSession& session);
// NSM01：只编码账号协议字节；不读取会话或凭据密码。
std::wstring EncodeSavedAccountName(std::wstring_view account);
std::wstring MakeSavedAccountDirectory(std::wstring_view account);
bool PrepareSavedAccountDirectory(std::wstring_view account, const std::wstring& directory);
// 场景5绑定实际账号；只返回路径是否变化，不表示文件或登录成功。
bool BindSessionSavedAccount(session::ClientSession& session);

// 原函数：0x005336D0。
void LoadSelectedLoginRecord_5336D0(session::ClientSession& session);

// 原函数：0x00533860。
void DeleteSavedAccountFiles_533860(session::ClientSession& session, const std::int32_t physicalSlot);

void RestoreCapability4CurrentSavedRecord(session::ClientSession& session);

// ALM02：参数已按50字节验证；同步当前记录和选中账号槽，仅写内存，供返回登录界面使用。
void CacheAutoLoginInputValues(session::ClientSession& session, std::wstring_view account, std::wstring_view password);

// 当前记录的密码／账号缓存；分别对应FF494F／FF4982。
std::wstring& GetCurrentSavedInputValueFF494F(session::ClientSession& session);

std::wstring& GetCurrentSavedInputValueFF4982(session::ClientSession& session);

std::wstring& GetCurrentSavedStallNameFF4D18(session::ClientSession& session);

std::wstring& GetCurrentSavedStallDescriptionFF4D28(session::ClientSession& session);

// 原函数：0x00533570。
void Sub_533570(
    session::ClientSession& session,
    std::wstring_view source,
    const std::int32_t logicalSlot);

// 原函数：0x005335B0。
void WriteSavedPassword_5335B0(
    session::ClientSession& session,
    std::wstring_view source,
    const std::int32_t logicalSlot);

// 原函数：0x00533640。
void WriteSavedAccount_533640(
    session::ClientSession& session,
    std::wstring_view source,
    const std::int32_t logicalSlot);

// 原函数：0x005335F0。
std::wstring& ReadSavedPassword_5335F0(
    session::ClientSession& session,
    std::wstring& output,
    const std::int32_t logicalSlot);

// 原函数：0x00533680。
std::wstring& ReadSavedAccount_533680(
    session::ClientSession& session,
    std::wstring& output,
    const std::int32_t logicalSlot);

// 只在玩家手工登录获得成功回包后提交历史和最近账号。
void RememberSuccessfulAccount(session::ClientSession& session, std::wstring_view account);

} // namespace cg::login::detail

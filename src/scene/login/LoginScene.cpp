#include "cg/network/CgConnection.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/render/Font.hpp"
#include "version.h"
#include "cg/scene/login/LoginScene.hpp"
#include <string>
#include "cg/text/Encoding.hpp"

#include "LoginSceneDependencies.hpp"
#include "LoginSceneState.hpp"
#include "LoginSavedState.hpp"
#include "../character_select/CharacterSelectSceneState.hpp"

#include "cg/scene/login/LoginInput.hpp"
#include "cg/scene/login/LoginMessage.hpp"
#include "cg/scene/login/LoginRequest.hpp"
#include "cg/scene/login/LoginState.hpp"
#include "cg/render/Palette.hpp"
#include "cg/network/NetworkRuntime.hpp"
#include "cg/platform/LegacyModuleDigest.hpp"
#include "cg/platform/LegacyWindow.hpp"
#include "cg/platform/platformTool.hpp"
#include "cg/render/RendererResources.hpp"
#include "cg/world/SceneState.hpp"

#include <Windows.h>
#include <shellapi.h>

#include <array>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib> // 原CRT接口：0x0053C649；原参数／返回合同由直接调用承接。
#include <cstdio> // 原格式化／扫描接口：0x0053B304；直接沿MSVC CRT。
#include <format>

#include "cg/core/vm.h"

namespace cg::login {

static constexpr wchar_t kVersion[] = CG_CLIENT_VERSION_W;

std::int32_t DrawClientVersion(
    const std::int16_t preferredX, const std::int16_t y, const std::int8_t color)
{
    const auto x = static_cast<std::int16_t>(std::clamp(
        620 - render::TextMeasure(kVersion, 0), 0, static_cast<int>(preferredX)));
    return render::DrawText3_456560(x, y, 0, color, kVersion, 0);
}
// 原 0x55C62C「無法連上伺服器。 」正文 17 字节；字符串字面量隐式追加 NUL。
static constexpr wchar_t kCannotConnect[] =
    L"无法连上伺服器。 ";
// 原 0x55C6E4「此帳號已在線上」正文 14 字节；字符串字面量隐式追加 NUL。
static constexpr wchar_t kAlreadyOnline[] =
    L"此帐号已在线上";
// 原 0x55C6A4「目前停權中」正文 10 字节；字符串字面量隐式追加 NUL。
static constexpr wchar_t kSuspended[] =
    L"目前停权中";
static constexpr wchar_t kMultiline[] = L"Multiline";
// 原 0x55C71C「--->請速回 SOFTSTAR 網站」正文 24 字节；字符串字面量隐式追加 NUL。
static constexpr wchar_t kAccountHelp4[] =
    L"";
// 原 0x55C700「--->註冊新帳號並移轉舊帳號」正文 26 字节；字符串字面量隐式追加 NUL。
static constexpr wchar_t kAccountHelp5[] =
    L"";

// 与角色选择及登录输入按钮共用同一七W32布局。
using LoginUiRecord = cg::ui::UiControlRecord;

static const LoginUiRecord gSwitchSceneUi {
    {540, 360, 64, 16}, 245045, 245047, 245046,
};
static const LoginUiRecord gCloseUi {
    {540, 392, 64, 16}, 245153, 245155, 245154,
};
static const LoginUiRecord gPreviousPageUi {
    {130, 310, 16, 16}, 243030, 243032, 243031,
};
static const LoginUiRecord gNextPageUi {
    {254, 310, 16, 16}, 243033, 243035, 243034,
};

// 原 0x55C038 只有前 25 项是星系，保留原位置和重叠顺序。
static constexpr std::array<ui::UiControlBounds, VisibleServerGroups> kGroupBounds {{
    {209, 108, 98, 34},
    {209, 236, 98, 34},
    {209, 172, 98, 34},
    {209, 204, 98, 34},
    {209, 140, 98, 34},
    {209, 268, 98, 34},
    {109, 204, 98, 34},
    {109, 172, 98, 34},
    {109, 108, 98, 34},
    {109, 300, 98, 34},
    {109, 268, 98, 34},
    {109, 300, 98, 34},
    {224, 338, 98, 34},
    {209, 268, 92, 34},
    {124, 338, 98, 34},
    {109, 108, 98, 34},
    {109, 172, 98, 34},
    {109, 108, 98, 34},
    {109, 204, 98, 34},
    {109, 236, 98, 34},
    {109, 268, 98, 34},
    {109, 140, 98, 34},
    {109, 108, 98, 34},
    {109, 204, 98, 34},
    {109, 236, 98, 34},
}};

static constexpr LoginUiRecord kBackToGroups { // 原 0x55C2F8。
    {168, 338, 92, 34}, 0x3BD35, 0x3BD37, 0x3BD36,
};

static LoginUiRecord GroupControl(std::int32_t id, const LoginServerGroup& group)
{
    return {kGroupBounds[id], group.graphic.normal, group.graphic.hover, group.graphic.hover};
}

static void SelectServerGroup(network::CgConnection& connection, std::int32_t id, std::int32_t offset = 0)
{
    auto& request = connection.LoginRequests();
    request.selectedLoginServerGroup = id;
    request.serverPage = offset / ServersPerPage;
    request.serverHighlight = offset % ServersPerPage;
    auto& controls = connection.LoginSceneUi().serverUi;
    controls = {};
    if (id < 0 || id >= VisibleServerGroups) return;

    // 两页共用原两列五行的矩形，空槽保留原位，不生成控件。
    for (std::int32_t line = 0; line < ServersPerGroup; ++line) {
        const auto& record = gLoginServerRecords_D69798[id * ServersPerGroup + line];
        if (!record.available) continue;
        const auto slot = line % ServersPerPage;
        const ui::UiControlBounds bounds {109 + 100 * (slot / 5), 108 + 32 * (slot % 5), 98, 34};
        controls[line] = {bounds, record.graphic.normal, record.graphic.hover, record.graphic.hover};
    }
}

void SynchronizeLoginServerSelection(network::CgConnection& connection)
{
    const auto index = connection.LoginRequests().selectedServerIndex;
    // 保留请求的原索引，未配置目标由连接流程报告失败，不替选其他线路。
    if (!IsLoginServerAvailable(index)) {
        SelectServerGroup(connection, -1);
        return;
    }
    SelectServerGroup(connection, index / ServersPerGroup, index % ServersPerGroup);
}

static void CopyText(std::wstring& destination, std::wstring_view source)
{
    destination = source;
}

static void IncrementSceneState(session::ClientSession& session)
{
    ++session.WorldScene().sceneState;
}

static void CopyAccountHelpLines(network::CgConnection& connection)
{
    auto& messageLines = connection.LoginMessages().lines;
    CopyText(messageLines[3], L"您可能遇到以下情形之一：" /* 原 0x55C798「您可能遇到以下 3 種情形之一：」正文 29 字节；字符串字面量隐式追加 NUL。 */);
    CopyText(messageLines[4], L"1.密码错误，请查明后重新输入" /* 原 0x55C778「1.密碼錯誤，請查明後重新輸入」正文 28 字节；字符串字面量隐式追加 NUL。 */);
    CopyText(messageLines[5], L"2.角色已经在线或者卡号" /* 原 0x55C754「2.未儲值，請至 SOFTSTAR 網站儲值」正文 32 字节；字符串字面量隐式追加 NUL。 */);
    // CopyText(messageLines[6], L"3.卡号" /* 原 0x55C738「3.新會員系統中查無此帳號」正文 24 字节；字符串字面量隐式追加 NUL。 */);
}

static void DrawCategoryControls(network::CgConnection& connection)
{
    const auto id = connection.LoginRequests().selectedLoginServerGroup;
    if (id >= 0) {
        if (id < VisibleServerGroups) {
            ui::DrawUiControl_45EFD0(connection.Owner(), &kBackToGroups, 10, 0, 0, 0);
        }
        return;
    }
    for (std::int32_t index = 0; index < VisibleServerGroups; ++index) {
        if (const auto* group = FindLoginServerGroup(index)) {
            const auto control = GroupControl(index, *group);
            ui::DrawUiControl_45EFD0(connection.Owner(), &control, 10, 0, 0, 0);
        }
    }
}

static std::int32_t SelectableServerIndex(std::int32_t id, std::int32_t line)
{
    if (id < 0 || id >= VisibleServerGroups || line < 0 || line >= ServersPerGroup) return -1;
    const auto index = id * ServersPerGroup + line;
    return IsLoginServerAvailable(index) ? index : -1;
}

std::wstring gExecutableDigest {}; // 原全局：0x00DA3A1C。

namespace detail {

// SGC01：手动和自动登录都必须命中已配置的服务器槽。
// 原函数：0x00507D90。
std::int32_t GetServerAddressInfo_507D90(
    std::int32_t serverIndex,
    std::wstring& serverAddress,
    std::uint16_t* port)
{
    if (!IsLoginServerAvailable(serverIndex)) {
        return -1;
    }

    VM_START
    const auto& record = gLoginServerRecords_D69798[static_cast<std::size_t>(serverIndex)];
    serverAddress = record.address;
    *port = static_cast<std::uint16_t>(std::wcstol(record.portText.c_str(), nullptr, 10));
    // NTM01：映射/策略DNS由CgConnection::BeginConnect接续，查询本身不再阻塞主线程。
    VM_END
    return 0;
}

} // namespace detail

// 原函数：0x0045FEA0。
void ProcessScene_45FEA0(session::ClientSession& session)
{
    auto& connection = session.Connection();
    auto& request = connection.LoginRequests();
    auto& serverUi = connection.LoginSceneUi().serverUi;
    auto& messageLines = connection.LoginMessages().lines;
    std::int32_t interactiveTail = 0;

    if (session.WorldScene().sceneState == 0) {
        session.WorldScene().sceneState = 1;
        connection.CharacterSelectUi().selectedCharacterName.clear();
        connection.DisconnectState() = 0;
        world::BeginSceneTransition(session);
        request.serverHighlight = 0;
        static_cast<void>(render::SelectSessionPalette(session, 27, 0));
        cg::audio::LoadAndPlayBGM(session, 17);
    }

    if (session.WorldScene().sceneState == 1) {
        interactiveTail = 1;
        // 仅自动登录的组没有手动控件，失败返回时回到星系列表。
        if (request.selectedLoginServerGroup >= VisibleServerGroups) {
            SelectServerGroup(connection, -1);
        }
        if ((cg::ui::QueryUiControlInputState_45F100(session, &gCloseUi) & 1) != 0) {
            detail::PlaySe(session, 54, 320, 240);
            ::PostMessageW(
                platform::gLegacyWindow, 0x10, 0, 0);
        } else if ((cg::ui::QueryUiControlInputState_45F100(session, &gSwitchSceneUi) & 1) != 0) {
            world::SetPendingSceneType(session, 1);
            static_cast<void>(render::SelectSessionPalette(session, 20, 1));
            detail::PlaySe(session, 54, 320, 240);
            cg::audio::BeginBgmFadeOut_52B990(session);
        } else if (request.selectedLoginServerGroup >= 0
            && (ui::QueryUiControlInputState_45F100(session, &kBackToGroups) & 1) != 0) {
            SelectServerGroup(connection, -1);
            detail::PlaySe(session, 54, 320, 240);
        } else if (request.selectedLoginServerGroup < 0) {
            for (std::int32_t id = 0; id < VisibleServerGroups; ++id) {
                const auto* group = FindLoginServerGroup(id);
                if (!group) continue;
                const auto control = GroupControl(id, *group);
                if ((ui::QueryUiControlInputState_45F100(session, &control) & 1) != 0) {
                    SelectServerGroup(connection, id);
                    detail::PlaySe(session, 51, 320, 240);
                    break;
                }
            }
        } else {
            for (std::int32_t slot = 0; slot < ServersPerPage; ++slot) {
                const auto line = request.serverPage * ServersPerPage + slot;
                const auto index = SelectableServerIndex(request.selectedLoginServerGroup, line);
                if (index < 0) continue;
                const auto input = ui::QueryUiControlInputState_45F100(session, &serverUi[line]);
                if ((input & 0x40) != 0) {
                    request.serverHighlight = slot;
                }
                if ((input & 0x80) != 0) {
                    request.selectedServerIndex = static_cast<std::int16_t>(index);
                    request.serverHighlight = slot;
                    detail::PlaySe(session, 53, 320, 240);
                    platform::ComputeExecutableDigest_5202E0(gExecutableDigest);
                    ReadInputValueFF494F_5203E0(session, request.password);
                    ReadInputValueFF4982_520440(session, request.account);
                    request.rememberManualLogin = true;
                    IncrementSceneState(session);
                    break;
                }
            }
        }
    }

    if (session.WorldScene().sceneState == 2) {
        ResetValues_45D980(connection);
        IncrementSceneState(session);
    }

    if (session.WorldScene().sceneState == 3) {
        const std::int32_t result = UpdateServerConnection(connection);
        if (result != 0 && request.rememberManualLogin) {
            request.rememberManualLogin = false;
            if (result == 1 && connection.LoginAccepted()) {
                detail::RememberSuccessfulAccount(session, request.account);
            }
        }
        switch (result) {
        case 1:
            session.MarkConnected();
            world::SetCurrentSceneType(session, 3);
            break;
        case -1:
            session.WorldScene().sceneState = 100;
            CopyText(request.sceneMessage, L"NETWORK还没准备好。" /* 原 0x55C7C4「NETWORK還沒準備好。」正文 19 字节；字符串字面量隐式追加 NUL。 */);
            connection.Shutdown();
            connection.DisconnectState() = 0;
            break;
        case -2: {
            session.WorldScene().sceneState = 100;
            const std::int16_t error = request.loginErrorCode;
            if (error > 1234) {
                CopyText(request.sceneMessage, kCannotConnect);
                request.loginErrorCode = 0;
            } else if (error == 1234) {
                request.loginErrorCode = 0;
                CopyText(request.sceneMessage, L"此伺服器很拥挤。" /* 原 0x55CAD0「此伺服器很擁擠。」正文 16 字节；字符串字面量隐式追加 NUL。 */);
            } else {
                switch (error) {
                case 1:
                    CopyText(request.sceneMessage, L"版本错误" /* 原 0x55C7B8「版本錯誤」正文 8 字节；字符串字面量隐式追加 NUL。 */);
                    request.loginErrorCode = 0;
                    break;
                case 2:
                case 5:
                    CopyText(request.sceneMessage, kMultiline);
                    CopyAccountHelpLines(connection);
                    // CopyText(messageLines[10], kAccountHelp4);
                    request.loginErrorCode = 0;
                    // CopyText(messageLines[11], kAccountHelp5);
                    break;
                case 3:
                    CopyText(request.sceneMessage, kMultiline);
                    CopyText(request.sceneMessage, L"Multiline_New");
                    CopyText(messageLines[0], L"        密码错误请重试        " /* 原 0x55CCEC「＝＝＝＝ 為了維護玩家帳號安全性 ＝＝＝＝」正文 40 字节；字符串字面量隐式追加 NUL。 */);
                    CopyText(messageLines[1], L"" /* 原 0x55CCC0「大宇資訊已於２００５／０５／１３全面變更」正文 40 字节；字符串字面量隐式追加 NUL。 */);
                    // CopyText(gValue9A620C[2], L"" /* 原 0x55CC94「所有玩家會員密碼、以及魔力寶貝遊戲密碼，」正文 40 字节；字符串字面量隐式追加 NUL。 */);
                    // CopyText(gValue9A620C[3], L"" /* 原 0x55CC6C「請玩家至SOFTSTAR會員中心領取新的密碼，」正文 38 字节；字符串字面量隐式追加 NUL。 */);
                    // CopyText(gValue9A620C[4], L"" /* 原 0x55CC48「詳情請參閱SOFTSTAR官方網站資訊：」正文 32 字节；字符串字面量隐式追加 NUL。 */);
                    // CopyText(gValue9A620C[5], L"" /* 原 0x55CC24「　　　　http://www.softstar.com.tw」正文 34 字节；字符串字面量隐式追加 NUL。 */);
                    CopyAccountHelpLines(connection);
                    request.loginErrorCode = 0;
                    // CopyText(messageLines[2], kAccountHelp4);
                    // CopyText(messageLines[3], kAccountHelp5);
                    break;
                case 4:
                    CopyText(request.sceneMessage, L"点数不足" /* 原 0x55C6F4「點數不足」正文 8 字节；字符串字面量隐式追加 NUL。 */);
                    request.loginErrorCode = 0;
                    break;
                case 6:
                    CopyText(request.sceneMessage, kAlreadyOnline);
                    request.loginErrorCode = 0;
                    break;
                case 7:
                    request.loginErrorCode = 0;
                    CopyText(request.sceneMessage, kAlreadyOnline);
                    break;
                case 8:
                    CopyText(request.sceneMessage, L"登入伺服器发生错误" /* 原 0x55C6D0「登入伺服器發生錯誤」正文 18 字节；字符串字面量隐式追加 NUL。 */);
                    request.loginErrorCode = 0;
                    break;
                case 9:
                    request.loginErrorCode = 0;
                    CopyText(request.sceneMessage, L"储值时间已到" /* 原 0x55C6C0「儲值時間已到」正文 12 字节；字符串字面量隐式追加 NUL。 */);
                    break;
                case 10:
                    CopyText(request.sceneMessage, L"计费方式有问题" /* 原 0x55C6B0「計費方式有問題」正文 14 字节；字符串字面量隐式追加 NUL。 */);
                    request.loginErrorCode = 0;
                    break;
                case 11:
                case 13:
                    request.loginErrorCode = 0;
                    CopyText(request.sceneMessage, kSuspended);
                    break;
                case 12:
                case 14:
                    CopyText(request.sceneMessage, kSuspended);
                    request.loginErrorCode = 0;
                    break;
                case 15:
                    request.loginErrorCode = 0;
                    CopyText(request.sceneMessage, L"未知的错误" /* 原 0x55C698「未知的錯誤」正文 10 字节；字符串字面量隐式追加 NUL。 */);
                    break;
                case 16:
                    CopyText(request.sceneMessage, L"伺服器负荷过重，请稍候再试。" /* 原 0x55C678「伺服器負荷過重，請稍候再試。」正文 28 字节；字符串字面量隐式追加 NUL。 */);
                    request.loginErrorCode = 0;
                    break;
                case 18:
                    request.loginErrorCode = 0;
                    CopyText(request.sceneMessage, L"请休息一下滑鼠，数秒后再尝试。" /* 原 0x55C658「請休息一下滑鼠，數秒後再嘗試。」正文 30 字节；字符串字面量隐式追加 NUL。 */);
                    break;
                case 19:
                    CopyText(request.sceneMessage, L"此伺服器不提供试玩服务" /* 原 0x55C640「此伺服器不提供試玩服務」正文 22 字节；字符串字面量隐式追加 NUL。 */);
                    request.loginErrorCode = 0;
                    break;
                case 20:
                    request.loginErrorCode = 0;
                    CopyText(request.sceneMessage, L"此电脑没有权限登入。（行动锁上锁）" /* 原 0x55CC00「此電腦沒有權限登入。（行動鎖上鎖）」正文 34 字节；字符串字面量隐式追加 NUL。 */);
                    break;
                case 21:
                    CopyText(request.sceneMessage, kMultiline);
                    CopyText(messageLines[6], L"本台机器之机码已停用。" /* 原 0x55CBE8「本台機器之機碼已停用。」正文 22 字节；字符串字面量隐式追加 NUL。 */);
                    CopyText(messageLines[7], L"请检查游戏点数。" /* 原 0x55CBD4「請檢查遊戲點數。」正文 16 字节；字符串字面量隐式追加 NUL。 */);
                    CopyText(messageLines[8], L"可能是点数不足导致登录之机码停用。" /* 原 0x55CBB0「可能是點數不足導致登錄之機碼停用。」正文 34 字节；字符串字面量隐式追加 NUL。 */);
                    CopyText(messageLines[9], L"储值后请稍待数分钟系统处理时间。" /* 原 0x55CB8C「儲值後請稍待數分鐘系統處理時間。」正文 32 字节；字符串字面量隐式追加 NUL。 */);
                    // CopyText(messageLines[10], L" ");
                    // CopyText(messageLines[11], L" ");
                    request.loginErrorCode = 0;
                    break;
                case 22:
                    request.loginErrorCode = 0;
                    CopyText(request.sceneMessage, L"此帐号已使用行动锁冻结。" /* 原 0x55CB70「此帳號已使用行動鎖凍結。」正文 24 字节；字符串字面量隐式追加 NUL。 */);
                    break;
                case 23:
                    request.openUrlAfterMessage = 1;
                    request.loginErrorCode = 0;
                    CopyText(request.sceneMessage, L"游戏密码已经过期。\n" /* 原55CAE4密码过期说明：139B正文含五个LF，字面量仅追加末尾NUL。 */);
                    break;
                default:
                    CopyText(request.sceneMessage, kCannotConnect);
                    request.loginErrorCode = 0;
                    break;
                }
            }
            connection.Shutdown();
            connection.DisconnectState() = 0;
            break;
        }
        case -3:
            session.WorldScene().sceneState = 100;
            CopyText(request.sceneMessage, L"无法连上更新伺服器" /* 原 0x55C618「無法連上更新伺服器」正文 18 字节；字符串字面量隐式追加 NUL。 */);
            connection.Shutdown();
            connection.DisconnectState() = 0;
            break;
        case -4:
            session.WorldScene().sceneState = 100;
            CopyText(request.sceneMessage, L"版本错误，请重新启动魔力宝贝。" /* 原 0x55C5F8「版本錯誤，請重新啟動魔力寶貝。」正文 30 字节；字符串字面量隐式追加 NUL。 */);
            connection.Shutdown();
            connection.DisconnectState() = 0;
            break;
        default:
            break;
        }
    }

    if (session.WorldScene().sceneState == 100) {
        ResetLoginMessage(connection);
        IncrementSceneState(session);
    }

    if (session.WorldScene().sceneState == 101 && UpdateLoginMessage(connection, request.sceneMessage) != 0) {
        if (request.openUrlAfterMessage != 0) {
            // ::ShellExecuteA(
            //     platform::gLegacyWindow,
            //     nullptr,
            //     "http://www.softstar.com.tw/Game/Index.aspx",
            //     nullptr,
            //     nullptr,
            //     1);
            request.openUrlAfterMessage = 0;
            world::SetPendingSceneType(session, 1);
        }
        session.WorldScene().sceneState = 1;
    }

    if (session.WorldScene().sceneState == 102) {
        if (UpdateLoginMessage(connection, request.sceneMessage) != 0) {
            session.WorldScene().sceneState = 1;
        }
    }

    cg::ui::DrawUiControl_45EFD0(session, &gCloseUi, 10, 0, 0, 0);
    cg::ui::DrawUiControl_45EFD0(session, &gSwitchSceneUi, 10, 0, 0, 0);
    DrawCategoryControls(connection);
    const auto id = request.selectedLoginServerGroup;
    const auto* group = FindLoginServerGroup(id);
    if (interactiveTail && id < VisibleServerGroups && group && group->hasSecondPage) {
        ui::DrawUiControl_45EFD0(session, &gNextPageUi, 10, 0, 0, 0);
        ui::DrawUiControl_45EFD0(session, &gPreviousPageUi, 10, 0, 0, 0);
        if ((ui::QueryUiControlInputState_45F100(session, &gNextPageUi) & 1) != 0) {
            request.serverPage = 1;
            detail::PlaySe(session, 51, 320, 240);
        }
        if ((ui::QueryUiControlInputState_45F100(session, &gPreviousPageUi) & 1) != 0) {
            request.serverPage = 0;
            detail::PlaySe(session, 51, 320, 240);
        }
    }
    for (std::int32_t slot = 0; slot < ServersPerPage; ++slot) {
        const auto line = request.serverPage * ServersPerPage + slot;
        if (SelectableServerIndex(id, line) < 0) continue;
        const auto style = interactiveTail ? 0 : (slot == request.serverHighlight ? 2 : 1);
        ui::DrawUiControl_45EFD0(session, &serverUi[line], 10, 0, 0, style);
    }

    static_cast<void>(render::HasLegacy3DDevice_44B610());
    cg::render::QueueOriginalPaletteGraphic_45F090(49, 67, 3, 0x3BEA3, 0, -1);
    cg::render::StretchGraphicToScreen(cg::render::QueueOriginalPaletteGraphic_45F090(0, 0, 3, 0x3BEA2, 0, -1), true);
    static_cast<void>(DrawClientVersion(540, 424, 0));
}

} // namespace cg::login

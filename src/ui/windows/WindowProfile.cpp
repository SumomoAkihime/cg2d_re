#include "cg/session/ClientSession.hpp"
#include "cg/network/CgConnection.hpp"
#include "../WindowRuntimeInternal.hpp"
#include "../../world/WorldMapState.hpp"
#include "../../world/WorldUpdateDependencies.hpp"

namespace cg::ui {
namespace detail {

// 回调与内部函数前置声明。

// 原函数：0x0049D8F0。
static void WindowProfile_RouteReply(
    session::ClientSession& session,
    std::int32_t type, std::int32_t value, std::int32_t request,
    std::int32_t target, char* text); // 先发布同源对话状态，再生产并打开60/61/62。

// 控件载荷、窗口状态、组件表与原型。

// 窗口函数实现。

// 原函数：0x00478330。
std::int32_t WindowProfile_HandleButtons(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    std::int32_t consumed = 0;
    switch (elementId) {
    case NativeElementKey(17): {
        const bool visible = world::detail::SelectedProfileValue04(*callbackWindow.ownerSession) != 0;
        if ((state & MouseFlag_Hover) != 0) {
            uiFrame.hoverText = visible
                ? L"不公开玩家简介"
                : L"公开玩家简介";
            consumed = 1;
        }
        if ((state & MouseFlag_LDownEvent) != 0) {
            static_cast<void>(callbackWindow.ownerSession->Connection().SetProfileVisibilityRequest(visible ? 0 : 1));
            if (!visible) {
                static_cast<void>(world::detail::PublishPlayerProfile_533C80(*callbackWindow.ownerSession, 1));
            }
            world::detail::SelectedProfileValue04(*callbackWindow.ownerSession) = visible ? 0 : 1;
        }
        return consumed;
    }
    case NativeElementKey(19):
    case NativeElementKey(20):
    case NativeElementKey(21): {
        constexpr std::array<std::int32_t, 3> images {244405, 243075, 244408};
        constexpr const wchar_t* hints[] {
            L"切换成玩家状态视窗。",
            L"切换成玩家明细视窗。",
            L"切换成玩家称号视窗。",
        };
        const std::int32_t position = index - 19;
        auto* const graphicElement = currentWindow->FindElementById(elementId);
        if (graphicElement) {
            auto* const graphic = graphicElement->data.graphic;
            if ((state & MouseFlag_Hover) != 0) {
                graphic->imageNo = images[position] + 2;
                uiFrame.hoverText = hints[position];
                consumed = 1;
            } else {
                graphic->imageNo = images[position];
            }
        }
        const std::int32_t target = index - 12;
        if ((state & MouseFlag_LDownEvent) != 0 && WindowRuntime_States(*callbackWindow.ownerSession)[target].window == nullptr) {
            currentWindow->state |= 0x8000u;
            static_cast<void>(WindowRuntime_Open(*callbackWindow.ownerSession, target));
            // 原三切页每轴先取当前/目标指针，再读坐标；见CAC10。
            WindowInstance* const sourceForX = currentWindow;
            WindowInstance* const targetForX = WindowRuntime_States(*callbackWindow.ownerSession)[target].window;
            const std::int32_t x = sourceForX->x;
            targetForX->x = x;
            WindowInstance* const sourceForY = currentWindow;
            WindowInstance* const targetForY = WindowRuntime_States(*callbackWindow.ownerSession)[target].window;
            const std::int32_t y = sourceForY->y;
            targetForY->y = y;
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 56, 320));
            WindowRuntime_QueuePagePresentation(*currentWindow, *targetForY);
            return 1;
        }
        return consumed;
    }
    case NativeElementKey(23):
    case NativeElementKey(24):
    case NativeElementKey(25): {
        auto* const graphicElement = currentWindow->FindElementById(elementId);
        if (graphicElement) {
            auto* const graphic = graphicElement->data.graphic;
            if ((state & MouseFlag_Hover) != 0) {
                graphic->imageNo = 243035;
                uiFrame.hoverText = L"开启目录视窗";
                consumed = 1;
            } else {
                graphic->imageNo = 243033;
            }
        }
        const std::int32_t category = index - 23;
        if ((state & MouseFlag_LDownEvent) != 0) {
            // 原检查窗口9，却写窗口59记录flags；第二检查仅是固定全局地址非零。
            if (WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_PlayerTitles].window != nullptr) {
                WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_OwnProfileCategory].flags |= 0x8000u;
            }
            callbackWindow.ownerSession->UiFrame().native.business.profileCategory1085DA0 = category;
            static_cast<void>(WindowRuntime_CreateAnimation(*callbackWindow.ownerSession, WindowId_OwnProfileCategory, 1, 0, nullptr));
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 56, 320));
            consumed = 1;
        }
        if (WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_OwnProfileCategory].window != nullptr && callbackWindow.ownerSession->UiFrame().native.business.profileCategory1085DA0 == category) {
            if (auto* const indexedElement = currentWindow->FindElementById(elementId); indexedElement) indexedElement->data.graphic->imageNo = 243034;
        }
        return consumed;
    }
    case NativeElementKey(29): {
        auto* const graphicElement = currentWindow->FindElementById(elementId);
        if (graphicElement) {
            auto* const graphic = graphicElement->data.graphic;
            if ((state & MouseFlag_Hover) != 0) {
                graphic->imageNo = 244420;
                uiFrame.hoverText = L"决定玩家简介";
                consumed = 1;
            } else {
                graphic->imageNo = 244418;
            }
        }
        if ((state & MouseFlag_LDownEvent) != 0) {
            static_cast<void>(WindowChat_RestoreInput(*callbackWindow.ownerSession));
            static_cast<void>(world::detail::PublishPlayerProfile_533C80(*callbackWindow.ownerSession, 0));
            return 1;
        }
        return consumed;
    }
    default:
        return 0;
    }
}

// 原函数：0x004D3020。
std::int32_t WindowProfile_SaveOrigin(session::ClientSession& session, const std::int32_t x, const std::int32_t y)
{
    auto& npcDialog = session.WorldScene().npcDialog;
    npcDialog.originX = x;
    npcDialog.originY = y;
    return x;
}

// 原函数：0x004D3040。
std::int32_t WindowProfile_CheckDistance(session::ClientSession& session, const std::int32_t rangeX, const std::int32_t rangeY)
{
    auto& npcDialog = session.WorldScene().npcDialog;
    const double playerX = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX) * 64.0;
    if (playerX != std::bit_cast<float>(
            static_cast<std::uint32_t>(session.WorldScene().map.worldXBits))) {
        return 0;
    }
    const double playerY = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY) * 64.0;
    if (playerY != std::bit_cast<float>(
            static_cast<std::uint32_t>(session.WorldScene().map.worldYBits))) {
        return 0;
    }
    double distanceX = static_cast<double>(npcDialog.originX * 64)
        - std::bit_cast<float>(
            static_cast<std::uint32_t>(session.WorldScene().map.worldXBits));
    if (distanceX < 0.0) {
        distanceX = -distanceX;
    }
    if (distanceX >= rangeX * 64) {
        return 1;
    }
    double distanceY = static_cast<double>(npcDialog.originY * 64)
        - std::bit_cast<float>(
            static_cast<std::uint32_t>(session.WorldScene().map.worldYBits));
    if (distanceY < 0.0) {
        distanceY = -distanceY;
    }
    return distanceY >= rangeY * 64 ? 1 : 0;
}

// 原函数：0x0049D8F0。
static void WindowProfile_RouteReply(
    session::ClientSession& session,
    const std::int32_t type, const std::int32_t value, const std::int32_t request,
    const std::int32_t target, char* const text)
{
    auto& npcDialog = session.WorldScene().npcDialog;
    if (npcDialog.type >= 0) {
        switch (request) {
        case 326:
        case 327:
        case 369:
        case 388:
        case 389:
        case 390:
            if (type != 32) {
                WindowRuntime_CloseByCategory(session, 2);
                WindowRuntime_CloseByCategory(session, 3);
            }
            break;
        default:
            break;
        }
    }
    npcDialog.type = type;
    npcDialog.value = value;
    npcDialog.request = request;
    npcDialog.target = target;
    const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    static_cast<void>(WindowProfile_SaveOrigin(session, x, y));
    switch (type) {
    case 38:
        world::detail::HandleProfileCategorySelectionReply_4C9E40(session, value, text);
        static_cast<void>(WindowRuntime_CreateAnimation(session, WindowId_ProfileCategory, 1, 0, nullptr));
        return;
    case 39:
        world::detail::HandleProfileSearchResultsReply_4CA330(session, value, text);
        static_cast<void>(WindowRuntime_CreateAnimation(session, WindowId_ProfileSearch, 1, 0, nullptr));
        return;
    case 40:
        world::detail::HandleViewedPlayerProfileReply_4CAC60(session, value, text);
        static_cast<void>(WindowRuntime_CreateAnimation(session, WindowId_ProfileView, 1, 0, nullptr));
        return;
    default:
        return;
    }
}

} // namespace detail

// 窗口函数实现。

// 原函数：0x0050F990。
void WindowProfile_ReceiveReply(cg::network::CgConnection& connection, const std::int32_t type, const std::int32_t value,
    const std::int32_t request, const std::int32_t target, char* const text)
{
    if (connection.Owner().WorldScene().gameplayRepliesSuppressed != 0) {
        return;
    }
    if (connection.Owner().WorldScene().logoutToTownPending != 0) {
        return;
    }
    if (world::ReadRippleGateOnce(connection.Owner()) != 0) {
        return;
    }
    detail::WindowProfile_RouteReply(connection.Owner(), type, value, request, target, text);
}

} // namespace cg::ui

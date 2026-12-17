#include "cg/session/ClientSession.hpp"
#include "cg/network/CgConnection.hpp"
#include "cg/scene/login/LoginRequest.hpp"
#include "cg/scene/login/LoginScene.hpp"
#include "../WindowRuntimeInternal.hpp"

#include <cstring>
#include <cstdio>
#include <ctime>

namespace cg::ui {
namespace detail {

// 回调与内部函数前置声明。

// 原函数：0x004A3760。
static std::int32_t WindowMail_CancelDelete(WindowInstance& callbackWindow, ElementId elementId, std::int32_t unusedState); // 取消时必要重开窗口21。

// 控件载荷、窗口状态、组件表与原型。

static constexpr std::array<std::wstring_view, login::ServersPerGroup> kLineNumbers {
    L"I", L"II", L"III", L"IV", L"V", L"VI", L"VII", L"VIII", L"IX", L"X",
    L"XI", L"XII", L"XIII", L"XIV", L"XV", L"XVI", L"XVII", L"XVIII", L"XIX", L"XX",
};

static constexpr std::array<std::uint8_t, 16> kMailStatusColors56F09C { // 原常量参考：0x0056F09C。
    7, 5, 1, 3, 4, 2, 6, 5, 1, 3, 4, 2, 6, 0, 0, 0,
};

// 窗口函数实现。

// 原函数：0x004A5390。
std::int32_t WindowMail_ResetComposeState(session::ClientSession& session)
{
    auto& business = session.UiFrame().native.business;
    WindowChoiceSlotsCC4CA0& choices = business.choicesCC4CA0;
    choices.value00 = 0;
    for (std::int32_t index = 0; index < 5; ++index) {
        choices.values04[index] = 0;
        choices.pairs18[index][1] = 0;
        choices.pairs18[index][0] = 0;
    }
    business.prefixD2F0B8.value26C = 0;
    business.prefixD2F0B8.value08 = -1;
    business.prefixD2F0B8.value0C = -1;
    return -1;
}

void WindowMail_InitializeDeleteConfirmation(session::ClientSession& session, const WindowElementCallback callback)
{
    auto& confirmation = session.UiFrame().native.confirmation;
    confirmation.visibleMaskCC4240 = 3;
    confirmation.widthUnitsCC4244 = 3;
    confirmation.valueCC424C = 0;
    confirmation.valueCC4248 = 0;
    confirmation.initializeCC4250 = nullptr;
    confirmation.actionsCC4254[5] = nullptr;
    confirmation.actionsCC4254[4] = nullptr;
    confirmation.actionsCC4254[3] = nullptr;
    confirmation.actionsCC4254[2] = nullptr;
    confirmation.actionsCC4254[0] = callback;
    confirmation.actionsCC4254[1] = &WindowMail_CancelDelete;
}

MailContactView WindowMail_MakeContactView(const world::detail::ContactRuntimeRecord& record)
{
    return {
        &record.used, &record.value02,
        &record.value08, &record.value0C,
        record.name10, record.text21, record.text32,
    };
}

MailContactView WindowMail_MakeContactView(const cg::world::OrderedRecord1051B14& record)
{
    return {
        &record.value08, &record.value0A,
        &record.value10, &record.value14,
        record.name18, record.title29,
        record.text3A,
    };
}

MailContactView WindowMail_MakeContactView(const world::detail::MiniMailContactRecord& record)
{
    return {
        &record.used, nullptr, // 迷你邮件的 sequence02 是排序序号，不是线路状态。
        &record.value08, &record.value0C,
        record.name10, record.text21, record.text32,
    };
}

static void WriteServerStatus(session::ClientSession& session, std::wstring& output,
    std::int32_t status, bool guildHeader)
{
    // 详细布局已隐藏 -1，预览布局原 0x638 - 8 为零填充，仅保留星系名。
    const bool groupOnly = guildHeader && status == -1;
    if (!groupOnly && (status < 1 || status > login::ServersPerGroup)) {
        output.clear();
        return;
    }
    const auto id = session.Connection().LoginRequests().selectedLoginServerGroup;
    const auto* group = login::FindLoginServerGroup(id);
    if (!group) {
        output = groupOnly ? L"" : L"在线";
        return;
    }
    const auto& name = guildHeader && !group->guildStatusName.empty() ? group->guildStatusName : group->name;
    if (groupOnly) {
        output = name;
        return;
    }
    // 对方线路未在本地开放时仍按协议状态命名，不改变可选线路。
    const auto& line = login::gLoginServerRecords_D69798[id * login::ServersPerGroup + status - 1];
    if (!line.name.empty()) {
        output = line.name;
    } else {
        output = name;
        output.append(L" ").append(kLineNumbers[status - 1]).append(L"线");
    }
}

void WindowMail_WriteGuildStatus(session::ClientSession& session, WindowTextData* const data, const std::int32_t status)
{
    auto& business = session.UiFrame().native.business;
    if (status == 0) {
        data->text = L"离线" /* 原常量参考：0x0058743C。 */;
        const std::int32_t currentStatus = cg::world::ReadGuildStatus10514AC(session);
        data->style.color = business.mailGuildColorsD6784C[currentStatus];
    } else {
        WriteServerStatus(session, data->text, status, true);
        data->style.color = business.mailGuildColorsD6784C[1];
    }
}

void WindowMail_WriteContactStatus(session::ClientSession& session,
    const MailContactView& record, WindowTextData* const data, const std::int16_t status)
{
    if (status == -1) {
        return;
    }
    if (status == 0) {
        data->text = L"离线" /* 原常量参考：0x0058743C。 */;
        const std::int16_t currentStatus = *record.status;
        data->style.color = kMailStatusColors56F09C[currentStatus];
    } else {
        WriteServerStatus(session, data->text, status, false);
        data->style.color = kMailStatusColors56F09C[1];
    }
}

void WindowMail_SetUnreadGraphic(WindowInstance* callbackWindow, const std::int32_t index)
{
    WindowInstance* const currentWindow = callbackWindow;
    if (!currentWindow) return;
    auto& business = callbackWindow->ownerSession->UiFrame().native.business;
    WindowInstance* const window = currentWindow;
    auto* elementsWindow = window;
    const std::int32_t blink = business.mailBlinkFlagD67B60;
    auto* const graphicElement = elementsWindow->FindElementById(NativeElementKey(index));
    if (graphicElement) {
        auto* const graphic = graphicElement->data.graphic;
        graphic->imageNo = blink != 0 ? 0x3B549 : 0x3B547;
    }
    return;
}

// 原函数：0x004A3600。
std::int32_t WindowMail_DeleteContact(WindowInstance& callbackWindow, const ElementId, const std::int32_t)
{
    auto& business = callbackWindow.ownerSession->UiFrame().native.business;
    const std::int32_t index = business.mailDeleteIndexD2DA8C;
    static_cast<void>(callbackWindow.ownerSession->Connection().RequestContactDeletion(index));
    const std::int32_t currentIndex = business.mailDeleteIndexD2DA8C;
    static_cast<void>(world::detail::ClearContactMailMessages_5192C0(*callbackWindow.ownerSession, currentIndex));
    static_cast<void>(cg::world::detail::SaveContactMailFile_519300(*callbackWindow.ownerSession));
    static_cast<void>(cg::world::detail::SaveGuildMailFile_519550(*callbackWindow.ownerSession));
    if (WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Contacts].window == nullptr) {
        static_cast<void>(WindowRuntime_CreateAnimation(*callbackWindow.ownerSession, WindowId_Contacts, 1, 0, nullptr));
    }
    static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 78, 320));
    return 1;
}

// 原函数：0x004A3660。
std::int32_t WindowMail_DeleteGuildMember(WindowInstance& callbackWindow, const ElementId, const std::int32_t)
{
    auto& business = callbackWindow.ownerSession->UiFrame().native.business;
    const std::int32_t index = business.mailDeleteIndexD2DA8C;
    const auto networkSession = callbackWindow.ownerSession->Connection().CaptureSession();
    const std::int32_t key = callbackWindow.ownerSession->WorldScene().guild.orderedRecords[index].value0C;
    static_cast<void>(callbackWindow.ownerSession->Connection().RequestGuildMemberDeletion(key));
    static_cast<void>(cg::world::detail::SaveContactMailFile_519300(*callbackWindow.ownerSession));
    static_cast<void>(cg::world::detail::SaveGuildMailFile_519550(*callbackWindow.ownerSession));
    static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 78, 320));
    return 1;
}

// 原函数：0x004A36B0。
std::int32_t WindowMail_DeleteMiniMailContact(WindowInstance& callbackWindow, const ElementId, const std::int32_t)
{
    auto& business = callbackWindow.ownerSession->UiFrame().native.business;
    const std::int32_t index = business.mailDeleteIndexD2DA8C;
    const auto& record = world::detail::ReadMiniMailContact1075A90(*callbackWindow.ownerSession, index);
    const std::int32_t key = record.key04;
    const std::wstring escapedText = input::EscapeTextAndNotify(record.name10, 255);
    const auto networkSession = callbackWindow.ownerSession->Connection().CaptureSession();
    static_cast<void>(callbackWindow.ownerSession->Connection().RequestMiniMailContactDeletion(key, escapedText));
    const std::int32_t currentIndex = business.mailDeleteIndexD2DA8C;
    world::detail::RemoveMiniMailContact_534480(*callbackWindow.ownerSession, currentIndex);
    static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 78, 320));
    return 1;
}

// 原函数：0x004A3760。
static std::int32_t WindowMail_CancelDelete(WindowInstance& callbackWindow, const ElementId, const std::int32_t)
{
    if (WindowRuntime_States(*callbackWindow.ownerSession)[WindowId_Contacts].window == nullptr) {
        static_cast<void>(WindowRuntime_CreateAnimation(*callbackWindow.ownerSession, WindowId_Contacts, 1, 0, nullptr));
    }
    return 1;
}

// MC01-C8：两邮件索引域共用std::sort；三向COMP<0表示在前，同键等价。
void WindowMail_SortIndices(session::ClientSession& session,
    std::int32_t* const first, const std::uint32_t count,
    std::int32_t (*compare)(session::ClientSession&, const std::int32_t*, const std::int32_t*))
{
    std::sort(first, first + count,
        [&session, compare](const std::int32_t left, const std::int32_t right) {
            return compare(session, &left, &right) < 0;
        });
}

// 4A5970各成功发送路径分别取时，不跨收件人复用时间或Input正文。
void WindowMail_FormatTimestamp(session::ClientSession& session, std::wstring& destination)
{
    __time64_t time;
    time = ::_time64(nullptr);
    const std::tm* const calendar = session.LocalTime(&time);
    const std::int32_t minute = calendar->tm_min;
    const std::int32_t hour = calendar->tm_hour;
    const std::int32_t day = calendar->tm_mday;
    const std::int32_t month = calendar->tm_mon;
    const std::int32_t year = calendar->tm_year;
    cg::text::FormatTo(destination, L"{:4}/{:2}/{:2} {:02}:{:02}",
        year + 1900, month + 1, day, hour, minute);
}

// 原函数：0x004A32B0。
std::int32_t WindowMail_AdvanceUnreadBlink(session::ClientSession& session)
{
    auto& business = session.UiFrame().native.business;
    const std::int32_t phase = (business.mailBlinkPhaseD67B5C + 1) % 16;
    business.mailBlinkPhaseD67B5C = phase;
    std::int32_t flag = business.mailBlinkFlagD67B60;
    if (phase == 0) {
        flag ^= 1;
        business.mailBlinkFlagD67B60 = flag;
    }
    return flag;
}

// 原函数：0x004A0940。
std::int32_t WindowMail_ResetSelectionState(session::ClientSession& session)
{
    auto& business = session.UiFrame().native.business;
    business.valuesD67B40[0] = 0;
    business.valuesD67B40[3] = 0;
    business.valuesD67B40[1] = 0;
    business.valuesD67B40[4] = 0;
    business.valuesD67B40[6] = 0;
    business.valuesD67B40[2] = 0;
    business.valuesD67B40[5] = 0;
    return 0;
}

} // namespace detail

} // namespace cg::ui

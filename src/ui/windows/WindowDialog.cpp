#include "cg/session/ClientSession.hpp"
#include "cg/network/CgConnection.hpp"
#include "cg/core/LegacyNoOp.hpp"
#include "cg/core/m_log.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/RendererResources.hpp"
#include "cg/ui/HitTest.hpp"
#include "../WindowRuntimeInternal.hpp"
#include "../NativeMenuSkin.hpp"
#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/audio/LegacyAudio.hpp"
#include "MercenaryDialogLayout.hpp"
#include "../../world/ChatHistory.hpp"
#include "../../world/PlayerState.hpp"
#include "../../world/WorldMapState.hpp"
#include "../../world/WorldObjectState.hpp"
#include "../../world/WorldUpdateDependencies.hpp"

#include <cstring>
#include <numeric>

namespace cg::ui {

// 固定元素ID；创建与业务查找使用同一枚举，0保留给自动分配。
enum class WindowDialogElementId : ElementId {
    HandleButtons = 1,
    HandleButtons_2 = 2,
    HandleButtons_3 = 3,
    HandleButtons_4 = 4,
    HandleButtons_5 = 5,
    HandleButtons_6 = 6,
    HandleTextSelection = 7,
    Element8 = 8,
    Element9 = 9,
    Element10 = 10,
    Element11 = 11,
    Element12 = 12,
    Element13 = 13,
    Element14 = 14,
    Element15 = 15,
    Element16 = 16,
    Element17 = 17,
    Element18 = 18,
    Element19 = 19,
};

namespace detail {

namespace {
constexpr std::uint8_t kMercenaryRoster = 0x08u;
constexpr std::uint8_t kMercenaryManagement = 0x10u;
constexpr std::uint8_t kMercenaryGamepad = 0x20u;
constexpr std::uint8_t kMercenaryBackPending = 0x40u;
constexpr std::uint8_t kMercenaryCatalogue = 0x80u;
constexpr int kMercenaryWorkbenchWidth = 760;
constexpr int kMercenaryWorkbenchHeight = 460;

std::uint32_t DialogPositionVariant(int width, int height, std::uint8_t options, std::wstring_view metadata)
{
    // The NPC dialog host is shared. Equal dimensions alone must not make a
    // skill page overwrite the astrolabe or a pet overwrite its master.
    std::uint32_t family = options & 0x98u;
    if (options & kMercenaryCatalogue) {
        constexpr std::array<std::wstring_view, 8> variants{
            L"MRC2|M|", L"MW2|T|", L"MW2|E|", L"MW2|O|", L"MW2|M|", L"MW2|D|", L"MW1|G|", L"MW2|P|"};
        for (std::size_t i = 0; i < variants.size(); ++i)
            if (metadata.starts_with(variants[i])) { family = 0xA1u + static_cast<std::uint32_t>(i); break; }
    }
    return (static_cast<std::uint32_t>(width) & 0xFFFu)
        | ((static_cast<std::uint32_t>(height) & 0xFFFu) << 12)
        | (family << 24);
}
}

MercenaryDialogLayout ReadMercenaryDialogLayout(const WindowInstance& window) noexcept
{
    MercenaryDialogLayout layout;
    if ((window.id != WindowId_Dialog && window.id != WindowId_DialogCreate) ||
        !window.ownerSession || (window.state & 0x8000u)) return layout;
    const auto& dialog = window.ownerSession->UiFrame().native.dialog;
    const auto& npc = window.ownerSession->WorldScene().npcDialog;
    const auto& message = dialog.message;
    if (npc.type != 2 || dialog.reply.type != 2 || npc.request != dialog.reply.request ||
        npc.target != dialog.reply.target || message.inputCount || !message.lines ||
        message.firstSelectableLine != 1 || message.lineCount < 2 ||
        message.lineCount > MercenaryDialogLayout::maxChoices + 1) return layout;
    if (message.options & kMercenaryCatalogue) {
        layout = ParseMercenaryCatalogue(dialog.lines.back().text, message.lineCount - 1);
    } else {
        if (message.lineCount > 9) return layout;
        if (message.options & kMercenaryRoster) layout.kind = MercenaryPanelKind::roster;
        else if (message.options & kMercenaryManagement) layout.kind = MercenaryPanelKind::management;
        else return layout;
        layout.count = layout.choiceCount = message.lineCount - 1;
    }
    layout.title = message.lines[0].text;
    for (int row = 0; row < layout.count; ++row) layout.labels[row] = message.lines[row + 1].text;
    return layout;
}

MercenaryCareDialog ReadMercenaryCareDialog(const WindowInstance& window) noexcept
{
    if ((window.id != WindowId_Dialog && window.id != WindowId_DialogCreate) ||
        !window.ownerSession || (window.state & 0x8000u)) return MercenaryCareDialog::none;
    auto& session = *window.ownerSession;
    const auto& dialog = session.UiFrame().native.dialog;
    const auto& npc = session.WorldScene().npcDialog;
    const auto& message = dialog.message;
    if (npc.type != dialog.reply.type || npc.request != dialog.reply.request ||
        npc.target != dialog.reply.target || message.inputCount || !message.lines)
        return MercenaryCareDialog::none;
    const int first = message.firstSelectableLine;
    if (npc.type == 2 && first > 0 && message.lineCount - first >= 2 &&
        message.lines[0].text.starts_with(L"佣兵整备") &&
        message.lines[first].text == L"恢复生命与魔力" &&
        message.lines[first + 1].text == L"治疗佣兵和宠物") return MercenaryCareDialog::menu;
    if (npc.type == 0 && message.buttons == 12) {
        for (int row = 0; row < message.lineCount; ++row)
            if (message.lines[row].text.starts_with(L"治疗费用 "))
                return MercenaryCareDialog::quote;
    }
    return MercenaryCareDialog::none;
}

static bool DismissMercenaryDialog(WindowInstance& window)
{
    if (ReadMercenaryDialogLayout(window).kind == MercenaryPanelKind::none) return false;
    const auto* close = window.FindElementById(WindowDialogElementId::HandleButtons_2);
    if (!close || !close->visible) return false;
    const auto session = window.ownerSession;
    auto& message = session->UiFrame().native.dialog.message;
    if (!message.reply || !message.reply(*session, 2, -1, nullptr, 0)) return false;
    window.state |= 0x8000u;
    message.closeCallbackPending = 0;
    return true;
}

static bool SubmitMercenaryChoice(WindowInstance& window, int row, int count);

static bool ReturnFromMercenaryDialog(WindowInstance& window)
{
    const auto panel = ReadMercenaryDialogLayout(window);
    if (panel.kind == MercenaryPanelKind::catalogue || panel.kind == MercenaryPanelKind::workbench)
        return SubmitMercenaryChoice(window, panel.backRow, panel.choiceCount);
    if (panel.kind != MercenaryPanelKind::management)
        return DismissMercenaryDialog(window);
    auto& session = *window.ownerSession;
    auto& npc = session.WorldScene().npcDialog;
    auto& message = session.UiFrame().native.dialog.message;
    auto& objects = session.WorldScene().objects;
    const int slot = world::detail::FindWorldObjectSlot_444FA0(session, npc.target);
    if (!objects || slot < 0 || static_cast<std::size_t>(slot) >= objects->size() ||
        !session.TacticalProtocol().npcDialogueAvailable) return DismissMercenaryDialog(window);
    const auto& actor = (*objects)[static_cast<std::size_t>(slot)];
    if (!actor.used || !actor.action || actor.objectIndex != npc.target) return DismissMercenaryDialog(window);

    const world::detail::NearbyNpc recruiter{npc.target, actor.coordinate0C.Peek(), actor.coordinate1C.Peek(), {}};
    const int type = npc.type;
    npc.type = -1;
    const auto result = world::detail::RequestNpcDialogue(session, recruiter);
    if (result != world::detail::FieldRequestResult::Queued) {
        npc.type = type;
        if (result == world::detail::FieldRequestResult::Throttled) message.options |= kMercenaryBackPending;
        return false;
    }
    window.state |= 0x8000u;
    message.closeCallbackPending = 0;
    return true;
}

static bool SubmitMercenaryChoice(WindowInstance& window, int row, int count)
{
    if (row < 0 || row >= count) return false;
    const auto panel = ReadMercenaryDialogLayout(window);
    if (panel.nativePanel && !MercenaryNativeEnabled(panel, row)) return false;
    if (panel.kind == MercenaryPanelKind::roster && panel.structured &&
        row < panel.count && panel.entries[row].state == 4) return false;
    auto& message = window.ownerSession->UiFrame().native.dialog.message;
    if ((message.options & kMercenaryBackPending) || !message.reply ||
        !message.reply(*window.ownerSession, 0, row, nullptr, 0)) return false;
    window.state |= 0x8000u;
    message.closeCallbackPending = 0;
    return true;
}

static void AdjustMercenaryPoint(WindowInstance& window, const MercenaryDialogLayout& panel,
    int row, int change)
{
    if (row < 0 || row >= 5) return;
    auto& draft = window.ownerSession->UiFrame().native.dialog.mercenaryDraft;
    if (change > 0 && std::accumulate(draft.begin(), draft.end(), 0) < panel.points &&
        draft[row] < std::min(9999, panel.pointLimits[row]))
        ++draft[row];
    else if (change < 0 && draft[row] > 0) --draft[row];
    else return;
    static_cast<void>(audio::PlaySe_52C450(*window.ownerSession, 51, 320));
}

static bool ConfirmMercenaryPoints(WindowInstance& window)
{
    auto& session = *window.ownerSession;
    auto& dialog = session.UiFrame().native.dialog;
    const auto& draft = dialog.mercenaryDraft;
    if (std::ranges::all_of(draft, [](int value) { return value == 0; })) return false;
    std::wstring data = L"BP";
    for (int i = 0; i < 5; ++i) {
        if (i) data += L',';
        data += std::to_wstring(draft[i]);
    }
    auto& scene = session.WorldScene();
    if (session.Connection().SendDialogResponse(scene.map.crypt->playerX, scene.map.crypt->playerY,
        dialog.reply.request, dialog.reply.target, 0, data) != network::SendResult::Queued) return false;
    scene.npcDialog.type = -1;
    window.state |= 0x8000u;
    dialog.message.closeCallbackPending = 0;
    static_cast<void>(audio::PlaySe_52C450(session, 79, 320));
    return true;
}

bool RouteMercenaryDialogGamepad(WindowInstance& window, int horizontal, int vertical,
    int pageStep, bool filter, bool confirm, bool back, bool recallAll)
{
    const auto panel = ReadMercenaryDialogLayout(window);
    if (panel.kind == MercenaryPanelKind::none) return false;
    auto& message = window.ownerSession->UiFrame().native.dialog.message;
    message.options |= kMercenaryGamepad;
    if (message.options & kMercenaryBackPending) return true;
    if (panel.nativePanel) {
        auto& dialog = window.ownerSession->UiFrame().native.dialog;
        const auto& mouse = window.ownerSession->UiFrame().mouse.state;
        if (mouse) {
            dialog.mercenaryPointerX = mouse->mouseX.Peek();
            dialog.mercenaryPointerY = mouse->mouseY.Peek();
        }
        const auto choose = [&](int row) { return SubmitMercenaryChoice(window, row, panel.count); };
        if (back) {
            if (panel.IsStatPanel() && std::ranges::any_of(dialog.mercenaryDraft, [](int n) { return n != 0; }))
                dialog.mercenaryDraft.fill(0);
            else (void)ReturnFromMercenaryDialog(window);
        } else if (confirm) {
            if (panel.IsStatPanel()) (void)ConfirmMercenaryPoints(window);
            else choose(message.selectedInput);
        } else if (panel.IsStatPanel() && horizontal) {
            AdjustMercenaryPoint(window, panel, message.selectedInput, horizontal);
        } else if (horizontal || vertical) {
            message.selectedInput = MercenaryNativeStep(panel, message.selectedInput, horizontal, vertical);
        } else if (panel.IsStatPanel()) {
            if (std::ranges::any_of(dialog.mercenaryDraft, [](int n){ return n != 0; })) return true;
            if (recallAll) choose(5);
            else if (filter) choose(6);
            else if (pageStep) choose(8);
        } else if (!panel.IsListPanel()) {
            if (pageStep) choose(pageStep < 0 ? panel.previousRow : panel.nextRow);
            else if (panel.workbenchPage != L'M' && (filter || recallAll))
                choose(panel.SlotCount() + int(filter));
        }
        return true;
    }
    const bool horizontalCards = panel.kind == MercenaryPanelKind::catalogue ||
        (panel.kind == MercenaryPanelKind::roster && panel.structured && !panel.dashboard);
    const int step = horizontalCards ? horizontal : vertical;
    if (back) (void)ReturnFromMercenaryDialog(window);
    else if (confirm) (void)SubmitMercenaryChoice(window, message.selectedInput, panel.count);
    else if (recallAll) (void)SubmitMercenaryChoice(window, panel.recallRow, panel.choiceCount);
    else if (filter) (void)SubmitMercenaryChoice(window,
        panel.kind == MercenaryPanelKind::roster && !panel.dashboard ? panel.backRow : panel.filterRow, panel.choiceCount);
    else if (pageStep)
        (void)SubmitMercenaryChoice(window, pageStep < 0 ? panel.previousRow : panel.nextRow, panel.choiceCount);
    else if (step)
        message.selectedInput = (message.selectedInput + (step > 0 ? 1 : panel.count - 1)) % panel.count;
    return true;
}

// 回调与内部函数前置声明。

// 原函数：0x0049CE70。
static std::int32_t WindowDialog_HandleButtons(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 六按钮与原位图号恢复。

// 原函数：0x0049CF70。
static std::int32_t WindowDialog_HandleTextSelection(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 输入行切换/文本行选择。

// 原函数：0x0049DA30。
static std::int32_t WindowDialog_Reply(
    session::ClientSession& session, std::int32_t button, std::int32_t row,
    const std::wstring* texts, std::uint8_t inputCount);

// 原函数：0x0049D2E0。
static void WindowDialog_Route(
    session::ClientSession& session,
    std::int32_t type, std::int32_t value, std::int32_t request,
    std::int32_t target, char* text); // SRD01：完整同类续接/重入新建及原五参数分派，原位text与副作用保持，非全机器返回等价。

// 原函数：0x0050E130。
static void WindowDialog_RouteReply(
    cg::network::CgConnection& networkConnection, std::int32_t type, std::int32_t value,
    std::int32_t request, std::int32_t target, char* text); // 50E110门禁后原共享尾入口。

// 原函数：0x0049DDB0。
static void WindowDialog_ParseGraphicTag(session::ClientSession& session, const char* text, std::int16_t x, std::int16_t y); // 内嵌g,标记原字节解析。

// 原函数：0x0049DF30。
static cg::yobi::YobiAction* WindowDialog_OpenText(
    session::ClientSession& session, std::int32_t x, std::int32_t y, std::int32_t width, std::int32_t height,
    std::int32_t imageNo, std::int32_t buttons, std::int32_t request,
    std::int32_t target, char* text); // 原位文本处理，借用共享行表创建常规对话。

// 原函数：0x0049E1D0。
static std::int32_t WindowDialog_DrawHealing(
    session::ClientSession& session, WindowInstance* window,
    std::int32_t button, std::int32_t row, std::int32_t unusedEvents);

// 原函数：0x0049E400。
static cg::yobi::YobiAction* WindowDialog_OpenHealing(
    session::ClientSession& session, std::int32_t x, std::int32_t y, std::int32_t width, std::int32_t height,
    std::int32_t imageNo, std::int32_t unusedButtons, std::int32_t request,
    std::int32_t target, const char* text); // 六治疗记录及第七合计项，共借CB1398行表。

// 原函数：0x0049C710。
static std::int32_t WindowDialog_Update(WindowInstance& callbackWindow, std::int32_t value);

// 原函数：0x0049CAD0。
static std::int32_t WindowDialog_Draw(WindowInstance& callbackWindow, std::int32_t value);

// 原函数：0x0049CDF0。
static void WindowDialog_Release(WindowInstance&);

// 控件载荷、窗口状态、组件表与原型。

static constexpr std::array<std::int32_t, 5> gHealthImages57CBA4 {22520, 22521, 22522, 22523, 22524}; // 原全局：0x0057CBA4。

static_assert(std::is_same_v<decltype(&WindowDialog_Reply), WindowDialogReplyCallback>);

static_assert(std::is_same_v<decltype(&WindowDialog_DrawHealing), WindowDialogFrameCallback>);

static WindowGraphicData gWindowGraphic56C9F8 {0x3B568, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x0056C9F8。

static WindowGraphicData gWindowGraphic56CA10 {0x3BE48, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x0056CA10。

static WindowGraphicData gWindowGraphic56CA28 {0x3BE4B, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x0056CA28。

static WindowGraphicData gWindowGraphic56CA40 {0x3BE4E, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x0056CA40。

static WindowGraphicData gWindowGraphic56CA58 {0x3BE54, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x0056CA58。

static WindowGraphicData gWindowGraphic56CA70 {0x3BE51, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x0056CA70。

static std::int32_t gWindowAnimationImageD6780C = 0; // 原全局：0x00D6780C。

static WindowElementPrototype gWindowElements56CA88[19] { // 原全局：0x0056CA88。
    {WindowElementType_Graphic, 0, 0, 66, 17, 1, {.graphic = &gWindowGraphic56C9F8}, &WindowDialog_HandleButtons, -1, static_cast<ElementId>(WindowDialogElementId::HandleButtons)},
    {WindowElementType_Graphic, 0, 20, 66, 17, 1, {.graphic = &gWindowGraphic56CA10}, &WindowDialog_HandleButtons, -1, static_cast<ElementId>(WindowDialogElementId::HandleButtons_2)},
    {WindowElementType_Graphic, 0, 20, 66, 17, 1, {.graphic = &gWindowGraphic56CA28}, &WindowDialog_HandleButtons, -1, static_cast<ElementId>(WindowDialogElementId::HandleButtons_3)},
    {WindowElementType_Graphic, 60, 0, 66, 17, 1, {.graphic = &gWindowGraphic56CA40}, &WindowDialog_HandleButtons, -1, static_cast<ElementId>(WindowDialogElementId::HandleButtons_4)},
    {WindowElementType_Graphic, 60, 20, 66, 17, 1, {.graphic = &gWindowGraphic56CA58}, &WindowDialog_HandleButtons, -1, static_cast<ElementId>(WindowDialogElementId::HandleButtons_5)},
    {WindowElementType_Graphic, 120, 0, 66, 17, 1, {.graphic = &gWindowGraphic56CA70}, &WindowDialog_HandleButtons, -1, static_cast<ElementId>(WindowDialogElementId::HandleButtons_6)},
    {WindowElementType_EventArea, 120, 0, 28, 8, 1, {.unusedValue = 0}, &WindowDialog_HandleTextSelection, -1, static_cast<ElementId>(WindowDialogElementId::HandleTextSelection)},
    {WindowElementType_Input, 80, 42, 0, 0, 1, {.unusedValue = 0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowDialogElementId::Element8)},
    {WindowElementType_Animation, 0, 0, 0, 0, 1, {.animationImageNo = &gWindowAnimationImageD6780C}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowDialogElementId::Element9)},
    {WindowElementType_Animation, 0, 0, 0, 0, 1, {.animationImageNo = &gWindowAnimationImageD6780C}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowDialogElementId::Element10)},
    {WindowElementType_Animation, 0, 0, 0, 0, 1, {.animationImageNo = &gWindowAnimationImageD6780C}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowDialogElementId::Element11)},
    {WindowElementType_Animation, 0, 0, 0, 0, 1, {.animationImageNo = &gWindowAnimationImageD6780C}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowDialogElementId::Element12)},
    {WindowElementType_Animation, 0, 0, 0, 0, 1, {.animationImageNo = &gWindowAnimationImageD6780C}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowDialogElementId::Element13)},
    {WindowElementType_Animation, 0, 0, 0, 0, 1, {.animationImageNo = &gWindowAnimationImageD6780C}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowDialogElementId::Element14)},
    {WindowElementType_Animation, 0, 0, 0, 0, 1, {.animationImageNo = &gWindowAnimationImageD6780C}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowDialogElementId::Element15)},
    {WindowElementType_Animation, 0, 0, 0, 0, 1, {.animationImageNo = &gWindowAnimationImageD6780C}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowDialogElementId::Element16)},
    {WindowElementType_Animation, 0, 0, 0, 0, 1, {.animationImageNo = &gWindowAnimationImageD6780C}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowDialogElementId::Element17)},
    {WindowElementType_Animation, 0, 0, 0, 0, 1, {.animationImageNo = &gWindowAnimationImageD6780C}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowDialogElementId::Element18)},
    // 原运行第19项与下一文本/元素源字节重叠；值1不是函数，visible0阻止正常调用。
    {WindowElementType_EventArea, 0x593850, 3, 0, 44, 0, {.unusedValue = 0},
        reinterpret_cast<WindowElementCallback>(std::uintptr_t{1}), -1, static_cast<ElementId>(WindowDialogElementId::Element19)},
};

// 原型：窗口36；原全局：0x0054E870。
WindowPrototype gWindowPrototypeDialog {2, 3, 0, 0, 0, 30, 0x80010101u, 19, gWindowElements56CA88, &WindowDialog_Update, &WindowDialog_Draw, &WindowDialog_Release}; // 36: 54E870

// 窗口函数实现。

// 原函数：0x0049C4D0。
void WindowDialog_Reset(session::ClientSession& session)
{
    auto& dialog = session.UiFrame().native.dialog;
    dialog.mercenaryDraft.fill(0);
    for (auto& image : dialog.images) {
        image.imageNo = 0;
    }
    dialog.imageCount = 0;
    WindowInstance* const window = WindowRuntime_States(session)[WindowId_Dialog].window;
    if (window != nullptr) {
        for (std::int32_t index = 8; index < 18; ++index) {
            if (auto* const indexedElement = window ? window->FindElementById(NativeElementKey(index)) : nullptr; indexedElement) indexedElement->visible = 0;
        }
    }
}

// 原函数：0x0049C510。
void WindowDialog_AddImage(
    session::ClientSession& session, const std::uint8_t used, const std::int32_t imageNo, const std::uint8_t direction,
    const std::int16_t x, const std::int16_t y)
{
    auto& dialog = session.UiFrame().native.dialog;
    const std::int32_t count = std::bit_cast<std::int8_t>(dialog.imageCount);
    if (count >= 10) {
        return;
    }
    auto& image = dialog.images[count];
    image.imageNo = imageNo;
    image.direction = direction;
    image.x = x;
    image.y = y;
    image.used = used;
    WindowInstance* const window = WindowRuntime_States(session)[WindowId_Dialog].window;
    if (window != nullptr) {
        auto* const element = window->FindElementById(NativeElementKey(count + 8));
        if (element) {
            cg::yobi::SetYobiActionField2A8(
                element->data.animation->action, imageNo);
            cg::yobi::SetYobiActionField2B8(
                element->data.animation->action,
                std::bit_cast<std::int8_t>(direction));
            element->visible = 0;
            element->x = x;
            element->y = y;
            if (used != 0) {
                element->visible = 1;
            }
        }
    }
    ++dialog.imageCount;
}

// 原函数：0x0049C600。
cg::yobi::YobiAction* WindowDialog_Open(
    session::ClientSession& session, std::int32_t x, std::int32_t y,
    const std::int32_t width, const std::int32_t height,
    const std::int32_t imageNo, const std::int32_t buttons, WindowDialogTextLine* const lines,
    const std::int32_t lineCount, const std::int32_t lineHeight,
    const std::int32_t firstSelectableLine, const std::uint8_t inputCount,
    std::int16_t* const inputY, const std::int32_t inputCapacity,
    const std::uint8_t distance, const std::uint8_t options,
    const WindowDialogReplyCallback reply, const WindowDialogFrameCallback frame,
    const std::uint32_t flags, const std::uint32_t mode)
{
    auto& dialog = session.UiFrame().native.dialog;
    m_log_iw(L"%d %d %d %d => ", x, y, width, height);
    AdaptWindowPosition(x, y, width, height);
    // Capture the current page before its message/size is replaced by the next page.
    for (const int id : {WindowId_Dialog, WindowId_DialogCreate})
        if (auto* previous = WindowRuntime_States(session)[id].window)
            WindowRuntime_RememberPopupPosition(*previous);
    WindowRuntime_ResolvePopupPosition(session, WindowId_DialogCreate,
        DialogPositionVariant(width, height, options, dialog.lines.back().text), width, height, x, y);
    x = static_cast<std::int16_t>(x);
    y = static_cast<std::int16_t>(y);
    // 36／37共享动态原型；恢复位置应使用本次请求的适配结果，不再回到占位的0,0。
    auto& prototype = WindowRuntime_DialogPrototype(session);
    prototype.defaultX = x;
    prototype.defaultY = y;
    m_log_iw(L"%d %d %d %d\n", x, y, width, height);
    dialog.message.width = std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(width));
    dialog.message.lines = lines;
    dialog.message.firstSelectableLine = firstSelectableLine;
    dialog.message.inputY = inputY;
    dialog.message.inputCount = inputCount;
    WindowRuntime_States(session)[WindowId_DialogCreate].y = std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y));
    dialog.message.inputCapacity = inputCapacity;
    WindowRuntime_States(session)[WindowId_DialogCreate].x = std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x));
    dialog.message.imageNo = imageNo;
    dialog.message.distance = distance;
    dialog.message.lineCount = lineCount;
    dialog.message.options = options;
    const auto height16 = std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(height));
    dialog.message.height = height16;
    dialog.message.reply = reply;
    dialog.message.buttons = buttons;
    dialog.message.lineHeight = lineHeight;
    dialog.message.frame = frame;
    const std::int32_t maximumLines = cg::yobi::CalculateDialogVisibleLines_49C5E0(height16, buttons, lineHeight);
    if (dialog.message.lineCount > maximumLines && !(options & kMercenaryCatalogue)) {
        dialog.message.lineCount = maximumLines;
    }
    WindowInstance* const first = WindowRuntime_States(session)[WindowId_Dialog].window;
    if (first != nullptr) {
        first->state |= 0x8000u;
    }
    WindowInstance* const second = WindowRuntime_States(session)[WindowId_DialogCreate].window;
    if (second != nullptr) {
        second->state |= 0x8000u;
    }
    return cg::yobi::CreateWindowOpeningAnimation_475950(session, x, y, width, height, 37, flags, mode, nullptr);
}

// 原函数：0x0049C710。
static std::int32_t WindowDialog_Update(WindowInstance& callbackWindow, const std::int32_t value)
{
    auto& dialog = callbackWindow.ownerSession->UiFrame().native.dialog;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    WindowInstance* const initialWindow = currentWindow;
    if (dialog.message.closeCallbackPending != 0 && (initialWindow->state & 0x8000u) != 0) {
        for (std::int32_t index = 0; index < 19; ++index) {
            if (auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(index)); indexedElement) indexedElement->visible = 0;
        }
        return 1;
    }
    if (value == -1) {
        const std::int32_t width = dialog.message.width;
        const std::int32_t buttons = dialog.message.buttons;
        initialWindow->width = width;
        const std::int32_t margin = buttons != 0 ? 24 : 0;
        currentWindow->height = dialog.message.height;
        WindowRuntime_UsePopupPosition(callbackWindow,
            DialogPositionVariant(width, currentWindow->height, dialog.message.options, dialog.lines.back().text));
        currentWindow->secondaryCount = 1;
        currentWindow->dragRects40[0] = {8, 0, std::max(0, width - 60),
            (dialog.message.options & 0x98u) || dialog.message.firstSelectableLine > 0 ? 35 : 16};
        // WindowDialog_Open已按实际请求矩形定位，此处只发布尺寸，避免再次适配。
        const std::uint32_t mask = static_cast<std::uint32_t>(dialog.message.buttons);
        std::int32_t buttonCount = 0;
        for (std::uint32_t bit = 1; bit < 64; bit <<= 1) {
            if ((mask & bit) != 0) {
                ++buttonCount;
            }
        }
        const std::int32_t spacing = (currentWindow->width - 48) / (buttonCount + 1);
        std::int32_t x = spacing - 9;
        for (std::int32_t index = 0, bit = 1; index < 6; ++index, bit <<= 1) {
            if (auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(index)); indexedElement) indexedElement->visible = 0;
            if ((dialog.message.buttons & bit) != 0) {
                if (auto* const indexedElement2 = currentWindow->FindElementById(NativeElementKey(index)); indexedElement2) indexedElement2->visible = 1;
                if (auto* const indexedElement3 = currentWindow->FindElementById(NativeElementKey(index)); indexedElement3) indexedElement3->width = 66;
                if (auto* const indexedElement4 = currentWindow->FindElementById(NativeElementKey(index)); indexedElement4) indexedElement4->height = 17;
                if (auto* const indexedElement5 = currentWindow->FindElementById(NativeElementKey(index)); indexedElement5) indexedElement5->x = x;
                x += spacing;
                WindowInstance* const window = currentWindow;
                if (auto* const indexedElement6 = window->FindElementById(NativeElementKey(index)); indexedElement6) indexedElement6->y = window->height + margin / 2 - margin - 25;
            }
        }
        if (auto* const handleTextSelectionElement = currentWindow->FindElementById(WindowDialogElementId::HandleTextSelection); handleTextSelectionElement) handleTextSelectionElement->x = 0;
        if (auto* const handleTextSelectionElement2 = currentWindow->FindElementById(WindowDialogElementId::HandleTextSelection); handleTextSelectionElement2) handleTextSelectionElement2->y = 0;
        WindowInstance* window = currentWindow;
        if (auto* const handleTextSelectionElement3 = window->FindElementById(WindowDialogElementId::HandleTextSelection); handleTextSelectionElement3) handleTextSelectionElement3->width = window->width;
        window = currentWindow;
        if (auto* const handleTextSelectionElement4 = window->FindElementById(WindowDialogElementId::HandleTextSelection); handleTextSelectionElement4) handleTextSelectionElement4->height = window->height;
        const auto mercenary = ReadMercenaryDialogLayout(callbackWindow);
        const auto care = ReadMercenaryCareDialog(callbackWindow);
        if (mercenary.kind != MercenaryPanelKind::none || care != MercenaryCareDialog::none) {
            if (auto* const close = window->FindElementById(WindowDialogElementId::HandleButtons_2)) {
                const auto rect = MercenaryPanelCloseRect(window->width);
                if (care != MercenaryCareDialog::none) close->visible = 1;
                close->x = rect.x;
                close->y = rect.y;
                close->width = rect.width;
                close->height = rect.height;
            }
            if (care == MercenaryCareDialog::quote) {
                for (int i = 0; i < 2; ++i) {
                    if (auto* element = window->FindElementById(NativeElementKey(2 + i))) {
                        element->x = (window->width - 12) / 2 + (i ? 8 : -130);
                        element->y = window->height - 75;
                        element->width = 122;
                        element->height = 27;
                    }
                }
            }
        }
        const std::int32_t count = std::bit_cast<std::int8_t>(dialog.message.inputCount);
        // The mercenary panel has no input fields and uses the dialog cursor as its selected row.
        dialog.message.selectedInput = mercenary.kind == MercenaryPanelKind::none ? -1 :
            std::clamp(mercenary.focusRow, 0, mercenary.count - 1);
        if (count > 0) {
            dialog.message.inputTexts.clear();
            try { dialog.message.inputTexts.resize(static_cast<std::size_t>(count)); }
            catch (const std::bad_alloc&) { dialog.message.inputTexts.clear(); }
            dialog.inputPrototype.maxCharPerLine = dialog.message.inputCapacity;
            if (auto* const element8 = currentWindow->FindElementById(WindowDialogElementId::Element8); element8) element8->visible = 1;
            const std::int16_t inputY = dialog.message.inputY[0];
            window = currentWindow;
            const std::int32_t y = window->y + inputY;
            const std::int32_t inputX = window->x + 24;
            static_cast<void>(WindowInput_ActivateElement(*callbackWindow.ownerSession, &dialog.inputPrototype, inputX, y, 0));
            input::SetContext_44B330(*callbackWindow.ownerSession, &dialog.input);
            window = currentWindow;
            auto* const element82 = window->FindElementById(WindowDialogElementId::Element8);
            if (element82) {
                callbackWindow.ownerSession->UiFrame().native.pointer.focusedElementData = element82->data.input;
            }
            if (auto* const element83 = window->FindElementById(WindowDialogElementId::Element8); element83) element83->data.input->context = &dialog.input;
            dialog.message.selectedInput = 0;
        }
        dialog.message.closeCallbackPending = 1;
        for (std::int32_t index = 8; index < 18; ++index) {
            const auto& image = dialog.images[index - 8];
            auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(index));
            if (indexedElement) {
                cg::yobi::SetYobiActionField2A8(
                    indexedElement->data.animation->action,
                    image.imageNo);
            }
            auto* const indexedElement2 = currentWindow->FindElementById(NativeElementKey(index));
            if (indexedElement2) {
                cg::yobi::SetYobiActionField2B8(
                    indexedElement2->data.animation->action,
                    std::bit_cast<std::int8_t>(image.direction));
            }
            auto* const indexedElement3 = currentWindow->FindElementById(NativeElementKey(index));
            if (indexedElement3) {
                cg::yobi::SetYobiActionMixFlagsOverrideValue(
                    indexedElement3->data.animation->action, render::GraphicMixFlag_OriginalPalette);
            }
            auto* const indexedElement4 = currentWindow->FindElementById(NativeElementKey(index));
            if (indexedElement4) {
                cg::yobi::SetYobiActionMixFlagsOverrideMask(
                    indexedElement4->data.animation->action, render::GraphicMixFlag_OriginalPalette);
            }
            if (auto* const indexedElement5 = currentWindow->FindElementById(NativeElementKey(index)); indexedElement5) indexedElement5->x = image.x;
            if (auto* const indexedElement6 = currentWindow->FindElementById(NativeElementKey(index)); indexedElement6) indexedElement6->y = image.y;
            if (auto* const indexedElement7 = currentWindow->FindElementById(NativeElementKey(index)); indexedElement7) indexedElement7->visible = 0;
            if (image.used != 0) {
                if (auto* const indexedElement8 = currentWindow->FindElementById(NativeElementKey(index)); indexedElement8) indexedElement8->visible = 1;
            }
        }
        return 1;
    }
    if (std::bit_cast<std::int8_t>(dialog.message.inputCount) > 0
        && dialog.message.inputTexts.empty()) {
        initialWindow->state |= 0x8000u;
        dialog.message.closeCallbackPending = 0;
    }
    dialog.message.hoveredButton = 0;
    dialog.message.hoveredRow = -1;
    dialog.message.events = MouseFlag_None;
    if ((dialog.message.options & kMercenaryBackPending) &&
        platform::ReadTickCount64() > callbackWindow.ownerSession->WorldScene().lastCursorFacingRequestTick + 500u) {
        dialog.message.options &= ~kMercenaryBackPending;
        if (ReadMercenaryDialogLayout(callbackWindow).kind == MercenaryPanelKind::management)
            (void)ReturnFromMercenaryDialog(callbackWindow);
    }
    return 1;
}

// 原函数：0x0049CAD0。
static std::int32_t WindowDialog_Draw(WindowInstance& callbackWindow, const std::int32_t)
{
    auto& dialog = callbackWindow.ownerSession->UiFrame().native.dialog;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    WindowInstance* window = currentWindow;
    if (dialog.message.closeCallbackPending != 0 && (window->state & 0x8000u) != 0) {
        return 1;
    }
    render::GraphicDescriptor16 descriptor {};
    const std::int16_t offsetX = -150;
    const std::int16_t offsetY = -8;
    const std::int16_t height = 16;
    const std::uint32_t color = 0xFFFFFFFFu;
    descriptor.sourceX = offsetX;
    descriptor.sourceY = offsetY;
    descriptor.sourceHeight = height;
    descriptor.color = color;
    descriptor.clipMode = 1;
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    if ((dialog.message.options & 4u) == 0) {
        const std::int32_t distance = std::bit_cast<std::int8_t>(dialog.message.distance);
        const std::int32_t close = WindowProfile_CheckDistance(*callbackWindow.ownerSession, distance, distance);
        window = currentWindow;
        if (close != 0) {
            window->state |= 0x8000u;
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 57, 320));
            window = currentWindow;
        }
    }
    const WindowDialogFrameCallback frame = dialog.message.frame;
    if (frame != nullptr) {
        const std::int32_t button = dialog.message.hoveredButton;
        if (button != 0) {
            dialog.message.events = MouseFlag_None;
        }
        const std::int32_t row = dialog.message.hoveredRow;
        if (row > 0) {
            dialog.message.events = MouseFlag_None;
        }
        const std::int32_t events = dialog.message.events;
        const std::int32_t close = frame(*callbackWindow.ownerSession, window, button, row, events);
        window = currentWindow;
        if (close != 0) {
            window->state |= 0x8000u;
            window = currentWindow;
            dialog.message.closeCallbackPending = 0;
        }
    }
    const auto mercenary = ReadMercenaryDialogLayout(callbackWindow);
    if (mercenary.kind != MercenaryPanelKind::none) {
        const auto primary = mercenary.nativePanel ? MercenaryNativePrimary(mercenary) :
            MercenaryPanelPrimaryRect(mercenary.kind, window->width, window->height, mercenary.dashboard);
        const auto back = mercenary.nativePanel ? MercenaryNativeControl(mercenary, mercenary.backRow) :
            MercenaryPanelBackRect(mercenary.kind, window->width, window->height, mercenary.dashboard);
        const auto hovered = [&](const MercenaryPanelRect& rect) {
            return HitTestMouseRect_5049A0(*window->ownerSession,
                window->x + rect.x, window->y + rect.y, window->x + rect.x + rect.width,
                window->y + rect.y + rect.height, -1) != 0;
        };
        MercenaryPanelInteraction input;
        input.selectedRow = dialog.message.selectedInput;
        input.hoveredRow = dialog.message.hoveredRow - dialog.message.firstSelectableLine;
        input.primaryHovered = hovered(primary);
        input.backHovered = hovered(back);
        input.primaryPressed = input.primaryHovered && (dialog.message.events & MouseFlag_LHoldPhysical) != 0;
        input.backPressed = (dialog.message.options & kMercenaryBackPending) ||
            (input.backHovered && (dialog.message.events & MouseFlag_LHoldPhysical) != 0);
        input.gamepad = (dialog.message.options & kMercenaryGamepad) != 0;
        const auto hold = (dialog.message.events & MouseFlag_LHoldPhysical) != 0;
        if (mercenary.nativePanel) {
            input.held = hold;
            input.draft = dialog.mercenaryDraft;
            if (const auto& mouse = window->ownerSession->UiFrame().mouse.state) {
                input.pointerX = mouse->mouseX.Peek();
                input.pointerY = mouse->mouseY.Peek();
            }
        }
        input.filterHovered = mercenary.filterRow >= 0 && hovered(MercenaryPanelFilterRect(mercenary.kind, window->width, window->height));
        input.previousHovered = mercenary.previousRow >= 0 && hovered(MercenaryPanelPreviousRect(mercenary.kind, window->width, window->height));
        input.nextHovered = mercenary.nextRow >= 0 && hovered(MercenaryPanelNextRect(mercenary.kind, window->width, window->height));
        input.filterPressed = input.filterHovered && hold;
        input.previousPressed = input.previousHovered && hold;
        input.nextPressed = input.nextHovered && hold;
        input.archiveHovered = mercenary.kind == MercenaryPanelKind::roster && !mercenary.dashboard && mercenary.backRow >= 0 &&
            hovered(MercenaryPanelArchiveRect(mercenary.kind, window->width, window->height));
        input.archivePressed = input.archiveHovered && hold;
        input.recallHovered = mercenary.recallRow >= 0 &&
            hovered(MercenaryPanelRecallAllRect(mercenary.kind, window->width, window->height));
        input.recallPressed = input.recallHovered && hold;
        const bool workbench = mercenary.kind == MercenaryPanelKind::workbench;
        const bool profileLayout = mercenary.structured && !workbench &&
            (mercenary.dashboard || mercenary.kind != MercenaryPanelKind::management);
        const auto catalogue = profileLayout ? mercenary.Catalogue() : MercenaryCatalogueLayout{};
        DrawMercenaryPanel(callbackWindow, mercenary.kind, mercenary.title, mercenary.Rows(),
            input, profileLayout ? &catalogue : nullptr, workbench ? &mercenary : nullptr);
        return 1;
    }
    const auto care = ReadMercenaryCareDialog(callbackWindow);
    if (care != MercenaryCareDialog::none) {
        DrawMercenaryCarePanel(callbackWindow, care);
        return 1;
    }
    for (std::int32_t row = 0; row < dialog.message.lineCount; ++row) {
        const std::wstring& text = dialog.message.lines[row].text;
        if (!text.empty()) {
            const auto x = static_cast<std::int16_t>(window->x + 24);
            const auto y = static_cast<std::int16_t>(window->y + row * dialog.message.lineHeight + 20);
            static_cast<void>(render::DrawColoredText(x, y, 3, 0, 0, text, 0,
                static_cast<std::int8_t>(callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex)));
            window = currentWindow;
        }
    }
    std::int32_t inputCount = std::bit_cast<std::int8_t>(dialog.message.inputCount);
    if (inputCount > 0) {
        const std::int32_t inputX = window->x + 24;
        std::int32_t selected = dialog.message.selectedInput;
        if (selected >= 0 && callbackWindow.ownerSession->UiFrame().inputState.currentContext != &dialog.input) {
            dialog.message.inputTexts[selected] = input::ContextText(dialog.input);
            selected = -1;
            window = currentWindow;
            inputCount = std::bit_cast<std::int8_t>(dialog.message.inputCount);
            dialog.message.selectedInput = -1;
        }
        std::int32_t row = 0;
        while (row < inputCount) {
            if (row == selected) {
                render::DrawInputText_4568A0(*callbackWindow.ownerSession, callbackWindow.ownerSession->UiFrame().inputState.currentContext);
            } else {
                static_cast<void>(render::DrawText_456780(
                    static_cast<std::int16_t>(inputX),
                    static_cast<std::int16_t>(window->y + dialog.message.inputY[row]),
                    3, 0, 0, dialog.message.inputTexts[row], 0,
                    static_cast<std::int8_t>(callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex)));
            }
            inputCount = std::bit_cast<std::int8_t>(dialog.message.inputCount);
            ++row;
            window = currentWindow;
            if (row < inputCount) {
                selected = dialog.message.selectedInput;
            }
        }
        if ((dialog.message.options & 2u) != 0) {
            const std::int32_t right = window->width - 24;
            std::int32_t left = 24;
            while (left < right) {
                auto width = static_cast<std::int16_t>(right - left);
                if (width > 300) {
                    width = 300;
                }
                descriptor.sourceWidth = width;
                std::int32_t input = 0;
                if (inputCount > 0) {
                    do {
                        const std::int32_t y = window->y + dialog.message.inputY[input];
                        const std::int32_t x = window->x + left;
                        static_cast<void>(render::DrawGraphic3_520970(
                            x, y, 223, 243225, 0, 1, 0, &descriptor));
                        inputCount = std::bit_cast<std::int8_t>(dialog.message.inputCount);
                        ++input;
                        if (input < inputCount) {
                            window = currentWindow;
                        }
                    } while (input < inputCount);
                    width = descriptor.sourceWidth;
                    window = currentWindow;
                }
                left += width;
            }
        }
    }
    WindowRuntime_DrawCurrent(callbackWindow);
    window = currentWindow;
    cg::yobi::DrawNineGrid_49BE00(
            dialog.message.imageNo, static_cast<std::int16_t>(window->x),
            static_cast<std::int16_t>(window->y), static_cast<std::int16_t>(window->width),
            static_cast<std::int16_t>(window->height), 223, -1,
            std::bit_cast<std::int32_t>(0x80FFFFFFu), 74, 54);
    static_cast<void>(render::ClearTextQueueTail_456D50(3));
    return 1;
}

// 原函数：0x0049CDF0。
static void WindowDialog_Release(WindowInstance& releasedWindow)
{
    auto& dialog = releasedWindow.ownerSession->UiFrame().native.dialog;
    if (dialog.message.closeCallbackPending != 0) {
        const WindowDialogReplyCallback reply = dialog.message.reply;
        if (reply != nullptr) {
            static_cast<void>(reply(*releasedWindow.ownerSession, 0, -1, nullptr, 0));
        }
    }
    std::int32_t count = std::bit_cast<std::int8_t>(dialog.message.inputCount);
    if (count <= 0) {
        return;
    }
    dialog.message.inputTexts.clear(); // 原0x0049CD70：正文由宽字符串结束寿命。
}

// 原函数：0x0049CE70。
static std::int32_t WindowDialog_HandleButtons(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& dialog = callbackWindow.ownerSession->UiFrame().native.dialog;
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    static constexpr std::int32_t images[6][3] {
        {243048, 243049, 243050},
        {245320, 245321, 245322},
        {245323, 245324, 245325},
        {245326, 245327, 245328},
        {245332, 245333, 245334},
        {245329, 245330, 245331},
    };
    auto* const dataElement = currentWindow->FindElementById(elementId);
    if (dataElement) {
        auto* const data = dataElement->data.graphic;
        const bool hovered = (state & MouseFlag_Hover) != 0;
        std::int32_t consumed = 0;
        if (hovered) {
            dialog.message.hoveredButton =
                std::bit_cast<std::int32_t>(1u << (static_cast<std::uint32_t>(index) & 31u));
        }
        if ((state & MouseFlag_LDownEvent) != 0) {
            if (dialog.message.reply != nullptr) {
                const std::int32_t selected = dialog.message.selectedInput;
                if (selected >= 0 && dialog.message.inputCount != 0) {
                    dialog.message.inputTexts[selected] = input::ContextText(dialog.input);
                }
                const std::uint8_t count = dialog.message.inputCount;
                const std::wstring* const texts = dialog.message.inputTexts.data();
                const auto button =
                    std::bit_cast<std::int32_t>(1u << (static_cast<std::uint32_t>(index) & 31u));
                if (dialog.message.reply(*callbackWindow.ownerSession, button, -1, texts, count) != 0) {
                    currentWindow->state |= 0x8000u;
                    dialog.message.closeCallbackPending = 0;
                }
            }
            consumed = 1;
        }
        data->imageNo = images[index][0];
        if (hovered) {
            data->imageNo = images[index][2];
        }
        if ((state & MouseFlag_LHoldPhysical) != 0) {
            data->imageNo = images[index][1];
        }
        return consumed;
    }
    return 0;
}

// 原函数：0x0049CF70。
static std::int32_t WindowDialog_HandleTextSelection(WindowInstance& callbackWindow, const ElementId, const std::int32_t state)
{
    auto& dialog = callbackWindow.ownerSession->UiFrame().native.dialog;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    std::int32_t inputCount = std::bit_cast<std::int8_t>(dialog.message.inputCount);
    dialog.message.events = state;
    if (ReadMercenaryCareDialog(callbackWindow) == MercenaryCareDialog::menu) {
        for (int row = 0; row < 2; ++row) {
            const auto r = MercenaryCareChoice(callbackWindow.width, row);
            const int x = callbackWindow.x + r.x, y = callbackWindow.y + r.y;
            if (!HitTestMouseRect_5049A0(*callbackWindow.ownerSession, x, y, x + r.width, y + r.height, -1))
                continue;
            dialog.message.hoveredRow = dialog.message.firstSelectableLine + row;
            if (state & MouseFlag_LDownEvent) (void)SubmitMercenaryChoice(callbackWindow, row, 2);
            return 1;
        }
        return 0;
    }
    const auto mercenary = ReadMercenaryDialogLayout(callbackWindow);
    if (mercenary.kind != MercenaryPanelKind::none) {
        const auto hit = [&](const MercenaryPanelRect& rect) {
            const auto x = currentWindow->x + rect.x;
            const auto y = currentWindow->y + rect.y;
            return rect.width > 0 && rect.height > 0 && HitTestMouseRect_5049A0(
                *callbackWindow.ownerSession, x, y, x + rect.width, y + rect.height, -1) != 0;
        };
        if (mercenary.nativePanel) {
            auto& message = dialog.message;
            const auto& mouse = callbackWindow.ownerSession->UiFrame().mouse.state;
            const bool click = (state & (MouseFlag_LDownEvent | MouseFlag_LDblClickEvent)) != 0;
            if (click || (mouse && (mouse->mouseX.Peek() != dialog.mercenaryPointerX ||
                mouse->mouseY.Peek() != dialog.mercenaryPointerY))) message.options &= ~kMercenaryGamepad;
            if ((state & MouseFlag_RDownEvent) || (click && hit(MercenaryNativeControl(mercenary, mercenary.backRow)))) {
                if (mercenary.IsStatPanel() &&
                    std::ranges::any_of(dialog.mercenaryDraft, [](int n) { return n != 0; }))
                    dialog.mercenaryDraft.fill(0);
                else (void)ReturnFromMercenaryDialog(callbackWindow);
                return 1;
            }
            if (message.options & kMercenaryGamepad) return 0;
            if (click && hit(MercenaryNativePrimary(mercenary))) {
                if (mercenary.IsStatPanel()) (void)ConfirmMercenaryPoints(callbackWindow);
                else (void)SubmitMercenaryChoice(callbackWindow, message.selectedInput, mercenary.count);
                return 1;
            }
            for (int row = 0; row < mercenary.count; ++row) {
                if (!hit(MercenaryNativeControl(mercenary, row))) continue;
                message.hoveredRow = row + message.firstSelectableLine;
                if (mercenary.IsStatPanel() && row < 5) {
                    for (const int change : {-1, 1}) {
                        if (!hit(MercenaryNativeAdjust(row, change))) continue;
                        const auto& draft = dialog.mercenaryDraft;
                        if (change < 0 ? !draft[row] :
                            (draft[row] >= mercenary.pointLimits[row] ||
                            std::accumulate(draft.begin(), draft.end(), 0) >= mercenary.points)) break;
                        callbackWindow.ownerSession->UiFrame().hoverText =
                            std::wstring(mercenary.workbenchEntries[row].name) + (change > 0 ? L" 加 1 点" : L" 撤销 1 点");
                        if (click || (state & MouseFlag_LRepeatDown)) {
                            message.selectedInput = row;
                            AdjustMercenaryPoint(callbackWindow, mercenary, row, change);
                            return 1;
                        }
                    }
                    if (click) message.selectedInput = row;
                    return int(click);
                }
                if (mercenary.IsStatPanel() &&
                    std::ranges::any_of(dialog.mercenaryDraft, [](int n){ return n != 0; })) return 1;
                if (!mercenary.IsStatPanel() && !mercenary.IsListPanel() && row < mercenary.SlotCount()) {
                    const auto& item = mercenary.workbenchEntries[row];
                    if (item.icon > 0) callbackWindow.ownerSession->UiFrame().hoverText = item.name;
                }
                if (!click) break;
                if (mercenary.IsListPanel() || mercenary.IsStatPanel() || row >= mercenary.SlotCount())
                    (void)SubmitMercenaryChoice(callbackWindow, row, mercenary.count);
                else if (MercenaryNativeEnabled(mercenary, row)) {
                    message.selectedInput = row;
                    if ((state & MouseFlag_LDblClickEvent) || mercenary.workbenchPage == L'M')
                        (void)SubmitMercenaryChoice(callbackWindow, row, mercenary.count);
                }
                return 1;
            }
            return 0;
        }
        if ((state & MouseFlag_LDownEvent) != 0) {
            if (hit(MercenaryPanelPrimaryRect(mercenary.kind, currentWindow->width, currentWindow->height, mercenary.dashboard))) {
                dialog.message.options &= ~kMercenaryGamepad;
                (void)SubmitMercenaryChoice(callbackWindow, dialog.message.selectedInput, mercenary.count);
                return 1;
            }
            if (hit(MercenaryPanelBackRect(mercenary.kind, currentWindow->width, currentWindow->height, mercenary.dashboard))) {
                (void)ReturnFromMercenaryDialog(callbackWindow);
                return 1;
            }
            const int width = currentWindow->width, height = currentWindow->height;
            for (const auto& [controlRow, rect] : {
                    std::pair{mercenary.filterRow, MercenaryPanelFilterRect(mercenary.kind, width, height)},
                    std::pair{mercenary.previousRow, MercenaryPanelPreviousRect(mercenary.kind, width, height)},
                    std::pair{mercenary.nextRow, MercenaryPanelNextRect(mercenary.kind, width, height)},
                    std::pair{mercenary.recallRow, MercenaryPanelRecallAllRect(mercenary.kind, width, height)},
                    std::pair{mercenary.kind == MercenaryPanelKind::roster && !mercenary.dashboard ? mercenary.backRow : -1,
                        MercenaryPanelArchiveRect(mercenary.kind, width, height)}}) {
                if (controlRow >= 0 && hit(rect)) {
                    (void)SubmitMercenaryChoice(callbackWindow,controlRow,mercenary.choiceCount);
                    return 1;
                }
            }
        }
        for (int row = 0; row < mercenary.count; ++row) {
            const auto rect = MercenaryPanelRowRect(mercenary.kind,
                currentWindow->width, currentWindow->height, row, mercenary.count, mercenary.dashboard);
            if (!hit(rect)) continue;
            dialog.message.hoveredRow = row + dialog.message.firstSelectableLine;
            if ((state & (MouseFlag_LDownEvent | MouseFlag_LDblClickEvent)) != 0) {
                dialog.message.selectedInput = row;
                dialog.message.options &= ~kMercenaryGamepad;
                if ((state & MouseFlag_LDblClickEvent) != 0)
                    (void)SubmitMercenaryChoice(callbackWindow,row,mercenary.count);
                return 1;
            }
            break;
        }
        return 0;
    }
    WindowInstance* window = currentWindow;
    const auto inputX = static_cast<std::int16_t>(window->x + 24);
    const auto inputWidth = static_cast<std::int16_t>(window->width - 48);
    std::int32_t consumed = 0;
    std::int32_t selected = 0;
    if (inputCount > 0) {
        do {
            const std::int32_t top = dialog.message.inputY[selected] + window->y;
            if (cg::ui::HitTestMouseRect_5049A0(*callbackWindow.ownerSession, inputX, top, inputX + inputWidth, top + 16, -1) != 0) {
                break;
            }
            inputCount = std::bit_cast<std::int8_t>(dialog.message.inputCount);
            ++selected;
            if (selected < inputCount) {
                window = currentWindow;
            }
        } while (selected < inputCount);
        window = currentWindow;
    }
    if (selected < std::bit_cast<std::int8_t>(dialog.message.inputCount)) {
        if (selected != dialog.message.selectedInput) {
            const std::int32_t top = dialog.message.inputY[selected] + window->y;
            cg::render::DrawGraphicHover(
                static_cast<std::uint16_t>(inputX), static_cast<std::uint16_t>(top),
                static_cast<std::uint16_t>(inputX + inputWidth), static_cast<std::uint16_t>(top + 16),
                223, callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex, 0);
            if ((state & MouseFlag_LDownEvent) != 0) {
                const std::int32_t previous = dialog.message.selectedInput;
                if (previous >= 0) {
                    dialog.message.inputTexts[previous] = input::ContextText(dialog.input);
                }
                if (auto* const element8 = currentWindow->FindElementById(WindowDialogElementId::Element8); element8) element8->visible = 1;
                const std::int16_t inputY = dialog.message.inputY[selected];
                const std::int32_t y = inputY + currentWindow->y;
                static_cast<void>(WindowInput_ActivateElement(*callbackWindow.ownerSession, &dialog.inputPrototype, inputX, y, 0));
                input::SetContext_44B330(*callbackWindow.ownerSession, &dialog.input);
                window = currentWindow;
                auto* const element82 = window->FindElementById(WindowDialogElementId::Element8);
                if (element82) {
                    callbackWindow.ownerSession->UiFrame().native.pointer.focusedElementData = element82->data.input;
                }
                if (auto* const element83 = window->FindElementById(WindowDialogElementId::Element8); element83) element83->data.input->context = &dialog.input;
                const std::wstring* const texts = dialog.message.inputTexts.data();
                dialog.message.selectedInput = selected;
                input::LoadInitialText_44A160(*callbackWindow.ownerSession, texts[selected]);
                consumed = 1;
            }
        }
    } else if (dialog.message.firstSelectableLine > 0) {
        const auto left = static_cast<std::int16_t>(window->x + 22);
        const auto top = static_cast<std::int16_t>(window->y + 18);
        const auto width = static_cast<std::int16_t>(window->width - 48);
        std::int32_t lineCount = dialog.message.lineCount;
        std::int32_t offset = 0;
        std::int32_t row = 0;
        while (row < lineCount) {
            if (cg::ui::HitTestMouseRect_5049A0(*callbackWindow.ownerSession, left, top + offset, left + width, top + offset + 20, -1) != 0) {
                lineCount = dialog.message.lineCount;
                if (row < lineCount) {
                    dialog.message.hoveredRow = row;
                }
                break;
            }
            const std::int32_t lineHeight = dialog.message.lineHeight;
            lineCount = dialog.message.lineCount;
            offset += lineHeight;
            ++row;
        }
        const std::int32_t lineHeight = dialog.message.lineHeight;
        row = dialog.message.firstSelectableLine;
        offset = row * lineHeight;
        if (row < lineCount) {
            bool found = false;
            do {
                if (cg::ui::HitTestMouseRect_5049A0(*callbackWindow.ownerSession,
                        left, top + offset, left + width, top + offset + 20, -1) != 0) {
                    found = true;
                    break;
                }
                const std::int32_t currentLineHeight = dialog.message.lineHeight;
                lineCount = dialog.message.lineCount;
                offset += currentLineHeight;
                ++row;
            } while (row < lineCount);
            if (found && row < dialog.message.lineCount
                && !dialog.message.lines[row].text.empty() && row >= 0) {
                cg::render::DrawGraphicHover(
                    static_cast<std::uint16_t>(left), static_cast<std::uint16_t>(top + offset),
                    static_cast<std::uint16_t>(left + width), static_cast<std::uint16_t>(top + offset + 20),
                    223, callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex, 0);
                if ((state & MouseFlag_LDownEvent) != 0) {
                    const std::int32_t previous = dialog.message.selectedInput;
                    if (previous >= 0) {
                        dialog.message.inputTexts[previous] = input::ContextText(dialog.input);
                    }
                    const WindowDialogReplyCallback reply = dialog.message.reply;
                    if (reply != nullptr) {
                        const std::uint8_t count = dialog.message.inputCount;
                        const std::int32_t first = dialog.message.firstSelectableLine;
                        const std::wstring* const texts = dialog.message.inputTexts.data();
                        if (reply(*callbackWindow.ownerSession, 0, row - first, texts, count) != 0) {
                            currentWindow->state |= 0x8000u;
                            dialog.message.closeCallbackPending = 0;
                        }
                    }
                    consumed = 1;
                }
            }
        }
    }
    return (dialog.message.options & 1u) != 0 ? 1 : consumed;
}

// 原函数：0x0049DA30。
static std::int32_t WindowDialog_Reply(
    session::ClientSession& session, const std::int32_t button, const std::int32_t row,
    const std::wstring* const texts, const std::uint8_t inputCount)
{
    auto& npcDialog = session.WorldScene().npcDialog;
    auto& dialog = session.UiFrame().native.dialog;
    std::wstring reply;
    if (button == 0) {
        if (row < 0) { npcDialog.type = -1; }
    } else {
        if (dialog.reply.type == 2) {
            cg::core::NullSub_509080();
            reply = input::EscapeText(std::to_wstring(-dialog.reply.firstLine));
        } else if (dialog.reply.type == 35) {
            if ((button & 1) != 0) {
                if (texts[0].empty() && texts[1].empty()) { return 0; }
                if (input::IsValidDelimitedFieldText_476740(texts[0]) == 0) { return 0; }
                if (input::IsValidDelimitedFieldText_476740(texts[1]) == 0) { return 0; }
                if (input::ContainsPipeOrBackslash_45E770(texts[0]) == 1) { return 0; }
                if (input::ContainsPipeOrBackslash_45E770(texts[1]) == 1) { return 0; }
            }
            cg::core::NullSub_509080();
            const std::wstring first = input::EscapeText(texts[0]);
            cg::core::NullSub_509080();
            const std::wstring second = input::EscapeText(texts[1]);
            reply = input::EscapeText(first + L"|" + second);
        } else {
            cg::core::NullSub_509080();
            reply = input::EscapeText(inputCount == 1 ? std::wstring_view(texts[0]) : std::wstring_view{});
        }
        // 原255B协议预算保留；动态编辑正文不在此静默截断。
        if (cg::text::ToGbk(reply).size() >= 255) {
            throw cg::text::GbkStorageError(ERROR_INSUFFICIENT_BUFFER, std::system_category(), "回复超过GBK协议字段容量");
        }
        const std::int32_t target = dialog.reply.target;
        const std::int32_t request = dialog.reply.request;
        const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
        const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
        if (session.Connection().SendDialogResponse(x, y, request, target, button,
                reply) != network::SendResult::Queued) { return 0; }
        npcDialog.type = -1;
        static_cast<void>(audio::PlaySe_52C450(session, 79, 320));
        static_cast<void>(audio::PlaySe_52C450(session, 57, 320));
    }
    if (row >= 0) {
        cg::core::NullSub_509080();
        reply = input::EscapeText(std::to_wstring(row + 1));
        const std::int32_t target = dialog.reply.target;
        const std::int32_t request = dialog.reply.request;
        const std::int32_t y = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
        const std::int32_t x = static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
        if (session.Connection().SendDialogResponse(x, y, request, target, 0,
                reply) != network::SendResult::Queued) { return 0; }
        npcDialog.type = -1;
        static_cast<void>(audio::PlaySe_52C450(session, 79, 320));
    }
    return 1;
}

// 原函数：0x0049DDB0。
static void WindowDialog_ParseGraphicTag(session::ClientSession& session, const char* const text, std::int16_t x, std::int16_t y)
{
    if (text[0] != 'g' || text[1] != ',') {
        return;
    }
    // 原32B区跨字段复用；空格只跳过写入，不压缩索引或初始化残留。
    std::array<char, 32> number;
    const char* cursor = text + 2;
    std::int32_t index = 0;
    while (cursor[index] != '\0' && cursor[index] != ',' && cursor[index] != '(') {
        if (cursor[index] != ' ') {
            number[index] = cursor[index];
        }
        ++index;
    }
    const char delimiter = cursor[index];
    number[index] = '\0';
    cursor += index + 1;
    const std::int32_t imageNo = std::atoi(number.data());
    std::uint8_t direction = 0;
    if (delimiter == ',') {
        ++cursor;
        index = 0;
        while (cursor[index] != '\0' && cursor[index] != ',' && cursor[index] != '(') {
            if (cursor[index] != ' ') {
                number[index] = cursor[index];
            }
            ++index;
        }
        number[index] = '\0';
        cursor += index + 1;
        direction = static_cast<std::uint8_t>(std::atoi(number.data()));
    }
    const char* const coordinates = const_cast<char*>(std::strchr(cursor, '('));
    if (coordinates != nullptr) {
        cursor = coordinates + 1;
        if (const_cast<char*>(std::strchr(cursor, ')')) != nullptr) {
            index = 0;
            while (cursor[index] != '\0' && cursor[index] != ',') {
                if (cursor[index] != ' ') {
                    number[index] = cursor[index];
                }
                ++index;
            }
            number[index] = '\0';
            cursor += index + 1;
            x = static_cast<std::int16_t>(std::atoi(number.data()));
            index = 0;
            while (cursor[index] != '\0' && cursor[index] != ',') {
                if (cursor[index] != ' ') {
                    number[index] = cursor[index];
                }
                ++index;
            }
            number[index] = '\0';
            y = static_cast<std::int16_t>(std::atoi(number.data()));
        }
    }
    WindowDialog_AddImage(session, 1, imageNo, direction, x, y);
}

// SRD01：原49D2E0完整515条；三阶段分派/原六处存放解析合并条件、fresh窗口与Y-X RNG/状态发布保持。
// 原函数：0x0049D2E0。
static void WindowDialog_Route(
    session::ClientSession& session,
    const std::int32_t type, const std::int32_t value, const std::int32_t request,
    const std::int32_t target, char* const text)
{
    auto& npcDialog = session.WorldScene().npcDialog;
    std::int32_t currentType = npcDialog.type;
    if (currentType >= 0 && type != currentType) {
        // 先解除旧对话状态并完成关闭，旧窗release不能消费随后发布的新数据。
        npcDialog.type = -1;
        if (currentType == 32) {
            for (WindowInstance*& window : WindowRuntime_Windows(session)) {
                if (window != nullptr && window->id == WindowId_TextList) {
                    WindowRuntime_Close(window);
                    window = nullptr;
                }
            }
        }
        WindowRuntime_CloseByCategory(session, 3);
        currentType = -1;
    }
    cg::yobi::YobiAction* created = nullptr;
    if (currentType >= 0) {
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
                currentType = -1;
                npcDialog.type = -1;
            }
            break;
        default:
            break;
        }
    }
    bool enterNewType = false;
    if (type == currentType) {
        switch (currentType) {
        case 21: {
            npcDialog.type = type;
            npcDialog.value = value;
            npcDialog.request = request;
            npcDialog.target = target;
            const std::int32_t y =
                static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
            const std::int32_t x =
                static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
            static_cast<void>(WindowProfile_SaveOrigin(session, x, y));
            WindowMessageBoard_ReceiveRecords(session, value, text);
            static_cast<void>(WindowRuntime_CreateAnimation(session, WindowId_MessageBoard, 1, 0, nullptr));
            break;
        }
        case 23:
        case 33:
            if (WindowBank_ReceiveStorageData(session, text) != 0) {
                if (WindowRuntime_States(session)[WindowId_Bank].window != nullptr) {
                    break;
                }
                created = cg::yobi::CreateBankWindowOpeningAnimation_4ABEF0(session, type == 33 ? 1 : 0, request, target, 1, 0);
                if (created != nullptr) {
                    break;
                }
            }
            if (WindowRuntime_States(session)[WindowId_Bank].window == nullptr) {
                enterNewType = true;
            }
            break;
        case 34:
            if (WindowBank_ReceiveStorageData(session, text) != 0) {
                if (WindowRuntime_States(session)[WindowId_ItemStorage].window != nullptr) {
                    break;
                }
                created = cg::yobi::CreateItemStorageWindowOpeningAnimation_4ACE80(session, 0, request, target, 0, 1, 0);
                if (created != nullptr) {
                    break;
                }
            }
            if (WindowRuntime_States(session)[WindowId_ItemStorage].window == nullptr) {
                enterNewType = true;
            }
            break;
        case 32:
            if (WindowRuntime_States(session)[WindowId_TextList].window == nullptr) {
                enterNewType = true;
            } else {
                WindowTextList_ContinueDialog(session, text);
            }
            break;
        default:
            break;
        }
    }
    if (!enterNewType && npcDialog.type >= 0) {
        return;
    }
    npcDialog.type = type;
    npcDialog.value = value;
    npcDialog.request = request;
    npcDialog.target = target;
    const std::int32_t y =
        static_cast<std::int32_t>(session.WorldScene().map.crypt->playerY);
    const std::int32_t x =
        static_cast<std::int32_t>(session.WorldScene().map.crypt->playerX);
    static_cast<void>(WindowProfile_SaveOrigin(session, x, y));
    switch (type) {
    case 0:
    case 1:
    case 2:
    case 35:
        static_cast<void>(WindowDialog_OpenText(session, 86, 98, 468, 260, 245300, value, request, target, text));
        return;
    case 10:
    case 11:
        static_cast<void>(WindowDialog_OpenText(session, 32, 12, 576, 432, 245300, value, request, target, text));
        return;
    case 5:
        static_cast<void>(WindowShopChoice_OpenBuySell(session, text));
        return;
    case 6:
        created = WindowShop_OpenBuy(session, text);
        return;
    case 7:
        created = WindowShop_OpenSell(session, text);
        return;
    case 16:
        static_cast<void>(WindowShopChoice_OpenSkillChoice(session, text));
        return;
    case 17:
        static_cast<void>(WindowPetSkillChoice_OpenLearn(session, text));
        return;
    case 18:
        static_cast<void>(WindowPetSkillChoice_OpenForget(session, text));
        return;
    case 19:
        static_cast<void>(WindowDialog_OpenHealing(session, 96, 108, 448, 240, 245300, value, request, target, text));
        return;
    case 20:
        static_cast<void>(WindowShop_OpenIdentify(session, text));
        return;
    case 21:
        WindowMessageBoard_ReceiveRecords(session, value, text);
        static_cast<void>(WindowRuntime_CreateAnimation(session, WindowId_MessageBoard, 1, 0, nullptr));
        return;
    case 22:
        static_cast<void>(WindowShop_OpenRepair(session, text));
        return;
    case 23:
    case 33:
        if (WindowBank_ReceiveStorageData(session, text) != 0 && WindowRuntime_States(session)[WindowId_Bank].window == nullptr) {
            created = cg::yobi::CreateBankWindowOpeningAnimation_4ABEF0(session, type == 33 ? 1 : 0, request, target, 1, 0);
        }
        if (created == nullptr && WindowRuntime_States(session)[WindowId_Bank].window == nullptr) {
            npcDialog.type = -1;
        }
        return;
    case 24:
        static_cast<void>(WindowPetSkillChoice_OpenPetSkills(session, text));
        return;
    case 25:
        WindowPetSkillChoice_ReceivePetCandidates(session, text);
        return;
    case 26:
    case 44:
        WindowPetSkillChoice_ReceiveSelectedPetSkills(session, text);
        return;
    case 27:
        static_cast<void>(WindowShopChoice_OpenExchangeChoice(session, text));
        return;
    case 28:
        static_cast<void>(WindowShop_OpenExchange(session, text));
        return;
    case 29:
        static_cast<void>(WindowInventory_OpenSpecialSelection(session, text));
        return;
    case 30:
        static_cast<void>(WindowShopChoice_OpenGiveReceiveChoice(session, text));
        return;
    case 31:
        static_cast<void>(WindowShop_OpenItemDetails(session, text));
        return;
    case 32:
        static_cast<void>(WindowTextList_Open(session, request, target, text));
        return;
    case 34:
        if (WindowBank_ReceiveStorageData(session, text) != 0 && WindowRuntime_States(session)[WindowId_ItemStorage].window == nullptr) {
            created = cg::yobi::CreateItemStorageWindowOpeningAnimation_4ACE80(session, 0, request, target, 0, 1, 0);
        }
        if (created == nullptr && WindowRuntime_States(session)[WindowId_ItemStorage].window == nullptr) {
            npcDialog.type = -1;
        }
        return;
    case 36:
        static_cast<void>(WindowAppearance_Open(session, request, target, text));
        return;
    case 37:
        static_cast<void>(WindowAppearance_OpenDialogPreview(session, value, request, target, text));
        return;
    case 42:
        static_cast<void>(WindowPetSkillChoice_OpenPetSkillsByTribe(session, text));
        return;
    case 43:
        WindowPetSkillChoice_ReceiveTribeCandidates(session, text);
        return;
    case 45:
        static_cast<void>(WindowShopChoice_OpenFirstCommandList(session, text));
        return;
    case 46:
        static_cast<void>(WindowCrystalShop_Open(session, text));
        return;
    case 47:
        static_cast<void>(WindowShopChoice_OpenSecondCommandList(session, text));
        return;
    case 48:
        static_cast<void>(WindowCrystalExchangeShop_Open(session, text));
        return;
    default:
        return;
    }
}

// 原函数：0x0050E130。
static void WindowDialog_RouteReply(
    cg::network::CgConnection& connection, const std::int32_t type, const std::int32_t value,
    const std::int32_t request, const std::int32_t target, char* const text)
{
    auto& npcDialog = connection.Owner().WorldScene().npcDialog;
    if (value == -1) {
        if (type != npcDialog.type) {
            return;
        }
        if (target != npcDialog.target) {
            return;
        }
        WindowRuntime_CloseByCategory(connection.Owner(), 3);
        npcDialog.type = -1;
        return;
    }
    WindowDialog_Route(connection.Owner(), type, value, request, target, text);
    cg::yobi::YobiAction* const action = world::FindObjectYobi_4462B0(connection.Owner(), target);
    world::FaceWorldActorTowardPlayer_43D860(connection.Owner(), action);
}

// 原函数：0x0049DF30。
static cg::yobi::YobiAction* WindowDialog_OpenText(
    session::ClientSession& session, const std::int32_t x, const std::int32_t y,
    const std::int32_t width, const std::int32_t height,
    const std::int32_t imageNo, const std::int32_t buttons,
    const std::int32_t request, const std::int32_t target, char* text)
{
    auto& npcDialog = session.WorldScene().npcDialog;
    auto& dialog = session.UiFrame().native.dialog;
    WindowDialog_Reset(session);
    dialog.reply.type = npcDialog.type;
    dialog.reply.request = request;
    dialog.reply.target = target;
    input::UnescapeLegacyTextAndNotify_52D2F0(text);
    const std::int32_t buttonHeight = buttons != 0 ? 24 : 0;
    const std::int32_t type = dialog.reply.type;
    std::int32_t inputHeight = 0;
    if (type == 1 || type == 11) {
        inputHeight = 28;
        dialog.inputY[0] = static_cast<std::int16_t>(height - buttonHeight - 44);
    }
    if (npcDialog.type == 35) {
        const std::int32_t contentHeight = height - inputHeight - buttonHeight;
        dialog.inputY[0] = static_cast<std::int16_t>(contentHeight - 118);
        dialog.inputY[1] = static_cast<std::int16_t>(contentHeight - 67);
    }
    std::int32_t lineHeight = 16;
    dialog.reply.firstLine = 0;
    if (type == 2) {
        lineHeight = 20;
        dialog.reply.firstLine = network::ParseDelimitedInteger_52CFA0(text, '\n', 1);
        if (char* const delimiter = std::strchr(text, '\n')) text = delimiter + 1;
        if ((dialog.reply.firstLine == 1 || dialog.reply.firstLine == 2) && buttons == 2) {
            const auto decoded = cg::text::FromGbkWide(text);
            std::wstring_view body(decoded);
            std::array<std::wstring_view, MercenaryDialogLayout::maxChoices + 2> parts{};
            std::size_t count = 0;
            while (!body.empty() && count < parts.size()) {
                const auto next = body.find(L'\n');
                auto part = body.substr(0, next);
                if (!part.empty() && part.back() == L'\r') part.remove_suffix(1);
                parts[count++] = part;
                body = next == body.npos ? std::wstring_view{} : body.substr(next + 1);
            }
            const auto headerLines = static_cast<std::size_t>(dialog.reply.firstLine);
            if (body.empty() && count > headerLines && count - headerLines <= MercenaryDialogLayout::maxChoices) {
                const auto choiceCount = count - headerLines;
                const auto catalogue = headerLines == 2 ?
                    ParseMercenaryCatalogue(parts[1], static_cast<int>(choiceCount)) : MercenaryDialogLayout{};
                const auto panel = headerLines == 2 ? catalogue.kind :
                    ClassifyMercenaryPanel(parts[0], {parts.data() + 1, choiceCount});
                if (panel != MercenaryPanelKind::none) {
                    const bool workbench = panel == MercenaryPanelKind::workbench;
                    const bool horizontalCards = panel == MercenaryPanelKind::catalogue ||
                        (panel == MercenaryPanelKind::roster && catalogue.structured && !catalogue.dashboard);
                    const int panelWidth = catalogue.nativePanel ?
                        (catalogue.IsListPanel() ? 344 : catalogue.IsStatPanel() ? 780 : 600) : workbench ?
                        std::clamp(render::GetRendererLogicalWidth() - 24, 600, kMercenaryWorkbenchWidth) :
                        catalogue.dashboard ?
                        std::clamp(render::GetRendererLogicalWidth() - 24,600,kMercenaryDashboardWidth) : horizontalCards ?
                        std::clamp(render::GetRendererLogicalWidth() - 24, 600, kMercenaryCatalogueWidth) :
                        kMercenaryPanelWidth;
                    const int panelHeight = catalogue.nativePanel ? (catalogue.IsListPanel() ?
                        std::max(293, 87 + catalogue.count * 32) : catalogue.IsStatPanel() ? 490 : 410) :
                        workbench ? kMercenaryWorkbenchHeight :
                        catalogue.dashboard ? kMercenaryDashboardHeight :
                        horizontalCards ? kMercenaryCatalogueHeight :
                        panel == MercenaryPanelKind::roster ? kMercenaryRosterHeight : kMercenaryManagementHeight;
                    dialog.lines[0].text = parts[0];
                    if (catalogue.structured) dialog.lines.back().text = parts[1];
                    for (std::size_t row = 0; row < choiceCount; ++row)
                        dialog.lines[row + 1].text = parts[row + headerLines];
                    return WindowDialog_Open(session, (640 - panelWidth) / 2, (480 - panelHeight) / 2,
                        panelWidth, panelHeight, imageNo, buttons, dialog.lines.data(),
                        static_cast<int>(choiceCount + 1), lineHeight, 1, 0, nullptr, 0, 2,
                        catalogue.structured ? kMercenaryCatalogue :
                            panel == MercenaryPanelKind::roster ? kMercenaryRoster : kMercenaryManagement,
                        &WindowDialog_Reply, nullptr, 1, 0);
                }
            }
        }
    }
    const std::int32_t columns = cg::yobi::CalculateDialogTextColumns_49C5C0(static_cast<std::int16_t>(width));
    const std::int32_t lines = cg::yobi::CalculateDialogVisibleLines_49C5E0(
        static_cast<std::int16_t>(height - inputHeight), buttons, lineHeight);
    char* marker = input::FindLegacyByte_44B4A0(text, "@");
    while (marker != nullptr) {
        char* const content = marker + 1;
        if (content[0] == '@') {
            content[1] = static_cast<char>(0xFF);
        } else if (content[0] == 'g' && content[1] == ',') {
            char* const end = input::FindLegacyByte_44B4A0(content, "@");
            if (end == nullptr) {
                break;
            }
            *end = '\0';
            WindowDialog_ParseGraphicTag(session, content,
                static_cast<std::int16_t>(static_cast<std::int16_t>(width) / 2),
                static_cast<std::int16_t>(static_cast<std::int16_t>(height) / 2));
            std::memset(marker, 0xFF, static_cast<std::size_t>(end - marker + 1));
        }
        marker = input::FindLegacyByte_44B4A0(content, "@");
    }
    char* output = text;
    for (char* cursor = text; ; ++cursor) {
        if (static_cast<std::uint8_t>(*cursor) == 0xFFu) {
            continue;
        }
        *output = *cursor;
        if (*cursor == '\0') {
            break;
        }
        ++output;
    }
    for (std::int32_t row = 0; row < lines; ++row) {
        static_cast<void>(input::ExtractDialogTextLine(dialog.lines[row].text, text, row, columns));
    }
    const auto first = dialog.reply.firstLine;
    const bool careMenu = type == 2 && first > 0 && first <= lines - 2 &&
        dialog.lines[0].text.starts_with(L"佣兵整备") && dialog.lines[first].text == L"恢复生命与魔力" &&
        dialog.lines[first + 1].text == L"治疗佣兵和宠物";
    bool careQuote = false;
    if (type == 0 && buttons == 12) {
        for (int row = 0; row < lines; ++row)
            if (dialog.lines[row].text.starts_with(L"治疗费用 ")) careQuote = true;
    }
    if (careMenu || careQuote) {
        constexpr int panelHeight = 298;
        return WindowDialog_Open(session, x, (480 - panelHeight) / 2, width, panelHeight,
            imageNo, buttons, dialog.lines.data(), lines, lineHeight, first, 0,
            nullptr, 0, 2, 0, &WindowDialog_Reply, nullptr, 1, 0);
    }
    if (npcDialog.type == 35) {
        return WindowDialog_Open(
            session, x, y, width, height, imageNo, buttons, dialog.lines.data(),
            lines, lineHeight, dialog.reply.firstLine, 2, dialog.inputY.data(),
            columns, 2, 2, &WindowDialog_Reply, nullptr, 1, 0);
    }
    return WindowDialog_Open(
        session, x, y, width, height, imageNo, buttons, dialog.lines.data(),
        lines, lineHeight, dialog.reply.firstLine, inputHeight != 0 ? 1 : 0,
        inputHeight != 0 ? dialog.inputY.data() : nullptr,
        columns, 2, 0, &WindowDialog_Reply, nullptr, 1, 0);
}

// 原函数：0x0049E1D0。
static std::int32_t WindowDialog_DrawHealing(
    session::ClientSession& session, WindowInstance* const window, const std::int32_t button,
    std::int32_t row, const std::int32_t)
{
    auto& uiFrame = session.UiFrame();
    auto& dialog = session.UiFrame().native.dialog;
    static_cast<void>(cg::yobi::CalculateDialogTextColumns_49C5C0(static_cast<std::int16_t>(window->width)));
    const std::int32_t visibleLines = cg::yobi::CalculateDialogVisibleLines_49C5E0(
        static_cast<std::int16_t>(window->height), 1, 16);
    if (button != 0) {
        uiFrame.hoverText = L"不治疗了。";
    }
    std::wstring buffer;
    for (std::int32_t index = 0; index < 7; ++index) {
        if (dialog.healing[index].level != 0) {
            cg::text::FormatTo(buffer, L"{:7} G", dialog.healing[index].cost);
            static_cast<void>(render::DrawText_456780(
                static_cast<std::int16_t>(window->x + 336),
                static_cast<std::int16_t>(window->y + index * 16 + 52),
                3, 0, 0, buffer, 0, static_cast<std::int8_t>(session.UiFrame().hoverFramePaletteIndex)));
            if (index < 6) {
                const std::int32_t imageIndex = WindowItem_HealthImageLevel(dialog.healing[index].health);
                static_cast<void>(cg::render::DrawGraphic(
                    window->x + 68, window->y + index * 16 + 60,
                    223, gHealthImages57CBA4[imageIndex], 0, nullptr));
            }
        }
    }
    cg::text::FormatTo(buffer, L"               所持金 {:7} 金币", session.WorldScene().player->valueFC);
    static_cast<void>(render::DrawText_456780(
        static_cast<std::int16_t>(window->x + 24),
        static_cast<std::int16_t>(window->y + 7 * 16 + 68),
        3, 0, 0, buffer, 0, static_cast<std::int8_t>(session.UiFrame().hoverFramePaletteIndex)));
    if (row >= visibleLines) {
        row = -1;
    }
    // row=-1时原前缀读取无论为何值都仍得到-1，只消去这次无结果读取。
    if (row != -1 && dialog.lines[row].text.empty()) {
        row = -1;
    }
    const std::int32_t first = dialog.reply.firstLine;
    if (row >= first && row <= 8) {
        const wchar_t* text;
        if (row == 8) {
            text = dialog.health != 0
                ? L"请求治疗所有受伤的人物。"
                : L"没有受伤的人物。";
        } else {
            text = dialog.healing[row - first].health != 0
                ? L"请求治疗此人物的伤势。"
                : L"此人物没有受伤。";
        }
        uiFrame.hoverText = text;
    }
    return 0;
}

// 原函数：0x0049E400。
static cg::yobi::YobiAction* WindowDialog_OpenHealing(
    session::ClientSession& session, const std::int32_t x, const std::int32_t y,
    const std::int32_t width, const std::int32_t height,
    const std::int32_t imageNo, const std::int32_t,
    const std::int32_t request, const std::int32_t target, const char* const text)
{
    auto& npcDialog = session.WorldScene().npcDialog;
    auto& dialog = session.UiFrame().native.dialog;
    WindowDialog_Reset(session);
    dialog.reply.type = npcDialog.type;
    dialog.reply.request = request;
    dialog.reply.target = target;
    for (auto& record : dialog.healing) {
        record.level = 0;
    }
    std::int32_t totalCost = 0;
    std::int32_t field = 1;
    dialog.health = 0;
    std::wstring buffer;
    char name[256];
    for (std::int32_t index = 0; index < 6; ++index) {
        auto& record = dialog.healing[index];
        record.level = network::ParseDelimitedInteger_52CFA0(text, '|', field++);
        if (record.level < 0) {
            record.level = 0;
            break;
        }
        record.health = network::ParseDelimitedInteger_52CFA0(text, '|', field++);
        static_cast<void>(network::ExtractDelimitedField_52CED0(text, '|', field++, 255, name));
        input::UnescapeLegacyTextAndNotify_52D2F0(name);
        record.name = cg::text::FromGbkWide(std::strlen(name) > 16 ? "???" : name);
        const std::int32_t cost = network::ParseDelimitedInteger_52CFA0(text, '|', field++);
        const std::int32_t totalHealth = dialog.health;
        record.cost = cost;
        totalCost += cost;
        dialog.health = totalHealth + record.health;
    }
    dialog.healing[6].level = 1;
    dialog.healing[6].cost = totalCost;
    buffer = L"         请选择治疗对象";
    dialog.lines[0].text = buffer;
    buffer = L"   Health   LV        Name             Gold";
    dialog.lines[1].text = buffer;
    for (std::int32_t index = 0; index < 6; ++index) {
        const auto& record = dialog.healing[index];
        if (record.level != 0) {
            buffer = std::format(L"           {:3}  {:<16}", record.level, record.name);
            dialog.lines[index + 2].text = buffer;
        } else {
            dialog.lines[index + 2].text.clear();
        }
    }
    buffer = L"           完整治疗";
    dialog.lines[8].text = buffer;
    buffer = L""; // 原String1@D68A7C虚拟零空格式，不借用593850。
    dialog.lines[9].text = buffer;
    dialog.lines[10].text = L"";
    dialog.reply.firstLine = 2;
    const std::int32_t columns = cg::yobi::CalculateDialogTextColumns_49C5C0(static_cast<std::int16_t>(width));
    const std::int32_t first = dialog.reply.firstLine;
    return WindowDialog_Open(
        session, x, y, width, height, imageNo, 2, dialog.lines.data(), first + 9,
        16, first, 0, nullptr, columns, 2, 0, &WindowDialog_Reply, &WindowDialog_DrawHealing, 1, 0);
}

} // namespace detail

// 窗口函数实现。

// 原函数：0x0050E110。
void WindowDialog_ReceiveReply(cg::network::CgConnection& networkConnection, const std::int32_t type, const std::int32_t value,
    const std::int32_t request, const std::int32_t target, char* const text)
{
    const auto& tactical = networkConnection.Owner().Tactical();
    if (networkConnection.Owner().WorldScene().gameplayRepliesSuppressed != 0 || tactical.Active() || tactical.view) {
        return;
    }
    if (networkConnection.Owner().WorldScene().logoutToTownPending != 0) {
        return;
    }
    const std::int32_t rippleGate = world::ReadRippleGateOnce(networkConnection.Owner());
    if (rippleGate != 0) {
        return;
    }
    detail::WindowDialog_RouteReply(networkConnection, type, value, request, target, text);
}

} // namespace cg::ui

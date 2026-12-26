#include "cg/session/ClientSession.hpp"
#include "cg/network/CgConnection.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/ui/HitTest.hpp"
#include "../WindowRuntimeInternal.hpp"
#include "../../world/PlayerState.hpp"
#include "../../world/WorldMapState.hpp"
#include "../../world/WorldUpdateDependencies.hpp"

namespace cg::ui {

// 固定元素ID；创建与业务查找使用同一枚举，0保留给自动分配。
enum class WindowTextListElementId : ElementId {
    DrawConfirmation = 1,
    ButtonClose = 2,
    EditTitle = 3,
    Element4 = 4,
    Element5 = 5,
    Element6 = 6,
    Element7 = 7,
    Element8 = 8,
    Element9 = 9,
    Element10 = 10,
    Element11 = 11,
    Element12 = 12,
    Element13 = 13,
    Element14 = 14,
    Element15 = 15,
    HandleVerticalScroll = 16,
    ButtonPreviousRow = 17,
    ButtonNextRow = 18,
    ButtonPreviousPage = 19,
    ButtonNextPage = 20,
    Scroll = 21,
    SubmitTitle = 22,
    SubmitSelection = 23,
    HandleItemSelection = 24,
    DrawBackgroundTooltip = 25,
    Element26 = 26,
};

namespace detail {

// 控件载荷、窗口状态、组件表与原型。


// 回调与内部函数前置声明。

// 原函数：0x004AD090。
static void WindowTextList_ReleaseLines(session::ClientSession& session); // 释放窗口51的行文本及原生指针表。

// 原函数：0x004AD0F0。
static std::uint32_t WindowTextList_RefreshLines(session::ClientSession& session, WindowInstance* window); // 九行刷新，返回末行含NUL长度。

// 原函数：0x004AD780。
static void WindowTextList_Release(WindowInstance&); // 51释放回调：行表、物品标记、条件关闭请求。

// 原函数：0x004AD800。
static std::int32_t WindowTextList_Update(WindowInstance& callbackWindow, std::int32_t value); // 51初始化、移动关闭及权限可见性。

// 原函数：0x004AD9F0。
static std::int32_t WindowTextList_Draw(WindowInstance& callbackWindow, std::int32_t unused); // 51滚动消费、标题输入及完整绘制。

// 原函数：0x004ADAA0。
static std::int32_t WindowTextList_DrawConfirmation(WindowInstance& callbackWindow, ElementId elementId, std::int32_t unused); // 51模态提示及固定确认按钮。

// 原函数：0x004ADBD0。
static std::int32_t WindowTextList_ButtonPreviousRow(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 上一行，bit400。

// 原函数：0x004ADC80。
static std::int32_t WindowTextList_ButtonNextRow(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 下一行，bit400。

// 原函数：0x004ADD50。
static std::int32_t WindowTextList_ButtonPreviousPage(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 上九行，bit2。

// 原函数：0x004ADE10。
static std::int32_t WindowTextList_ButtonNextPage(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 下九行，bit2。

// 原函数：0x004ADEF0。
static std::int32_t WindowTextList_Scroll(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 51滚轮，draw阶段再刷新文本。

// 原函数：0x004ADF40。
static std::int32_t WindowTextList_SubmitTitle(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 标题双次转义与N请求。

// 原函数：0x004AE170。
static std::int32_t WindowTextList_SubmitSelection(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 当前选择I请求，不预拒绝负值。

// 原函数：0x004AE260。
static std::int32_t WindowTextList_EditTitle(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 标题编辑焦点与InputContext借用。

// 原函数：0x004AE350。
static std::int32_t WindowTextList_HandleItemSelection(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 51物品选择落点/拖出与失效清理。

// 原函数：0x004AE5B0。
static std::int32_t WindowTextList_DrawBackgroundTooltip(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 仅在提示为空时填背景提示。

// 原函数：0x004AD780。
static void WindowTextList_Release(WindowInstance&);

// 原函数：0x004AD800。
static std::int32_t WindowTextList_Update(WindowInstance& callbackWindow, std::int32_t value);

// 原函数：0x004AD9F0。
static std::int32_t WindowTextList_Draw(WindowInstance& callbackWindow, std::int32_t value);

// 控件载荷、窗口状态、组件表与原型。


static WindowGraphicData gWindowGraphic5718A8 {0x3B539, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x005718A8。

static WindowGraphicData gWindowGraphic5718C0 {0x3BA6A, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x005718C0。

static WindowGraphicData gWindowGraphic5718D8 {0x3BA6B, 0, 0, 0, 0, 0x80FFFFFFu}; // 原全局：0x005718D8。

static WindowGraphicData gWindowGraphic5718F0 {0x3B598, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x005718F0。

static WindowGraphicData gWindowGraphic571908 {0x3B592, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00571908。

static WindowGraphicData gWindowGraphic571920 {0x3B595, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00571920。

static WindowGraphicData gWindowGraphic571938 {0x3B9F7, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00571938。

static WindowGraphicData gWindowGraphic571950 {0x3BA6C, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00571950。

static WindowGraphicData gWindowGraphic571968 {0x3B556, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00571968。

static WindowGraphicData gWindowGraphic571980 {0x3B559, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x00571980。

static WindowTextPrototype gWindowText571998 { // 原全局：0x00571998。
    {0, 12, 0, 0}, L"家族兽", // 原常量参考：0x00585E88。
};

static WindowTextPrototype gWindowTexts5719A0[9] { // 原全局：0x005719A0。
    {{0, 12, 0, 0}, L"状态"}, // 原常量参考：0x00585E80。
    {{0, 12, 0, 0}, L"状态"}, // 原常量参考：0x00585E80。
    {{0, 12, 0, 0}, L"状态"}, // 原常量参考：0x00585E80。
    {{0, 12, 0, 0}, L"状态"}, // 原常量参考：0x00585E80。
    {{0, 12, 0, 0}, L"状态"}, // 原常量参考：0x00585E80。
    {{0, 12, 0, 0}, L"状态"}, // 原常量参考：0x00585E80。
    {{0, 12, 0, 0}, L"状态"}, // 原常量参考：0x00585E80。
    {{0, 12, 0, 0}, L"状态"}, // 原常量参考：0x00585E80。
    {{0, 12, 0, 0}, L"状态"}, // 原常量参考：0x00585E80。
};

static std::uint32_t gWindowMouseFlagsD67898 = 0; // 原全局：0x00D67898。

static WindowElementPrototype gWindowElements5719E8[26] { // 原全局：0x005719E8。
    {WindowElementType_EventArea, 0, 0, 330, 110, 1, {.unusedValue = 0}, &WindowTextList_DrawConfirmation, -1, static_cast<ElementId>(WindowTextListElementId::DrawConfirmation)},
    {WindowElementType_Graphic, 211, 8, 11, 11, 1, {.graphic = &gWindowGraphic5718A8}, &WindowRuntime_ButtonClose, -1, static_cast<ElementId>(WindowTextListElementId::ButtonClose)},
    {WindowElementType_EventArea, 57, 30, 150, 12, 1, {.unusedValue = 0}, &WindowTextList_EditTitle, -1, static_cast<ElementId>(WindowTextListElementId::EditTitle)},
    {WindowElementType_Text, 57, 30, 0, 0, 1, {.text = &gWindowText571998}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowTextListElementId::Element4)},
    {WindowElementType_Input, 57, 30, 0, 0, 1, {.unusedValue = 0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowTextListElementId::Element5)},
    {WindowElementType_Text, 17, 64, 0, 0, 1, {.text = &gWindowTexts5719A0[0]}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowTextListElementId::Element6)},
    {WindowElementType_Text, 17, 81, 0, 0, 1, {.text = &gWindowTexts5719A0[1]}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowTextListElementId::Element7)},
    {WindowElementType_Text, 17, 98, 0, 0, 1, {.text = &gWindowTexts5719A0[2]}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowTextListElementId::Element8)},
    {WindowElementType_Text, 17, 115, 0, 0, 1, {.text = &gWindowTexts5719A0[3]}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowTextListElementId::Element9)},
    {WindowElementType_Text, 17, 132, 0, 0, 1, {.text = &gWindowTexts5719A0[4]}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowTextListElementId::Element10)},
    {WindowElementType_Text, 17, 149, 0, 0, 1, {.text = &gWindowTexts5719A0[5]}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowTextListElementId::Element11)},
    {WindowElementType_Text, 17, 166, 0, 0, 1, {.text = &gWindowTexts5719A0[6]}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowTextListElementId::Element12)},
    {WindowElementType_Text, 17, 183, 0, 0, 1, {.text = &gWindowTexts5719A0[7]}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowTextListElementId::Element13)},
    {WindowElementType_Text, 17, 200, 0, 0, 1, {.text = &gWindowTexts5719A0[8]}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowTextListElementId::Element14)},
    {WindowElementType_Graphic, 212, 75, 0, 14, 1, {.graphic = &gWindowGraphic5718F0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowTextListElementId::Element15)},
    {WindowElementType_MouseArea, 212, 75, 11, 136, 1, {.mouseFlags = &gWindowMouseFlagsD67898}, &WindowElement_HandleVerticalScroll, -1, static_cast<ElementId>(WindowTextListElementId::HandleVerticalScroll)},
    {WindowElementType_Graphic, 212, 65, 11, 11, 1, {.graphic = &gWindowGraphic571908}, &WindowTextList_ButtonPreviousRow, -1, static_cast<ElementId>(WindowTextListElementId::ButtonPreviousRow)},
    {WindowElementType_Graphic, 212, 210, 11, 11, 1, {.graphic = &gWindowGraphic571920}, &WindowTextList_ButtonNextRow, -1, static_cast<ElementId>(WindowTextListElementId::ButtonNextRow)},
    {WindowElementType_Graphic, 169, 225, 18, 18, 1, {.graphic = &gWindowGraphic571968}, &WindowTextList_ButtonPreviousPage, -1, static_cast<ElementId>(WindowTextListElementId::ButtonPreviousPage)},
    {WindowElementType_Graphic, 189, 225, 18, 18, 1, {.graphic = &gWindowGraphic571980}, &WindowTextList_ButtonNextPage, -1, static_cast<ElementId>(WindowTextListElementId::ButtonNextPage)},
    {WindowElementType_EventArea, 0, 0, 231, 305, 1, {.unusedValue = 0}, &WindowTextList_Scroll, -1, static_cast<ElementId>(WindowTextListElementId::Scroll)},
    {WindowElementType_Graphic, 165, 43, 57, 17, 1, {.graphic = &gWindowGraphic571938}, &WindowTextList_SubmitTitle, -1, static_cast<ElementId>(WindowTextListElementId::SubmitTitle)},
    {WindowElementType_Graphic, 74, 237, 57, 17, 1, {.graphic = &gWindowGraphic571950}, &WindowTextList_SubmitSelection, -1, static_cast<ElementId>(WindowTextListElementId::SubmitSelection)},
    {WindowElementType_EventArea, 15, 225, 48, 48, 1, {.unusedValue = 0}, &WindowTextList_HandleItemSelection, -1, static_cast<ElementId>(WindowTextListElementId::HandleItemSelection)},
    {WindowElementType_Graphic, 0, 0, 267, 305, 1, {.graphic = &gWindowGraphic5718C0}, &WindowTextList_DrawBackgroundTooltip, -1, static_cast<ElementId>(WindowTextListElementId::DrawBackgroundTooltip)},
    {WindowElementType_Graphic, 12, 27, 0, 0, 1, {.graphic = &gWindowGraphic5718D8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowTextListElementId::Element26)},
};

// 原型：窗口51；原全局：0x0054EB70。
WindowPrototype gWindowPrototypeTextList {0, 4, 100, 100, 231, 305, 0x80010101u, 26, gWindowElements5719E8, &WindowTextList_Update, &WindowTextList_Draw, &WindowTextList_Release}; // 51: 54EB70

// 窗口函数实现。

// 原函数：0x004AD090。
static void WindowTextList_ReleaseLines(session::ClientSession& session)
{
    auto& textList = session.UiFrame().native.textList;
    textList.lines.clear();
    textList.lineCount = 0;
}

// 原函数：0x004AD0F0。
static std::uint32_t WindowTextList_RefreshLines(session::ClientSession& session, WindowInstance* const window)
{
    auto& textList = session.UiFrame().native.textList;
    std::uint32_t result = 0;
    for (std::int32_t line = 0; line < 9; ++line) {
        const std::int32_t index = textList.scroll + line;
        const std::int32_t count = textList.lineCount;
        auto* const dataElement = window ? window->FindElementById(NativeElementKey(line + 5)) : nullptr;
        if (dataElement) {
            auto* const data = dataElement->data.text;
            const std::wstring_view source =
                index < count ? std::wstring_view(textList.lines[index]) : std::wstring_view{};
            result = static_cast<std::uint32_t>(source.size() + 1);
            data->text = source;
        }
    }
    return result;
}

// 两个生产入口共享原双遍算法；预计数的<=和实际末段推进30不能合并。
static void WindowTextList_RebuildLines(session::ClientSession& session, char* const text)
{
    auto& textList = session.UiFrame().native.textList;
    const std::wstring contents = cg::text::FromGbkWide(text);
    textList.lines = render::Font::split(contents, 0, 30 * render::GetFontMetrics(0).sWidth);
    textList.lineCount = static_cast<std::int32_t>(textList.lines.size());
}

// 原函数：0x004AD180。
cg::yobi::YobiAction* WindowTextList_Open(
    session::ClientSession& session,
    const std::int32_t request, const std::int32_t target, const char* const text)
{
    auto& textList = session.UiFrame().native.textList;
    textList.request = request;
    textList.target = target;
    std::array<char, 3072> buffer;
    if (network::ExtractDelimitedField_52CED0(text, '|', 1, 1023, buffer.data()) != 0) {
        return nullptr;
    }
    input::UnescapeLegacyTextAndNotify_52D2F0(buffer.data());
    textList.title = cg::text::FromGbkWide(buffer.data());
    WindowTextList_ReleaseLines(session);
    network::ExtractDelimitedField_52CED0(text, '|', 2, 1023, buffer.data());
    input::UnescapeLegacyTextAndNotify_52D2F0(buffer.data());
    WindowTextList_RebuildLines(session, buffer.data());
    return WindowRuntime_CreateAnimation(session, WindowId_TextList, 1, 0, nullptr);
}

// 原函数：0x004AD470。
void WindowTextList_ContinueDialog(session::ClientSession& session, const char* const text)
{
    auto& textList = session.UiFrame().native.textList;
    std::array<char, 3072> buffer;
    if (network::ExtractDelimitedField_52CED0(text, '|', 1, 1023, buffer.data()) != 0) {
        return;
    }
    input::UnescapeLegacyTextAndNotify_52D2F0(buffer.data());
    WindowInstance* const window = WindowRuntime_States(session)[WindowId_TextList].window;
    textList.title = cg::text::FromGbkWide(buffer.data());
    auto* const element4 = window ? window->FindElementById(WindowTextListElementId::Element4) : nullptr;
    if (element4) {
        auto* const title = element4->data.text;
        title->text = textList.title;
    }
    WindowTextList_ReleaseLines(session);
    network::ExtractDelimitedField_52CED0(text, '|', 2, 1023, buffer.data());
    input::UnescapeLegacyTextAndNotify_52D2F0(buffer.data());
    WindowTextList_RebuildLines(session, buffer.data());
    WindowInstance* const updatedWindow = WindowRuntime_States(session)[WindowId_TextList].window;
    if (updatedWindow != nullptr) {
        static_cast<void>(WindowTextList_RefreshLines(session, updatedWindow));
    }
}

// 原函数：0x004AD780。
static void WindowTextList_Release(WindowInstance& releasedWindow)
{
    auto& inventory = releasedWindow.ownerSession->UiFrame().native.inventory;
    auto& npcDialog = releasedWindow.ownerSession->WorldScene().npcDialog;
    auto& textList = releasedWindow.ownerSession->UiFrame().native.textList;
    WindowTextList_ReleaseLines(*releasedWindow.ownerSession);
    if (textList.selectedItem >= 0) {
        auto* const hover = reinterpret_cast<unsigned char*>(inventory.slotUseCounts.data());
        const unsigned char value = hover[textList.selectedItem];
        if (std::bit_cast<std::int8_t>(value) >= 0) {
            hover[textList.selectedItem] = static_cast<unsigned char>(value - 1);
        }
        textList.selectedItem = -1;
    }
    if (textList.closeRequest != 0) {
        const std::int32_t target = textList.target;
        const std::int32_t request = textList.request;
        const std::int32_t y =
            static_cast<std::int32_t>(releasedWindow.ownerSession->WorldScene().map.crypt->playerY);
        const std::int32_t x =
            static_cast<std::int32_t>(releasedWindow.ownerSession->WorldScene().map.crypt->playerX);
        static_cast<void>(releasedWindow.ownerSession->Connection().SendDialogResponse(x, y, request, target, 0, L"C"));
    }
    npcDialog.type = -1;
}

// 原函数：0x004AD800。
static std::int32_t WindowTextList_Update(WindowInstance& callbackWindow, const std::int32_t value)
{
    auto& npcDialog = callbackWindow.ownerSession->WorldScene().npcDialog;
    auto& textList = callbackWindow.ownerSession->UiFrame().native.textList;
    auto& inputs = callbackWindow.ownerSession->UiFrame().native.inputs;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    if (value == -1) {
        textList.selectedItem = -1;
        textList.scroll = 0;
        if (auto* const editTitleElement = currentWindow->FindElementById(WindowTextListElementId::EditTitle); editTitleElement) editTitleElement->visible = 1;
        if (auto* const element4 = currentWindow->FindElementById(WindowTextListElementId::Element4); element4) element4->visible = 1;
        if (auto* const element5 = currentWindow->FindElementById(WindowTextListElementId::Element5); element5) element5->visible = 0;
        auto* const element42 = currentWindow->FindElementById(WindowTextListElementId::Element4);
        if (element42) {
            auto* const title = element42->data.text;
            title->text = textList.title;
        }
        static_cast<void>(WindowTextList_RefreshLines(*callbackWindow.ownerSession, currentWindow));
        if (auto* const drawConfirmationElement = currentWindow->FindElementById(WindowTextListElementId::DrawConfirmation); drawConfirmationElement) drawConfirmationElement->visible = 0;
        textList.closeRequest = 1;
    }
    bool close = true;
    if (npcDialog.type == 32) {
        close = WindowProfile_CheckDistance(*callbackWindow.ownerSession, 1, 1) != 0;
    } else {
        textList.closeRequest = 0;
    }
    if (close) {
        currentWindow->state |= 0x8000u;
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 57, 320));
    }
    if (callbackWindow.ownerSession->UiFrame().inputState.currentContext != &inputs.textListTitle) {
        if (auto* const editTitleElement = currentWindow->FindElementById(WindowTextListElementId::EditTitle); editTitleElement) editTitleElement->visible = 1;
        if (auto* const element4 = currentWindow->FindElementById(WindowTextListElementId::Element4); element4) element4->visible = 1;
        if (auto* const element5 = currentWindow->FindElementById(WindowTextListElementId::Element5); element5) element5->visible = 0;
    }
    if ((static_cast<std::uint8_t>(cg::world::ReadGuildValue10514B4(*callbackWindow.ownerSession)) & 4u) != 0) {
        if (auto* const submitSelectionElement = currentWindow->FindElementById(WindowTextListElementId::SubmitSelection); submitSelectionElement) submitSelectionElement->visible = 0;
        if (textList.selectedItem >= 0) {
            if (auto* const submitSelectionElement2 = currentWindow->FindElementById(WindowTextListElementId::SubmitSelection); submitSelectionElement2) submitSelectionElement2->visible = 1;
        }
    }
    if (auto* const editTitleElement = currentWindow->FindElementById(WindowTextListElementId::EditTitle); editTitleElement) editTitleElement->visible = 0;
    if (auto* const submitTitleElement = currentWindow->FindElementById(WindowTextListElementId::SubmitTitle); submitTitleElement) submitTitleElement->visible = 0;
    if ((static_cast<std::uint8_t>(cg::world::ReadGuildValue10514B4(*callbackWindow.ownerSession)) & 0x80u) != 0) {
        if (auto* const editTitleElement2 = currentWindow->FindElementById(WindowTextListElementId::EditTitle); editTitleElement2) editTitleElement2->visible = 1;
        if (auto* const submitTitleElement2 = currentWindow->FindElementById(WindowTextListElementId::SubmitTitle); submitTitleElement2) submitTitleElement2->visible = 1;
    }
    if (auto* const submitSelectionElement = currentWindow->FindElementById(WindowTextListElementId::SubmitSelection); submitSelectionElement) submitSelectionElement->visible = 0;
    if ((static_cast<std::uint8_t>(cg::world::ReadGuildValue10514B4(*callbackWindow.ownerSession)) & 4u) != 0) {
        if (textList.selectedItem < 0) {
            return 1;
        }
        if (auto* const submitSelectionElement2 = currentWindow->FindElementById(WindowTextListElementId::SubmitSelection); submitSelectionElement2) submitSelectionElement2->visible = 1;
    }
    if (textList.selectedItem >= 0
        && callbackWindow.ownerSession->WorldScene().playerItems[textList.selectedItem].itemType == 53) {
        if (auto* const submitSelectionElement2 = currentWindow->FindElementById(WindowTextListElementId::SubmitSelection); submitSelectionElement2) submitSelectionElement2->visible = 1;
    }
    return 1;
}

// 原函数：0x004AD9F0。
static std::int32_t WindowTextList_Draw(WindowInstance& callbackWindow, const std::int32_t)
{
    auto& textList = callbackWindow.ownerSession->UiFrame().native.textList;
    auto& inputs = callbackWindow.ownerSession->UiFrame().native.inputs;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    if (auto* const element15 = currentWindow->FindElementById(WindowTextListElementId::Element15); element15) element15->visible = 1;
    if (textList.lineCount - 9 <= 0) {
        if (auto* const element152 = currentWindow->FindElementById(WindowTextListElementId::Element15); element152) element152->visible = 0;
    }
    WindowInstance* window = currentWindow;
    auto* const handleVerticalScrollElement = window->FindElementById(WindowTextListElementId::HandleVerticalScroll);
    if (handleVerticalScrollElement) {
        auto* const mouse = handleVerticalScrollElement->data.mouse;
        if ((static_cast<std::uint8_t>(mouse->flags) & 1u) != 0) {
            auto* const handleVerticalScrollElement2 = window->FindElementById(WindowTextListElementId::HandleVerticalScroll);
            if (handleVerticalScrollElement2) {
                textList.scroll = WindowScroll_ReadPosition(
                    handleVerticalScrollElement2, textList.lineCount - 9);
            }
            static_cast<void>(WindowTextList_RefreshLines(*callbackWindow.ownerSession, currentWindow));
            window = currentWindow;
        }
    }
    auto* const element5 = window->FindElementById(WindowTextListElementId::Element5);
    if (element5) {
        const std::int32_t y = window->y + element5->y;
        auto* const element52 = window->FindElementById(WindowTextListElementId::Element5);
        if (element52) {
            const std::int32_t x = window->x + element52->x;
            static_cast<void>(WindowInput_ActivateElement(*callbackWindow.ownerSession, &inputs.textListTitlePrototype, x, y, 2));
        }
    }
    WindowRuntime_DrawCurrent(callbackWindow);
    return 1;
}

// 原函数：0x004ADAA0。
static std::int32_t WindowTextList_DrawConfirmation(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t)
{
    auto& textList = callbackWindow.ownerSession->UiFrame().native.textList;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    render::GraphicDescriptor16 descriptor {};
    const std::uint32_t color = 0xFFFFFFFFu;
    descriptor.color = color;
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    std::int32_t imageNo = 243048;
    if (cg::ui::HitTestMouseRect_5049A0(*callbackWindow.ownerSession, 287, 218, 353, 235, -1) != 0) {
        imageNo = 243050;
        if ((static_cast<std::uint8_t>(platform::ReadSessionMouseEdgeButtons(*callbackWindow.ownerSession)) & platform::LegacyMouseEdge_LDown) != 0) {
            if (auto* const indexedElement = currentWindow->FindElementById(elementId); indexedElement) indexedElement->visible = 0;
            currentWindow->state &= ~2u;
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
            imageNo = 243049;
        }
    }
    static_cast<void>(cg::render::DrawGraphic(320, 227, 226, imageNo, 0, &descriptor));
    static_cast<void>(render::DrawText_456780(185, 185, 4, 0, 0, textList.modalText, 0, static_cast<std::uint8_t>(callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex)));
    cg::yobi::DrawNineGrid_49BE00(
        245300, 155, 155, 330, 110, 226, -1,
        std::bit_cast<std::int32_t>(std::uint32_t{0x80FFFFFF}), 74, 54);
    render::ClearTextQueueTail_456D50(3);
    return 1;
}

// 原函数：0x004ADBD0。
static std::int32_t WindowTextList_ButtonPreviousRow(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& textList = callbackWindow.ownerSession->UiFrame().native.textList;
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto* const graphicElement = currentWindow->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    std::int32_t result = 0;
    if ((state & MouseFlag_LRepeatDown) != 0) {
        if (textList.scroll > 0) {
            --textList.scroll;
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
        } else {
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
        }
        const std::int32_t position = textList.scroll;
        WindowInstance* const window = currentWindow;
        const std::int32_t maximum = textList.lineCount - 9;
        auto* const indexedElement = window->FindElementById(NativeElementKey(index - 1));
        if (indexedElement) {
            static_cast<void>(WindowScroll_SetPosition(indexedElement, maximum, position));
        }
        static_cast<void>(WindowTextList_RefreshLines(*callbackWindow.ownerSession, currentWindow));
        result = 1;
    }
    if (graphic) graphic->imageNo = 243090;
    if ((state & MouseFlag_Hover) != 0) {
        if (graphic) graphic->imageNo = 243092;
    }
    if ((state & MouseFlag_LHoldPhysical) != 0) {
        if (graphic) graphic->imageNo = 243091;
    }
    return result;
}

// 原函数：0x004ADC80。
static std::int32_t WindowTextList_ButtonNextRow(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& textList = callbackWindow.ownerSession->UiFrame().native.textList;
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto* const graphicElement = currentWindow->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    std::int32_t result = 0;
    if ((state & MouseFlag_LRepeatDown) != 0) {
        const std::int32_t last = textList.lineCount - 9;
        if (textList.scroll < (last < 0 ? 0 : last)) {
            ++textList.scroll;
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
        } else {
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
        }
        const std::int32_t position = textList.scroll;
        const std::int32_t maximum = textList.lineCount - 9;
        auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(index - 2));
        if (indexedElement) {
            static_cast<void>(WindowScroll_SetPosition(indexedElement, maximum, position));
        }
        static_cast<void>(WindowTextList_RefreshLines(*callbackWindow.ownerSession, currentWindow));
        result = 1;
    }
    if (graphic) graphic->imageNo = 243093;
    if ((state & MouseFlag_Hover) != 0) {
        if (graphic) graphic->imageNo = 243095;
    }
    if ((state & MouseFlag_LHoldPhysical) != 0) {
        if (graphic) graphic->imageNo = 243094;
    }
    return result;
}

// 原函数：0x004ADD50。
static std::int32_t WindowTextList_ButtonPreviousPage(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& textList = callbackWindow.ownerSession->UiFrame().native.textList;
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto* const graphicElement = currentWindow->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    std::int32_t result = 0;
    if ((state & MouseFlag_LDownEvent) != 0) {
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, textList.scroll > 0 ? 51 : 55, 320));
        textList.scroll -= 9;
        if (textList.scroll < 0) {
            textList.scroll = 0;
        }
        const std::int32_t position = textList.scroll;
        const std::int32_t maximum = textList.lineCount - 9;
        auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(index - 3));
        if (indexedElement) {
            static_cast<void>(WindowScroll_SetPosition(indexedElement, maximum, position));
        }
        static_cast<void>(WindowTextList_RefreshLines(*callbackWindow.ownerSession, currentWindow));
        result = 1;
    }
    if (graphic) graphic->imageNo = 243030;
    if ((state & MouseFlag_Hover) != 0) {
        if (graphic) graphic->imageNo = 243032;
    }
    if ((state & MouseFlag_LHoldPhysical) != 0) {
        if (graphic) graphic->imageNo = 243031;
    }
    return result;
}

// 原函数：0x004ADE10。
static std::int32_t WindowTextList_ButtonNextPage(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& textList = callbackWindow.ownerSession->UiFrame().native.textList;
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto* const graphicElement = currentWindow->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    std::int32_t result = 0;
    if ((state & MouseFlag_LDownEvent) != 0) {
        const std::int32_t last = textList.lineCount - 9;
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession,
            last > 0 && textList.scroll < last ? 51 : 55, 320));
        const std::int32_t maximum = textList.lineCount - 9;
        textList.scroll += 9;
        const std::int32_t limit = maximum < 0 ? 0 : maximum;
        if (textList.scroll > limit) {
            textList.scroll = limit;
        }
        const std::int32_t position = textList.scroll;
        auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(index - 4));
        if (indexedElement) {
            static_cast<void>(WindowScroll_SetPosition(indexedElement, maximum, position));
        }
        static_cast<void>(WindowTextList_RefreshLines(*callbackWindow.ownerSession, currentWindow));
        result = 1;
    }
    if (graphic) graphic->imageNo = 243033;
    if ((state & MouseFlag_Hover) != 0) {
        if (graphic) graphic->imageNo = 243035;
    }
    if ((state & MouseFlag_LHoldPhysical) != 0) {
        if (graphic) graphic->imageNo = 243034;
    }
    return result;
}

// 原函数：0x004ADEF0。
static std::int32_t WindowTextList_Scroll(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& textList = callbackWindow.ownerSession->UiFrame().native.textList;
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    if ((state & (MouseFlag_Hover | MouseFlag_Dragging)) != 0) {
        const std::int32_t count = textList.lineCount;
        const std::int32_t wheel = std::bit_cast<std::int32_t>(platform::ReadSessionMouseWheelDelta(*callbackWindow.ownerSession));
        const std::int32_t position = textList.scroll;
        auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(index - 5));
        if (indexedElement) {
            textList.scroll =
                WindowScroll_ApplyWheel(indexedElement, position, count - 9, wheel);
        }
    }
    return 0;
}

// 原函数：0x004ADF40。
static std::int32_t WindowTextList_SubmitTitle(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& textList = callbackWindow.ownerSession->UiFrame().native.textList;
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    auto& inputs = callbackWindow.ownerSession->UiFrame().native.inputs;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto* elementsWindow = currentWindow;
    auto* const graphicElement = elementsWindow->FindElementById(elementId);
    auto* const graphic = graphicElement ? graphicElement->data.graphic : nullptr;
    std::int32_t consumed = 0;
    auto* const element5 = elementsWindow->FindElementById(WindowTextListElementId::Element5);
    if (element5) {
        if (element5->visible != 0) {
            if ((state & MouseFlag_Hover) != 0) {
                uiFrame.hoverText = L"变更家族兽名称。";
            }
            if ((state & MouseFlag_LDownEvent) != 0 || platform::ReadKeyFlag4_4597A0(*callbackWindow.ownerSession, 13) != 0) {
                const std::wstring proposedTitle = input::ContextText(inputs.textListTitle);
                const std::wstring name = input::EscapeTextAndNotify(proposedTitle, 255);
                const std::wstring packet = input::EscapeText(L"N|" + name, 255);
                textList.title = proposedTitle;
                static_cast<void>(WindowChat_RestoreInput(*callbackWindow.ownerSession));
                auto* const element4 = currentWindow->FindElementById(WindowTextListElementId::Element4);
                if (element4) {
                    auto* const title = element4->data.text;
                    title->text = textList.title;
                }
                if (auto* const element52 = currentWindow->FindElementById(WindowTextListElementId::Element5); element52) element52->visible = 0;
                if (auto* const editTitleElement = currentWindow->FindElementById(WindowTextListElementId::EditTitle); editTitleElement) editTitleElement->visible = 1;
                if (auto* const element42 = currentWindow->FindElementById(WindowTextListElementId::Element4); element42) element42->visible = 1;
                const std::int32_t target = textList.target;
                const std::int32_t request = textList.request;
                const std::int32_t y =
                    static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerY);
                const std::int32_t x =
                    static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerX);
                static_cast<void>(callbackWindow.ownerSession->Connection().SendDialogResponse(x, y, request, target, 0, packet));
                static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
                consumed = 1;
            }
        } else if ((state & MouseFlag_LDownEvent) != 0) {
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
        }
    }
    if (graphic) graphic->imageNo = 244215;
    if ((state & MouseFlag_Hover) != 0) {
        if (graphic) graphic->imageNo = 244217;
    }
    if (callbackWindow.ownerSession->UiFrame().inputState.currentContext != &inputs.textListTitle) {
        if (graphic) graphic->imageNo = 244216;
    }
    return consumed;
}

// 原函数：0x004AE170。
static std::int32_t WindowTextList_SubmitSelection(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& textList = callbackWindow.ownerSession->UiFrame().native.textList;
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto* const graphicElement = currentWindow->FindElementById(elementId);
    if (graphicElement) {
        auto* const graphic = graphicElement->data.graphic;
        std::int32_t consumed = 0;
        if ((state & MouseFlag_Hover) != 0) {
            uiFrame.hoverText = L"用滑鼠拖放物品至此视窗做为饲料。";
        }
        if ((state & MouseFlag_LDownEvent) != 0) {
            const auto buffer = std::format(L"I|{}", textList.selectedItem);
            const std::int32_t target = textList.target;
            const std::int32_t request = textList.request;
            const std::int32_t y =
                static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerY);
            const std::int32_t x =
                static_cast<std::int32_t>(callbackWindow.ownerSession->WorldScene().map.crypt->playerX);
            static_cast<void>(callbackWindow.ownerSession->Connection().SendDialogResponse(x, y, request, target, 0, buffer));
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
            consumed = 1;
        }
        graphic->imageNo = 244332;
        if ((state & MouseFlag_Hover) != 0) {
            graphic->imageNo = 244334;
        }
        if ((state & MouseFlag_LHoldPhysical) != 0) {
            graphic->imageNo = 244333;
        }
        if (textList.selectedItem < 0) {
            graphic->imageNo = 244333;
        }
        return consumed;
    }
    return 0;
}

// 原函数：0x004AE260。
static std::int32_t WindowTextList_EditTitle(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& textList = callbackWindow.ownerSession->UiFrame().native.textList;
    auto& inputs = callbackWindow.ownerSession->UiFrame().native.inputs;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    const std::uint32_t imageNo = callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex;
    auto* const indexedElement = currentWindow->FindElementById(elementId);
    if (indexedElement) {
        WindowElement_DrawHoverFrame(indexedElement, state, imageNo);
    }
    if ((state & MouseFlag_LDownEvent) == 0) {
        return 0;
    }
    if (auto* const editTitleElement = currentWindow->FindElementById(WindowTextListElementId::EditTitle); editTitleElement) editTitleElement->visible = 0;
    if (auto* const element4 = currentWindow->FindElementById(WindowTextListElementId::Element4); element4) element4->visible = 0;
    if (auto* const element5 = currentWindow->FindElementById(WindowTextListElementId::Element5); element5) element5->visible = 1;
    WindowInstance* const window = currentWindow;
    auto* const element52 = window->FindElementById(WindowTextListElementId::Element5);
    if (element52) {
        const std::int32_t y = window->y + element52->y;
        auto* const element53 = window->FindElementById(WindowTextListElementId::Element5);
        if (element53) {
            const std::int32_t x = window->x + element53->x;
            static_cast<void>(WindowInput_ActivateElement(*callbackWindow.ownerSession, &inputs.textListTitlePrototype, x, y, 0));
        }
    }
    input::SetContext_44B330(*callbackWindow.ownerSession, &inputs.textListTitle);
    input::LoadInitialText_44A160(*callbackWindow.ownerSession, textList.title);
    WindowInstance* const focusedWindow = currentWindow;
    auto* const element54 = focusedWindow->FindElementById(WindowTextListElementId::Element5);
    if (element54) {
        callbackWindow.ownerSession->UiFrame().native.pointer.focusedElementData = element54->data.input;
    }
    if (auto* const element55 = focusedWindow->FindElementById(WindowTextListElementId::Element5); element55) element55->data.input->context = &inputs.textListTitle;
    static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
    return 1;
}

// 原函数：0x004AE350。
static std::int32_t WindowTextList_HandleItemSelection(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& textList = callbackWindow.ownerSession->UiFrame().native.textList;
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    WindowInstance* const window = currentWindow;
    auto* const xElement = window->FindElementById(elementId);
    if (!xElement) { return 0; }
    const auto x = std::bit_cast<std::int16_t>(
        static_cast<std::uint16_t>(xElement->x + window->x));
    auto* const yElement = window->FindElementById(elementId);
    if (!yElement) { return 0; }
    const auto y = std::bit_cast<std::int16_t>(
        static_cast<std::uint16_t>(yElement->y + window->y));
    render::GraphicDescriptor16 descriptor {};
    const std::uint32_t color = 0xFFFFFFFFu;
    descriptor.color = color;
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    std::int32_t consumed = 0;
    std::uint8_t events = static_cast<std::uint8_t>(state);
    auto* const occupancy = reinterpret_cast<unsigned char*>(inventory.slotUseCounts.data());
    if ((events & (MouseFlag_Dragging | MouseFlag_DragFinish)) != 0 && WindowDrag_ReadKind(*callbackWindow.ownerSession) != 2 && WindowDrag_ReadKind(*callbackWindow.ownerSession) != 8) {
        events &= static_cast<std::uint8_t>(~(MouseFlag_Dragging | MouseFlag_DragFinish));
        consumed = 1;
    }
    if ((events & MouseFlag_DragFinish) != 0) {
        const std::int32_t source = WindowDrag_ReadSourceIndex(*callbackWindow.ownerSession);
        if (source >= 8) {
            if ((static_cast<std::uint8_t>(cg::world::ReadGuildValue10514B4(*callbackWindow.ownerSession)) & 4u) != 0
                || callbackWindow.ownerSession->WorldScene().playerItems[source].itemType == 53) {
                const unsigned char previous = occupancy[textList.selectedItem];
                if (std::bit_cast<std::int8_t>(previous) >= 0) {
                    occupancy[textList.selectedItem] = static_cast<unsigned char>(previous - 1);
                }
                const unsigned char next = occupancy[source];
                textList.selectedItem = source;
                occupancy[source] = static_cast<unsigned char>(next + 1);
            } else {
                WindowInstance* const modalWindow = currentWindow;
                textList.modalText = L"你没有喂食宠物的权限。";
                if (auto* const drawConfirmationElement = modalWindow->FindElementById(WindowTextListElementId::DrawConfirmation); drawConfirmationElement) drawConfirmationElement->visible = 1;
                currentWindow->state |= 2u;
                static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
            }
            WindowDrag_Reset(*callbackWindow.ownerSession);
        }
    }
    std::int32_t selected;
    if ((events & MouseFlag_Hover) != 0 && (events & MouseFlag_LDownEvent) != 0) {
        selected = textList.selectedItem;
        if (selected >= 0) {
            static_cast<void>(WindowItemDrag_Start(*callbackWindow.ownerSession, selected, 1));
            const unsigned char previous = occupancy[textList.selectedItem];
            if (std::bit_cast<std::int8_t>(previous) >= 0) {
                occupancy[textList.selectedItem] = static_cast<unsigned char>(previous - 1);
            }
            textList.selectedItem = -1;
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 51, 320));
            selected = textList.selectedItem;
        }
        consumed = 1;
    } else {
        selected = textList.selectedItem;
    }
    if ((events & (MouseFlag_Hover | MouseFlag_Dragging)) != 0) {
        cg::render::DrawGraphicHover(
            static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y),
            static_cast<std::uint16_t>(x + 48), static_cast<std::uint16_t>(y + 48),
            223, callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex, 0);
        selected = textList.selectedItem;
    }
    if (selected >= 0) {
        const auto& item = callbackWindow.ownerSession->WorldScene().playerItems[selected];
        if (item.used != 0) {
            static_cast<void>(cg::render::DrawGraphic(
                x + 24, y + 24, 223, item.imageNo, 0, &descriptor));
            return consumed;
        }
        const unsigned char previous = occupancy[selected];
        if (std::bit_cast<std::int8_t>(previous) >= 0) {
            occupancy[selected] = static_cast<unsigned char>(previous - 1);
        }
        textList.selectedItem = -1;
    }
    return consumed;
}

// 原函数：0x004AE5B0。
static std::int32_t WindowTextList_DrawBackgroundTooltip(WindowInstance& callbackWindow, const ElementId, const std::int32_t state)
{
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    if ((state & MouseFlag_Hover) != 0 && uiFrame.hoverText.empty()) {
        uiFrame.hoverText = L"从物品视窗以滑鼠拖放方式选择要喂的饲料。";
    }
    return 0;
}

} // namespace detail

} // namespace cg::ui

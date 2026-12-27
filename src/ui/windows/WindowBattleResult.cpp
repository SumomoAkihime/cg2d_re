#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/session/ClientSession.hpp"
#include "../WindowRuntimeInternal.hpp"
#include "../WindowComponents.hpp"
#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/audio/LegacyAudio.hpp"
#include "../../world/BattleState.hpp"
#include "../../world/PlayerState.hpp"
#include "../../world/NameColors.hpp"

#include <format>

namespace cg::ui {

// 固定元素ID；创建与业务查找使用同一枚举，0保留给自动分配。
enum class WindowBattleResultElementId : ElementId {
    ButtonClose = 1,
    Element2 = 2,
    Element3 = 3,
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
    Element16 = 16,
    Element17 = 17,
    Element18 = 18,
    Element19 = 19,
    Element20 = 20,
    Element21 = 21,
    Element22 = 22,
    Element23 = 23,
    Element24 = 24,
    Element25 = 25,
    Element26 = 26,
    Element27 = 27,
    Element28 = 28,
    Element29 = 29,
    Element30 = 30,
    Element31 = 31,
    Element32 = 32,
    Element33 = 33,
    Element34 = 34,
    Element35 = 35,
    Element36 = 36,
    Element37 = 37,
    Element38 = 38,
    Element39 = 39,
    Element40 = 40,
    Element41 = 41,
    Element42 = 42,
    Element43 = 43,
    Element44 = 44,
    Element45 = 45,
    Element46 = 46,
    Element47 = 47,
    Element48 = 48,
    Element49 = 49,
    Element50 = 50,
    Element51 = 51,
    Element52 = 52,
    Element53 = 53,
    Element54 = 54,
    Element55 = 55,
    Element56 = 56,
    Element57 = 57,
    Element58 = 58,
    Element59 = 59,
    Element60 = 60,
    Element61 = 61,
    Element62 = 62,
    Element63 = 63,
    Element64 = 64,
    HandleSideArea = 65,
    HandleSideArea_66 = 66,
};

// 固定元素ID；创建与业务查找使用同一枚举，0保留给自动分配。
enum class WindowBattleResultElementId_gWindowElements56C2C8 : ElementId {
    ButtonCloseResult = 1,
    Element2 = 2,
    Element3 = 3,
    Element4 = 4,
};


namespace detail {

// 回调与内部函数前置声明。

// 原函数：0x00499880。
static std::int32_t WindowRuntime_ButtonCloseResult(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 结果窗关闭按钮，固定入口图形载荷。

// 原函数：0x00499750。
static std::int32_t WindowBattleResult_ButtonClose(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 窗口30点击关闭，索引未使用。

// 原函数：0x004991C0。
static std::int32_t WindowBattleResult_Update(WindowInstance& callbackWindow, std::int32_t value);

// 原函数：0x004996C0。
static std::int32_t WindowBattleResult_Draw(WindowInstance& callbackWindow, std::int32_t value);

// 原函数：0x00499790。
static std::int32_t WindowDpResult_Update(WindowInstance& callbackWindow, std::int32_t value);

// 控件载荷、窗口状态、组件表与原型。

static WindowGraphicData gWindowGraphic56B918 {0x3BA7E, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x0056B918。

static WindowGraphicData gWindowGraphic56B930 {0x3BA7F, 0, 0, 0, 0, 0x80FFFFFFu}; // 原全局：0x0056B930。

static WindowGraphicData gWindowGraphic56B960 {0x3B614, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x0056B960。

static WindowGraphicData gWindowGraphic56B978 {0x3BA80, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x0056B978。

static WindowTextPrototype gWindowText56B990 { // 原全局：0x0056B990。
    {0, 12, 0, 0}, L"？？？？？？？？", // 原常量参考：0x00585FA0。
};

static WindowTextPrototype gWindowText56B998 { // 原全局：0x0056B998。
    {0, 12, 0, 0}, L"+000000", // 原常量参考：0x00585F98。
};

static WindowTextPrototype gWindowText56B9A0 {{}, L"？？？？？？？？"}; // 原全局：0x0056B9A0。 // 原常量参考：0x00585FA0。

static WindowTextPrototype gWindowText56B9A8 { // 原全局：0x0056B9A8。
    {0, 12, 0, 0}, L"？？？？？？？？", // 原常量参考：0x00585FA0。
};

static WindowTextPrototype gWindowText56B9B0 { // 原全局：0x0056B9B0。
    {0, 12, 0, 0}, L"+000", // 原常量参考：0x00585F90。
};

static WindowGraphicData gWindowGraphic56C2A0 {0x3B568, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x0056C2A0。

static WindowTextPrototype gWindowText56C2B8 { // 原全局：0x0056C2B8。
    {0, 1, 0, 0}, L"结果", // 原常量参考：0x00585F88。
};

static WindowTextPrototype gWindowText56C2C0 { // 原全局：0x0056C2C0。
    {0, 1, 0, 0}, L"?????  +000000", // 原常量参考：0x00585F78。
};

static WindowElementPrototype gWindowElements56B9B8[66] { // 原全局：0x0056B9B8。
    {WindowElementType_EventArea, 0, 27, 490, 274, 1, {.unusedValue = 0}, &WindowBattleResult_ButtonClose, -1, static_cast<ElementId>(WindowBattleResultElementId::ButtonClose)},
    {WindowElementType_Graphic, 268, 40, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element2)},
    {WindowElementType_Graphic, 268, 59, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element3)},
    {WindowElementType_Graphic, 268, 78, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element4)},
    {WindowElementType_Graphic, 268, 97, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element5)},
    {WindowElementType_Graphic, 72, 47, 0, 0, 1, {.graphic = &gWindowGraphic56B960}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element6)},
    {WindowElementType_Graphic, 72, 66, 0, 0, 1, {.graphic = &gWindowGraphic56B960}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element7)},
    {WindowElementType_Graphic, 72, 85, 0, 0, 1, {.graphic = &gWindowGraphic56B960}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element8)},
    {WindowElementType_Graphic, 72, 104, 0, 0, 1, {.graphic = &gWindowGraphic56B960}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element9)},
    {WindowElementType_Text, 86, 46, 0, 0, 1, {.text = &gWindowText56B990}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element10)},
    {WindowElementType_Text, 86, 65, 0, 0, 1, {.text = &gWindowText56B990}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element11)},
    {WindowElementType_Text, 86, 84, 0, 0, 1, {.text = &gWindowText56B990}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element12)},
    {WindowElementType_Text, 86, 103, 0, 0, 1, {.text = &gWindowText56B990}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element13)},
    {WindowElementType_Text, 226, 46, 0, 0, 1, {.text = &gWindowText56B998}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element14)},
    {WindowElementType_Text, 226, 65, 0, 0, 1, {.text = &gWindowText56B998}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element15)},
    {WindowElementType_Text, 226, 84, 0, 0, 1, {.text = &gWindowText56B998}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element16)},
    {WindowElementType_Text, 226, 103, 0, 0, 1, {.text = &gWindowText56B998}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element17)},
    {WindowElementType_Graphic, 468, 44, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element18)},
    {WindowElementType_Graphic, 468, 60, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element19)},
    {WindowElementType_Graphic, 468, 76, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element20)},
    {WindowElementType_Graphic, 468, 92, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element21)},
    {WindowElementType_Graphic, 468, 108, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element22)},
    {WindowElementType_Graphic, 468, 124, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element23)},
    {WindowElementType_Graphic, 468, 140, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element24)},
    {WindowElementType_Graphic, 468, 156, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element25)},
    {WindowElementType_Graphic, 468, 172, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element26)},
    {WindowElementType_Graphic, 468, 188, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element27)},
    {WindowElementType_Graphic, 468, 204, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element28)},
    {WindowElementType_Graphic, 468, 220, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element29)},
    {WindowElementType_Graphic, 468, 236, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element30)},
    {WindowElementType_Graphic, 468, 252, 0, 0, 1, {.graphic = &gWindowGraphic56B978}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element31)},
    {WindowElementType_Text, 283, 50, 0, 0, 1, {.text = &gWindowText56B9A8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element32)},
    {WindowElementType_Text, 283, 66, 0, 0, 1, {.text = &gWindowText56B9A8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element33)},
    {WindowElementType_Text, 283, 82, 0, 0, 1, {.text = &gWindowText56B9A8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element34)},
    {WindowElementType_Text, 283, 98, 0, 0, 1, {.text = &gWindowText56B9A8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element35)},
    {WindowElementType_Text, 283, 114, 0, 0, 1, {.text = &gWindowText56B9A8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element36)},
    {WindowElementType_Text, 283, 130, 0, 0, 1, {.text = &gWindowText56B9A8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element37)},
    {WindowElementType_Text, 283, 146, 0, 0, 1, {.text = &gWindowText56B9A8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element38)},
    {WindowElementType_Text, 283, 162, 0, 0, 1, {.text = &gWindowText56B9A8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element39)},
    {WindowElementType_Text, 283, 178, 0, 0, 1, {.text = &gWindowText56B9A8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element40)},
    {WindowElementType_Text, 283, 194, 0, 0, 1, {.text = &gWindowText56B9A8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element41)},
    {WindowElementType_Text, 283, 210, 0, 0, 1, {.text = &gWindowText56B9A8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element42)},
    {WindowElementType_Text, 283, 226, 0, 0, 1, {.text = &gWindowText56B9A8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element43)},
    {WindowElementType_Text, 283, 242, 0, 0, 1, {.text = &gWindowText56B9A8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element44)},
    {WindowElementType_Text, 283, 258, 0, 0, 1, {.text = &gWindowText56B9A8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element45)},
    {WindowElementType_Text, 448, 50, 0, 0, 1, {.text = &gWindowText56B9B0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element46)},
    {WindowElementType_Text, 448, 66, 0, 0, 1, {.text = &gWindowText56B9B0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element47)},
    {WindowElementType_Text, 448, 82, 0, 0, 1, {.text = &gWindowText56B9B0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element48)},
    {WindowElementType_Text, 448, 98, 0, 0, 1, {.text = &gWindowText56B9B0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element49)},
    {WindowElementType_Text, 448, 114, 0, 0, 1, {.text = &gWindowText56B9B0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element50)},
    {WindowElementType_Text, 448, 130, 0, 0, 1, {.text = &gWindowText56B9B0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element51)},
    {WindowElementType_Text, 448, 146, 0, 0, 1, {.text = &gWindowText56B9B0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element52)},
    {WindowElementType_Text, 448, 162, 0, 0, 1, {.text = &gWindowText56B9B0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element53)},
    {WindowElementType_Text, 448, 178, 0, 0, 1, {.text = &gWindowText56B9B0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element54)},
    {WindowElementType_Text, 448, 194, 0, 0, 1, {.text = &gWindowText56B9B0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element55)},
    {WindowElementType_Text, 448, 210, 0, 0, 1, {.text = &gWindowText56B9B0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element56)},
    {WindowElementType_Text, 448, 226, 0, 0, 1, {.text = &gWindowText56B9B0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element57)},
    {WindowElementType_Text, 448, 242, 0, 0, 1, {.text = &gWindowText56B9B0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element58)},
    {WindowElementType_Text, 448, 258, 0, 0, 1, {.text = &gWindowText56B9B0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element59)},
    {WindowElementType_Text, 72, 171, 0, 0, 1, {.text = &gWindowText56B9A0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element60)},
    {WindowElementType_Text, 72, 220, 0, 0, 1, {.text = &gWindowText56B9A0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element61)},
    {WindowElementType_Text, 72, 269, 0, 0, 1, {.text = &gWindowText56B9A0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element62)},
    {WindowElementType_Graphic, 0, 0, 0, 0, 1, {.graphic = &gWindowGraphic56B918}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element63)},
    {WindowElementType_Graphic, 15, 27, 0, 0, 1, {.graphic = &gWindowGraphic56B930}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId::Element64)},
    {WindowElementType_EventArea, 9, 0, 481, 27, 1, {.unusedValue = 0}, &WindowElement_HandleSideArea, -1, static_cast<ElementId>(WindowBattleResultElementId::HandleSideArea)},
    {WindowElementType_EventArea, 493, 7, 18, 78, 1, {.unusedValue = 0}, &WindowElement_HandleSideArea, -1, static_cast<ElementId>(WindowBattleResultElementId::HandleSideArea_66)},
};

static WindowElementPrototype gWindowElements56C2C8[4] { // 原全局：0x0056C2C8。
    {WindowElementType_Graphic, 42, 106, 66, 17, 1, {.graphic = &gWindowGraphic56C2A0}, &WindowRuntime_ButtonCloseResult, -1, static_cast<ElementId>(WindowBattleResultElementId_gWindowElements56C2C8::ButtonCloseResult)},
    {WindowElementType_Text, 20, 10, 0, 0, 1, {.text = &gWindowText56C2B8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId_gWindowElements56C2C8::Element2)},
    {WindowElementType_Text, 20, 40, 0, 0, 1, {.text = &gWindowText56C2C0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId_gWindowElements56C2C8::Element3)},
    {WindowElementType_Text, 20, 65, 0, 0, 1, {.text = &gWindowText56C2C0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattleResultElementId_gWindowElements56C2C8::Element4)},
};

// 原型：窗口30；原全局：0x0054E780。
WindowPrototype gWindowPrototypeBattleResult {1, 3, 40, 40, 490, 301, 0x80010101u, 66, gWindowElements56B9B8, &WindowBattleResult_Update, &WindowBattleResult_Draw, &WindowRuntime_ReleaseDefault}; // 30: 54E780

// 原型：窗口31；原全局：0x0054E7B0。
WindowPrototype gWindowPrototypeDpResult {3, 3, 245, 170, 150, 140, 0x80010101u, 4, gWindowElements56C2C8, &WindowDpResult_Update, &WindowRuntime_DrawLargeFrame, &WindowRuntime_ReleaseDefault}; // 31: 54E7B0

// 窗口函数实现。

// 原函数：0x00499880。
static std::int32_t WindowRuntime_ButtonCloseResult(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    WindowInstance* const window = currentWindow;
    auto* const graphicElement = window->FindElementById(elementId);
    if (graphicElement) {
        auto* const graphic = graphicElement->data.graphic;
        const std::int32_t consumed = (state & MouseFlag_Hover) != 0 ? 1 : 0;
        if ((state & MouseFlag_LDownEvent) != 0) {
            window->state |= 0x8000u;
            static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 57, 320));
        }
        graphic->imageNo = 0x3B568;
        if ((state & MouseFlag_Hover) != 0) {
            graphic->imageNo = 0x3B56A;
        }
        if ((state & MouseFlag_LHoldPhysical) != 0) {
            graphic->imageNo = 0x3B569;
        }
        return consumed;
    }
    return 0;
}

// 原函数：0x004991C0。
static std::int32_t WindowBattleResult_Update(WindowInstance& callbackWindow, const std::int32_t value)
{
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    world::PollPetNameColors(*currentWindow->ownerSession);
    if (value == -1) {
        const auto& results = currentWindow->ownerSession->WorldScene().battleResult.records;
        for (std::int32_t row = 0; row < 4; ++row) {
            const world::BattleResultRecord* const result = &results[row];
            if (auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(row + 5)); indexedElement) indexedElement->visible = 0;
            if (auto* const indexedElement2 = currentWindow->FindElementById(NativeElementKey(row + 9)); indexedElement2) indexedElement2->visible = 0;
            if (auto* const indexedElement3 = currentWindow->FindElementById(NativeElementKey(row + 13)); indexedElement3) indexedElement3->visible = 0;
            if (auto* const indexedElement4 = currentWindow->FindElementById(NativeElementKey(row + 1)); indexedElement4) indexedElement4->visible = 0;
            if (result->value00 == 0xFFFFu || currentWindow->ownerSession->WorldScene().battleResult.multiPet) {
                continue;
            }
            if (auto* const indexedElement5 = currentWindow->FindElementById(NativeElementKey(row + 5)); indexedElement5) indexedElement5->visible = 1;
            if (auto* const indexedElement6 = currentWindow->FindElementById(NativeElementKey(row + 9)); indexedElement6) indexedElement6->visible = 1;
            if (auto* const indexedElement7 = currentWindow->FindElementById(NativeElementKey(row + 13)); indexedElement7) indexedElement7->visible = 1;
            const std::uint16_t target = result->value00;
            std::wstring name;
            std::int16_t nameColor = -1;
            if (target == 0xFFFEu) {
                nameColor = static_cast<std::int16_t>(callbackWindow.ownerSession->WorldScene().player->value188 & 0xFFu);
                const std::int32_t health = WindowItem_HealthImageLevel(callbackWindow.ownerSession->WorldScene().player->valueF4);
                WindowInstance* const window = currentWindow;
                name = world::GetPlayerDisplayText(*callbackWindow.ownerSession, 1);
                auto* const graphicElement = window->FindElementById(NativeElementKey(row + 5));
                if (graphicElement) {
                    auto* const graphic = graphicElement->data.graphic;
                    graphic->imageNo = gHealthImages57E6A4[health];
                }
            } else {
                const auto slot = static_cast<std::int16_t>(target);
                const std::int32_t health = WindowItem_HealthImageLevel((*callbackWindow.ownerSession->WorldScene().petRecords)[slot].values70[25]);
                WindowInstance* const window = currentWindow;
                auto* const graphicElement = window->FindElementById(NativeElementKey(row + 5));
                if (graphicElement) {
                    auto* const graphic = graphicElement->data.graphic;
                    graphic->imageNo = gHealthImages57E6A4[health];
                }
                const auto nameSlot = static_cast<std::int16_t>(result->value00);
                const auto& pet = (*callbackWindow.ownerSession->WorldScene().petRecords)[nameSlot];
                name = pet.name6BD[0] != '\0' ? pet.name6BD.data() : pet.name6AC.data();
                nameColor = pet.nameColor;
            }
            if (auto* const indexedElement8 = currentWindow->FindElementById(NativeElementKey(row + 9)); indexedElement8) {
                indexedElement8->data.text->text = name;
                indexedElement8->data.text->style.color = nameColor >= 0
                    ? static_cast<std::uint8_t>(nameColor) : 0;
            }
            if (result->value02 != 0) {
                if (auto* const indexedElement9 = currentWindow->FindElementById(NativeElementKey(row + 1)); indexedElement9) indexedElement9->visible = 1;
            }
            const std::uint16_t experienceTarget = result->value00;
            const bool atLimit = experienceTarget == 0xFFFEu
                ? (callbackWindow.ownerSession->WorldScene().player->value68 == -1)
                : ((*callbackWindow.ownerSession->WorldScene().petRecords)[static_cast<std::int16_t>(experienceTarget)].values0C[5] == -1);
            if (atLimit) {
                if (auto* const indexedElement9 = currentWindow->FindElementById(NativeElementKey(row + 13)); indexedElement9) indexedElement9->data.text->text = L"  ---  ";
            } else {
                WindowInstance* const window = currentWindow;
                const std::int32_t experience = result->value04;
                auto* const indexedElement9 = window->FindElementById(NativeElementKey(row + 13));
                if (indexedElement9) {
                    cg::text::FormatTo(indexedElement9->data.text->text, L"{:+7}", experience);
                }
            }
        }
        const auto& names = currentWindow->ownerSession->WorldScene().battleResult.names;
        for (std::int32_t row = 0; row < 3; ++row) {
            WindowInstance* const window = currentWindow;
            const wchar_t* const name = names[row].data();
            if (auto* const indexedElement = window->FindElementById(NativeElementKey(row + 59)); indexedElement) indexedElement->data.text->text = name;
        }

        const auto& skillResults = currentWindow->ownerSession->WorldScene().battleResult.skills;
        std::int32_t row = 0;
        for (const auto& pair : callbackWindow.ownerSession->WorldScene().playerSkills.pairs) {
            const std::uint16_t used = pair.used;
            const auto index = static_cast<std::int16_t>(pair.index);
            if (used == 0) {
                continue;
            }
            const auto* const skill = &callbackWindow.ownerSession->WorldScene().playerSkills.skills[index];
            const std::int32_t category = skill->canRebirth;
            if (category != 0 && category != 5) {
                continue;
            }
            const world::BattleSkillResultRecord* const result = &skillResults[index];
            if (result->value00 == 0 && result->value04 == 0) {
                continue;
            }
            const std::int32_t level = skill->level;
            const std::int32_t maxLevel = skill->maxLevel;
            if (level < maxLevel) {
                WindowInstance* const window = currentWindow;
                const std::int32_t experience = result->value04;
                auto* const indexedElement = window->FindElementById(NativeElementKey(row + 45));
                if (indexedElement) {
                    cg::text::FormatTo(indexedElement->data.text->text, L"{:+5}", experience);
                }
            } else {
                if (auto* const indexedElement = currentWindow->FindElementById(NativeElementKey(row + 45)); indexedElement) indexedElement->data.text->text = L" --- ";
            }
            WindowInstance* const window = currentWindow;
            const auto& name = skill->name;
            if (auto* const indexedElement = window->FindElementById(NativeElementKey(row + 31)); indexedElement) indexedElement->data.text->text = name;
            if (auto* const indexedElement2 = currentWindow->FindElementById(NativeElementKey(row + 31)); indexedElement2) indexedElement2->data.text->style.color = 0;
            if (auto* const indexedElement3 = currentWindow->FindElementById(NativeElementKey(row + 45)); indexedElement3) indexedElement3->data.text->style.color = 0;
            if (auto* const indexedElement4 = currentWindow->FindElementById(NativeElementKey(row + 17)); indexedElement4) indexedElement4->visible = 0;
            if (result->value00 != 0) {
                if (auto* const indexedElement5 = currentWindow->FindElementById(NativeElementKey(row + 17)); indexedElement5) indexedElement5->visible = 1;
            }
            ++row;
            if (row >= 10) {
                break;
            }
        }
        for (; row < 14; ++row) {
            WindowInstance* window = currentWindow;
            const char* text = "";
            if (auto* const indexedElement = window->FindElementById(NativeElementKey(row + 31)); indexedElement) indexedElement->data.text->text = cg::text::FromGbkWide(text);
            window = currentWindow;
            text = "";
            if (auto* const indexedElement2 = window->FindElementById(NativeElementKey(row + 45)); indexedElement2) indexedElement2->data.text->text = cg::text::FromGbkWide(text);
            if (auto* const indexedElement3 = currentWindow->FindElementById(NativeElementKey(row + 17)); indexedElement3) indexedElement3->visible = 0;
        }
        currentWindow->ownerSession->WorldScene().battleResult.closeTick = platform::ReadTickCount64() + 5000u;
    }
    const auto& battleResult = currentWindow->ownerSession->WorldScene().battleResult;
    const auto& results = battleResult.records;
    for (std::int32_t row = 0; !battleResult.multiPet && row < 4; ++row) {
        const std::uint16_t target = results[row].value00;
        if (target == 0xFFFFu) continue;
        const std::int16_t nameColor = target == 0xFFFEu
            ? static_cast<std::int16_t>(currentWindow->ownerSession->WorldScene().player->value188 & 0xFFu)
            : target < 5 ? (*currentWindow->ownerSession->WorldScene().petRecords)[target].nameColor : -1;
        if (auto* const nameElement = currentWindow->FindElementById(NativeElementKey(row + 9)); nameElement) {
            nameElement->data.text->style.color = nameColor >= 0
                ? static_cast<std::uint8_t>(nameColor) : 0;
        }
    }
    const std::uint64_t now = platform::ReadTickCount64();
    if (currentWindow->ownerSession->WorldScene().battleResult.closeTick < now) {
        currentWindow->state |= 0x8000u;
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 57, 320));
    }
    return 1;
}

// 原函数：0x004996C0。
static std::int32_t WindowBattleResult_Draw(WindowInstance& callbackWindow, const std::int32_t)
{
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    render::GraphicDescriptor16 descriptor {};
    descriptor.color = 0xFFFFFFFFu;
    descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
    auto& session = *currentWindow->ownerSession;
    const auto& scene = session.WorldScene();
    constexpr int left = 15, top = 27, right = 274, bottom = 122;
    if (scene.battleResult.multiPet) {
        constexpr int pitch = 13, firstRow = bottom - 6 * pitch;
        constexpr int titleGold = 100, highlight = 116;
        render::ClearTextQueueTail_456D50(3);
        int y = top + 2;
        const auto draw = [&](int x, int end, std::wstring_view text, int color, bool alignRight = false) {
            if (alignRight) x = std::max(x, end - render::TextMeasure(text, 12));
            const std::array<std::int32_t, 4> clip{currentWindow->x + x, currentWindow->y + y,
                currentWindow->x + end, currentWindow->y + y + pitch};
            render::DrawText2_456670(static_cast<std::int16_t>(clip[0]), static_cast<std::int16_t>(clip[1]),
                3, 12, static_cast<std::int8_t>(color), text, 0, &clip);
        };
        const auto fill = [&](int x, int rowY, int width, int height, std::uint32_t color) {
            render::DrawRectangle(static_cast<std::int16_t>(currentWindow->x + x),
                static_cast<std::int16_t>(currentWindow->y + rowY),
                static_cast<std::int16_t>(width), static_cast<std::int16_t>(height), 0xDF, color);
        };
        draw(18, 158, L"参战成员", titleGold);
        draw(190, 268, L"获得经验", titleGold, true);
        fill(left, firstRow - 2, right - left - 4, 1, 0xCFCCBC93u);
        y = firstRow;
        for (const auto& record : scene.battleResult.records) {
            if (record.value00 == 0xFFFFu) continue;
            int color = 0;
            bool capped = false;
            std::wstring name;
            const bool player = record.value00 == 0xFFFEu;
            if (player && scene.player) {
                name = world::GetPlayerDisplayText(session, 1);
                color = scene.player->value188 & 0xFFu;
                capped = scene.player->value68.Peek() == -1;
            } else if (record.value00 < 5 && scene.petRecords) {
                const auto& pet = (*scene.petRecords)[record.value00];
                name = pet.name6BD.empty() ? pet.name6AC : pet.name6BD;
                color = pet.nameColor < 0 ? 0 : pet.nameColor;
                capped = pet.values0C[5].Peek() == -1;
            } else continue;
            draw(19, 47, player ? L"人物" : std::format(L"宠 {}", record.value00 + 1), player ? 117 : titleGold);
            draw(51, record.value02 ? 156 : 185, name, color);
            if (record.value02) {
                draw(160, 187, L"升级", highlight);
                fill(157, y, 30, pitch, 0x975B390Du);
            }
            draw(190, 268, capped ? L"满级" : std::format(L"{:+}", record.value04),
                capped ? titleGold : record.value04 == 0 ? 11 : 0, true);
            // 同层逆序绘制。原窗的半透明底色仍在，只轻压明暗以区分人物与随宠。
            const bool alternate = ((y - firstRow) / pitch) % 2 != 0;
            fill(left, y, right - left - 4, pitch, player ? 0x3DAD803Fu : alternate ? 0x410E0C08u : 0x190E0C08u);
            y += pitch;
        }
        // 经验数字后方常有高亮地图和角色，增加单独的深色衬底，不覆盖物品或技能。
        fill(left, top, right - left - 4, bottom - top, 0xA121293Eu);
        render::ClearTextQueueTail_456D50(3);
    }
    const auto& graphics = scene.battleResult.graphics;
    for (std::int32_t row = 0; row < 3; ++row) {
        const std::int32_t image = graphics[row];
        if (image >= 0) {
            WindowInstance* const window = currentWindow;
            const std::int32_t y = window->y;
            const std::int32_t x = window->x;
            cg::render::DrawGraphic(x + 39, y + 166 + row * 49, 223, image, 0, &descriptor);
        }
    }
    if (scene.battleResult.multiPet) {
        // 244350 的四行标题与虚线印在外框图上。仅挖去经验区域，保留独立的半透明底图 244351。
        constexpr auto frameId = static_cast<ElementId>(WindowBattleResultElementId::Element63);
        if (auto* frame = currentWindow->FindElementById(frameId); frame && frame->visible == 1) {
            const auto drawPart = [&](int x1, int y1, int x2, int y2) {
                const UIClipRect clip{static_cast<short>(currentWindow->x + x1), static_cast<short>(currentWindow->y + y1),
                    static_cast<short>(currentWindow->x + x2), static_cast<short>(currentWindow->y + y2)};
                WindowRuntime_DrawElement(callbackWindow, frameId, currentWindow->x, currentWindow->y, &clip);
            };
            drawPart(0, 0, 512, top);
            drawPart(0, top, left, bottom);
            drawPart(right, top, 512, bottom);
            drawPart(0, bottom, 512, 301);
            frame->visible = 0;
            WindowRuntime_DrawCurrent(callbackWindow);
            frame->visible = 1;
            return 1;
        }
    }
    WindowRuntime_DrawCurrent(callbackWindow);
    return 1;
}

// 原函数：0x00499750。
static std::int32_t WindowBattleResult_ButtonClose(WindowInstance& callbackWindow, const ElementId, const std::int32_t state)
{
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    std::int32_t consumed = (state & MouseFlag_Hover) != 0 ? 1 : 0;
    if ((state & MouseFlag_LDownEvent) != 0) {
        currentWindow->state |= 0x8000u;
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 57, 320));
        consumed = 1;
    }
    return consumed;
}

// 原函数：0x00499790。
static std::int32_t WindowDpResult_Update(WindowInstance& callbackWindow, const std::int32_t value)
{
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    if (value == -1) {
        const std::uint64_t now = platform::ReadTickCount64();
        WindowInstance* window = currentWindow;
        currentWindow->ownerSession->WorldScene().battleResult.closeTick = now + 5000u;
        const std::int32_t delta = currentWindow->ownerSession->WorldScene().battleResult.dpDelta;
        auto* const element3 = window->FindElementById(WindowBattleResultElementId::Element3);
        if (element3) {
            cg::text::FormatTo(element3->data.text->text, L"DP   {:+9}", delta);
        }
        window = currentWindow;
        const std::int32_t total = currentWindow->ownerSession->WorldScene().battleResult.dpTotal;
        auto* const element4 = window->FindElementById(WindowBattleResultElementId::Element4);
        if (element4) {
            cg::text::FormatTo(element4->data.text->text, L"Total{:9}", total);
        }
    }
    const std::uint64_t now = platform::ReadTickCount64();
    if (currentWindow->ownerSession->WorldScene().battleResult.closeTick < now) {
        currentWindow->state |= 0x8000u;
        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 57, 320));
    }
    return 1;
}

} // namespace detail

} // namespace cg::ui

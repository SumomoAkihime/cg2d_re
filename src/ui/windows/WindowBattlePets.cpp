#include "cg/session/ClientSession.hpp"
#include "cg/network/CgConnection.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/tactical/TacticalBattleControls.hpp"
#include "../TacticalBattleWindows.hpp"
#include "../WindowRuntimeInternal.hpp"
#include "../../world/BattleState.hpp"
#include "../../world/PlayerState.hpp"
#include "../../world/NameColors.hpp"

namespace cg::ui {

// 固定元素ID；创建与业务查找使用同一枚举，0保留给自动分配。
enum class WindowBattlePetsElementId : ElementId {
    ButtonClose = 1,
    ButtonReturn = 2,
    SelectRow = 3,
    SelectRow_4 = 4,
    SelectRow_5 = 5,
    Element6 = 6,
    Element7 = 7,
    HandleSideArea = 8,
    TacticalPage = 9,
};

namespace detail {

// 回调与内部函数前置声明。

// 原函数：0x0049B630。
static std::int32_t WindowBattlePets_Update(WindowInstance& callbackWindow, std::int32_t unused); // 窗口28归还按钮显隐。

// 原函数：0x0049BA10。
static std::int32_t WindowBattlePets_ButtonReturn(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 窗口28宠物归还M|FF。

// 原函数：0x0049BB00。
static std::int32_t WindowBattlePets_SelectRow(WindowInstance& callbackWindow, ElementId elementId, std::int32_t state); // 窗口28三条宠物选择行。

// 原函数：0x0049B670。
static void WindowBattlePets_Refresh(
    session::ClientSession& session,
    std::int16_t x, std::int16_t y, std::int32_t petIndex,
    std::uint8_t textLayer, std::int32_t graphicLayer,
    const render::GraphicDescriptor16* descriptor, bool tactical = false); // 快照数值与宠物属性行。

// 控件载荷、窗口状态、组件表与原型。

static WindowGraphicData gWindowGraphic56C798 {0x3B538, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x0056C798。

static WindowGraphicData gWindowGraphic56C7B0 {0x3BA74, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x0056C7B0。

static WindowGraphicData gWindowGraphic56C7C8 {0x3BA75, 0, 0, 0, 0, 0x80FFFFFFu}; // 原全局：0x0056C7C8。

static WindowGraphicData gWindowGraphic56C7E0 {0x3BA76, 0, 0, 0, 0, 0xFFFFFFFFu}; // 原全局：0x0056C7E0。

static WindowElementPrototype gWindowElements56C800[8] { // 原全局：0x0056C800。
    {WindowElementType_Graphic, 302, 9, 11, 11, 1, {.graphic = &gWindowGraphic56C798}, &WindowRuntime_ButtonClose, -1, static_cast<ElementId>(WindowBattlePetsElementId::ButtonClose)},
    {WindowElementType_Graphic, 258, 173, 57, 17, 1, {.graphic = &gWindowGraphic56C7E0}, &WindowBattlePets_ButtonReturn, -1, static_cast<ElementId>(WindowBattlePetsElementId::ButtonReturn)},
    {WindowElementType_EventArea, 15, 28, 300, 48, 1, {.unusedValue = 0}, &WindowBattlePets_SelectRow, -1, static_cast<ElementId>(WindowBattlePetsElementId::SelectRow)},
    {WindowElementType_EventArea, 15, 76, 300, 48, 1, {.unusedValue = 0}, &WindowBattlePets_SelectRow, -1, static_cast<ElementId>(WindowBattlePetsElementId::SelectRow_4)},
    {WindowElementType_EventArea, 15, 124, 300, 48, 1, {.unusedValue = 0}, &WindowBattlePets_SelectRow, -1, static_cast<ElementId>(WindowBattlePetsElementId::SelectRow_5)},
    {WindowElementType_Graphic, 0, 0, 320, 353, 1, {.graphic = &gWindowGraphic56C7B0}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattlePetsElementId::Element6)},
    {WindowElementType_Graphic, 12, 25, 320, 353, 1, {.graphic = &gWindowGraphic56C7C8}, &WindowElement_NoOp, -1, static_cast<ElementId>(WindowBattlePetsElementId::Element7)},
    {WindowElementType_EventArea, 320, 7, 18, 78, 1, {.unusedValue = 0}, &WindowElement_HandleSideArea, -1, static_cast<ElementId>(WindowBattlePetsElementId::HandleSideArea)},
};

// 原型：窗口28；原全局：0x0054E810。
WindowPrototype gWindowPrototypeBattlePets {0, 4, 100, 100, 356, 223, 0x80010101u, 8, gWindowElements56C800, &WindowBattlePets_Update, &WindowRuntime_DrawDefault, &WindowRuntime_ReleaseDefault}; // 28: 54E810

static std::int32_t TacticalPetPage(WindowInstance& window, ElementId id, std::int32_t events)
{
    auto& session = *window.ownerSession;
    auto* controls = session.Tactical().controls.get();
    if (!controls || controls->optionMenu != tactical::Kind::Pet || !tactical::CommandFrameReady(session)) return 0;
    if ((events & MouseFlag_Hover) != 0) {
        if (auto* element = window.FindElementById(id)) {
            WindowElement_DrawHoverFrame(element, events, session.UiFrame().hoverFramePaletteIndex);
        }
    }
    if ((events & MouseFlag_LDownEvent) == 0) return 0;
    controls->petPage = 1 - controls->petPage;
    static_cast<void>(audio::PlaySe_52C450(session, 51, 320));
    return 1;
}

static std::int32_t TacticalPetsDraw(WindowInstance& window, std::int32_t value)
{
    const auto& battle = window.ownerSession->Tactical();
    auto* source = tactical::CommandSession(*window.ownerSession);
    if (!battle.controls || !source) return 1;
    const auto result = WindowRuntime_DrawDefault(window, value);
    const wchar_t* label = battle.controls->gamepadOptionSlot >= 0
        ? L"A 确认 · LB/RB 翻页 · B 返回"
        : battle.controls->petPage == 0 ? L"1 / 2  查看宠物 4～5" : L"2 / 2  查看宠物 1～3";
    static_cast<void>(render::DrawText_456780(static_cast<std::int16_t>(window.x + 20),
        static_cast<std::int16_t>(window.y + 173), 3, 8, 0, label, 0, 0));
    const auto& roster = source->Tactical().latest->pets;
    if (roster && roster->empty()) {
        static_cast<void>(render::DrawText_456780(static_cast<std::int16_t>(window.x + 20),
            static_cast<std::int16_t>(window.y + 195), 3, 8, 0, L"当前没有可用的宠物指令", 0, 0));
    }
    return result;
}

void OpenTacticalPets(session::ClientSession& session)
{
    auto* window = WindowRuntime_Open(session, WindowId_BattlePets);
    if (!window) return;
    window->state &= ~0x8000u;
    window->draw = TacticalPetsDraw;
    window->release = ReleaseTacticalWindow;
    constexpr auto pageId = static_cast<ElementId>(WindowBattlePetsElementId::TacticalPage);
    if (!window->FindElementById(pageId)) {
        auto& page = WindowRuntime_AddElement(*window, pageId);
        page.type = WindowElementType_EventArea;
        page.x = 15;
        page.y = 171;
        page.width = 206;
        page.height = 20;
        page.visible = 1;
        page.mouseCallback = TacticalPetPage;
    }
}

static bool IsTacticalPets(const WindowInstance& window)
{
    return window.release == ReleaseTacticalWindow || WindowRuntime_UsesTacticalHud(*window.ownerSession);
}

// 窗口函数实现。

// 原函数：0x0049B630。
static std::int32_t WindowBattlePets_Update(WindowInstance& callbackWindow, const std::int32_t)
{
    auto& session = *callbackWindow.ownerSession;
    if (IsTacticalPets(callbackWindow)) {
        if (auto* button = callbackWindow.FindElementById(WindowBattlePetsElementId::ButtonReturn)) {
            button->visible = tactical::PetForSlot(session, 255) != nullptr;
        }
        return 1;
    }
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    if (auto* const buttonReturnElement = currentWindow->FindElementById(WindowBattlePetsElementId::ButtonReturn); buttonReturnElement) buttonReturnElement->visible = 0;
    if (world::FindBattlePetIndex_43C4B0(*callbackWindow.ownerSession) != -1) {
        if (auto* const buttonReturnElement2 = currentWindow->FindElementById(WindowBattlePetsElementId::ButtonReturn); buttonReturnElement2) buttonReturnElement2->visible = 1;
    }
    return 1;
}

// 原函数：0x0049BA10。
static std::int32_t WindowBattlePets_ButtonReturn(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    auto& session = *callbackWindow.ownerSession;
    if (IsTacticalPets(callbackWindow)) {
        auto* element = callbackWindow.FindElementById(elementId);
        if (!element || !element->data.graphic) return 0;
        const auto* option = tactical::PetForSlot(session, 255);
        const int focus = session.Tactical().controls->gamepadOptionSlot;
        const bool hover = focus == 255 || (focus < 0 && (state & MouseFlag_Hover) != 0);
        if (option && focus == 255)
            WindowElement_DrawHoverFrame(element, MouseFlag_Hover, session.UiFrame().hoverFramePaletteIndex);
        element->data.graphic->imageNo = !option || (state & MouseFlag_LHoldPhysical) != 0 ? 0x3BA77
            : hover ? 0x3BA78 : 0x3BA76;
        if (hover) {
            session.UiFrame().hoverText = option ? L"收回战棋中的宠物。" : L"当前无法收回宠物。";
            if (option) tactical::HoverOption(session, {tactical::Kind::Pet, 255, option->key});
        }
        if ((state & MouseFlag_LDownEvent) == 0) return 0;
        if (option) tactical::ChooseAction(session, {tactical::Kind::Pet, 255, option->key});
        else static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
        return 1;
    }
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto* const graphicElement = currentWindow->FindElementById(elementId);
    if (graphicElement) {
        auto* const graphic = graphicElement->data.graphic;
        std::int32_t consumed = 0;
        if ((state & MouseFlag_Hover) != 0) {
            uiFrame.hoverText = L"让这只宠物归还。";
        }
        if ((state & MouseFlag_LDownEvent) != 0) {
            if (world::FindBattlePetIndex_43C4B0(*callbackWindow.ownerSession) != -1) {
                std::array<char, 768> buffer;
                std::sprintf(buffer.data(), "M|%X", 255u);
                static_cast<void>(callbackWindow.ownerSession->Connection().SendBattlePacket(cg::text::FromGbkWide(buffer.data())));
                currentWindow->state |= 0x8000u;
                callbackWindow.ownerSession->WorldScene().battle.playerActionState = 1;
                static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 57, 320));
            }
            consumed = 1;
        }
        graphic->imageNo = 0x3BA76;
        if ((state & MouseFlag_Hover) != 0) {
            graphic->imageNo = 0x3BA78;
        }
        if ((state & MouseFlag_LHoldPhysical) != 0) {
            graphic->imageNo = 0x3BA77;
        }
        return consumed;
    }
    return 0;
}

// 原函数：0x0049B670。
static void WindowBattlePets_Refresh(
    session::ClientSession& session,
    const std::int16_t x, const std::int16_t y, const std::int32_t petIndex,
    const std::uint8_t textLayer, const std::int32_t graphicLayer,
    const render::GraphicDescriptor16* const descriptor, const bool tacticalWindow)
{
    auto& inventory = session.UiFrame().native.inventory;
    world::PollPetNameColors(session);
    std::int32_t battleImage = 0x3B58D;
    std::int32_t readyImage = 0x3B58A;
    const auto& pet = (*session.WorldScene().petRecords)[petIndex];
    if (pet.used == 1 && (tacticalWindow || pet.flags6AA == 1 || pet.flags6AA == 2)) {
        static_cast<void>(render::ClearTextQueueTail_456D50(textLayer));
        static_cast<void>(render::DrawText_456780(
            0, 0, textLayer, 8, 0, L"", 0, 0));
        const auto drawText = [&](const std::wstring_view text, const std::int32_t dx, const std::int32_t dy) {
            static_cast<void>(render::DrawText_456780(
                std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x + dx)),
                std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y + dy)),
                textLayer, 8, 0, text, 0, 0));
        };
        static_cast<void>(render::DrawText_456780(
            std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x + 10)),
            std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y + 5)),
            textLayer, 8,
            std::bit_cast<std::int8_t>(static_cast<std::uint8_t>(pet.nameColor >= 0 ? pet.nameColor : 0)),
            pet.name6BD.empty() ? pet.name6AC : pet.name6BD, 0, 0));
        std::wstring buffer;
        cg::text::FormatTo(buffer, L"{:3}", pet.value08);
        drawText(buffer, 140, 5);
        const std::int32_t tribe = std::bit_cast<std::int16_t>(pet.value04);
        if (tribe >= 0 && tribe < 20) {
            drawText(gTribeNames57CB54[tribe], 130, 19);
        }
        const tactical::Unit* active = nullptr;
        if (tacticalWindow && pet.flags6AA == 2 && session.Tactical().latest) {
            const auto& snapshot = *session.Tactical().latest;
            for (const auto& unit : snapshot.units) {
                if (!unit.enemy && !tactical::IsBattleCharacter(unit) &&
                    tactical::PetMaster(unit) == snapshot.owner && !unit.escaped) {
                    active = &unit;
                    break;
                }
            }
        }
        const auto display = [&](int index, int battleValue) {
            return tacticalWindow ? pet.values0C[index].Peek() : battleValue;
        };
        const auto& vitals = inventory.battlePetVitals[petIndex];
        const auto maxHp = active ? active->maxHp : display(1, vitals.maxHp);
        const auto hp = active ? active->hp : display(0, vitals.hp);
        cg::text::FormatTo(buffer, L"{:6}/{:6}", hp, maxHp);
        drawText(buffer, 35, 19);
        const auto maxFp = active ? active->maxMp : display(3, vitals.maxFp);
        const auto fp = active ? active->mp : display(2, vitals.fp);
        cg::text::FormatTo(buffer, L"{:6}/{:6}", fp, maxFp);
        drawText(buffer, 35, 32);
        for (std::int32_t row = 0; row < 4; ++row) {
            const std::int32_t segments = pet.values70[21 + row] / 10;
            const auto& images = gPetBarImages57E434[row];
            const std::int32_t barY = y + 6 + row * 10;
            if (segments > 1) {
                static_cast<void>(render::DrawGraphic3_520970(
                    x + 175, barY, static_cast<std::uint8_t>(graphicLayer), images[0], 0, 1, 0, descriptor));
                std::int32_t barX = x + 181;
                for (std::int32_t middle = 0; middle < segments - 2; ++middle) {
                    static_cast<void>(render::DrawGraphic3_520970(
                        barX, barY, static_cast<std::uint8_t>(graphicLayer), images[1], 0, 1, 0, descriptor));
                    barX += 6;
                }
                static_cast<void>(render::DrawGraphic3_520970(
                    barX, barY, static_cast<std::uint8_t>(graphicLayer), images[2], 0, 1, 0, descriptor));
            } else if (segments == 1) {
                static_cast<void>(render::DrawGraphic3_520970(
                    x + 175, barY, static_cast<std::uint8_t>(graphicLayer), images[3], 0, 1, 0, descriptor));
            }
        }
        const std::uint16_t flags = pet.flags6AA;
        if (flags == 2) {
            battleImage = 0x3B58C;
        }
        if (flags == 1) {
            readyImage = 0x3B589;
        }
    }
    static_cast<void>(render::DrawGraphic3_520970(
        x + 241, y + 6, static_cast<std::uint8_t>(graphicLayer), battleImage, 0, 1, 0, descriptor));
    static_cast<void>(render::DrawGraphic3_520970(
        x + 267, y + 25, static_cast<std::uint8_t>(graphicLayer), readyImage, 0, 1, 0, descriptor));
    static_cast<void>(render::DrawGraphic3_520970(
        x, y, static_cast<std::uint8_t>(graphicLayer), 0x3B5C4, 0, 1, 0, descriptor));
}

static std::int32_t TacticalPetRow(WindowInstance& window, ElementId id, std::int32_t events)
{
    auto& session = *window.ownerSession;
    const auto* controls = session.Tactical().controls.get();
    auto* element = window.FindElementById(id);
    auto* source = tactical::CommandSession(session);
    if (!controls || controls->optionMenu != tactical::Kind::Pet || !element || !source) return 0;
    const int slot = static_cast<int>(id) - static_cast<int>(WindowBattlePetsElementId::SelectRow) + 3 * controls->petPage;
    if (slot < 0 || slot >= 5) return 0;
    const auto* option = tactical::PetForSlot(session, slot);
    render::GraphicDescriptor16 descriptor {};
    descriptor.color = option ? 0xFFFFFFFFu : 0x80FFFFFFu;
    descriptor.mixFlags = render::GraphicMixFlag_OriginalPalette;
    if (option && option->graphic > 0)
        static_cast<void>(render::DrawGraphic(window.x + element->x + 28, window.y + element->y + 24,
            223, option->graphic, 0, &descriptor));
    else if (option && source->Tactical().latest->active == source->Tactical().latest->owner
        && source->WorldScene().petRecords && slot < 5
        && (*source->WorldScene().petRecords)[slot].used == 1) {
        WindowBattlePets_Refresh(*source, static_cast<std::int16_t>(window.x + element->x),
            static_cast<std::int16_t>(window.y + element->y), slot, 3, 223, &descriptor, true);
    }
    if (option && !option->name.empty())
        static_cast<void>(render::DrawText_456780(static_cast<std::int16_t>(window.x + element->x + 58),
            static_cast<std::int16_t>(window.y + element->y + 17), 3, 12, 0, option->name, 0, 0));
    const bool hover = controls->gamepadOptionSlot == slot
        || (controls->gamepadOptionSlot < 0 && (events & MouseFlag_Hover) != 0);
    if (hover) {
        WindowElement_DrawHoverFrame(element, MouseFlag_Hover, session.UiFrame().hoverFramePaletteIndex);
        session.UiFrame().hoverText = option
            ? (option->name.empty() ? L"召唤这只宠物；已有出战宠物时会换宠。" : option->name)
            : L"当前没有可用的宠物指令。";
        if (option) tactical::HoverOption(session, {tactical::Kind::Pet, slot, option->key});
    }
    if ((events & MouseFlag_LDownEvent) == 0) return 0;
    if (option) tactical::ChooseAction(session, {tactical::Kind::Pet, slot, option->key});
    else static_cast<void>(audio::PlaySe_52C450(session, 55, 320));
    return 1;
}

// 原函数：0x0049BB00。
static std::int32_t WindowBattlePets_SelectRow(WindowInstance& callbackWindow, const ElementId elementId, const std::int32_t state)
{
    if (IsTacticalPets(callbackWindow)) return TacticalPetRow(callbackWindow, elementId, state);
    auto& uiFrame = callbackWindow.ownerSession->UiFrame();
    const std::int32_t index = static_cast<std::int32_t>(elementId) - 1; // 原生业务索引，独立于元素排序。
    WindowInstance* const currentWindow = &callbackWindow;
    if (!currentWindow) return 0;
    auto& inventory = callbackWindow.ownerSession->UiFrame().native.inventory;
    WindowInstance* const window = currentWindow;
    auto* const elementPtr = window->FindElementById(elementId);
    if (elementPtr) {
        const WindowElement* const element = elementPtr;
        const auto x = std::bit_cast<std::int16_t>(
            static_cast<std::uint16_t>(static_cast<std::uint16_t>(window->x)
                + static_cast<std::uint16_t>(element->x)));
        const auto y = std::bit_cast<std::int16_t>(
            static_cast<std::uint16_t>(static_cast<std::uint16_t>(window->y)
                + static_cast<std::uint16_t>(element->y)));
        render::GraphicDescriptor16 descriptor {};
        const std::uint32_t color = 0xFFFFFFFFu;
        descriptor.color = color;
        descriptor.mixFlags = cg::render::GraphicMixFlag_OriginalPalette;
        std::int32_t selected = -1;
        std::int32_t visible = -1;
        for (const auto& pair : callbackWindow.ownerSession->WorldScene().petPairs) {
            const std::int32_t petIndex = std::bit_cast<std::int16_t>(pair.index);
            const auto& pet = (*callbackWindow.ownerSession->WorldScene().petRecords)[petIndex];
            if (pet.used == 1 && (pet.flags6AA == 1 || pet.flags6AA == 2)) {
                ++visible;
            }
            if (visible == index - 2) {
                selected = petIndex;
                break;
            }
        }
        if (selected < 0) {
            return 0;
        }
        std::int32_t consumed = 0;
        const auto& pet = (*callbackWindow.ownerSession->WorldScene().petRecords)[selected];
        if (pet.used == 1) {
            std::uint16_t flags = pet.flags6AA;
            if (flags == 1 || flags == 2) {
                if ((state & MouseFlag_Hover) != 0) {
                    auto* const indexedElement = window->FindElementById(elementId);
                    if (indexedElement) {
                        WindowElement_DrawHoverFrame(indexedElement, state, callbackWindow.ownerSession->UiFrame().hoverFramePaletteIndex);
                    }
                    flags = pet.flags6AA;
                    if (flags != 2) {
                        const wchar_t* const hint = inventory.battlePetVitals[selected].hp > 0
                            ? L"召唤宠物。"
                            : L"这只宠物昏倒了。";
                        uiFrame.hoverText = hint;
                    }
                }
                if ((state & MouseFlag_LDownEvent) != 0) {
                    if (inventory.battlePetVitals[selected].hp <= 0 || flags == 2) {
                        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 55, 320));
                    } else {
                        std::array<char, 768> buffer;
                        std::sprintf(buffer.data(), "M|%X", static_cast<std::uint32_t>(selected));
                        static_cast<void>(callbackWindow.ownerSession->Connection().SendBattlePacket(cg::text::FromGbkWide(buffer.data())));
                        currentWindow->state |= 0x8000u;
                        callbackWindow.ownerSession->WorldScene().battle.playerActionState = 1;
                        static_cast<void>(audio::PlaySe_52C450(*callbackWindow.ownerSession, 57, 320));
                    }
                    consumed = 1;
                }
            }
        }
        WindowBattlePets_Refresh(*callbackWindow.ownerSession, x, y, selected, 3, 223, &descriptor);
        return consumed;
    }
    return 0;
}

} // namespace detail

} // namespace cg::ui

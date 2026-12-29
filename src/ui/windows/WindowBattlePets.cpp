#include "cg/session/ClientSession.hpp"
#include "cg/network/CgConnection.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/tactical/TacticalBattleControls.hpp"
#include "cg/tactical/TacticalProtocol.hpp"
#include "../NativeMenuSkin.hpp"
#include "../ArcaneButtonSkin.hpp"
#include "../TacticalPetVisual.hpp"
#include "../TacticalBattleWindows.hpp"
#include "../WindowRuntimeInternal.hpp"
#include "../../world/BattleState.hpp"
#include "../../world/PlayerState.hpp"
#include "../../world/NameColors.hpp"

#include <algorithm>
#include <format>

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
    TacticalConfirm = 11,
    TacticalReceiver = 12,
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

constexpr int kTacticalPetTop = 30, kTacticalPetHeight = 48;
constexpr int kTacticalPetWidth = 432, kTacticalPetFooter = kTacticalPetTop + 5 * kTacticalPetHeight;
constexpr std::array<ElementId, 5> kTacticalPetRows{3, 4, 5, 9, 10};
constexpr ElementId kTacticalPetConfirm = static_cast<ElementId>(WindowBattlePetsElementId::TacticalConfirm);

static const world::PetRuntimeRecord* TacticalLocalPet(session::ClientSession& source, int slot)
{
    const auto& state = *source.Tactical().latest;
    const auto& world = source.WorldScene();
    if (state.active != state.owner || !world.petRecords || slot < 0 || slot >= 5) return nullptr;
    const auto& pet = (*world.petRecords)[slot];
    return pet.used == 1 ? &pet : nullptr;
}

static std::int32_t TacticalPetConfirm(WindowInstance& window, ElementId, std::int32_t events)
{
    if ((events & MouseFlag_LDownEvent) == 0) return 0;
    tactical::ConfirmPetOption(*window.ownerSession);
    return 1;
}

constexpr ElementId kTacticalReceiver = static_cast<ElementId>(WindowBattlePetsElementId::TacticalReceiver);

static std::int32_t TacticalPetReceiver(WindowInstance& window, ElementId, std::int32_t events)
{
    if (events & MouseFlag_Hover)
        window.ownerSession->UiFrame().hoverText = L"点击切换公共空位或指定接收人。接收人需在自己的行动里派宠。";
    if (!(events & MouseFlag_LDownEvent)) return 0;
    tactical::CyclePetReceiver(*window.ownerSession, 1);
    return 1;
}

namespace petDispatch {

constexpr int Width = 532, Top = 54, Row = 51, FooterHeight = 80;

// 只收起服务端确认的空槽。元素 ID 仍然对应原槽号，预览、手柄和点击共用同一个目标。
static bool ShowSlot(const tactical::Snapshot& state, int slot)
{
    return !state.petSlots || (*state.petSlots)[slot].has_value() ||
        tactical::FindOwnedBattlePet(state, state.active, slot, false) ||
        (state.pets && std::ranges::any_of(*state.pets, [slot](const auto& pet) { return pet.slot == slot; }));
}

constexpr int Left = 18, Right = Width - 28;
constexpr int Ink = 0x8C, Muted = 0xFC, White = 0x80, Gold = 0xF4;

static void Text(const WindowInstance& window, int x, int y, int right, std::wstring_view value,
    int color = Ink, int font = 12, bool centered = false)
{
    if (value.empty() || right <= x) return;
    if (centered) x += std::max(0, (right - x - render::TextMeasure(value, font)) / 2);
    const std::array<std::int32_t, 4> clip{window.x + x, window.y + y, window.x + right, window.y + y + 20};
    render::DrawText2_456670(static_cast<std::int16_t>(window.x + x), static_cast<std::int16_t>(window.y + y),
        3, static_cast<std::int8_t>(font), static_cast<std::int8_t>(color), value, 0, &clip);
}

static void Rect(const WindowInstance& window, int x, int y, int width, int height, std::uint32_t color,
    std::uint8_t layer = 223)
{
    if (width <= 0 || height <= 0) return;
    render::DrawRectangle(static_cast<std::int16_t>(window.x + x), static_cast<std::int16_t>(window.y + y),
        static_cast<std::int16_t>(width), static_cast<std::int16_t>(height), layer, color);
}

static void Gauge(const WindowInstance& window, int y, int amount, int maximum, bool hp)
{
    constexpr int track = 66;
    Text(window, 212, y, 233, hp ? L"HP" : L"MP", White);
    Text(window, 309, y, 402, std::format(L"{}/{}", amount, maximum), White);
    const auto fill = maximum > 0 ? static_cast<int>(
        static_cast<std::int64_t>(std::clamp(amount, 0, maximum)) * track / maximum) : 0;
    // 同层逆序提交高光、实值、凹槽和描边。零值与无上限都不画填充。
    Rect(window, 236, y + 4, fill, 1, hp ? 0xFFFFBB92u : 0xFFB1E8FFu);
    Rect(window, 236, y + 4, fill, 5, hp ? 0xFFE96551u : 0xFF469ECDu);
    Rect(window, 235, y + 3, track + 2, 7, 0xFF1A2131u);
    Rect(window, 234, y + 2, track + 4, 9, 0xFFB69962u);
}

static void Card(WindowInstance& window, session::ClientSession& source, int slot)
{
    auto& session = *window.ownerSession;
    const auto& controls = *session.Tactical().controls;
    const auto& state = *source.Tactical().latest;
    const auto* area = window.FindElementById(kTacticalPetRows[slot]);
    if (!area || !area->visible) return;
    const auto* option = tactical::PetForSlot(session, slot);
    const auto* deployed = tactical::FindOwnedBattlePet(state, state.active, slot, false);
    const auto* local = TacticalLocalPet(source, slot);
    const auto* status = state.petSlots && (*state.petSlots)[slot] ? &*(*state.petSlots)[slot] : nullptr;
    // 第 255 项是收回指令，不能拿它的图号、名称描述另一只宠物。
    const auto* info = option && option->slot == slot ? option : nullptr;
    if (!deployed && !info && state.pets) {
        for (const auto& entry : *state.pets) {
            if (entry.slot == slot) { info = &entry; break; }
        }
    }
    const bool occupied = deployed || status || info || (!state.petSlots && local);
    const bool leaving = controls.petPreview && deployed && controls.petPreview->choice.petOut == deployed->id;
    const bool selected = leaving || (controls.petPreview && controls.petPreview->choice.tech == slot);
    const bool focus = controls.gamepadOptionSlot == slot ||
        (controls.gamepadOptionSlot < 0 && area->mouseState != WindowMouseState_None);
    const int y = area->y;
    const auto edge = selected ? 0xFFFFDD85u : focus ? 0xFFF3C374u : 0xFFAC905Fu;
    const auto fill = selected ? 0xFF345560u : focus ? 0xFF455574u :
        occupied ? (slot % 2 ? 0xFF353D55u : 0xFF39435Du) : 0xFF343A4Au;
    Text(window, 21, y + 18, 36, std::to_wstring(slot + 1), Gold, 12, true);
    if (!occupied) {
        Text(window, 88, y + 18, 310, state.petSlots || (state.active == state.owner && source.WorldScene().petRecords)
            ? L"空槽" : L"暂无宠物资料", White);
    } else {
        std::wstring_view name;
        if (deployed) name = deployed->name;
        if (name.empty() && status) name = status->name;
        if (name.empty() && info) name = info->name;
        if (name.empty() && local) name = local->name6BD.empty() ? local->name6AC : local->name6BD;
        Text(window, 88, y + 7, 205, name.empty() ? L"宠物" : name, White, 10);
        if (status) {
            Text(window, 88, y + 29, 123, status->relation, Gold);
            if (status->loyalty >= 0) Text(window, 125, y + 29, 205, std::format(L"忠诚 {}", status->loyalty), Gold);
        }
        // 只按行动人物的真实槽号取图。本人随身记录是末级回退，佣兵不可借用。
        int graphic = deployed ? deployed->graphic : 0;
        if (graphic <= 0 && status) graphic = status->graphic;
        if (graphic <= 0 && info) graphic = info->graphic;
        if (graphic <= 0 && local) graphic = local->imageNo6A0;
        if (graphic <= 0 || !petVisual::Sprite(graphic, window.x + 43, window.y + y + 10, 31, 31))
            petVisual::Icon(window.x + 47, window.y + y + 14, 8, 23);
        render::DrawPngImage(L"effects/arcane-ui/battle-dial.png", nullptr,
            window.x + 37, window.y + y + 4, 43, 43, 0xFFFFFFFFu, 223);
        const auto* actor = tactical::FindUnit(state, state.active);
        if (deployed) {
            Gauge(window, y + 8, deployed->hp, deployed->maxHp, true);
            Gauge(window, y + 28, deployed->mp, deployed->maxMp, false);
            Text(window, 405, y + 6, 498, actor ? std::format(L"在场 · 距{}格",
                tactical::FootprintDistance(actor->cell, 1, deployed->cell, 1)) : L"已上场", Gold, 12, true);
        } else {
            // 候补快照没有实时体力和魔力，随身值必须明确注明来源。
            if (local) {
                Gauge(window, y + 8, local->values0C[0].Peek(), local->values0C[1].Peek(), true);
                Gauge(window, y + 28, local->values0C[2].Peek(), local->values0C[3].Peek(), false);
            } else Text(window, 212, y + 18, 398, L"上场后显示 HP 和 MP", White, 12, true);
            const bool reserve = info || (status && status->reason.empty());
            Text(window, 403, y + 6, 500, local ? (reserve ? L"候补·随身记录" : L"场外·随身记录")
                : reserve ? L"候补" : L"未上场", White, 12, true);
        }
        std::wstring_view action = L"不可选择";
        if (leaving) action = L"选中离场";
        else if (selected) action = L"等待确认";
        else if (deployed && option) action = option->giveTo.empty() ? L"收回" : L"收回或让位";
        else if (option) action = option->out >= 0 ? L"替换" : L"增派";
        else if (info) action = L"另选离场宠";
        else if (status && !status->reason.empty()) action = status->reason;
        else if (deployed) action = L"暂不可收";
        if (option) {
            arcaneButtonSkin::DrawTextButton(window.x + 407, window.y + y + 23, 89, 20, action,
                focus, selected, area->mouseState == WindowMouseState_Press);
        } else Text(window, 405, y + 28, 498, action, White, 12, true);
        Rect(window, 205, y + 8, 1, 34, 0xFF697085u);
        Rect(window, 400, y + 8, 1, 34, 0xFF697085u);
    }
    // 卡面低于精灵、文字和按钮。描边与实心底都先于象牙框。
    Rect(window, Left + 1, y + 2, Right - Left - 2, Row - 4, fill, 222);
    Rect(window, Left, y + 1, Right - Left, Row - 2, edge, 221);
    if (selected || focus) Rect(window, Left + 1, y + 2, 2, Row - 4, edge);
}

static std::int32_t Draw(WindowInstance& window, session::ClientSession& source, std::int32_t value)
{
    auto& session = *window.ownerSession;
    const auto& controls = *session.Tactical().controls;
    const auto& state = *source.Tactical().latest;
    const auto* actor = tactical::FindUnit(state, state.active);
    const auto* recall = tactical::PetForSlot(session, 255);
    const auto& preview = controls.petPreview;
    const bool canGive = recall && !recall->giveTo.empty() && preview && preview->choice.tech >= 255;
    const bool pad = controls.gamepadOptionSlot >= 0;
    render::ClearTextQueueTail_456D50(3);
    const int footer = window.height - FooterHeight;
    // 短窗保留右上翼饰和底部圆角，裁掉中间纯色部分。
    if (window.height < 293)
        nativeMenuSkin::DrawFrame(window, 220, L"effects/arcane-ui/arcane-ivory-background.png",
            nativeMenuSkin::IvoryBackground, {0, 148, 333, 370});
    else nativeMenuSkin::DrawIvoryFrame(window);
    Text(window, 48, 10, Width - 48, L"宠物调度", Ink, 1, true);
    if (actor) Text(window, 22, 35, 179, actor->name, Ink, 10);
    // 倒地仍占位，退出场地的宠物不再计数。
    const auto people = state.rosterPeople ? state.rosterPeople :
        std::ranges::count_if(state.units, [](const tactical::Unit& unit) {
            return !unit.enemy && tactical::IsBattleCharacter(unit);
        });
    const auto seats = people + std::ranges::count_if(state.units, [](const tactical::Unit& unit) {
        return !unit.enemy && !unit.escaped && !tactical::IsBattleCharacter(unit);
    });
    const auto occupied = std::ranges::count_if(state.units, [&](const tactical::Unit& unit) {
        return !unit.enemy && !unit.escaped && !tactical::IsBattleCharacter(unit) &&
            unit.owner == state.owner && tactical::PetMaster(unit) == state.active;
    });
    if (actor) Text(window, 182, 36, 277, std::format(L"携宠  {} / {}", occupied, actor->petCapacity));
    Text(window, 288, 36, 374, std::format(L"我方  {} / 6", seats));
    for (int i = 0; i < 6; ++i) {
        const int x = 379 + 21 * i;
        if (i < seats) petVisual::Icon(window.x + x, window.y + 33, i < people ? 6 : 8, 18);
        else Text(window, x, 36, x + 18, L"○", Muted, 12, true);
    }
    bool hasRows = false;
    for (int slot = 0; slot < 5; ++slot) {
        if (!TacticalPetRowVisible(window, slot)) continue;
        hasRows = true;
        Card(window, source, slot);
    }
    if (!hasRows) {
        petVisual::Icon(window.x + 183, window.y + Top + 12, 8, 26);
        Text(window, 220, Top + 18, 390, L"未携带宠物", Muted, 10);
    }

    const auto button = [&](ElementId id, std::wstring_view caption, bool enabled) {
        const auto* element = window.FindElementById(id);
        if (!element || !element->visible) return;
        arcaneButtonSkin::DrawTextButton(window.x + element->x, window.y + element->y, element->width,
            element->height, caption, element->mouseState != WindowMouseState_None, false,
            element->mouseState == WindowMouseState_Press, enabled);
    };
    button(kTacticalPetConfirm, L"确认", preview.has_value());
    if (auto* receiver = window.FindElementById(kTacticalReceiver)) {
        receiver->visible = canGive;
        if (canGive) {
            const auto* target = tactical::FindUnit(state, preview->choice.tech - 256);
            button(kTacticalReceiver, target ? std::format(L"让给 {}号 {}", target->id + 1, target->name)
                : L"公共空位 · 切换", true);
        }
    }
    if (preview) {
        const int slot = preview->choice.tech;
        const auto* option = tactical::FindPetAction(state, preview->choice.petOut, slot);
        const auto* departing = tactical::FindUnit(state, preview->choice.petOut);
        const auto outgoing = departing ? std::format(L"{}号宠 {}", departing->petSlot + 1, departing->name)
            : L"当前出战宠物";
        std::wstring result = L"收回 " + outgoing;
        std::wstring landing;
        if (slot >= 0 && slot < 5) {
            const auto* pet = TacticalLocalPet(source, slot);
            const auto name = option && !option->name.empty() ? option->name :
                pet ? (pet->name6BD.empty() ? pet->name6AC : pet->name6BD) : std::wstring{};
            result = departing ? std::format(L"{}号宠 换为 {}号宠 {}", departing->petSlot + 1, slot + 1, name)
                : std::format(L"增派 {}号宠 {}", slot + 1, name);
            landing = std::format(L"落点 ({}, {})  ·  ", preview->cell % tactical::kBoardWidth,
                preview->cell / tactical::kBoardWidth);
        }
        Text(window, 22, footer + 10, canGive ? 233 : 329, result, Ink, 10);
        if (option && !canGive) Text(window, 332, footer + 11, 412, std::format(L"AT {}", option->timing.at));
        const auto* focusedPet = pad ? tactical::PetForSlot(session, controls.gamepadOptionSlot) : nullptr;
        const wchar_t* padAction = !focusedPet ? L"请选择可用宠物，B 取消" :
            tactical::PetOptionConfirmsPreview(controls, *focusedPet)
                ? L"A 确认消耗行动，B 取消" : L"A 预览当前宠物，B 取消";
        if (canGive) Text(window, 22, footer + 34, Right, pad ?
            std::wstring(L"左右切换接收人，上下选替换宠。") + padAction :
            L"可选候补替换，或切换让位对象。确认消耗行动，右键取消。", Muted);
        else Text(window, 22, footer + 34, Right, landing + (pad ? padAction :
            L"点击确认消耗行动，右键取消选择"), Muted);
    } else {
        const bool empty = !hasRows;
        const bool unavailable = state.pets && state.pets->empty();
        Text(window, 22, footer + 10, 412, empty ? L"当前没有可用的宠物指令" :
            seats >= 6 && !occupied ? L"我方已满员，需要队友先腾出席位" :
            unavailable ? L"当前没有可用的宠物指令" : L"选择宠物预览调度", Ink, 10);
        Text(window, 22, footer + 34, Right, empty || unavailable ? (pad ? L"B 返回" : L"右键返回战斗") :
            pad ? L"方向键或 LB/RB 选择  ·  A 预览  ·  B 返回" :
            L"选在场宠可收回或让位，再选候补可替换。直接选候补可增派。", Muted);
    }
    std::wstring holds = L"预约席位";
    for (const int id : state.seatHolds) {
        if (const auto* recipient = tactical::FindUnit(state, id))
            holds += state.seatHolds.size() == 1 ? std::format(L"  {}号 {}", id + 1, recipient->name)
                : std::format(L"  {}号", id + 1);
    }
    if (state.seatHolds.empty()) holds += L"  无";
    Text(window, 22, footer + 53, state.petTraining >= 0 ? 274 : Right, holds);
    if (state.petTraining >= 0)
        Text(window, 283, footer + 53, Right, state.petNext > 0 ?
            std::format(L"调教 {}  ·  下个名额需 {}", state.petTraining, state.petNext) :
            std::format(L"调教 {}  ·  已达上限", state.petTraining));
    return WindowRuntime_DrawDefault(window, value);
}

} // namespace petDispatch

static std::int32_t TacticalPetsDraw(WindowInstance& window, std::int32_t value)
{
    auto& session = *window.ownerSession;
    // 仅请求当前指令来源本人的私有五槽。沿用原来的节流，发包后重取会话和快照。
    if (auto* owner = tactical::CommandSession(session);
        owner && owner->Tactical().latest->active == owner->Tactical().latest->owner)
        world::PollPetNameColors(*owner);
    if (auto* owner = tactical::CommandSession(session);
        owner && owner->Tactical().latest->active == owner->Tactical().latest->owner)
        (void)tactical::RequestStatusResistances(*owner);
    const auto& battle = session.Tactical();
    auto* source = tactical::CommandSession(session);
    if (!battle.controls || !source || (window.state & 0x8000u) || window.scriptHidden) return 1;
    const auto& controls = *battle.controls;
    const auto& state = *source->Tactical().latest;
    if (state.multiPet) return petDispatch::Draw(window, *source, value);
    const auto* recall = tactical::PetForSlot(session, 255);
    const auto text = [&](int x, int y, int right, std::wstring_view title, int color = 0x8C) {
        const std::array<std::int32_t, 4> clip{window.x + x, window.y + y, window.x + right, window.y + y + 16};
        render::DrawText2_456670(static_cast<std::int16_t>(window.x + x), static_cast<std::int16_t>(window.y + y),
            3, 12, static_cast<std::int8_t>(color), title, 0, &clip);
    };
    render::ClearTextQueueTail_456D50(3);
    nativeMenuSkin::DrawIvoryFrame(window);
    const auto* actor = tactical::CommandUnit(session);
    text(20, 10, state.petRoster ? 296 : window.width - 50,
        actor ? L"宠物调度  ·  " + actor->name : L"宠物调度");
    const auto current = std::ranges::find_if(state.units, [&](const tactical::Unit& unit) {
        return !unit.enemy && !unit.escaped && !tactical::IsBattleCharacter(unit) &&
            unit.owner == state.owner && tactical::PetMaster(unit) == state.active;
    });
    bool full = false;
    if (state.petRoster) {
        // 倒地单位仍占位。只有服务端本轮返回的增派、替换和收回项可以提交。
        const auto seats = state.rosterPeople + std::ranges::count_if(state.units, [&](const tactical::Unit& unit) {
            if (unit.enemy) return false;
            if (tactical::IsBattleCharacter(unit)) return !state.rosterPeople && !unit.escaped;
            return !unit.escaped;
        });
        text(306, 10, window.width - 49, std::format(L"我方 {}/6", seats));
        full = seats >= 6 && current == state.units.end();
    }
    for (int slot = 0; slot < 5; ++slot) {
        const auto* area = window.FindElementById(kTacticalPetRows[slot]);
        if (!area) continue;
        const auto* option = tactical::PetForSlot(session, slot);
        const auto* local = TacticalLocalPet(*source, slot);
        const auto* deployed = tactical::FindOwnedBattlePet(state, state.active, slot, local && local->flags6AA == 2);
        const bool leaving = controls.petPreview && deployed && controls.petPreview->choice.petOut == deployed->id;
        const bool selected = leaving || (controls.petPreview && controls.petPreview->choice.tech == slot);
        const auto* info = option;
        const bool focus = controls.gamepadOptionSlot == slot ||
            (controls.gamepadOptionSlot < 0 && area->mouseState != WindowMouseState_None);
        const int y = area->y;
        const auto fill = selected ? 0xFFD1A96Du : focus ? 0xFFE3C99Cu : slot % 2 ? 0xFFE8D5B3u : 0xFFF0E1C4u;
        text(20, y + 16, 33, std::to_wstring(slot + 1));
        const int ink = option ? 0x8C : 0xFC;
        if (local) {
            render::GraphicDescriptor16 descriptor{};
            descriptor.color = option ? 0xFFFFFFFFu : 0x80FFFFFFu;
            descriptor.mixFlags = render::GraphicMixFlag_OriginalPalette;
            WindowBattlePets_Refresh(*source, static_cast<std::int16_t>(window.x + 32),
                static_cast<std::int16_t>(window.y + y), slot, 3, 223, &descriptor, true);
            text(41, y + 18, 66, L"HP");
            text(41, y + 31, 66, L"MP");
            const auto relation = source->TacticalProtocol().statusResistances.petRelations[slot];
            if (!relation.empty()) text(332, y + 5, 365, relation);
            text(365, y + 5, 417, std::format(L"忠诚{}", local->values70[10]));
        } else if (deployed || info) {
            const int graphic = deployed ? deployed->graphic : info->graphic;
            if (graphic > 0) {
                render::GraphicDescriptor16 descriptor{};
                descriptor.color = 0xFFFFFFFFu;
                descriptor.mixFlags = render::GraphicMixFlag_OriginalPalette;
                static_cast<void>(render::DrawGraphic(window.x + 62, window.y + y + 24, 223, graphic, 0, &descriptor));
            }
            const auto& name = deployed ? deployed->name : info->name;
            text(94, y + (deployed ? 6 : 16), 328, name.empty() ? L"宠物" : name);
            if (deployed) text(94, y + 25, 328, std::format(L"HP {}/{}  MP {}/{}",
                deployed->hp, deployed->maxHp, deployed->mp, deployed->maxMp));
        } else {
            // 旧服只给合法选项。佣兵缺失的槽不能冒用本人的宠物或推断为空。
            text(43, y + 16, 327, state.petSlots || (state.active == state.owner && source->WorldScene().petRecords)
                ? L"空槽" : L"暂无宠物资料", 0xFC);
        }
        const auto label = leaving ? L"选中离场" : selected ? L"等待确认" :
            deployed ? L"出战中" : option ? (recall ? L"可替换" : L"可增派") : L"不可选择";
        text(333, y + 25, 414, label, ink);
        // 同层后入的面板在下方，须先提交宠物资料、图标和操作文字。
        nativeMenuSkin::Panel(window.x + area->x, window.y + y, area->width, area->height,
            focus || selected ? 0xFF865D2Au : 0xFFB49A72u, fill);
    }
    const auto* button = window.FindElementById(kTacticalPetConfirm);
    const bool pending = controls.petPreview.has_value();
    const bool hovered = button && button->mouseState != WindowMouseState_None;
    if (button) {
        nativeMenuSkin::Panel(window.x + button->x, window.y + button->y, button->width, button->height,
            0xFF9A7E50u, pending ? (hovered ? 0xFFE3C99Cu : 0xFFD1A96Du) : 0xFFE8D5B3u);
        text(button->x + 18, button->y + 4, button->x + button->width, L"确认", pending ? 0x8C : 0xFC);
    }
    const bool pad = controls.gamepadOptionSlot >= 0;
    if (const auto& preview = controls.petPreview) {
        const int slot = preview->choice.tech;
        const auto* option = tactical::FindPetAction(state, preview->choice.petOut, slot);
        const auto* departing = tactical::FindUnit(state, preview->choice.petOut);
        const auto outgoing = departing ? std::format(L"{}号宠 {}", departing->petSlot + 1, departing->name) :
            current != state.units.end() ? current->name : L"当前出战宠物";
        std::wstring result = L"收回 " + outgoing;
        std::wstring landing;
        if (slot < 255) {
            const auto* pet = TacticalLocalPet(*source, slot);
            const auto name = pet ? (pet->name6BD.empty() ? pet->name6AC : pet->name6BD)
                : option ? option->name : std::wstring{};
            result = std::format(L"{}第 {} 槽 {}", recall ? outgoing + L" 换为 " : L"召唤 ", slot + 1, name);
            landing = std::format(L"落点 ({}, {})  ·  ", preview->cell % tactical::kBoardWidth,
                preview->cell / tactical::kBoardWidth);
        }
        text(18, kTacticalPetFooter + 9, 281, result);
        text(18, kTacticalPetFooter + 29, 416, landing + (pad ? L"A 确认  ·  B 取消  ·  消耗本次行动"
            : L"点击确认消耗本次行动，右键取消选择"));
    } else {
        text(18, kTacticalPetFooter + 9, 281, full ? L"已满员，需先收回一只宠物"
            : state.pets && state.pets->empty() ? L"当前没有可用的宠物指令" : L"选择宠物或收回，预览后确认");
        text(18, kTacticalPetFooter + 29, 416, pad ? L"方向键或 LB/RB 选择  ·  A 预览  ·  B 返回"
            : L"可用指令与落点以本次行动为准", 0xFC);
    }
    return WindowRuntime_DrawDefault(window, value);
}

bool TacticalPetRowVisible(WindowInstance& window, int slot)
{
    if (slot < 0 || slot >= static_cast<int>(kTacticalPetRows.size())) return false;
    const auto* area = window.FindElementById(kTacticalPetRows[slot]);
    return area && area->visible;
}

void OpenTacticalPets(session::ClientSession& session)
{
    auto* window = WindowRuntime_Open(session, WindowId_BattlePets);
    if (!window) return;
    window->state &= ~0x8000u;
    window->draw = TacticalPetsDraw;
    window->release = ReleaseTacticalWindow;
    auto* source = tactical::CommandSession(session);
    const bool multi = source && source->Tactical().latest->multiPet;
    window->width = multi ? petDispatch::Width : kTacticalPetWidth;
    if (!multi) window->height = kTacticalPetFooter + 54;
    // 只改战棋窗口实例。普通战斗保留原三行、原底图和原回调。
    for (const auto id : {WindowBattlePetsElementId::Element6, WindowBattlePetsElementId::Element7})
        if (auto* element = window->FindElementById(id)) element->visible = 0;
    if (auto* close = window->FindElementById(WindowBattlePetsElementId::ButtonClose))
        close->x = window->width - 42;
    if (auto* side = window->FindElementById(WindowBattlePetsElementId::HandleSideArea)) {
        side->width = 14;
        side->x = window->width - side->width;
    }
    if (auto* recall = window->FindElementById(WindowBattlePetsElementId::ButtonReturn)) {
        recall->x = 285;
        recall->y = kTacticalPetFooter + 6;
    }
    const auto setArea = [&](ElementId id, int x, int y, int width, int height, WindowElementCallback callback) {
        auto* area = window->FindElementById(id);
        if (!area) area = &WindowRuntime_AddElement(*window, id);
        area->type = WindowElementType_EventArea;
        area->x = x; area->y = y; area->width = width; area->height = height;
        area->visible = 1;
        area->mouseCallback = callback;
    };
    if (multi) {
        int y = petDispatch::Top;
        for (int slot = 0; slot < 5; ++slot) {
            const auto id = kTacticalPetRows[slot];
            if (!petDispatch::ShowSlot(*source->Tactical().latest, slot)) {
                if (auto* area = window->FindElementById(id)) area->visible = 0;
                continue;
            }
            setArea(id, petDispatch::Left, y, petDispatch::Right - petDispatch::Left,
                petDispatch::Row, WindowBattlePets_SelectRow);
            y += petDispatch::Row;
        }
        const int footer = std::max(y, petDispatch::Top + petDispatch::Row);
        window->height = footer + petDispatch::FooterHeight;
        setArea(kTacticalPetConfirm, 418, footer + 5, 84, 24, TacticalPetConfirm);
        setArea(kTacticalReceiver, 238, footer + 7, 172, 20, TacticalPetReceiver);
        window->FindElementById(kTacticalReceiver)->visible = 0;
    } else {
        for (int slot = 0; slot < 5; ++slot)
            setArea(kTacticalPetRows[slot], 15, kTacticalPetTop + slot * kTacticalPetHeight,
                window->width - 30, kTacticalPetHeight, WindowBattlePets_SelectRow);
        setArea(kTacticalPetConfirm, 350, kTacticalPetFooter + 3, 64, 22, TacticalPetConfirm);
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
            auto* source = tactical::CommandSession(session);
            button->visible = source && !source->Tactical().latest->multiPet && tactical::PetForSlot(session, 255);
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
            session.UiFrame().hoverText = option ? L"预览收回当前出战宠物，确认后才消耗行动。" : L"当前无法收回宠物。";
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
    if (!tacticalWindow) world::PollPetNameColors(session);
    const auto ink = static_cast<std::int8_t>(tacticalWindow ? 0x8C : 0);
    std::int32_t battleImage = 0x3B58D;
    std::int32_t readyImage = 0x3B58A;
    const auto& pet = (*session.WorldScene().petRecords)[petIndex];
    if (pet.used == 1 && (tacticalWindow || pet.flags6AA == 1 || pet.flags6AA == 2)) {
        render::ClearTextQueueTail_456D50(textLayer);
        static_cast<void>(render::DrawText_456780(
            0, 0, textLayer, 8, 0, L"", 0, 0));
        const auto drawText = [&](const std::wstring_view text, const std::int32_t dx, const std::int32_t dy) {
            static_cast<void>(render::DrawText_456780(
                std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x + dx)),
                std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y + dy)),
                textLayer, 8, ink, text, 0, 0));
        };
        static_cast<void>(render::DrawText_456780(
            std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(x + 10)),
            std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(y + 5)),
            textLayer, 8,
            std::bit_cast<std::int8_t>(static_cast<std::uint8_t>(pet.nameColor >= 0 ? pet.nameColor : ink)),
            pet.name6BD.empty() ? pet.name6AC : pet.name6BD, 0, 0));
        std::wstring buffer;
        cg::text::FormatTo(buffer, L"{:3}", pet.value08);
        drawText(buffer, 140, 5);
        const std::int32_t tribe = std::bit_cast<std::int16_t>(pet.value04);
        if (tribe >= 0 && tribe < 20) {
            drawText(gTribeNames57CB54[tribe], 130, 19);
        }
        const tactical::Unit* active = nullptr;
        bool candidate = false;
        if (tacticalWindow && session.Tactical().latest) {
            const auto& snapshot = *session.Tactical().latest;
            active = tactical::FindOwnedBattlePet(snapshot, snapshot.active, petIndex, pet.flags6AA == 2);
            candidate = snapshot.pets && std::ranges::any_of(*snapshot.pets,
                [petIndex](const tactical::PetOption& entry) { return entry.slot == petIndex; });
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
        const int flags = tacticalWindow ? (active ? 2 : candidate ? 1 : 0) : pet.flags6AA;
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
    if (!controls || controls->optionMenu != tactical::Kind::Pet) return 0;
    const auto row = std::ranges::find(kTacticalPetRows, id);
    if (row == kTacticalPetRows.end()) return 0;
    const int slot = static_cast<int>(row - kTacticalPetRows.begin());
    const auto* option = tactical::PetForSlot(session, slot);
    if (controls->gamepadOptionSlot == slot ||
        (controls->gamepadOptionSlot < 0 && (events & MouseFlag_Hover) != 0)) {
        if (controls->gamepadOptionSlot < 0) {
            session.UiFrame().hoverText = !option ? L"当前没有可用指令，请检查距离、候补资格或可用席位。" :
                option->slot == 255 ? L"选中这只宠物，预览收回、让位或换上候补。" : L"选择后可预览落点，确认后才消耗行动。";
        }
        if (option) tactical::HoverOption(session, {tactical::Kind::Pet, option->slot, option->key, -1, option->out});
    }
    if ((events & MouseFlag_LDownEvent) == 0) return 0;
    if (option) tactical::ChooseAction(session, {tactical::Kind::Pet, option->slot, option->key, -1, option->out});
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

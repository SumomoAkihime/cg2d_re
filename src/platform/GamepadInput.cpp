#include "cg/platform/GamepadInput.hpp"

#include "cg/platform/GamepadDevice.hpp"
#include "cg/platform/LegacyCursor.hpp"
#include "cg/platform/LegacyMouse.hpp"
#include "cg/platform/LegacyWindow.hpp"
#include "cg/platform/Startup.hpp"
#include "cg/script/LuaRuntime.hpp"
#include "cg/session/ClientHost.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/tactical/TacticalBattleControls.hpp"
#include "cg/tactical/TacticalBattleView.hpp"
#include "cg/ui/GamepadNpcMenu.hpp"
#include "cg/ui/GamepadTextEntry.hpp"
#include "cg/ui/GamepadWindowFocus.hpp"
#include "cg/ui/WindowRuntime.hpp"
#include "../ui/WindowRuntimeState.hpp"
#include "../ui/WindowExtension.hpp"
#include "SessionWindow.hpp"
#include "../Yobi/base.hpp"
#include "../world/WorldMapState.hpp"

#include <Windows.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <utility>
#include <numbers>
#include <optional>

namespace cg::tactical {
bool NavigateFieldTactics(session::ClientSession&, int, int, int, bool, bool, bool, bool);
}

namespace cg::platform {
namespace {

constexpr float kMoveDeadZone = 0.32f;
constexpr float kCursorDeadZone = 0.22f;
constexpr float kCursorSpeed = 920.0f;
constexpr std::array<std::uint8_t, 1> kGamepadKeys{VK_ESCAPE};

struct GamepadInputState {
    std::uint64_t sessionId = 0;
    GamepadSample previous;
    bool waitingForNeutral = true;
    bool confirmConsumed = false;
    bool cancelConsumed = false;
    bool chatFocused = false;
    bool npcDirectionHeld = false;
    int toolbarIndex = -1;
    bool toolbarStickConsumed = false;
    GamepadBottomBarAction bottomBarAction;
    std::uint32_t consumedButtons = 0;
    bool bottomBarShortcutsVisible = false;
    bool viewHeld = false;
    bool fieldViewHeld = false, fieldViewChord = false;
    ULONGLONG fieldViewDownTick = 0;
    bool viewChord = false;
    ULONGLONG viewDownTick = 0;
    bool leftDown = false;
    bool rightDown = false;
    std::array<bool, kGamepadKeys.size()> keys{};
    ULONGLONG lastTick = 0;
    ULONGLONG nextWheelTick = 0;
    ULONGLONG nextZoomTick = 0;
    ULONGLONG nextDirectionTick = 0;
    int repeatDirection = -1;
    int wheelDirection = 0;
    int zoomDirection = 0;
    float cursorX = 0.0f;
    float cursorY = 0.0f;
    POINT cursorScreen{};
    POINT observedCursor{};
    bool cursorKnown = false;
    bool observedCursorKnown = false;
};

struct BottomBarBinding {
    GamepadButton button;
    std::wstring_view hint;
};

// 顺序与原生底栏七个窗口按钮一致。
constexpr std::array<BottomBarBinding, 7> kBottomBarBindings{{
    {GamepadButton::West, L"LT + X"},
    {GamepadButton::North, L"LT + Y"},
    {GamepadButton::South, L"LT + A"},
    {GamepadButton::East, L"LT + B"},
    {GamepadButton::Left, L"LT + ←"},
    {GamepadButton::Right, L"LT + →"},
    {GamepadButton::Start, L"LT + 菜单"},
}};

constexpr std::uint32_t kBottomBarButtonMask = [] {
    auto result = static_cast<std::uint32_t>(GamepadButton::Up) | static_cast<std::uint32_t>(GamepadButton::Down);
    for (const auto& binding : kBottomBarBindings)
        result |= static_cast<std::uint32_t>(binding.button);
    return result;
}();

GamepadInputState gPad;

void ReleaseControls() noexcept
{
    for (std::size_t index = 0; index < kGamepadKeys.size(); ++index)
        if (gPad.keys[index]) SetGamepadKey(gPad.sessionId, kGamepadKeys[index], false);
    if (gPad.leftDown || gPad.rightDown)
        CancelGamepadPointerButtons(gPad.sessionId);
    gPad.keys = {};
    gPad.leftDown = false;
    gPad.rightDown = false;
}

void ReleaseInputs() noexcept
{
    if (gPad.sessionId) {
        if (auto* owner = session::GetClientHost().FindSession(gPad.sessionId))
            tactical::EndGamepadInspection(*owner);
    }
    ReleaseControls();
    gPad = {};
    ui::CloseGamepadNpcMenu();
    ui::CloseGamepadTextEntry();
}

bool Neutral(const GamepadSample& sample) noexcept
{
    return sample.buttons == 0
        && std::hypot(sample.leftX, sample.leftY) < kMoveDeadZone
        && std::hypot(sample.rightX, sample.rightY) < kCursorDeadZone;
}

bool TextEntryActive(const session::ClientSession& session) noexcept
{
    const auto& frame = session.UiFrame();
    const auto* input = frame.inputState.currentContext;
    return !frame.ime.composition.empty() || frame.ime.candidateList != nullptr
        || frame.focusedInput.winId >= 0
        || (input && (input != &frame.native.inputs.chat || !frame.native.inputs.chat.empty()
            || gPad.chatFocused || frame.tacticalHud.chatExpanded));
}

bool CanUseBottomBarShortcuts(session::ClientSession& session) noexcept
{
    if (session.WorldScene().npcDialog.type != -1 || TextEntryActive(session)
        || ui::detail::WindowDrag_ReadKind(session) != 0 || session.UiFrame().pointerDrag.windowId >= 0
        || ReadSessionMouseHeldButtons(session) != 0) return false;
    for (const int id : {ui::WindowId_Dialog, ui::WindowId_DialogCreate, ui::WindowId_Quantity,
             ui::WindowId_Confirmation, ui::WindowId_Trade}) {
        const auto* modal = ui::WindowRuntime_FindInstance(session, id);
        if (modal && !modal->scriptHidden && !(modal->state & 0x8000u)) return false;
    }
    return true;
}

bool HandleBottomBarShortcuts(session::ClientSession& session, GamepadSample& sample, bool map) noexcept
{
    gPad.consumedButtons &= sample.buttons;
    if (!map || !sample.Down(GamepadButton::LeftTrigger) || ui::GamepadTextEntryActive()
        || gPad.leftDown || gPad.rightDown) {
        sample.buttons &= ~gPad.consumedButtons;
        return false;
    }

    gPad.bottomBarShortcutsVisible = CanUseBottomBarShortcuts(session);
    const auto pressed = sample.buttons & ~gPad.previous.buttons & ~gPad.consumedButtons;
    if (gPad.bottomBarShortcutsVisible) {
        for (std::size_t index = 0; index < kBottomBarBindings.size(); ++index) {
            if (pressed & static_cast<std::uint32_t>(kBottomBarBindings[index].button)) {
                gPad.bottomBarAction = {static_cast<int>(index), false};
                break;
            }
        }
    }
    // 按键比扳机晚松开时，它仍属于刚才的快捷组合。
    gPad.consumedButtons |= sample.buttons & kBottomBarButtonMask;
    gPad.toolbarIndex = -1;
    gPad.repeatDirection = -1;
    ReleaseControls();
    gPad.previous = sample;
    return true;
}

bool MovePointer(session::ClientSession& target, float dx, float dy,
    std::optional<ui::GamepadWindowPoint> focus = std::nullopt) noexcept
{
    const auto window = reinterpret_cast<HWND>(gLegacyWindow);
    const auto game = SessionGameRect(window);
    if (IsRectEmpty(&game) || gWindowWidth <= 0 || gWindowHeight <= 0) return false;
    const auto width = static_cast<float>(gWindowWidth);
    const auto height = static_cast<float>(gWindowHeight);
    const auto physicalWidth = static_cast<float>(game.right - game.left);
    const auto physicalHeight = static_cast<float>(game.bottom - game.top);

    POINT current{};
    const bool haveCursor = GetCursorPos(&current) != FALSE;
    if (!gPad.cursorKnown || !haveCursor || current.x != gPad.cursorScreen.x || current.y != gPad.cursorScreen.y) {
        POINT client = current;
        if (haveCursor && ScreenToClient(window, &client) && PtInRect(&game, client)) {
            gPad.cursorX = static_cast<float>(client.x - game.left) * width / physicalWidth;
            gPad.cursorY = static_cast<float>(client.y - game.top) * height / physicalHeight;
        } else {
            gPad.cursorX = width * 0.5f;
            gPad.cursorY = height * 0.5f;
        }
    }
    gPad.cursorX = std::clamp(focus ? static_cast<float>(focus->x) : gPad.cursorX + dx, 0.0f, width - 1.0f);
    gPad.cursorY = std::clamp(focus ? static_cast<float>(focus->y) : gPad.cursorY + dy, 0.0f, height - 1.0f);

    const int x = static_cast<int>(gPad.cursorX), y = static_cast<int>(gPad.cursorY);
    POINT screen{
        game.left + std::clamp(static_cast<LONG>((x + 0.5f) * physicalWidth / width), 0L, game.right - game.left - 1),
        game.top + std::clamp(static_cast<LONG>((y + 0.5f) * physicalHeight / height), 0L, game.bottom - game.top - 1)
    };
    if (!ClientToScreen(window, &screen) || !IsClientWindowForeground()) return false;
    if ((!haveCursor || screen.x != current.x || screen.y != current.y)
        && !SetCursorPos(screen.x, screen.y)) return false;
    gPad.cursorKnown = true;
    gPad.cursorScreen = screen;
    gPad.observedCursor = screen;
    gPad.observedCursorKnown = true;
    ResetLegacyMousePosition_506890(target, x, y);
    target.UiFrame().mouse.state->drawingSuppression = 0;
    UpdateSystemCursorLocation(IsPointerInGameClient());
    return IsPointerInGameClient();
}

struct MovementIntent {
    float x;
    float y;
    int Direction() const noexcept
    {
        if (std::hypot(x, y) < kMoveDeadZone) return -1;
        const float sector = std::atan2(y, x) * (4.0f / std::numbers::pi_v<float>);
        // A screen-right step follows (+1,+1) on the isometric world grid.
        return (static_cast<int>(std::round(sector)) + 11) % 8;
    }
};

MovementIntent Movement(const GamepadSample& sample) noexcept
{
    const auto x = static_cast<int>(sample.Down(GamepadButton::Right)) - static_cast<int>(sample.Down(GamepadButton::Left));
    const auto y = static_cast<int>(sample.Down(GamepadButton::Down)) - static_cast<int>(sample.Down(GamepadButton::Up));
    if (x != 0 || y != 0) return {static_cast<float>(x), static_cast<float>(y)};
    return {sample.leftX, sample.leftY};
}

void UpdateFieldMovement(session::ClientSession& session, int direction, bool interact) noexcept
{
    auto& scene = session.WorldScene();
    if (!scene.player || !scene.player->action || !scene.map.crypt) return;
    if (interact) {
        const int facing = direction >= 0 ? direction : scene.player->action->direction;
        world::detail::RequestFieldTurn(session, facing, true);
        return;
    }
    if (direction < 0) return;
    constexpr std::array<std::array<int, 2>, 8> deltas{{
        {0,-1}, {1,-1}, {1,0}, {1,1}, {0,1}, {-1,1}, {-1,0}, {-1,-1}
    }};
    const auto& [dx, dy] = deltas[direction];
    const auto x = scene.map.crypt->playerX.Peek() + dx, y = scene.map.crypt->playerY.Peek() + dy;
    if (world::detail::QueueFieldStep(session, x, y) == world::detail::FieldRequestResult::Blocked)
        world::detail::RequestFieldTurn(session, direction, false);
}

struct DirectionStep {
    int x = 0;
    int y = 0;
    explicit operator bool() const noexcept { return x || y; }
};

DirectionStep NavigationStep(const MovementIntent move, ULONGLONG now) noexcept
{
    const int direction = move.Direction();
    if (direction < 0) {
        gPad.repeatDirection = -1;
        return {};
    }
    const bool newDirection = direction != gPad.repeatDirection;
    if (!newDirection && now < gPad.nextDirectionTick) return {};
    gPad.repeatDirection = direction;
    gPad.nextDirectionTick = now + (newDirection ? 280 : 125);
    const auto component = [](float value) {
        return static_cast<int>(value > kMoveDeadZone * 0.7f) - static_cast<int>(value < -kMoveDeadZone * 0.7f);
    };
    return {component(move.x), component(move.y)};
}

int MenuDirectionKey(DirectionStep step, const MovementIntent move) noexcept
{
    if (step.x && (!step.y || std::abs(move.x) >= std::abs(move.y))) return step.x < 0 ? VK_LEFT : VK_RIGHT;
    if (step.y) return step.y < 0 ? VK_UP : VK_DOWN;
    return 0;
}

bool IsInputChat(const session::ClientSession& session) noexcept
{
    const auto& frame = session.UiFrame();
    return frame.inputState.currentContext == &frame.native.inputs.chat;
}

bool PointInChatInput(session::ClientSession& session) noexcept
{
    if (!session.UiFrame().inputState.chatPanelVisible) return false;
    const auto& mouse = *session.UiFrame().mouse.state;
    for (const int id : {ui::WindowId_Chat, ui::WindowId_CompactChat}) {
        const auto* window = ui::WindowRuntime_FindInstance(session, id);
        if (!window || window->scriptHidden || (window->state & 0x8000u) || ui::WindowRuntime_HidesHudWindow(session, id))
            continue;
        const auto* input = window->FindElementById(1);
        if (!input || !input->visible) continue;
        const int x = mouse.mouseX.Peek() - window->x - input->x;
        const int y = mouse.mouseY.Peek() - window->y - input->y;
        if (x >= 0 && y >= 0 && x < input->width && y < input->height) return true;
    }
    return false;
}

bool HandleBottomBarSelection(session::ClientSession& session, GamepadSample& sample, bool map,
    ULONGLONG now) noexcept
{
    const bool stickCentered = std::hypot(sample.leftX, sample.leftY) < kMoveDeadZone;
    if (stickCentered) gPad.toolbarStickConsumed = false;
    if (gPad.toolbarStickConsumed) sample.leftX = sample.leftY = 0.0f;

    const auto pressed = [&](GamepadButton button) { return sample.Down(button) && !gPad.previous.Down(button); };
    const bool toggle = pressed(GamepadButton::Start) || pressed(GamepadButton::LeftStick);
    if (gPad.toolbarIndex < 0 && !toggle) return false;
    const bool allowed = map && !ui::GamepadTextEntryActive() && !gPad.leftDown && !gPad.rightDown
        && CanUseBottomBarShortcuts(session);
    if (!allowed && gPad.toolbarIndex < 0) return false;
    if (!allowed) {
        gPad.toolbarIndex = -1;
    } else if (toggle && gPad.toolbarIndex < 0) {
        gPad.toolbarIndex = 0;
        gPad.repeatDirection = -1;
    } else if (toggle || pressed(GamepadButton::East)) {
        gPad.toolbarIndex = -1;
    } else if (pressed(GamepadButton::South)) {
        gPad.bottomBarAction = {gPad.toolbarIndex, true};
        gPad.toolbarIndex = -1;
    } else {
        const int dpadX = sample.Down(GamepadButton::Right) - sample.Down(GamepadButton::Left);
        const float x = dpadX ? static_cast<float>(dpadX) : sample.leftX;
        const auto step = NavigationStep({x, 0.0f}, now);
        const int count = static_cast<int>(kBottomBarBindings.size());
        gPad.toolbarIndex = (gPad.toolbarIndex + step.x + count) % count;
    }

    if (gPad.toolbarIndex < 0) {
        // 退出选择时，按住的 A/B、方向或菜单键不再传给地图和窗口。
        gPad.consumedButtons |= sample.buttons;
        gPad.toolbarStickConsumed = !stickCentered;
        gPad.repeatDirection = -1;
    }
    ReleaseControls();
    gPad.previous = sample;
    return true;
}

int RepeatStep(int direction, int& previous, ULONGLONG& nextTick, ULONGLONG now, ULONGLONG interval) noexcept
{
    if (direction != previous) {
        previous = direction;
        nextTick = now;
    }
    if (!direction || now < nextTick) return 0;
    nextTick = now + interval;
    return direction;
}

// View 短按在松开时才复位视距。组合键只响应新按下的键，松开顺序不影响消耗。
bool HandleBattleShortcuts(session::ClientSession& session, const GamepadSample& sample, ULONGLONG now)
{
    const bool down = sample.Down(GamepadButton::Back);
    if (!session.Tactical().Active() || ui::GamepadTextEntryActive() || TextEntryActive(session)
        || gPad.leftDown || gPad.rightDown || ReadSessionMouseHeldButtons(session) != 0) {
        gPad.viewHeld = false;
        return false;
    }
    if (!down) {
        if (gPad.viewHeld && !gPad.viewChord && now - gPad.viewDownTick < 350)
            tactical::ResetTacticalCamera(session);
        gPad.viewHeld = false;
        return false;
    }
    if (!gPad.viewHeld) {
        if (gPad.previous.Down(GamepadButton::Back)) return false;
        gPad.viewHeld = true;
        gPad.viewChord = false;
        gPad.viewDownTick = now;
    }
    using Shortcut = tactical::GamepadBattleShortcut;
    constexpr std::array shortcuts{
        std::pair{GamepadButton::Up, Shortcut::Timeline}, std::pair{GamepadButton::Down, Shortcut::Enemy},
        std::pair{GamepadButton::Left, Shortcut::Character}, std::pair{GamepadButton::Right, Shortcut::Pet},
        std::pair{GamepadButton::Start, Shortcut::MercenaryTactics},
        std::pair{GamepadButton::LeftShoulder, Shortcut::ToggleCommands},
        std::pair{GamepadButton::RightShoulder, Shortcut::ReturnToController},
    };
    constexpr std::array slots{GamepadButton::South, GamepadButton::East, GamepadButton::West, GamepadButton::North};
    const auto pressed = sample.buttons & ~gPad.previous.buttons & ~static_cast<std::uint32_t>(GamepadButton::Back);
    if (pressed) {
        gPad.viewChord = true;
        // 同一帧多个按键不能同时触发两项操作。
        if (std::has_single_bit(pressed)) {
            if (pressed == static_cast<std::uint32_t>(GamepadButton::RightStick))
                static_cast<void>(tactical::ToggleBattleHudFocus(session));
            for (const auto& [button, shortcut] : shortcuts)
                if (pressed == static_cast<std::uint32_t>(button)) tactical::UseGamepadBattleShortcut(session, shortcut);
            for (int i = 0; i < static_cast<int>(slots.size()); ++i)
                if (pressed == static_cast<std::uint32_t>(slots[i])) tactical::UseGamepadSkillSlot(session, i);
        }
    }
    gPad.consumedButtons |= sample.buttons & ~static_cast<std::uint32_t>(GamepadButton::Back);
    gPad.repeatDirection = -1;
    gPad.wheelDirection = 0;
    ReleaseControls();
    gPad.previous = sample;
    return true;
}

int WheelStep(const GamepadSample& sample, ULONGLONG now) noexcept
{
    const int direction = static_cast<int>(sample.Down(GamepadButton::RightShoulder))
        - static_cast<int>(sample.Down(GamepadButton::LeftShoulder));
    return RepeatStep(direction, gPad.wheelDirection, gPad.nextWheelTick, now, 230) * WHEEL_DELTA;
}

} // namespace

GamepadBottomBarAction TakeGamepadBottomBarAction(const session::ClientSession& session) noexcept
{
    if (session::GetClientHost().CurrentSession() != &session) return {};
    const auto action = gPad.bottomBarAction;
    gPad.bottomBarAction = {};
    return action;
}

int GamepadBottomBarSelection(const session::ClientSession& session) noexcept
{
    return session::GetClientHost().CurrentSession() == &session ? gPad.toolbarIndex : -1;
}

std::wstring_view GamepadBottomBarShortcutHint(const session::ClientSession& session, int index) noexcept
{
    if (!gPad.bottomBarShortcutsVisible || session::GetClientHost().CurrentSession() != &session
        || index < 0 || static_cast<std::size_t>(index) >= kBottomBarBindings.size()) return {};
    return kBottomBarBindings[static_cast<std::size_t>(index)].hint;
}

bool GamepadBattleShortcutsVisible(const session::ClientSession& session) noexcept
{
    return gPad.viewHeld && session::GetClientHost().CurrentSession() == &session
        && GetTickCount64() - gPad.viewDownTick >= 180;
}

void UpdateGamepadInput(bool automationOwnsInput) noexcept
{
    gPad.bottomBarAction = {};
    gPad.bottomBarShortcutsVisible = false;
    auto sample = ReadGamepadDevice();
    auto& host = session::GetClientHost();
    auto* target = host.CurrentSession();
    if (automationOwnsInput || !IsClientWindowForeground() || gWindowActiveState != 2
        || !target || !target->UiFrame().mouse.state || sample.deviceId == 0) {
        ReleaseInputs();
        return;
    }
    const auto id = host.CurrentId();
    if (id != gPad.sessionId || sample.deviceId != gPad.previous.deviceId) {
        ReleaseInputs();
        gPad.sessionId = id;
        gPad.previous = sample;
    }
    if (gPad.waitingForNeutral) {
        gPad.waitingForNeutral = !Neutral(sample);
        gPad.lastTick = GetTickCount64();
        return;
    }

    const auto now = GetTickCount64();
    const float dt = static_cast<float>(std::min<ULONGLONG>(now - gPad.lastTick, 40)) / 1000.0f;
    gPad.lastTick = now;
    const auto pressed = [&](GamepadButton button) { return sample.Down(button) && !gPad.previous.Down(button); };
    const bool battle = target->Tactical().Active();
    const auto& scene = target->WorldScene();
    const bool map = scene.sceneType == 9 && !battle;
    bool fieldChatRequested = pressed(GamepadButton::Back);
    if (map && scene.npcDialog.type == -1 && !ui::GamepadTextEntryActive() && !TextEntryActive(*target)
        && !gPad.leftDown && !gPad.rightDown && !ReadSessionMouseHeldButtons(*target)) {
        if (sample.Down(GamepadButton::Back)) {
            if (!gPad.fieldViewHeld) {
                gPad.fieldViewHeld = true;
                gPad.fieldViewChord = false;
                gPad.fieldViewDownTick = now;
            }
            if (pressed(GamepadButton::Start)) {
                gPad.fieldViewChord = true;
                static_cast<void>(ui::WindowRuntime_ToggleFieldTactics(*target));
                gPad.consumedButtons |= static_cast<std::uint32_t>(GamepadButton::Start);
            }
            ReleaseControls();
            gPad.previous = sample;
            return;
        }
        if (gPad.fieldViewHeld) {
            fieldChatRequested = !gPad.fieldViewChord && now - gPad.fieldViewDownTick < 350;
            gPad.fieldViewHeld = gPad.fieldViewChord = false;
        }
    } else {
        gPad.fieldViewHeld = gPad.fieldViewChord = false;
    }
    if (map && !ui::GamepadTextEntryActive() && !TextEntryActive(*target) && !gPad.leftDown && !gPad.rightDown
        && ui::WindowRuntime_FieldTacticsFront(*target)) {
        const auto step = NavigationStep(Movement(sample), now);
        tactical::NavigateFieldTactics(*target, step.x, step.y,
            int(pressed(GamepadButton::RightShoulder)) - int(pressed(GamepadButton::LeftShoulder)),
            pressed(GamepadButton::South), pressed(GamepadButton::East) || pressed(GamepadButton::Start),
            pressed(GamepadButton::West), pressed(GamepadButton::North));
        ReleaseControls();
        gPad.confirmConsumed = sample.Down(GamepadButton::South);
        gPad.cancelConsumed = sample.Down(GamepadButton::East);
        gPad.previous = sample;
        return;
    }
    if (ui::GamepadNpcMenuActive()) {
        const auto step = NavigationStep(Movement(sample), now);
        ui::UpdateGamepadNpcMenu(*target, step.y ? step.y : step.x, pressed(GamepadButton::South),
            !map || scene.npcDialog.type != -1 || TextEntryActive(*target)
            || ui::HasGamepadWindowFocus(*target) || ReadSessionMouseHeldButtons(*target) != 0
            || pressed(GamepadButton::East) || pressed(GamepadButton::North) || pressed(GamepadButton::Start)
            || pressed(GamepadButton::Back));
        ReleaseControls();
        if (!ui::GamepadNpcMenuActive()) {
            gPad.repeatDirection = -1;
            gPad.waitingForNeutral = !Neutral(sample);
        }
        gPad.previous = sample;
        return;
    }
    if (HandleBottomBarShortcuts(*target, sample, map)
        || HandleBottomBarSelection(*target, sample, map, now)
        || HandleBattleShortcuts(*target, sample, now)) return;
    const bool npc = map && scene.npcDialog.type != -1;
    const auto move = Movement(sample);
    const int fieldDirection = move.Direction();
    const bool interact = map && pressed(GamepadButton::North);
    if (interact && !npc && target->TacticalProtocol().npcDialogueAvailable
        && !TextEntryActive(*target) && !ui::GamepadTextEntryActive() && !ui::HasGamepadWindowFocus(*target)
        && !gPad.leftDown && !gPad.rightDown && ReadSessionMouseHeldButtons(*target) == 0) {
        if (ui::OpenGamepadNpcMenu(*target)) gPad.repeatDirection = -1;
        gPad.previous = sample;
        return;
    }
    // The held direction picks which NPC to face without queuing a step after Y.
    if (interact && fieldDirection >= 0) gPad.npcDirectionHeld = true;
    if (!map || fieldDirection < 0) gPad.npcDirectionHeld = false;
    const auto step = NavigationStep(gPad.npcDirectionHeld ? MovementIntent{} : move, now);
    const bool south = sample.Down(GamepadButton::South);
    const bool cancel = pressed(GamepadButton::East);
    if (cancel) gPad.cancelConsumed = false;
    if (battle && tactical::NavigateMercenaryTactics(*target, step.x, step.y,
        int(pressed(GamepadButton::RightShoulder)) - int(pressed(GamepadButton::LeftShoulder)),
        pressed(GamepadButton::South), cancel || pressed(GamepadButton::Start), pressed(GamepadButton::West),
        pressed(GamepadButton::North))) {
        ReleaseControls();
        gPad.confirmConsumed = south;
        gPad.cancelConsumed = cancel;
        gPad.previous = sample;
        return;
    }
    if (cancel && gPad.leftDown) {
        ReleaseControls();
        gPad.confirmConsumed = south;
        gPad.cancelConsumed = true;
        gPad.previous = sample;
        return;
    }
    const bool menu = pressed(GamepadButton::Start);
    const bool back = pressed(GamepadButton::Back);
    const bool openText = !gPad.leftDown && !gPad.rightDown
        && (battle ? pressed(GamepadButton::North) : map ? fieldChatRequested : back);
    if (openText && !ui::GamepadTextEntryActive()) {
        if (battle && !TextEntryActive(*target)) {
            if (target->UiFrame().tacticalHud.chatExpanded)
                static_cast<void>(ui::detail::WindowChat_RestoreInput(*target));
            else
                ui::detail::WindowRuntime_ToggleTacticalChat(*target);
        }
        if (map && !npc && !ui::HasGamepadWindowFocus(*target) && !target->UiFrame().inputState.currentContext)
            static_cast<void>(ui::detail::WindowChat_RestoreInput(*target));
        if (ui::BeginGamepadTextEntry(*target)) {
            if (battle) tactical::EndGamepadInspection(*target);
            ReleaseControls();
            gPad.toolbarIndex = -1;
            gPad.chatFocused = IsInputChat(*target);
            gPad.previous = sample;
            return;
        }
    }
    if (ui::GamepadTextEntryActive()) {
        ui::UpdateGamepadTextEntry(*target, step.x, step.y, pressed(GamepadButton::South), cancel || back,
            pressed(GamepadButton::West), pressed(GamepadButton::North),
            pressed(GamepadButton::LeftShoulder), menu);
        if (cancel) gPad.cancelConsumed = true;
        gPad.confirmConsumed = south;
        gPad.previous = sample;
        return;
    }
    if (cancel && gPad.chatFocused && IsInputChat(*target)) {
        auto& frame = target->UiFrame();
        input::SetContext_44B330(*target, nullptr);
        frame.native.pointer.focusedElementData = nullptr;
        frame.focusedInput = {};
        gPad.chatFocused = false;
        gPad.cancelConsumed = true;
        ReleaseControls();
        gPad.previous = sample;
        return;
    }
    if (!IsInputChat(*target) || menu) gPad.chatFocused = false;

    const bool textEntry = TextEntryActive(*target);
    const bool pointerHeld = gPad.leftDown || gPad.rightDown;
    // 原生窗口和战术编辑器优先处理输入，HUD 焦点只在它们之后接管。
    if (battle && !textEntry && !pointerHeld && !ui::HasGamepadWindowFocus(*target)
        && !ReadSessionMouseHeldButtons(*target)
        && tactical::NavigateBattleHud(*target, step.y, pressed(GamepadButton::South) && !cancel
            && !pressed(GamepadButton::Start), cancel)) {
        if (south || cancel) gPad.consumedButtons |= sample.buttons
            & (static_cast<std::uint32_t>(GamepadButton::South) | static_cast<std::uint32_t>(GamepadButton::East));
        ReleaseControls();
        gPad.previous = sample;
        return;
    }
    const bool cameraEnabled = battle && !textEntry && !pointerHeld;
    const bool panCamera = cameraEnabled && sample.Down(GamepadButton::LeftStick);
    const float stick = std::hypot(sample.rightX, sample.rightY);
    const float cursorAmount = std::clamp((stick - kCursorDeadZone) / (1.0f - kCursorDeadZone), 0.0f, 1.0f);
    const float travel = !panCamera && stick > kCursorDeadZone
        ? kCursorSpeed * dt * cursorAmount * cursorAmount / stick : 0.0f;
    const int zoomDirection = cameraEnabled
        ? static_cast<int>(sample.Down(GamepadButton::RightTrigger))
            - static_cast<int>(sample.Down(GamepadButton::LeftTrigger))
        : 0;
    const int zoom = RepeatStep(zoomDirection, gPad.zoomDirection, gPad.nextZoomTick, now, 190);
    if (cameraEnabled) {
        const float pan = panCamera && stick > kCursorDeadZone ? cursorAmount / stick : 0.0f;
        tactical::SubmitGamepadCameraInput(*target, {sample.rightX * pan, sample.rightY * pan}, zoom);
    }
    POINT cursor{};
    const bool cursorRead = GetCursorPos(&cursor) != FALSE;
    const bool mouseMoved = cursorRead && gPad.observedCursorKnown
        && (cursor.x != gPad.observedCursor.x || cursor.y != gPad.observedCursor.y);
    gPad.observedCursor = cursor;
    gPad.observedCursorKnown = cursorRead;
    if (mouseMoved) gPad.cursorKnown = false;
    const bool pointerMoved = travel > 0.0f || mouseMoved;
    const int wheel = WheelStep(sample, now);
    const int shoulder = wheel / WHEEL_DELTA;
    if (battle) {
        if (pointerMoved || pointerHeld || textEntry || sample.Down(GamepadButton::RightStick)
            || ReadSessionMouseHeldButtons(*target) != 0) {
            tactical::EndGamepadInspection(*target);
        } else if (tactical::NavigateGamepadInspection(*target, step.x, step.y, shoulder, cancel || menu)) {
            if (cancel || menu || south) gPad.consumedButtons |= sample.buttons;
            ReleaseControls();
            gPad.previous = sample;
            return;
        }
    }
    const bool windowFocus = ui::HasGamepadWindowFocus(*target);
    const bool panelConfirm = pressed(GamepadButton::South) && !cancel && !menu;
    const bool mercenaryFilter = pressed(GamepadButton::North);
    const bool mercenaryRecallAll = pressed(GamepadButton::West);
    const int mercenaryPage = static_cast<int>(pressed(GamepadButton::RightShoulder))
        - static_cast<int>(pressed(GamepadButton::LeftShoulder));
    if (map && npc && windowFocus && !textEntry && !pointerHeld &&
        (step.x || step.y || panelConfirm || cancel || mercenaryFilter || mercenaryPage || mercenaryRecallAll) &&
        ui::NavigateGamepadMercenaryPanel(*target, step.x, step.y, mercenaryPage,
            mercenaryFilter, panelConfirm, cancel, mercenaryRecallAll)) {
        ReleaseControls();
        gPad.confirmConsumed = south;
        gPad.cancelConsumed = cancel;
        gPad.previous = sample;
        return;
    }
    if (cancel && map && !npc && windowFocus && ui::CloseTopmostNonDefaultWindow(*target))
        gPad.cancelConsumed = true;
    std::optional<ui::GamepadWindowPoint> focus;
    bool pageClick = false;
    const int directionKey = MenuDirectionKey(step, move);
    if (!pointerMoved && !pointerHeld && windowFocus && !textEntry) {
        const auto& mouse = *target->UiFrame().mouse.state;
        const int x = mouse.mouseX.Peek(), y = mouse.mouseY.Peek();
        if (shoulder && !south) {
            focus = ui::FindGamepadWindowFocus(*target, x, y, 0, 0, shoulder);
            pageClick = focus.has_value();
        }
        if (!focus && directionKey) {
            const int horizontal = (directionKey == VK_RIGHT) - (directionKey == VK_LEFT);
            const int vertical = (directionKey == VK_DOWN) - (directionKey == VK_UP);
            focus = ui::FindGamepadWindowFocus(*target, x, y, horizontal, vertical, 0);
        }
    }

    const bool confirm = pressed(GamepadButton::South) && !cancel && !menu;
    if (pressed(GamepadButton::South)) gPad.confirmConsumed = !confirm;
    bool battleScroll = false;
    if (battle && !textEntry && !pointerHeld) {
        const bool navigatesWithShoulders = tactical::GamepadBattleShouldersNavigate(*target);
        const auto battleStep = pointerMoved || windowFocus ? DirectionStep{} : step;
        const int cycle = !windowFocus && navigatesWithShoulders ? shoulder : 0;
        const bool ownsNavigation = tactical::HandleGamepadBattleNavigation(*target, battleStep.x, battleStep.y, cycle,
            confirm && !windowFocus, pointerMoved && !cycle);
        if (confirm) gPad.confirmConsumed = ownsNavigation && !windowFocus;
        battleScroll = cycle != 0;
        if (!windowFocus && !pointerMoved && !ownsNavigation) {
            if (directionKey) static_cast<void>(tactical::HandleGamepadTacticalMenuKey(*target, directionKey));
            const auto* controls = target->Tactical().controls.get();
            if (confirm && controls && !controls->gamepadPointerMode && (controls->commands || controls->skills))
                gPad.confirmConsumed = tactical::HandleGamepadTacticalMenuKey(*target, VK_RETURN);
        }
    }

    const std::array<bool, kGamepadKeys.size()> nextKeys{
        sample.Down(GamepadButton::Start)
            || (sample.Down(GamepadButton::East) && !gPad.cancelConsumed
                && (!map || npc || windowFocus || textEntry))
    };
    for (std::size_t i = 0; i < kGamepadKeys.size(); ++i)
        if (nextKeys[i] != gPad.keys[i]) SetGamepadKey(id, kGamepadKeys[i], nextKeys[i]);
    gPad.keys = nextKeys;

    const bool doubleClick = pressed(GamepadButton::West) && !gPad.leftDown;
    const bool left = (south && !gPad.confirmConsumed) || doubleClick || pageClick;
    const bool right = sample.Down(GamepadButton::RightStick);
    const int scroll = pageClick || battleScroll ? 0 : wheel;
    const float pointerTravel = battleScroll ? 0.0f : travel;
    const bool needsPointer = focus || pointerTravel > 0.0f || (left && !gPad.leftDown)
        || (right && !gPad.rightDown) || scroll;
    const bool pointerReady = !needsPointer
        || MovePointer(*target, sample.rightX * pointerTravel, sample.rightY * pointerTravel, focus);
    if ((left != gPad.leftDown || doubleClick) && (!left || pointerReady)) {
        if (left && !pageClick && !windowFocus && PointInChatInput(*target)) gPad.chatFocused = true;
        else if (left && !pageClick) gPad.chatFocused = false;
        SetGamepadPointerButton(id, GamepadPointerButton::Left, left, doubleClick);
        gPad.leftDown = left;
    }
    if (right != gPad.rightDown && (!right || pointerReady)) {
        SetGamepadPointerButton(id, GamepadPointerButton::Right, right);
        gPad.rightDown = right;
    }
    if (scroll && pointerReady) {
        const auto& mouse = *target->UiFrame().mouse.state;
        script::AddLuaMouseWheel(*target, mouse.mouseX.Peek(), mouse.mouseY.Peek(), scroll);
    }
    if (map && !npc && !TextEntryActive(*target) && !windowFocus
        && !gPad.leftDown && !gPad.rightDown && !nextKeys[0]
        && (interact || (!gPad.npcDirectionHeld && !sample.Down(GamepadButton::North))))
        UpdateFieldMovement(*target, fieldDirection, interact);
    gPad.previous = sample;
}

void ShutdownGamepadInput() noexcept
{
    ReleaseInputs();
    ShutdownGamepadDevice();
}

} // namespace cg::platform

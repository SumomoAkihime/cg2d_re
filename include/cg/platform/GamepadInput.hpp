#pragma once

#include <cstdint>
#include <string_view>

namespace cg::session { class ClientSession; }

namespace cg::platform {

enum class GamepadPointerButton : std::uint8_t { Left, Right };

void UpdateGamepadInput(bool automationOwnsInput) noexcept;
void ShutdownGamepadInput() noexcept;
bool GamepadBattleShortcutsVisible(const session::ClientSession& session) noexcept;

struct GamepadBottomBarAction {
    int index = -1;
    bool openOnly = false;
};

// The field bottom bar consumes one request during its normal window update.
GamepadBottomBarAction TakeGamepadBottomBarAction(const session::ClientSession& session) noexcept;
int GamepadBottomBarSelection(const session::ClientSession& session) noexcept;
std::wstring_view GamepadBottomBarShortcutHint(const session::ClientSession& session, int index) noexcept;

// Bridge to native input bits. Each source releases its own presses.
void SetGamepadKey(std::uint64_t sessionId, std::uint8_t key, bool down) noexcept;
void SetGamepadPointerButton(std::uint64_t sessionId, GamepadPointerButton button, bool down,
    bool doubleClick = false) noexcept;
void CancelGamepadPointerButtons(std::uint64_t sessionId) noexcept;

} // namespace cg::platform

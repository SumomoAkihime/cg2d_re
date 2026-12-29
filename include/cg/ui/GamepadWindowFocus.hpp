#pragma once

#include <array>
#include <optional>

namespace cg::session { class ClientSession; }

namespace cg::ui {

struct GamepadWindowPoint {
    int x = 0;
    int y = 0;
};

// Finds the next visible, interactive control in the foremost ordinary window.
// dx/dy are signed direction hints and pageStep is -1/+1 for shoulder buttons.
std::optional<GamepadWindowPoint> FindGamepadWindowFocus(
    session::ClientSession& session, int currentX, int currentY,
    int dx, int dy, int pageStep);

bool HasGamepadWindowFocus(session::ClientSession& session);
bool NavigateGamepadMercenaryPanel(session::ClientSession& session, int horizontal, int vertical,
    int pageStep, bool filter, bool confirm, bool back, bool recallAll);

struct WindowInstance;
namespace detail {
std::optional<GamepadWindowPoint> MoveShopChoiceFocus(const WindowInstance& window, int cursorY, int step);
std::optional<std::array<GamepadWindowPoint, 2>> ShopConfirmationFocus(const WindowInstance& window);
} // namespace detail

} // namespace cg::ui

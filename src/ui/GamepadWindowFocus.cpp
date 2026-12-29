#include "cg/ui/GamepadWindowFocus.hpp"

#include "cg/ui/WindowRuntime.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/platform/Startup.hpp"
#include "WindowExtension.hpp"
#include "WindowComponentHost.hpp"
#include "WindowRuntimeInternal.hpp"
#include "windows/MercenaryDialogLayout.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace cg::ui {
namespace {

bool IsWindowUsable(session::ClientSession& session, const WindowInstance& window) noexcept
{
    switch (window.id) {
    case WindowId_StatusBar: case WindowId_CompactStatusBar: case WindowId_CollapsedStatusBar:
    case WindowId_ShortcutBar: case WindowId_CollapsedShortcutBar: case WindowId_BottomBar:
    case WindowId_Chat: case WindowId_CompactChat: case WindowId_TimerNotice:
    case WindowId_BattleStateNotice: case WindowId_BattleCommand:
    case 80001: // Lua 高级功能入口，和底栏一样保持可点的被动 HUD。
        return false;
    case WindowId_BattleItems: case WindowId_BattlePets: case WindowId_Skill:
        if (WindowRuntime_UsesTacticalHud(session)) return false;
        break;
    default:
        break;
    }
    return !window.scriptHidden && !(window.state & 0x8000u)
        && !WindowRuntime_HidesHudWindow(session, window.id) && window.width > 0 && window.height > 0;
}

bool IsInteractive(const WindowElement& element) noexcept
{
    return element.visible == 1 && element.hitable && !element.removed
        && !element.detaching && element.parentId == 0 && element.width > 0 && element.height > 0
        && ((element.mouseCallback && element.mouseCallback != &detail::WindowElement_NoOp)
            || element.refClick >= 0 || element.refEvent >= 0 || element.refPress >= 0);
}

bool HasControls(session::ClientSession& session, const WindowInstance& window) noexcept
{
    return IsWindowUsable(session, window)
        && std::ranges::any_of(window.sortedMap, [](const auto& entry) {
            return entry.second && IsInteractive(*entry.second);
        });
}

WindowInstance* FrontWindow(session::ClientSession& session)
{
    const auto& native = detail::WindowRuntime_Windows(session);
    const int count = static_cast<int>(std::ranges::find(native, nullptr) - native.begin());
    for (const auto& entry : MergeWindowOrder(session, count))
        if (HasControls(session, *entry.window)) return entry.window;
    return nullptr;
}

std::optional<GamepadWindowPoint> Center(const WindowInstance& window, const WindowElement& element) noexcept
{
    const int left = std::max(0, window.x + element.x);
    const int top = std::max(0, window.y + element.y);
    const int right = std::min(platform::gWindowWidth, window.x + element.x + element.width);
    const int bottom = std::min(platform::gWindowHeight, window.y + element.y + element.height);
    if (left >= right || top >= bottom) return std::nullopt;
    return GamepadWindowPoint{(left + right) / 2, (top + bottom) / 2};
}

const WindowElement* PageElement(const WindowInstance& window, const int direction, const int currentX) noexcept
{
    switch (window.id) {
    case WindowId_Arcane:
        return window.FindElementById(direction < 0 ? 6u : 7u);
    case WindowId_Skill:
        return window.FindElementById(direction < 0 ? 15u : 16u);
    case WindowId_Inventory:
    case WindowId_Bank:
        return detail::WindowInventory_GamepadPageElement(window, direction, currentX);
    default:
        return nullptr;
    }
}

std::optional<GamepadWindowPoint> MercenaryCareRowFocus(const WindowInstance& window,
    int currentX, int currentY, int direction) noexcept
{
    if (!direction || detail::ReadMercenaryCareDialog(window) != detail::MercenaryCareDialog::menu)
        return std::nullopt;
    int row = direction > 0 ? -1 : 2;
    for (int i = 0; i < 2; ++i) {
        const auto r = detail::MercenaryCareChoice(window.width, i);
        if (currentX >= window.x + r.x && currentX < window.x + r.x + r.width &&
            currentY >= window.y + r.y && currentY < window.y + r.y + r.height) row = i;
    }
    const int next = std::clamp(row + (direction > 0 ? 1 : -1), 0, 1);
    const auto r = detail::MercenaryCareChoice(window.width, next);
    return GamepadWindowPoint{window.x + r.x + r.width / 2, window.y + r.y + r.height / 2};
}

} // namespace

bool HasGamepadWindowFocus(session::ClientSession& session)
{
    for (const auto* window : detail::WindowRuntime_Windows(session))
        if (window && HasControls(session, *window)) return true;
    for (const auto& extension : session.UiFrame().extension.windows)
        if (extension && (extension->window.state & component_detail::WIN_STATE_ACTIVE)
            && HasControls(session, extension->window)) return true;
    return false;
}

bool NavigateGamepadMercenaryPanel(session::ClientSession& session, int horizontal, int vertical,
    int pageStep, bool filter, bool confirm, bool back, bool recallAll)
{
    auto* window = FrontWindow(session);
    return window && detail::RouteMercenaryDialogGamepad(*window, horizontal, vertical,
        pageStep, filter, confirm, back, recallAll);
}

std::optional<GamepadWindowPoint> FindGamepadWindowFocus(
    session::ClientSession& session, const int currentX, const int currentY,
    const int dx, const int dy, const int pageStep)
{
    const auto* window = FrontWindow(session);
    if (!window) return std::nullopt;
    if (window->id == WindowId_ShopChoice)
        return detail::MoveShopChoiceFocus(*window, currentY, dy);
    if (window->id == WindowId_Shop) {
        if (const auto confirmation = detail::ShopConfirmationFocus(*window)) {
            if (pageStep || !dx) return std::nullopt;
            return (*confirmation)[dx < 0 ? 0 : 1];
        }
    }
    if (pageStep) {
        const auto* page = PageElement(*window, pageStep, currentX);
        return page && IsInteractive(*page) ? Center(*window, *page) : std::nullopt;
    }
    if (const auto care = MercenaryCareRowFocus(*window, currentX, currentY, dy)) return care;
    if (!dx && !dy) return std::nullopt;

    std::optional<GamepadWindowPoint> best;
    std::optional<GamepadWindowPoint> closest;
    float bestScore = std::numeric_limits<float>::max();
    float nearest = std::numeric_limits<float>::max();
    const auto candidate = [&](GamepadWindowPoint point) {
        if (point.x < 0 || point.y < 0 || point.x >= platform::gWindowWidth || point.y >= platform::gWindowHeight) return;
        const float x = static_cast<float>(point.x - currentX);
        const float y = static_cast<float>(point.y - currentY);
        const float distance = std::hypot(x, y);
        if (distance < nearest) {
            nearest = distance;
            closest = point;
        }
        const float forward = x * static_cast<float>(dx) + y * static_cast<float>(dy);
        if (forward <= 0) return;
        const float side = std::abs(x * static_cast<float>(dy) - y * static_cast<float>(dx));
        const float score = forward + 2.0f * side;
        if (score < bestScore) {
            bestScore = score;
            best = point;
        }
    };

    for (const auto& [order, element] : window->sortedMap) {
        static_cast<void>(order);
        if (!element || !IsInteractive(*element)) continue;
        if (window->id == WindowId_Inventory && element->elementId == 5) {
            // The original hit area covers the whole bag. Each slot matches HandleItems.
            const int left = window->x + element->x + 15;
            const int top = window->y + element->y + 48;
            for (int row = 0; row < 4; ++row) {
                for (int col = 0; col < 5; ++col) {
                    const int x = left + col * 50, y = top + row * 50;
                    if (currentX >= x && currentX < x + 50 && currentY >= y && currentY < y + 50) continue;
                    candidate({x + 24, y + 24});
                }
            }
            continue;
        }
        // Whole-window scrolling areas aren't actionable focus targets.
        if (element->width >= window->width && element->height >= window->height) continue;
        const int left = window->x + element->x, top = window->y + element->y;
        if (currentX >= left && currentX < left + element->width
            && currentY >= top && currentY < top + element->height) continue;
        if (auto point = Center(*window, *element)) candidate(*point);
    }

    const bool outside = currentX < window->x || currentX >= window->x + window->width
        || currentY < window->y || currentY >= window->y + window->height;
    return best ? best : (outside ? closest : std::nullopt);
}

} // namespace cg::ui

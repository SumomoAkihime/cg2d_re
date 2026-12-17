#pragma once

#include <cstdint>
#include <string_view>

namespace cg::session { class ClientSession; }

namespace cg::platform {

enum class AutomationMouseAction { move, press, release, doubleClick, wheel };
enum class AutomationMouseButton { left, right };

// Inputs are applied to the legacy per-session client state. Coordinates are
// logical game pixels; wheel delta uses the same signed units as WM_MOUSEWHEEL.
bool ApplyAutomationMouse(std::uint64_t session, AutomationMouseAction action,
    int x, int y, AutomationMouseButton button = AutomationMouseButton::left,
    int delta = 0) noexcept;
bool ApplyAutomationKey(std::uint64_t session, std::uint8_t virtualKey, bool pressed) noexcept;
// Inserts UTF-16 text through the existing input context; it does not synthesize key events.
bool AppendAutomationText(std::uint64_t session, std::wstring_view text);

// Makes only this session the scoped UI/input target for the current thread/frame.
// Physical OS focus and cursor are never changed; previous scope and active state are restored.
class AutomationInputScope final {
public:
    explicit AutomationInputScope(session::ClientSession& session) noexcept;
    ~AutomationInputScope();
    AutomationInputScope(const AutomationInputScope&) = delete;
    AutomationInputScope& operator=(const AutomationInputScope&) = delete;
private:
    session::ClientSession* previous_;
    std::int32_t previousActiveState_;
};

bool IsAutomationInputScope(const session::ClientSession& session) noexcept;
bool IsAutomationInputScopeActive() noexcept;

} // namespace cg::platform

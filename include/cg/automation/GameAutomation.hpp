#pragma once

#include "cg/platform/AutomationInput.hpp"

#include <yaml-cpp/yaml.h>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace cg::session { class ClientSession; }

namespace cg::automation {

enum class UiInputAction { move, click, doubleClick, drag, scroll, key, text };

struct UiInput {
    UiInputAction action = UiInputAction::move;
    platform::AutomationMouseButton button = platform::AutomationMouseButton::left;
    int x = 0;
    int y = 0;
    int endX = 0;
    int endY = 0;
    int wheelDelta = 0;
    int holdFrames = 1;
    std::array<std::uint8_t, 3> modifiers{};
    std::uint8_t key = 0;
    std::wstring text;
};

[[nodiscard]] bool IsUiInputMethod(std::string_view method) noexcept;
[[nodiscard]] YAML::Node PrepareUiInput(std::string_view method, const YAML::Node& arguments, UiInput& input);
[[nodiscard]] bool CanCloseSession(session::ClientSession& session);

// 由客户端主线程对已选定的会话调用。
YAML::Node ExecuteGameAutomation(session::ClientSession& session, std::string_view method,
    const YAML::Node& arguments, bool currentFrameReady = false);

} // namespace cg::automation

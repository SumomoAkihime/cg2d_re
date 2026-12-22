#pragma once

#include <cstdint>

namespace cg::platform {

enum class GamepadButton : std::uint32_t {
    South = 1u << 0,
    East = 1u << 1,
    West = 1u << 2,
    North = 1u << 3,
    Start = 1u << 4,
    Back = 1u << 5,
    LeftShoulder = 1u << 6,
    RightShoulder = 1u << 7,
    Up = 1u << 8,
    Down = 1u << 9,
    Left = 1u << 10,
    Right = 1u << 11,
    LeftStick = 1u << 12,
    RightStick = 1u << 13,
    LeftTrigger = 1u << 14,
    RightTrigger = 1u << 15
};

struct GamepadSample {
    std::uint32_t deviceId = 0;
    std::uint32_t buttons = 0;
    float leftX = 0, leftY = 0, rightX = 0, rightY = 0;

    bool Down(GamepadButton button) const noexcept {
        return (buttons & static_cast<std::uint32_t>(button)) != 0;
    }
};

GamepadSample ReadGamepadDevice() noexcept;
void ShutdownGamepadDevice() noexcept;

} // namespace cg::platform

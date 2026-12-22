#include "cg/platform/GamepadDevice.hpp"

#include <SDL3/SDL.h>

namespace cg::platform {
namespace {

constexpr Uint64 kRetryIntervalMs = 500;
constexpr Sint16 kTriggerThreshold = 7800;
SDL_Gamepad* g_gamepad = nullptr;
bool g_initializedByUs = false;
Uint64 g_nextAttempt = 0;

float NormalizeAxis(Sint16 value) noexcept {
    const float normalized = value < 0
        ? static_cast<float>(value) / 32768.0f
        : static_cast<float>(value) / 32767.0f;
    return normalized;
}

void SetButton(GamepadSample& sample, GamepadButton target,
               SDL_GamepadButton source) noexcept {
    if (SDL_GetGamepadButton(g_gamepad, source)) {
        sample.buttons |= static_cast<std::uint32_t>(target);
    }
}

bool TryOpenGamepad(Uint64 now) noexcept {
    if (g_gamepad || now < g_nextAttempt) return g_gamepad != nullptr;
    g_nextAttempt = now + kRetryIntervalMs;

    if (!g_initializedByUs &&
        (SDL_WasInit(SDL_INIT_GAMEPAD) & SDL_INIT_GAMEPAD) == 0) {
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) return false;
        g_initializedByUs = true;
        // The client has a Win32 message pump. Poll input rather than posting SDL input events.
        SDL_SetGamepadEventsEnabled(false);
        SDL_SetJoystickEventsEnabled(false);
    }

    SDL_UpdateGamepads();
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    if (!ids) return false;
    for (int i = 0; i < count; ++i) {
        if (SDL_IsGamepad(ids[i])) {
            g_gamepad = SDL_OpenGamepad(ids[i]);
            if (g_gamepad) break;
        }
    }
    SDL_free(ids);
    return g_gamepad != nullptr;
}

} // namespace

GamepadSample ReadGamepadDevice() noexcept {
    GamepadSample sample{};
    const Uint64 now = SDL_GetTicks();
    if (!TryOpenGamepad(now)) return sample;

    SDL_UpdateGamepads();
    if (!SDL_GamepadConnected(g_gamepad)) {
        SDL_CloseGamepad(g_gamepad);
        g_gamepad = nullptr;
        g_nextAttempt = now + kRetryIntervalMs;
        return sample;
    }

    const SDL_JoystickID id = SDL_GetGamepadID(g_gamepad);
    if (id > 0) sample.deviceId = static_cast<std::uint32_t>(id);
    SetButton(sample, GamepadButton::South, SDL_GAMEPAD_BUTTON_SOUTH);
    SetButton(sample, GamepadButton::East, SDL_GAMEPAD_BUTTON_EAST);
    SetButton(sample, GamepadButton::West, SDL_GAMEPAD_BUTTON_WEST);
    SetButton(sample, GamepadButton::North, SDL_GAMEPAD_BUTTON_NORTH);
    SetButton(sample, GamepadButton::Start, SDL_GAMEPAD_BUTTON_START);
    SetButton(sample, GamepadButton::Back, SDL_GAMEPAD_BUTTON_BACK);
    SetButton(sample, GamepadButton::LeftShoulder, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
    SetButton(sample, GamepadButton::RightShoulder, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    SetButton(sample, GamepadButton::Up, SDL_GAMEPAD_BUTTON_DPAD_UP);
    SetButton(sample, GamepadButton::Down, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    SetButton(sample, GamepadButton::Left, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    SetButton(sample, GamepadButton::Right, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    SetButton(sample, GamepadButton::LeftStick, SDL_GAMEPAD_BUTTON_LEFT_STICK);
    SetButton(sample, GamepadButton::RightStick, SDL_GAMEPAD_BUTTON_RIGHT_STICK);
    if (SDL_GetGamepadAxis(g_gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) >= kTriggerThreshold)
        sample.buttons |= static_cast<std::uint32_t>(GamepadButton::LeftTrigger);
    if (SDL_GetGamepadAxis(g_gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) >= kTriggerThreshold)
        sample.buttons |= static_cast<std::uint32_t>(GamepadButton::RightTrigger);
    sample.leftX = NormalizeAxis(SDL_GetGamepadAxis(g_gamepad, SDL_GAMEPAD_AXIS_LEFTX));
    sample.leftY = NormalizeAxis(SDL_GetGamepadAxis(g_gamepad, SDL_GAMEPAD_AXIS_LEFTY));
    sample.rightX = NormalizeAxis(SDL_GetGamepadAxis(g_gamepad, SDL_GAMEPAD_AXIS_RIGHTX));
    sample.rightY = NormalizeAxis(SDL_GetGamepadAxis(g_gamepad, SDL_GAMEPAD_AXIS_RIGHTY));
    return sample;
}

void ShutdownGamepadDevice() noexcept {
    if (g_gamepad) {
        SDL_CloseGamepad(g_gamepad);
        g_gamepad = nullptr;
    }
    if (g_initializedByUs) SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    g_initializedByUs = false;
    g_nextAttempt = 0;
}

} // namespace cg::platform

#pragma once

#include "../../ui/UiControlRecord.hpp"
#include "cg/input/Input.hpp"
#include "cg/scene/login/LoginScene.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace cg::yobi { struct YobiAction; }
namespace cg::login {

// 原 0x9A4E80/0x9A5958/0x9A50D4/0x9A4B90，只由登录进度更新读写。
struct LoginProgressLayout {
    std::int32_t rowCount = 0;
    std::int32_t columnCount = 0;
    std::int32_t y = 0;
    std::int32_t x = 0;
};

// 原 0x9A4E8C/0x9A60E0/0x9A60E4/0x9A4CC0，只由连接提示更新读写。
struct ServerConnectionLayout {
    std::int32_t columnCount = 0;
    std::int32_t rowCount = 0;
    std::int32_t x = 0;
    std::int32_t y = 0;
};

// 能力 4 登录界面的删除确认模态状态与动作借用。
struct Capability4ModalState {
    std::int32_t initialized = 0; // 原 0x9A57E4。
    std::int32_t sentinel = -2; // 原 0x55C580。
    std::int32_t width = 0; // 原 0x9A4EA8。
    std::int32_t height = 0; // 原 0x9A5448。
    std::int32_t x = 0; // 原 0x9A4B78。
    std::int32_t y = 0; // 原 0x9A4E7C。
    yobi::YobiAction* action = nullptr; // 原 0x9A6EBC。
};

// 能力 3 登录开场的跨帧动画状态；动作指针借用 Yobi 对象。
struct Capability3IntroState {
    std::int32_t phase9A5550 = 0;
    std::int32_t alpha9A4D08 = 0;
    std::int32_t alpha9A4CA0 = 0;
    std::int32_t alpha9A5E70 = 0;
    yobi::YobiAction* leftAction9A50C0 = nullptr;
    yobi::YobiAction* rightAction9A50C4 = nullptr;
    std::wstring message9A50E8;
};

// 服务器列表图片号会在分类选择后改写，不能跨登录会话共用。
struct LoginSceneState {
    LoginSceneState() = default;
    LoginSceneState(const LoginSceneState&) = delete;
    LoginSceneState& operator=(const LoginSceneState&) = delete;
    LoginSceneState(LoginSceneState&&) = delete;
    LoginSceneState& operator=(LoginSceneState&&) = delete;

    input::InputContext context9A4D20 {}; // 原 0x9A4D20。
    input::InputContext context9A5960 {}; // 原 0x9A5960。
    input::InputContext context9A5678 {}; // 原 0x9A5678。
    std::int16_t context9A5960X = 0; // 原 0x9A4B8C。
    std::int16_t context9A5960Y = 0; // 原 0x9A4B8A。
    std::int16_t context9A5678X = 0; // 原 0x9A4B9E。
    std::int16_t context9A5678Y = 0; // 原 0x9A4B9C。
    std::int32_t inputFocusIndex = 0; // 原 0x9A6E20。
    std::uint32_t capability3OverlayAlpha = 0; // 原 0x9A6200。
    std::int32_t capability3InputFocus = 0; // 原 0x9A6EA0。
    std::int32_t capability3InputPending = 0; // 原 0x9A6E9C。
    std::int32_t loginInputFocus = 1; // 原 0x55A048。
    std::int32_t loginInputPending = 0; // 原 0x9A6E28。
    std::int32_t capability4FrameCounter = 0; // 原 0x9A4F2C。
    std::int32_t capability4IntroAlpha = 0; // 原 0x9A4D00。
    std::int32_t capability4IntroPhase = 0; // 原 0x9A4B7C。
    std::wstring capability4Message; // 原 0x9A4A78。
    std::wstring outerLoginErrorMessage; // 原 0x9A4BA0。
    std::wstring loginModeMessage; // 原 0x9A5FE0。
    Capability4ModalState capability4Modal {};
    Capability3IntroState capability3Intro {};
    std::array<input::InputContext*, 3> inputFocusTable {
        &context9A5960, &context9A5678, &context9A5960,
    }; // 原 0x559FFC；借用本实例的两个上下文。
    LoginProgressLayout loginProgressLayout {};
    ServerConnectionLayout serverConnectionLayout {};
    std::uint16_t loginProgressPhase = 0; // 原 0x9A6E8C。
    yobi::YobiAction* loginProgressAction = nullptr; // 原 0x9A6E90。
    std::wstring serverConnectingText; // 原 0x9A5D6C。
    yobi::YobiAction* serverConnectionAction = nullptr; // 原 0x9A6E40。
    std::array<ui::UiControlRecord, ServersPerGroup> serverUi {};
};

} // namespace cg::login

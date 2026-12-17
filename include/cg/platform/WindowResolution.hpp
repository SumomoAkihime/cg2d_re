#pragma once

#include <array>

namespace cg::platform {

struct WindowResolution {
    int width;
    int height;
    constexpr bool operator==(const WindowResolution&) const = default;
};

inline constexpr std::array<WindowResolution, 6> kWindowResolutions{{
    {640, 480}, {800, 600}, {960, 720}, {1280, 720}, {1280, 960}, {1920, 1080},
}};

// 设置窗口提交请求，主循环在帧边界统一更改游戏画布和客户区。
void RequestWindowResolution(WindowResolution resolution) noexcept;

// 成功切换后记住当前档位，供下次无显式尺寸参数的启动使用。
void CommitWindowResolution(WindowResolution resolution) noexcept;

} // namespace cg::platform

#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace cg::platform {

struct WindowResolution {
    std::wstring name;
    int width;
    int height;
    int dpi; // 0 跟随所在显示器。
};

// 所有会话共享同一窗口。启动时在 BinLoader 筛选之前一次性装入列表。
void InitializeWindowResolutions(std::vector<WindowResolution> resolutions);
// 菜单排队，主循环在帧边界准备。仅在呈现成功后确认档位。
const WindowResolution& SelectedResolution() noexcept;
bool SelectAdjacentResolution(bool previous);
const WindowResolution& RequestedResolution() noexcept;
void CompleteResolutionChange(const WindowResolution& target);
void RetryResolutionSave() noexcept;
void CancelResolutionChange(const WindowResolution& target) noexcept;

} // namespace cg::platform

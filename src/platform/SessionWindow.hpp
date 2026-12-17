#pragma once

#include <Windows.h>
#include <cstdint>

struct SDL_Renderer;

namespace cg::platform {

// 窗口外框包含标题；输入、呈现和截图使用同一客户区内游戏矩形。
UINT SessionGameDpi(HWND window) noexcept;
SIZE SessionGameSize(UINT windowDpi) noexcept;
void AdjustSessionWindowRect(RECT& rectangle, UINT dpi) noexcept;
RECT SessionGameRect(HWND window) noexcept;
// 使用窗口现有 DPI/标题边距，设置精确游戏区并使标题留在显示器工作区。
bool ResizeSessionGameArea(int width, int height) noexcept;
// 只在标题缓存失效时调用；目标纹理由呈现器持有，坐标为外框像素。
std::uint64_t SessionCaptionRevision() noexcept;
struct SessionCaptionAssets; // 呈现器独占的可见标签和图标纹理；仅在平台实现中展开。
bool DrawSessionCaption(HWND window, SDL_Renderer* renderer, SessionCaptionAssets*& assets);
void ReleaseSessionCaptionAssets(SessionCaptionAssets* assets) noexcept;
bool HandleSessionWindowMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam, LRESULT& result);

// 接受已初始化且未关闭会话的激活请求；true仅表示入队，实际切换在帧边界进行。
bool RequestSessionActivation(std::uint64_t sessionId);
// 窗口回调只排队；主循环消息泵后、遍历会话前处理，最后一项关闭返回false。
bool ProcessSessionWindowCommands();
enum class CloseSessionResult { closed, unavailable, switchFailed };
CloseSessionResult CloseSessionWindow(std::uint64_t id);
void RefreshSessionWindow();
void ShutdownSessionWindow() noexcept;

} // namespace cg::platform

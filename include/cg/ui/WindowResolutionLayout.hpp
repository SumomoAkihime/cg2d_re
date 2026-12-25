#pragma once

namespace cg::session { class ClientSession; }

namespace cg::ui {

// 保留会话现有窗口及其输入状态。
void RelayoutAfterResolutionChange(session::ClientSession& session, int oldWidth, int oldHeight);

} // namespace cg::ui

#pragma once
// UTF-8；战棋菜单键盘入口沿与鼠标相同的资格及提交路径。
namespace cg::session { class ClientSession; }
namespace cg::ui::detail {
bool HandleTacticalMenuKey(session::ClientSession& session, int key);
}

#pragma once
#include <string>
namespace cg::tactical { struct Unit; struct SkillMenuEntry; }
// UTF-8；战棋菜单键盘入口沿与鼠标相同的资格及提交路径。
namespace cg::session { class ClientSession; }
namespace cg::ui::detail {
std::wstring TacticalSkillRowName(session::ClientSession& source, const tactical::Unit& actor,
    const tactical::SkillMenuEntry& row);
bool HandleTacticalMenuKey(session::ClientSession& session, int key);
}

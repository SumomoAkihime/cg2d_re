#pragma once

namespace cg::session { class ClientSession; }
namespace cg::tactical { struct Unit; }
namespace cg::ui { struct WindowInstance; }

namespace cg::ui::detail {

void OpenTacticalCommands(session::ClientSession& session, const tactical::Unit& unit);
void OpenTacticalSkills(session::ClientSession& session);
bool IsTacticalSkillWindow(const WindowInstance& window);
void ReleaseTacticalWindow(WindowInstance& window);

} // namespace cg::ui::detail

#pragma once

namespace cg::session { class ClientSession; }
namespace cg::tactical { struct Unit; }
namespace cg::ui { struct WindowInstance; }

namespace cg::ui::detail {

void OpenTacticalCommands(session::ClientSession& session, const tactical::Unit& unit);
void OpenTacticalSkills(session::ClientSession& session);
void OpenTacticalItems(session::ClientSession& session);
void OpenTacticalPets(session::ClientSession& session);
bool TacticalPetRowVisible(WindowInstance& window, int slot);
bool TacticalBombAvailable(session::ClientSession& session, int slot, int fp);
bool IsTacticalSkillWindow(const WindowInstance& window);
bool IsExpandedFieldSkillWindow(const WindowInstance& window);
void ReleaseTacticalWindow(WindowInstance& window);

} // namespace cg::ui::detail

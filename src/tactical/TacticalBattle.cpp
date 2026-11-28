#include "cg/tactical/TacticalBattle.hpp"
#include "cg/tactical/TacticalBattleControls.hpp"
#include "cg/tactical/TacticalBattleView.hpp"

namespace cg::tactical {

BattleSession::BattleSession() = default;
BattleSession::~BattleSession() = default;

void ResetBattlePresentation(BattleSession& battle) noexcept
{
    battle.controls.reset();
    battle.view.reset();
}

} // namespace cg::tactical

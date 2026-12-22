#pragma once

#include "cg/tactical/TacticalBattleControls.hpp"

namespace cg::tactical {

// 只保存技能身份，查找和消耗条件一律重新取当前回合数据。
using GamepadSkillSlots = std::array<std::optional<ActionChoice>, 4>;
constexpr bool GamepadSkillKind(Kind kind) noexcept
{
    return kind == Kind::Skill || kind == Kind::Interrupt || kind == Kind::Defend;
}

[[nodiscard]] GamepadSkillSlots ReadGamepadSkills(session::ClientSession& source, bool pet);
[[nodiscard]] bool SetGamepadSkill(session::ClientSession& source, bool pet, int slot,
    std::optional<ActionChoice> choice);

} // namespace cg::tactical

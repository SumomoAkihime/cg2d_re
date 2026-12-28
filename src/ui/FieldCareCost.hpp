#pragma once

#include "cg/world/SkillRuntimeSlots.hpp"

namespace cg::ui::detail {

// 旧服仍下发各等级的固定耗魔。浮动费用只在选定目标后由战棋服核算。
inline bool HasVariableCareCost(bool tactical, const world::SkillRuntimeRecord& skill, int technique)
{
    return tactical && (skill.skillId == 223 || skill.skillId == 224)
        && skill.techniques3C[technique].value7C == 1;
}

inline int FieldSkillMinimumMp(bool tactical, const world::SkillRuntimeRecord& skill, int technique)
{
    if (HasVariableCareCost(tactical, skill, technique)) return 1;
    return skill.techniques3C[technique].value7C * skill.fpReduce / 100;
}

} // namespace cg::ui::detail

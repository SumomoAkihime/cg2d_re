#include "cg/tactical/TacticalSkillMenu.hpp"

#include <algorithm>
#include <limits>

namespace cg::tactical {

int SkillGroup(const Skill& skill)
{
    return skill.effectCommand >= 0 ? skill.effectCommand
        : skill.command == kTauntCommand ? 2008 : skill.tech / 100;
}

bool IsMagicMenuSkill(const Skill& skill)
{
    return skill.menuMetadata && skill.magic && skill.school != MagicSchool::Unknown;
}

const wchar_t* MagicSchoolName(int school)
{
    constexpr const wchar_t* names[]{L"地", L"水", L"火", L"风", L"时", L"空", L"幻"};
    if (school == kAllMagicSchools) return L"全部";
    return school >= 0 && school < kMagicSchoolCount ? names[school] : L"未分类";
}

std::vector<SkillMenuEntry> BuildSkillMenu(const Unit& actor, SkillMenu menu, int school, int group)
{
    std::vector<const Skill*> ordered;
    for (const auto& skill : actor.skills) {
        if (IsPausedDanceTech(skill.tech)) continue; // 保留原能力限制。
        if (IsMagicMenuSkill(skill) != (menu == SkillMenu::Magic)) continue;
        if (menu == SkillMenu::Magic && school != kAllMagicSchools && static_cast<int>(skill.school) != school) continue;
        if (group >= 0 && SkillGroup(skill) != group) continue;
        ordered.push_back(&skill);
    }
    std::ranges::stable_sort(ordered, {}, [](const Skill* skill) {
        const int slot = IsJobCraftTech(skill->tech) ? -1 : skill->skillSlot < 0 ? 30 : skill->skillSlot;
        return std::array{slot, skill->subSlot, skill->tech};
    });
    std::vector<SkillMenuEntry> rows;
    std::vector<int> grouped;
    const bool player = IsBattleCharacter(actor);
    if (player && actor.hasInterrupt && menu == SkillMenu::Crafts && group < 0)
        rows.push_back({{Kind::Interrupt}});
    for (const auto* skill : ordered) {
        if (IsJobCraftTech(skill->tech)) {
            // 实战技独立成行；不挂入原生技能的等级子页，也不依赖演练资源。
            if (player && menu == SkillMenu::Crafts && group < 0) {
                if (skill->tech == kDualFormTech) {
                    rows.push_back({{Kind::Skill, skill->tech, 1}});
                    rows.push_back({{Kind::Skill, skill->tech, 2}});
                } else {
                    rows.push_back({{Kind::Skill, skill->tech}});
                }
            }
            continue;
        }
        const int main = SkillGroup(*skill);
        const bool dance = skill->command == kDanceCommand || IsAttributeDance(skill->command);
        if (menu == SkillMenu::Crafts && player && group < 0 && !dance) {
            // 不同 CP 档仍可主动选低阶；同价战技沿用最高可学级别快捷入口。
            if (skill->menuMetadata && skill->usesCp && !skill->magic &&
                std::ranges::none_of(ordered, [&](const Skill* candidate) {
                    return SkillGroup(*candidate) == main && candidate->usesCp &&
                        !candidate->magic && candidate->cp != skill->cp;
                })) {
                bool qualified = false;
                int highest = std::numeric_limits<int>::min();
                for (const auto* candidate : ordered) {
                    if (SkillGroup(*candidate) != main || !candidate->usesCp || candidate->magic) continue;
                    if (candidate->eligible && !qualified) {
                        qualified = true;
                        highest = candidate->level;
                    } else if (candidate->eligible == qualified) highest = std::max(highest, candidate->level);
                }
                // 不按 available/CP 过滤；相同最高等级的效果变体全部保留。
                if (skill->eligible != qualified || skill->level != highest) continue;
            } else {
                if (std::ranges::find(grouped, main) != grouped.end()) continue;
                grouped.push_back(main);
                rows.push_back({{Kind::Skill, skill->tech}, main});
                continue;
            }
        }
        rows.push_back({{Kind::Skill, skill->tech}, -1});
    }
    if (menu == SkillMenu::Crafts && group < 0) {
        rows.push_back({{Kind::Defend}});
        if (player) {
            if (actor.transformMode >= 0) rows.push_back({{Kind::Transform}});
            rows.push_back({{Kind::Pet}});
        }
    }
    return rows;
}

} // namespace cg::tactical

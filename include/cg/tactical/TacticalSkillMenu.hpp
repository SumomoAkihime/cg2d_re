#pragma once

#include "cg/tactical/TacticalBattleControls.hpp"

namespace cg::tactical {

// UTF-8；绘制、命中与世界镜头共享最终窗口像素预算。
struct CommandMenuLayout {
    int width, height, buttonWidth, buttonHeight, fontSize, anchorLift;
};
inline CommandMenuLayout ReadCommandMenuLayout(int width, int height) noexcept
{
    if (width >= 1500 && height >= 1000) return {540, 500, 152, 66, 26, 64};
    if (width >= 1000 && height >= 700) return {440, 400, 120, 54, 20, 52};
    return {320, 280, 100, 46, 16, 40};
}

struct SkillMenuLayout {
    int width, height, rowFont, bodyFont, titleFont;
    int margin, schoolY, schoolHeight, rowY, rowHeight, rows, detailY, footerY;
};
inline SkillMenuLayout ReadSkillMenuLayout(int width, int height) noexcept
{
    SkillMenuLayout result;
    if (width >= 1500 && height >= 1000)
        result = {1040, 700, 24, 20, 28, 32, 64, 38, 112, 48, 0, 516, 652};
    else if (width >= 1000 && height >= 700)
        result = {780, 500, 20, 16, 24, 28, 56, 32, 96, 40, 0, 344, 452};
    else if (width >= 760 && height >= 580)
        result = {600, 420, 18, 16, 22, 28, 54, 30, 92, 36, 0, 268, 372};
    else
        result = {500, 324, 16, 16, 20, 24, 52, 28, 88, 32, 0, 192, 276};
    result.rows = (result.detailY - result.rowY - 4) / result.rowHeight;
    return result;
}

int SkillGroup(const Skill& skill);
bool IsMagicMenuSkill(const Skill& skill);
std::vector<SkillMenuEntry> BuildSkillMenu(const Unit& actor, SkillMenu menu, int school, int group);
const wchar_t* MagicSchoolName(int school);

} // namespace cg::tactical

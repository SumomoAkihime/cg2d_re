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
    return {320, 280, 100, 40, 16, 40};
}

struct SkillMenuLayout {
    int width, height, rowFont, bodyFont, titleFont;
    int margin, schoolY, schoolHeight, rowY, rowHeight, rows, detailY, footerY;
};
inline constexpr int kSkillMenuMaxRows = 10;

inline SkillMenuLayout ReadSkillMenuLayout(int width, int height) noexcept
{
    const auto layout = [](int panelWidth, int panelHeight, int margin, int rows) {
        constexpr int rowY = 56, rowHeight = 23;
        return SkillMenuLayout{panelWidth, panelHeight, 12, 12, 12,
            margin, 31, 20, rowY, rowHeight, rows, rowY + rows * rowHeight + 5, panelHeight - 41};
    };
    if (width >= 1500 && height >= 1000) return layout(680, 468, 26, kSkillMenuMaxRows);
    if (width >= 1000 && height >= 700) return layout(590, 456, 24, kSkillMenuMaxRows);
    if (width >= 760 && height >= 580) return layout(510, 414, 22, 9);
    return layout(436, 344, 20, 6);
}

int SkillGroup(const Skill& skill);
bool IsMagicMenuSkill(const Skill& skill);
std::vector<SkillMenuEntry> BuildSkillMenu(const Unit& actor, SkillMenu menu, int school, int group);
const wchar_t* MagicSchoolName(int school);

} // namespace cg::tactical

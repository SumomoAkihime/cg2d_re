#pragma once

#include "cg/tactical/TacticalBattleControls.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace cg::tactical {

// 普通视距使用原尺寸的 133×208 面板和 12 像素指针。远景只压缩行距和图标，字图保持 1:1。
struct CommandMenuLayout {
    static constexpr int rows = 6;
    static constexpr int mercenaryRows = 3;
    static constexpr int fullMercenaryRows = 7;
    static constexpr int pointer = 12;
    static constexpr int inset = 8;
    int width, height, rowHeight, iconSize, anchorLift, rowCount;

    std::array<int, 4> ButtonRect(int row, bool onLeft) const noexcept
    {
        return {inset + (onLeft ? 0 : pointer), inset + row * rowHeight,
            width - pointer - 2 * inset, rowHeight - 1};
    }
};

inline CommandMenuLayout ReadCommandMenuLayout(int width, int height, float relativeZoom,
    bool mercenary = false, bool extendedMercenary = false) noexcept
{
    const float scale = std::clamp(0.60f + 0.40f * relativeZoom, 0.76f, 1.0f);
    const int lift = width >= 1500 && height >= 1000 ? 64 : width >= 1000 && height >= 700 ? 52 : 40;
    const int pitch = std::max(28, static_cast<int>(std::lround(32 * scale)));
    const int rows = mercenary ? (extendedMercenary ? CommandMenuLayout::fullMercenaryRows : CommandMenuLayout::mercenaryRows)
        : CommandMenuLayout::rows;
    return {145 - 2 * (32 - pitch), rows * pitch + 2 * CommandMenuLayout::inset,
        pitch, pitch - 8, static_cast<int>(std::lround(lift * scale)), rows};
}

CommandMenuLayout CurrentCommandMenuLayout(session::ClientSession& session) noexcept;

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

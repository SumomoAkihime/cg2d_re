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

inline SkillMenuLayout ReadSkillMenuLayout(int width, int height, int count = kSkillMenuMaxRows) noexcept
{
    const bool hd = width >= 1000 && height >= 700;
    const auto layout = [hd, count](int panelWidth, int fullHeight, int margin, int capacity) {
        constexpr int rowY = 65;
        constexpr int nativeFrameHeight = 293;
        const int rowHeight = hd ? 25 : 23;
        constexpr int font = 12;
        const int rows = std::clamp(count, hd ? 2 : 4, capacity);
        // 空筛选仍须容纳原生边框的上下装饰。
        const int panelHeight = std::max(nativeFrameHeight, fullHeight - (capacity - rows) * rowHeight);
        return SkillMenuLayout{panelWidth, panelHeight, font, font, 1,
            margin, 39, 20, rowY, rowHeight, rows, rowY + rows * rowHeight + 7, panelHeight - 41};
    };
    if (width >= 1500 && height >= 1000) return layout(620, 500, 26, kSkillMenuMaxRows);
    if (hd) return layout(530, 486, 24, kSkillMenuMaxRows);
    if (width >= 760 && height >= 580) return layout(510, 423, 22, 9);
    return layout(436, 353, 20, 6);
}

int SkillGroup(const Skill& skill);
bool IsMagicMenuSkill(const Skill& skill);
std::vector<SkillMenuEntry> BuildSkillMenu(const Unit& actor, SkillMenu menu, int school, int group);
const wchar_t* MagicSchoolName(int school);

} // namespace cg::tactical

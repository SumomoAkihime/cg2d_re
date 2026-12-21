#pragma once

#include "cg/tactical/TacticalBattleControls.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace cg::tactical {

// 主环所有尺寸共用一个缩放比例。普通视距保留原图尺寸，最远处仍留足点选面积。
struct CommandMenuLayout {
    int width, height, buttonWidth, buttonHeight, fontSize, anchorLift;
    int radiusX, radiusY, dialDiameter, iconSize;

    // 从右侧顺时针排列。共用取整后的偏移，避免奇数半径下对称按钮相差一像素。
    std::array<int, 4> ButtonRect(int direction) const noexcept
    {
        const int half = (radiusX + 1) / 2;
        const int rise = static_cast<int>(std::lround(radiusY * std::numbers::sqrt3 / 2));
        const std::array dx{radiusX, half, -half, -radiusX, -half, half};
        const std::array dy{0, rise, rise, 0, -rise, -rise};
        return {(width - buttonWidth) / 2 + dx[direction], (height - buttonHeight) / 2 + dy[direction],
            buttonWidth, buttonHeight};
    }
};

inline CommandMenuLayout ReadCommandMenuLayout(int width, int height, float relativeZoom) noexcept
{
    const float scale = std::clamp(0.60f + 0.40f * relativeZoom, 0.76f, 1.0f);
    const auto px = [scale](int value) { return static_cast<int>(std::lround(value * scale)); };
    // 外框、按钮和盘面按偶数像素取整，左右、上下共用同一条中心线。
    const auto even = [&](int value) { return 2 * px(value / 2); };
    const auto layout = [&](int w, int h, int bw, int bh, int font, int lift) {
        return CommandMenuLayout{even(w), even(h), even(bw), even(bh), px(font), px(lift),
            px((w - bw) / 2 - 4), px((h - bh) / 2 - 12), even(w - bw + 12),
            px(std::min(40, bw * 32 / 100))};
    };
    if (width >= 1500 && height >= 1000) return layout(540, 500, 152, 66, 26, 64);
    if (width >= 1000 && height >= 700) return layout(440, 400, 120, 54, 20, 52);
    return layout(320, 280, 100, 40, 16, 40);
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

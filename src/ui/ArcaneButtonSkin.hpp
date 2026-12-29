#pragma once

#include "cg/render/Font.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/PngImage.hpp"
#include "cg/render/TextPendingQueue.hpp"

#include <algorithm>
#include <array>
#include <string_view>

namespace cg::ui::detail::arcaneButtonSkin {

enum class Label { Skills, Profession, Astrolabe };

inline void DrawFace(int x, int y, int width, int height, int image)
{
    // The 64×20 BIN sprites leave a continuous blank area between the original characters.
    constexpr int cap = 7, repeat = 14, sourceCenter = 25, half = 10;
    const auto column = [&](int offset, int sourceX, int span) {
        const auto strip = [&](int row, int sourceY, int size) {
            render::GraphicDescriptor16 d{};
            d.sourceX = static_cast<std::int16_t>(sourceX);
            d.sourceY = static_cast<std::int16_t>(sourceY);
            d.sourceWidth = static_cast<std::int16_t>(span);
            d.sourceHeight = static_cast<std::int16_t>(size);
            d.color = 0xFFFFFFFFu;
            d.clipMode = 1;
            d.mixFlags = render::GraphicMixFlag_OriginalPalette;
            render::DrawGraphic(x + offset + 32, y + row + 10, 223, image, 0, &d);
        };
        strip(0, 0, half);
        for (int dy = half; dy < height - half; dy += half)
            strip(dy, 5, std::min(half, height - half - dy));
        strip(height - half, half, half);
    };
    column(0, 0, cap);
    for (int dx = cap; dx < width - cap; dx += repeat)
        column(dx, sourceCenter, std::min(repeat, width - cap - dx));
    column(width - cap, 64 - cap, cap);
}

inline int ColorFrame(bool hovered, bool active, bool pressed, bool enabled = true)
{
    if (pressed || !enabled) return 2;
    return active || hovered ? 1 : 0;
}

inline void DrawButtonFace(int x, int y, int width, int height, int state, bool active)
{
    if (active && state == 1) {
        // Invert the original green highlight and shadow to distinguish the selected tab.
        const auto left = static_cast<std::int16_t>(x + 2);
        const auto span = static_cast<std::int16_t>(width - 4);
        render::DrawRectangle(left, static_cast<std::int16_t>(y + 1), span, 1, 223, 0xFF87B45Cu);
        render::DrawRectangle(left, static_cast<std::int16_t>(y + height - 2), span, 1, 223, 0xFFCEE0BCu);
    }
    DrawFace(x, y, width, height, 244164 + state);
}

// Row order in panel-button-labels.png. Each column uses the corresponding
// BIN state's text palette. The large and small labels are drawn at 1:1.
inline constexpr std::array<std::wstring_view, 52> PanelCaptions{
    L"聊天", L"收起聊天", L"收起指令", L"展开指令", L"恢复视距",
    L"可用魔法", L"魔法图鉴", L"属性", L"状态", L"全部", L"已解锁", L"未解锁",
    L"地", L"水", L"火", L"风", L"时", L"空", L"幻", L"›",
    L"正在同步…", L"免费激活星盘", L"请重新与技师交谈",
    L"制作魔晶", L"晶孔维护", L"魔晶修复", L"制作", L"修复", L"升级", L"开孔", L"关闭",
    L"战斗战术", L"自动已启用", L"自动已暂停",
    L"整理", L"钱包", L"编队", L"连携", L"刷新", L"保存编队", L"保存中",
    L"连携训练", L"返回编队", L"上阵", L"休息", L"已学满", L"职阶不足",
    L"1人5宠", L"3人3宠", L"学习 2 人", L"学习 3 人", L"学习 4 人",
};

inline int CaptionWidth(std::wstring_view text, bool large)
{
    if (text == L"›") return large ? 12 : 10;
    return static_cast<int>(text.size()) * (large ? 19 : 13) + 2;
}

inline void DrawPanelCaption(int x, int y, int width, int height, std::wstring_view text, int state,
    bool centered, int offset = 0)
{
    if (text.empty() || width <= 0) return;
    const bool large = height > 20 && CaptionWidth(text, true) <= width;
    const int captionWidth = CaptionWidth(text, large);
    const auto caption = std::ranges::find(PanelCaptions, text);
    if (caption != PanelCaptions.end() && captionWidth <= width) {
        constexpr int frameWidth = 160, rowHeight = 36, largeHeight = 20, smallHeight = 16;
        const int sx = state * frameWidth;
        const int sy = static_cast<int>(caption - PanelCaptions.begin()) * rowHeight + (large ? 0 : largeHeight);
        const int captionHeight = large ? largeHeight : smallHeight;
        const render::PngRectangle source{sx, sy, sx + captionWidth, sy + captionHeight};
        const int left = x + (centered ? (width - captionWidth) / 2 : 0) + offset;
        const int top = y + (height - captionHeight) / 2 + offset;
        if (render::DrawPngImage(L"effects/arcane-ui/panel-button-labels.png", &source, left, top,
            captionWidth, captionHeight, 0xFFFFFFFFu, 223) >= 0) return;
    }

    const auto font = static_cast<std::int8_t>(large ? 1 : 12);
    const int left = x + (centered ? std::max(0, (width - render::TextMeasure(text, font)) / 2) : 0);
    const int top = y + (height - render::GetFontMetrics(font).sHeight) / 2;
    const std::array<std::int32_t, 4> clip{x, y, x + width, y + height};
    render::ClearTextQueueTail_456D50(3);
    render::DrawText2_456670(static_cast<std::int16_t>(left + offset), static_cast<std::int16_t>(top + offset),
        3, font, static_cast<std::int8_t>(0x80), text, 0, &clip);
    render::ClearTextQueueTail_456D50(3);
}

inline void DrawTextButton(int x, int y, int width, int height, std::wstring_view label,
    bool hovered, bool active, bool pressed, bool enabled = true)
{
    const int state = ColorFrame(hovered, active, pressed, enabled);
    DrawPanelCaption(x + 4, y, width - 8, height, label, state, true, static_cast<int>(pressed && enabled));
    DrawButtonFace(x, y, width, height, state, active);
}

inline void DrawFilterButton(int x, int y, int width, int height, std::wstring_view label,
    std::wstring_view value, bool hovered, bool pressed, bool enabled = true)
{
    const int state = ColorFrame(hovered, false, pressed, enabled);
    const bool large = height > 20;
    const int titleLeft = large ? 14 : 8, valueLeft = large ? 64 : 42;
    const int arrowLeft = width - (large ? 20 : 14);
    // Keep the label, value, and arrow in the same columns in every state.
    DrawPanelCaption(x + titleLeft, y, valueLeft - titleLeft, height, label, state, false);
    DrawPanelCaption(x + valueLeft, y, arrowLeft - valueLeft, height, value, state, false);
    DrawPanelCaption(x + arrowLeft, y, width - arrowLeft - 2, height, L"›", state, false);
    DrawButtonFace(x, y, width, height, state, false);
}

inline void Draw(int x, int y, int width, int height, Label label, bool hovered, bool active, bool pressed)
{
    const int state = ColorFrame(hovered, active, pressed);
    const bool star = label == Label::Astrolabe;
    const bool large = !star && height > 20;
    const int labelHeight = star ? 20 : large ? 22 : 16;
    const int labelWidth = star ? 35 : large ? 95 : 68;
    const int offset = static_cast<int>(pressed);
    const int textX = x + (width - labelWidth) / 2 + (star ? 9 : 0) + offset;
    const int textY = y + (height - labelHeight) / 2 + offset;
    const int sourceX = star ? 190 : label == Label::Skills ? 0 : labelWidth;
    const int sourceY = (star || large ? 0 : 66) + state * labelHeight;

    // Generate the labels from each BIN state's text palette. Draw at the authored pixel size.
    constexpr auto atlas = L"effects/arcane-ui/skill-tab-labels.png";
    const render::PngRectangle text{sourceX, sourceY, sourceX + labelWidth, sourceY + labelHeight};
    if (render::DrawPngImage(atlas, &text, textX, textY, labelWidth, labelHeight, 0xFFFFFFFFu, 223) < 0) {
        constexpr std::array<std::wstring_view, 3> names{L"技能一览", L"职业战技", L"星盘"};
        const auto name = names[static_cast<int>(label)];
        const int font = large ? 1 : 12;
        const int labelX = x + (width - render::TextMeasure(name, font)) / 2 + offset;
        render::DrawText2_456670(static_cast<std::int16_t>(labelX),
            static_cast<std::int16_t>(y + (height - render::GetFontMetrics(font).sHeight) / 2 + offset),
            3, static_cast<std::int8_t>(font), static_cast<std::int8_t>(0x80), name, 0);
    } else if (star) {
        constexpr render::PngRectangle compass{190, 66, 206, 82};
        render::DrawPngImage(atlas, &compass, x + 6 + offset, y + (height - 16) / 2 + offset, 16, 16,
            0xFFFFFFFFu, 223);
    }
    DrawButtonFace(x, y, width, height, state, active);
}

} // namespace cg::ui::detail::arcaneButtonSkin

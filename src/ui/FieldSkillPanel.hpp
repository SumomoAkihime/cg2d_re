#pragma once

#include "TacticalProfessionGuide.hpp"

namespace cg::ui::detail::fieldSkill {

// 241×258 为原生窗口的命中尺寸，264×258 的 BIN 图右侧另有一段可拖动的羽饰。
inline constexpr int Width = 360, Height = 400, ExtraX = Width - 241, ExtraY = Height - 258;
inline constexpr int Left = 14, Right = 221 + ExtraX, ScrollX = 223 + ExtraX;
inline constexpr int TabX = 16, TabY = 31, TabWidth = 104, TabGap = 8, TabHeight = 24;
inline constexpr int RowsY = 59, RowHeight = 26, CraftHeight = 30;
inline constexpr int InfoY = RowsY + 10 * RowHeight + 1, Bottom = 246 + ExtraY;
inline constexpr int Font = 12, FontHeight = 12; // font.yml 的原生宋体，按目标字号栅格化。

// DrawGraphic 使用图档锚点。切片只重复无字、无装饰的区域，源和目标始终为 1:1。
struct Bin {
    int image, anchorX, anchorY;
    std::uint8_t layer;
    std::uint32_t tint = 0xFFFFFFFFu;

    void tile(int x, int y, int width, int height, int sx, int sy, int sw, int sh) const
    {
        render::GraphicDescriptor16 d{};
        d.color = tint;
        d.mixFlags = render::GraphicMixFlag_OriginalPalette;
        d.clipMode = 1;
        d.sourceX = static_cast<std::int16_t>(sx);
        d.sourceY = static_cast<std::int16_t>(sy);
        for (int dy = 0; dy < height; dy += sh) {
            d.sourceHeight = static_cast<std::int16_t>(std::min(sh, height - dy));
            for (int dx = 0; dx < width; dx += sw) {
                d.sourceWidth = static_cast<std::int16_t>(std::min(sw, width - dx));
                render::DrawGraphic(x + dx + anchorX, y + dy + anchorY, layer, image, 0, &d);
            }
        }
    }
    void part(int x, int y, int sx, int sy, int width, int height) const
    {
        tile(x, y, width, height, sx, sy, width, height);
    }
};

inline void Frame(const WindowInstance& w, int image, bool tabs)
{
    const int x = w.x, y = w.y;
    const Bin frame{image, 131, 129, 221};
    // 和 Element29 一样，仅在内容区铺一次原版黑底，避免接缝处重复叠加透明度。
    const Bin backing{0x3BA27, 112, 111, 220, 0x80FFFFFFu};
    backing.tile(x + 12, y + 27, 224 + ExtraX, 221 + ExtraY, 0, 0, 224, 221);

    // 在平坦的底纹处增加宽度，标题上的“等级”单独左移，给两位数等级留出宽度。
    frame.part(x, y, 0, 0, 104, 27);
    frame.tile(x + 104, y, ExtraX, 27, 104, 0, 26, 27);
    frame.part(x + 104 + ExtraX, y, 104, 0, 160, 11);
    constexpr int shift = 32;
    frame.part(x + 104 + ExtraX, y + 11, 104 + shift, 11, 100 - shift, 16);
    frame.tile(x + 204 + ExtraX - shift, y + 11, shift, 16, 204, 11, 12, 16);
    frame.part(x + 204 + ExtraX, y + 11, 204, 11, 60, 16);

    // 两侧的直边不在同一高度。左侧 180..201 已进入下沿的弧形高光，不能平铺。
    const auto side = [&](int sx, int width, int repeatY, int repeatHeight) {
        const int dx = x + sx + (sx ? ExtraX : 0);
        frame.part(dx, y + 27, sx, 27, width, repeatY - 27);
        frame.tile(dx, y + repeatY, width, ExtraY, sx, repeatY, width, repeatHeight);
        frame.part(dx, y + repeatY + ExtraY, sx, repeatY, width, 245 - repeatY);
    };
    side(0, 16, 54, 35); // 左内角最远延伸到第 15 列，直边只取原图 54..88 行。
    side(235, 29, 180, 22);
    frame.part(x, y + 245 + ExtraY, 0, 245, 74, 13);
    frame.tile(x + 74, y + 245 + ExtraY, ExtraX, 13, 74, 245, 46, 13);
    frame.part(x + 74 + ExtraX, y + 245 + ExtraY, 74, 245, 190, 13);

    // 原生滚动槽和蓝灰说明底纹在同一张技能窗图上。
    const int scroll = x + ScrollX;
    frame.part(scroll, y + RowsY, 223, 47, 11, 11);
    frame.tile(scroll, y + RowsY + 11, 11, 10 * RowHeight - 23, 223, 58, 11, 137);
    frame.part(scroll, y + RowsY + 10 * RowHeight - 12, 223, 195, 11, 12);
    frame.tile(x + 18, y + InfoY, Right - 18, Bottom - InfoY - 1, 18, 207, 203, 38);
    if (image == 0x3BA26) { // 技能等级页的“经验”和虚线。
        frame.part(x + 110, y + TabY + 6, 74, 27, 89, 16);
        frame.tile(x + 199, y + TabY + 21, 90, 1, 106, 42, 56, 1);
    } else if (image == 0x3BA24 && !tabs) {
        frame.part(x + 29, y + TabY + 6, 29, 29, 27, 15);
    }
}

inline void Title(const WindowInstance& w, std::wstring_view title, std::wstring_view counter)
{
    // “职业”“技能名称”“等级”均由标题栏原图提供。
    const int titleRight = Width - 38 - render::TextMeasure(counter, Font);
    professionGuide::Text(w, 87, 10, title, 127, titleRight, Font);
    professionGuide::Right(w, Width - 28, 10, counter, 127, Font);
}

inline void Tabs(const WindowInstance& w, bool profession, int hover)
{
    professionGuide::SkillTabs(w, profession, hover, TabX, TabY, TabWidth, TabHeight, TabWidth + TabGap);
    // Align the divider with the original outlines of the skill rows.
    professionGuide::Fill(w, Left, RowsY - 3, Right - Left, 1, 0xFF947647u);
    professionGuide::Fill(w, Left, RowsY - 2, Right - Left, 1, 0xFFEBD8B6u);
}

// 所有技能行均为 208×16。用左侧的无字区域加宽、补高，内嵌字样单独原样取回。
inline void RowFace(const WindowInstance& w, int top, int height, int image)
{
    const int x = w.x + Left, y = w.y + top;
    const Bin row{image, 103, 8, 222};
    const auto band = [&](int dy, int h, int sy, int sh) {
        row.tile(x, y + dy, 132, h, 0, sy, 132, sh);
        row.tile(x + 132, y + dy, Right - Left - 139, h, 8, sy, 124, sh);
        row.tile(w.x + Right - 7, y + dy, 7, h, 200, sy, 7, sh);
    };
    band(0, 3, 0, 3);
    band(3, height - 6, 3, 10);
    band(height - 3, 3, 13, 3);
}

inline void SkillRow(const WindowInstance& w, int row, int image, std::wstring_view name, int color,
    int level, std::wstring_view value, bool slots)
{
    const int top = RowsY + row * RowHeight;
    const int labelY = w.y + top + (RowHeight - 12) / 2;
    constexpr int gradeX = Right - 124, costX = Right - 59;
    const Bin labels{image, 103, 8, 223};
    render::ClearTextQueueTail_456D50(3);
    professionGuide::Text(w, Left + 9, top + (RowHeight - FontHeight) / 2, name, color,
        (level >= 0 ? gradeX : costX) - 8, Font);
    if (level >= 0) {
        labels.part(w.x + gradeX, labelY, 139, 2, 13, 12);
        WindowNumber_Draw(w.x + gradeX + 19, labelY - 2, std::format(L"{:2}", level), 1, 0, 0, 223);
    }
    labels.part(w.x + costX, labelY, slots ? 177 : 172, 2, 13, 12);
    if (value == L"???" || value == L"浮动")
        professionGuide::Text(w, costX + 21, top + (RowHeight - FontHeight) / 2, value, color, Right, Font);
    else
        WindowNumber_Draw(w.x + costX + 19, labelY - 2, value, 1, 0, 0, 223);
    RowFace(w, top, RowHeight, image);
}

inline void Guide(const WindowInstance& w, const tactical::ProfessionGuide& guide, int selected, int hover)
{
    const int count = static_cast<int>(guide.rows.size());
    if (!count) {
        professionGuide::Text(w, Left + 11, Height / 2, L"当前职业暂无专属战技。", 0, Right, Font);
        return;
    }
    const int current = std::clamp(hover >= 0 ? hover : selected, 0, count - 1);
    for (int i = 0; i < count; ++i) {
        const auto& entry = guide.rows[i];
        const int top = RowsY + i * CraftHeight, y = top + (CraftHeight - FontHeight) / 2;
        const bool unlocked = guide.rank >= entry.minimumRank;
        const int color = i == current ? 0xFB : unlocked ? 0 : 7;
        const int image = 0x3B5B7 + (i == current ? (i == hover ? 2 : 1) : 0);
        render::ClearTextQueueTail_456D50(3);
        professionGuide::Text(w, Left + 11, y, professionGuide::EntryName(entry), color, 193, Font);
        professionGuide::Right(w, 248, y, entry.tech ? std::format(L"{} CP", entry.cp) : L"被动", color, Font);
        professionGuide::Right(w, Right - 11, y, unlocked ? L"已解锁" : std::format(L"第{}阶解锁", entry.minimumRank), color, Font);
        RowFace(w, top, CraftHeight, image);
    }
    const auto& entry = guide.rows[current];
    professionGuide::DrawDetails(w, entry, guide.rank >= entry.minimumRank, RowsY + count * CraftHeight + 4, Right, Bottom, Font);
}

inline void Description(const WindowInstance& w, std::wstring_view text)
{
    if (text.empty()) return;
    int y = InfoY + 5;
    for (const auto& line : render::Font::split(text, Font, Right - 37)) {
        if (y + FontHeight > Bottom) break;
        professionGuide::Text(w, 26, y, line, 0, Right - 6, Font);
        y += 16;
    }
}

} // namespace cg::ui::detail::fieldSkill

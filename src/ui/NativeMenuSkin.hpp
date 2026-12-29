#pragma once

#include "WindowRuntimeInternal.hpp"
#include "TacticalProfessionGuide.hpp"
#include "cg/render/PngImage.hpp"

#include <algorithm>
#include <array>
#include <cstdint>

namespace cg::ui::detail::nativeMenuSkin {

inline constexpr std::uint32_t OliveBackground = 0xFF545243u;
inline constexpr std::uint32_t IvoryBackground = 0xFFF8E5C3u;
inline constexpr int PanelTitleFont = 1, PanelBodyFont = 10, PanelCompactFont = 12;
// The unscaled kit has a clear title band between the rim and the inset rule.
// The button is anchored to its own socket, independently of the font metrics.
inline constexpr int TitleTop = 9, TitleBottom = 26;
constexpr int CenterInTitle(int height) { return TitleTop + (TitleBottom - TitleTop - height) / 2; }
inline constexpr int TitleY = CenterInTitle(14), CloseY = 6, CloseInset = 44, CloseSize = 17;
inline constexpr std::uint32_t IvoryGlint = 0xFFFFF9E1u;
inline constexpr int NoTextShadow = 0x80;
inline constexpr int PanelTitleInk = NoTextShadow | 12;
inline constexpr int PanelBodyInk = NoTextShadow | 123;

inline void Panel(int x, int y, int width, int height, std::uint32_t edge, std::uint32_t fill,
    std::uint8_t layer = 223)
{
    render::DrawRectangle(static_cast<std::int16_t>(x + 1), static_cast<std::int16_t>(y + 1),
        static_cast<std::int16_t>(width - 2), static_cast<std::int16_t>(height - 2), layer, fill);
    render::DrawRectangle(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
        static_cast<std::int16_t>(width), static_cast<std::int16_t>(height), static_cast<std::uint8_t>(layer - 1), edge);
}

inline void DrawDivider(int x, int y, int width)
{
    if (width <= 0) return;
    render::DrawRectangle(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
        static_cast<std::int16_t>(width), 1, 223, 0xFFAD9161u);
    render::DrawRectangle(static_cast<std::int16_t>(x), static_cast<std::int16_t>(y + 1),
        static_cast<std::int16_t>(width), 1, 223, 0xFFFFF9E1u);
}

inline void DrawFrame(const WindowInstance& window, std::uint8_t layer = 221,
    const wchar_t* texture = L"effects/arcane-ui/skills-background.png", std::uint32_t fill = 0xFF000001u,
    std::array<int, 4> sourceY = {0, 181, 258, 370})
{
    // Original 360x370 panel: repeat and crop the nine regions without scaling corners or the close recess.
    constexpr std::array<int, 4> sourceX{0, 80, 252, 360};
    if (window.width < 188 || window.height < sourceY[1] + sourceY[3] - sourceY[2]) {
        if (window.width > 2 && window.height > 2)
            Panel(window.x, window.y, window.width, window.height, 0xFFDED4B8u, fill, layer);
        return;
    }
    const std::array targetX{0, 80, window.width - 108, window.width};
    const std::array targetY{0, sourceY[1], window.height - (sourceY[3] - sourceY[2]), window.height};
    bool failed = false;
    for (int row = 0; row < 3; ++row) for (int column = 0; column < 3; ++column) {
        const int tileWidth = sourceX[column + 1] - sourceX[column];
        const int tileHeight = sourceY[row + 1] - sourceY[row];
        for (int y = targetY[row]; y < targetY[row + 1]; y += tileHeight)
            for (int x = targetX[column]; x < targetX[column + 1]; x += tileWidth) {
                const int width = std::min(tileWidth, targetX[column + 1] - x);
                const int height = std::min(tileHeight, targetY[row + 1] - y);
                const render::PngRectangle source{sourceX[column], sourceY[row],
                    sourceX[column] + width, sourceY[row] + height};
                failed |= render::DrawPngImage(texture, &source,
                    window.x + x, window.y + y, width, height, 0xFFFFFFFFu, layer) < 0;
            }
    }
    if (failed) Panel(window.x, window.y, window.width, window.height, 0xFFDED4B8u, fill,
        layer == 221 ? 223 : layer);
}

inline void DrawOliveFrame(const WindowInstance& window, std::uint8_t layer = 220)
{
    DrawFrame(window, layer, L"effects/arcane-ui/arcane-background.png", OliveBackground);
}

inline void DrawIvoryFrame(const WindowInstance& window, std::uint8_t layer = 220)
{
    constexpr auto texture = L"effects/arcane-ui/arcane-ivory-background.png";
    DrawFrame(window, layer, texture, IvoryBackground);
    if (window.width < 188 || window.height < 293) return;
    // Keep both curved corners untouched. Reinforce the straight lower inset at native scale.
    const auto x = static_cast<std::int16_t>(window.x + 15);
    const auto y = static_cast<std::int16_t>(window.y + window.height - 11);
    const auto width = static_cast<std::int16_t>(window.width - 46);
    render::DrawRectangle(x, y, width, 1, static_cast<std::uint8_t>(layer + 1), 0xFF92815Au);
    render::DrawRectangle(x, static_cast<std::int16_t>(y + 1), width, 1,
        static_cast<std::uint8_t>(layer + 1), IvoryGlint);
}

inline void DrawSpine(int center, int top, int height)
{
    for (int offset = 0; offset < height; offset += 550) {
        const int span = std::min(550, height - offset);
        const render::PngRectangle strip{0, 4, 7, 4 + span};
        render::DrawPngImage(L"effects/arcane-ui/astrolabe-rules.png", &strip,
            center - 3, top + offset, 7, span, 0xFFE2CD98u, 223);
    }
}

inline void DrawOrnament(int center, int y, int halfWidth, std::wstring_view caption, int font)
{
    const int gap = render::TextMeasure(caption, font) / 2 + 15;
    if (gap + 18 > halfWidth) return;
    constexpr render::PngRectangle star{87, 16, 93, 22};
    for (int side : {-1, 1}) {
        const int left = side < 0 ? center - halfWidth : center + gap + 5;
        DrawDivider(left, y, halfWidth - gap - 5);
        render::DrawPngImage(L"effects/arcane-ui/battle-plaques.png", &star,
            center + side * gap - 3, y - 2, 6, 6, 0xFFFFFFFFu, 224);
    }
}

inline void DrawPanelTitle(const WindowInstance& window, std::wstring_view label, int mode = 4,
    int rightLimit = 0)
{
    const int left = window.x + 22;
    const int right = rightLimit ? rightLimit : window.x + window.width - 52;
    const int width = render::TextMeasure(label, PanelTitleFont);
    const int start = std::max(left, std::min(window.x + (window.width - 13 - width) / 2, right - width));
    const int center = start + width / 2;
    DrawOrnament(center, window.y + CenterInTitle(2), std::min(center - left, right - center), label, PanelTitleFont);
    const std::array<std::int32_t, 4> clip{left, window.y + TitleTop, right, window.y + TitleBottom};
    render::DrawText2_456670(static_cast<std::int16_t>(start), static_cast<std::int16_t>(window.y + TitleY),
        static_cast<std::int8_t>(mode), PanelTitleFont, static_cast<std::int8_t>(PanelTitleInk), label, 0, &clip);
}

// Keep the original beveled corners and stretch only the flat pane and its straight edges.
inline void DrawIvoryPane(int x, int y, int width, int height)
{
    if (width < 18 || height < 18) return;
    constexpr std::array sx{0, 8, 408, 416}, sy{0, 8, 80, 88};
    const std::array dx{0, 8, width - 8, width}, dy{0, 8, height - 8, height};
    for (int row = 0; row < 3; ++row) for (int col = 0; col < 3; ++col) {
        const render::PngRectangle src{sx[col], sy[row], sx[col + 1], sy[row + 1]};
        if (render::DrawPngImage(L"effects/arcane-ui/battle-party-trim.png", &src,
            x + dx[col], y + dy[row], dx[col + 1] - dx[col], dy[row + 1] - dy[row],
            0xFFFFFFFFu, 221) < 0) {
            Panel(x, y, width, height, 0xFFA9905Cu, 0xFFF7EED9u, 222);
            return;
        }
    }
}

inline void DrawNameplate(int x, int y, int width, std::wstring_view label, int mode = 4, int paddingY = 0)
{
    if (width < 36) return;
    constexpr std::array sx{0, 18, 424, 442};
    const std::array dx{0, 18, width - 18, width};
    const int height = 19 + 2 * paddingY;
    for (int i = 0; i < 3; ++i) {
        const auto strip = [&](int source, int rows, int top, int span) {
            const render::PngRectangle src{sx[i], source, sx[i + 1], source + rows};
            return render::DrawPngImage(L"effects/arcane-ui/battle-status-panel.png", &src,
                x + dx[i], y + top, dx[i + 1] - dx[i], span, 0xFFFFFFFFu, 223) >= 0;
        };
        // The two gems occupy rows 5–15. Only extend the plain strips on either side.
        const bool drawn = paddingY == 0 ? strip(0, 19, 0, 19) :
            strip(0, 4, 0, 4) && strip(4, 1, 4, 1 + paddingY) &&
            strip(5, 11, 5 + paddingY, 11) && strip(16, 1, 16 + paddingY, 1 + paddingY) &&
            strip(17, 2, height - 2, 2);
        if (!drawn) {
            Panel(x, y, width, height, 0xFFA9905Cu, 0xFF263C3Du, 223);
            break;
        }
    }
    constexpr int font = 13;
    const int start = x + std::max(15, (width - render::TextMeasure(label, font)) / 2);
    const std::array<std::int32_t, 4> clip{x + 15, y, x + width - 15, y + height};
    render::DrawText2_456670(static_cast<std::int16_t>(start), static_cast<std::int16_t>(y + (paddingY ? 4 : 3) + paddingY),
        static_cast<std::int8_t>(mode), font, static_cast<std::int8_t>(NoTextShadow), label, 0, &clip);
}

inline void DrawRow(int x, int y, int width, int image)
{
    constexpr int left = 172, right = 23, repeat = 12, middle = 184;
    const int origin = x + 105, center = y + 8;
    professionGuide::Strip(origin, center, image, 0, left, 16);
    for (int offset = left; offset < width - right; offset += repeat) {
        const auto extent = static_cast<std::int16_t>(std::min(repeat, width - right - offset));
        professionGuide::Strip(origin + offset, center, image, middle, extent, 16);
    }
    professionGuide::Strip(origin + width - right, center, image, middle, right, 16);
}

inline void DrawTab(int x, int y, int width, int image, int height = 15)
{
    constexpr int cap = 16, repeat = 24;
    constexpr int nativeHeight = 15, topHeight = 8;
    const int origin = x + 40, center = y + 8;
    const int extraHeight = height - nativeHeight;
    const auto drawStrip = [&](int offset, std::int16_t from, std::int16_t extent) {
        if (extraHeight <= 0) {
            professionGuide::Strip(origin + offset, center, image, from, extent, nativeHeight);
            return;
        }
        // Repeat the middle row so the original top and bottom edges stay at native scale.
        professionGuide::Strip(origin + offset, center, image, from, extent, topHeight);
        for (int row = 0; row < extraHeight; ++row)
            professionGuide::Strip(origin + offset, center + topHeight + row, image, from, extent, 1, topHeight - 1);
        professionGuide::Strip(origin + offset, center + topHeight + extraHeight, image, from, extent,
            nativeHeight - topHeight, topHeight);
    };
    drawStrip(0, 0, cap);
    for (int offset = cap; offset < width - cap; offset += repeat) {
        const auto extent = static_cast<std::int16_t>(std::min(repeat, width - cap - offset));
        drawStrip(offset, 27, extent);
    }
    drawStrip(width - cap, 64, cap);
}

// WindowDialog 的“确定”三帧为 68×17，锚点 (-33,-9)，末两列透明。
// 只取三帧均无原字的两端和中段。上下各取一段，重复中间的纯色行来保留原像素边框。
inline void DrawDialogButton(int x,int y,int width,int image,int height=20) {
    constexpr int left=14,right=12,repeat=11;
    constexpr int nativeHeight=17;
    const int span=std::clamp(height,16,28);
    const auto top=static_cast<std::int16_t>(span/2);
    const auto bottom=static_cast<std::int16_t>(span-top);
    const auto strip=[&](int offset,std::int16_t from,std::int16_t extent) {
        professionGuide::Strip(x+33+offset,y+9,image,from,extent,top);
        professionGuide::Strip(x+33+offset,y+9+top,image,from,extent,bottom,static_cast<std::int16_t>(nativeHeight-bottom));
    };
    strip(0,0,left);
    for(int offset=left;offset<width-right;offset+=repeat)
        strip(offset,29,static_cast<std::int16_t>(std::min(repeat,width-right-offset)));
    strip(width-right,54,right);
}
inline void DrawClose(const WindowInstance& window, ElementId id, std::uint8_t layer = 223)
{
    const auto* close = window.FindElementById(id);
    const wchar_t* path = close && close->mouseState == WindowMouseState_Press ? L"effects/arcane-ui/close-pressed.png"
        : close && close->mouseState == WindowMouseState_Hover ? L"effects/arcane-ui/close-hover.png" : L"effects/arcane-ui/close.png";
    render::DrawPngImage(path, nullptr, window.x + window.width - CloseInset,
        window.y + CloseY, CloseSize, CloseSize, 0xFFFFFFFFu, layer);
}

} // namespace cg::ui::detail::nativeMenuSkin

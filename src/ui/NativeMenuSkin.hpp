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
    DrawFrame(window, layer, L"effects/arcane-ui/arcane-ivory-background.png", IvoryBackground);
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
    constexpr int rightOffset = 44, topOffset = 6, size = 17;
    const auto* close = window.FindElementById(id);
    const wchar_t* path = close && close->mouseState == WindowMouseState_Press ? L"effects/arcane-ui/close-pressed.png"
        : close && close->mouseState == WindowMouseState_Hover ? L"effects/arcane-ui/close-hover.png" : L"effects/arcane-ui/close.png";
    render::DrawPngImage(path, nullptr, window.x + window.width - rightOffset,
        window.y + topOffset, size, size, 0xFFFFFFFFu, layer);
}

} // namespace cg::ui::detail::nativeMenuSkin

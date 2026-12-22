#pragma once

#include "cg/render/Canvas.hpp"
#include "cg/render/PngImage.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace cg::ui::arcaneDialSkin {

// 高清图集按逻辑像素绘制，金边、中枢、选中框与等级牌共用这一档尺寸。
inline constexpr int HdCoreDiameter = 88, HdOuterDiameter = 73;
inline constexpr auto HdCoreAtlas = L"effects/arcane-ui/astrolabe-core-hd.png";
inline constexpr bool HdSocket(int diameter) {
    return diameter == HdOuterDiameter || diameter == HdCoreDiameter;
}

namespace detail {
inline constexpr std::uint32_t Ink = 0xFF111A25u;
inline constexpr std::uint32_t Plate = 0xFF1B2734u;
inline constexpr std::uint32_t PlateLight = 0xFF263443u;
inline constexpr std::uint32_t Brass = 0xFF9D8055u;
inline constexpr std::uint32_t BrassBright = 0xFFC4A46Bu;
inline constexpr std::uint32_t Muted = 0xFF526170u;

inline cg::render::CanvasShape Circle(float x, float y, float radius, std::uint32_t color, bool border = false, int thickness = 1, int segments = 32)
{
    cg::render::CanvasShape s;
    s.type = border ? cg::render::CanvasShapeType::CircleBorder : cg::render::CanvasShapeType::Circle;
    s.x = x; s.y = y; s.radius = radius; s.color = color; s.thickness = thickness; s.segments = segments;
    return s;
}

inline cg::render::CanvasShape Line(float x1, float y1, float x2, float y2, std::uint32_t color, int thickness = 1)
{
    cg::render::CanvasShape s;
    s.type = cg::render::CanvasShapeType::Line;
    s.x1 = x1; s.y1 = y1; s.x2 = x2; s.y2 = y2; s.color = color; s.thickness = thickness;
    return s;
}

inline void ReflectionArc(std::vector<render::CanvasShape>& shapes, float center, float radius,
    float first, float last, std::uint32_t color, int thickness)
{
    render::CanvasShape arc;
    arc.type = render::CanvasShapeType::PathBorder;
    arc.thickness = thickness;
    arc.color = color;
    constexpr int segments = 16;
    arc.points.reserve(segments + 1);
    for (int i = 0; i <= segments; ++i) {
        const float angle = first + (last - first) * i / segments;
        arc.points.push_back({center + radius * std::cos(angle), center + radius * std::sin(angle)});
    }
    shapes.push_back(std::move(arc));
}
}

inline std::int32_t DrawPlate(int cx, int cy, int diameter)
{
    const int d = std::max(1, diameter);
    const int left = cx - d / 2, top = cy - d / 2;
    struct PlateTexture {int size; const wchar_t* path;};
    constexpr PlateTexture textures[]{
        {172, L"effects/arcane-ui/astrolabe-royal-enamel-172.png"},
        {228, L"effects/arcane-ui/astrolabe-royal-enamel-228.png"},
        {230, L"effects/arcane-ui/astrolabe-royal-enamel-230.png"},
        {280, L"effects/arcane-ui/astrolabe-royal-enamel-280.png"},
        {350, L"effects/arcane-ui/astrolabe-royal-enamel-350.png"},
        {464, L"effects/arcane-ui/astrolabe-royal-enamel-464.png"},
    };
    // Use the prefiltered texture at the native plate size, including the 640×480 layout.
    for (const auto& texture : textures) {
        if (texture.size != d) continue;
        const auto drawn = render::DrawPngImage(texture.path, nullptr, left, top, d, d, 0xFFFFFFFFu, 221);
        if (drawn >= 0) return drawn;
        break;
    }
    constexpr render::PngImageStyle smooth{};
    const auto drawn = render::DrawPngImage(L"effects/arcane-ui/astrolabe-royal-enamel.png",
        nullptr, left, top, d, d, 0xFFFFFFFFu, 221, nullptr, &smooth);
    if (drawn >= 0) return drawn;

    // Keep a legible dial when the resource pack has yet to be updated.
    const float r = d * 0.5f;
    std::vector<cg::render::CanvasShape> s;
    s.reserve(32);
    s.push_back(detail::Circle(r, r, r - 1, detail::Ink, false, 1, 48));
    s.push_back(detail::Circle(r, r, r - 2, detail::Brass, true, std::max(1, d / 115), 48));
    s.push_back(detail::Circle(r, r, r - d * .055f, detail::Plate, false, 1, 48));
    s.push_back(detail::Circle(r, r, r - d * .055f, detail::Muted, true, 1, 48));
    s.push_back(detail::Circle(r, r, r - d * .105f, detail::PlateLight, true, 1, 40));
    // Sparse major and minor marks keep the radial structure legible at game scale.
    for (int i = 0; i < 24; ++i) {
        const float a = (6.28318530718f * i) / 24.0f - 1.57079632679f;
        const bool major = (i % 3) == 0;
        const float outer = r - d * .065f;
        const float inner = outer - (major ? d * .040f : d * .018f);
        s.push_back(detail::Line(r + std::cos(a) * inner, r + std::sin(a) * inner,
                                 r + std::cos(a) * outer, r + std::sin(a) * outer,
                                 major ? detail::Brass : detail::Muted, 1));
    }
    return render::DrawCanvasClipped(left, top, d, d, 221, s);
}

// 仅在两种分辨率的金边图集都不可用时使用。
inline std::int32_t DrawFallbackSocket(int cx, int cy, int diameter, int ring, std::uint32_t routeAccent)
{
    const int d = std::max(1, diameter);
    const float r = d * .5f, center = static_cast<float>(d / 2);
    constexpr std::uint32_t shadow = 0xFF423021u, metal = 0xFFC29B66u;
    constexpr std::uint32_t glint = 0xFFFFEBC2u, well = 0xFF27445Eu;
    std::uint32_t stateAccent = metal;
    switch (ring) {
        case 1: stateAccent = 0xFFE4C182u; break;
        case 3: stateAccent = 0xFF86B9AAu; break;
        case 4: stateAccent = 0xFF8BD38Bu; break;
        case 5: stateAccent = 0xFFE27971u; break;
        default: break;
    }
    std::vector<render::CanvasShape> shapes;
    shapes.reserve(14);
    shapes.push_back(detail::Circle(center, center, r - .5f, 0xFF27251Fu, false, 1, 48));
    shapes.push_back(detail::Circle(center, center, r - 2, metal, false, 1, 48));
    shapes.push_back(detail::Circle(center, center, r - 3.5f, glint, true, 1, 48));
    detail::ReflectionArc(shapes, center, r - 4, 3.58f, 5.47f, glint, 2);
    detail::ReflectionArc(shapes, center, r - 4, .45f, 2.3f, shadow, 2);
    shapes.push_back(detail::Circle(center, center, r - 6, shadow, false, 1, 48));
    shapes.push_back(detail::Circle(center, center, r - 8.5f, well, false, 1, 48));
    detail::ReflectionArc(shapes, center, r - 8, .45f, 2.68f, metal, 1);
    if (ring == 1 || ring >= 4)
        shapes.push_back(detail::Circle(center, center, r - 2.5f, stateAccent, true, 2, 48));
    if (routeAccent)
        shapes.push_back(detail::Circle(center, center, r - 6.5f, routeAccent, true, 2, 48));
    detail::ReflectionArc(shapes, center, r - 4.1f, 3.95f, 4.65f, glint, 1);
    detail::ReflectionArc(shapes, center, r - 7.5f, .33f, 1.5f, ring == 3 ? stateAccent : metal, 1);
    return render::DrawCanvasClipped(cx - d / 2, cy - d / 2, d, d, 223, shapes);
}

// 中枢图集第四格的铭牌可见范围为 (16,53)..(56,70)，以孔位下沿为基准。
inline constexpr int LevelPlateTop(int diameter) { return diameter / 2 - (HdSocket(diameter) ? 21 : 15); }

inline void DrawLevelPlate(int cx, int top, bool core, int diameter)
{
    if (HdSocket(diameter)) {
        // 第四格的铭牌从 (22,73) 开始，外孔仅缩去牌面中间的 8 像素。
        const int half = core ? 28 : 24;
        const render::PngRectangle a{322,73,322+half,97}, b{378-half,73,378,97};
        if (render::DrawPngImage(HdCoreAtlas, &a, cx-half, top, half, 24, 0xFFFFFFFFu, 223) >= 0) {
            render::DrawPngImage(HdCoreAtlas, &b, cx, top, half, 24, 0xFFFFFFFFu, 223);
            return;
        }
    }
    // 外孔仅裁掉中间的 6 px，保留两端金边和原尺寸圆角。
    constexpr int left = 3 * 72 + 16, right = left + 40;
    const int half = core ? 20 : 17;
    const auto draw = [top](int x, int from, int width) {
        const render::PngRectangle source{from, 53, from + width, 70};
        render::DrawPngImage(L"effects/arcane-ui/astrolabe-core.png", &source,
            x, top, width, 17, 0xFFFFFFFFu, 223);
    };
    if (core) draw(cx - half, left, 2 * half);
    else {
        draw(cx - half, left, half);
        draw(cx, right - half, half);
    }
}

// 中枢图集每格 72 px，包含 64 px 的镶边和抗锯齿留白。
inline bool DrawCore(int cx, int cy, bool equipped, int ring, std::uint32_t routeAccent, int diameter)
{
    const bool hd = diameter == HdCoreDiameter;
    const int tileSize = hd ? 100 : 72;
    const auto drawTile = [=](int tile, std::uint32_t color) {
        const render::PngRectangle source{tile * tileSize, 0, (tile + 1) * tileSize, tileSize};
        return render::DrawPngImage(hd ? HdCoreAtlas : L"effects/arcane-ui/astrolabe-core.png", &source,
            cx - tileSize / 2, cy - tileSize / 2, tileSize, tileSize, color, 223);
    };
    std::uint32_t accent = routeAccent;
    if (ring == 4) accent = 0xFF8BD38Bu;
    else if (ring == 5) accent = 0xFFE27971u;
    else if (ring == 1 && !accent) accent = 0xFFFFDE91u;
    else if (ring == 3 && !accent) accent = 0xFF80BBBEu;
    if (accent) drawTile(2, accent);
    return drawTile(equipped ? 1 : 0, 0xFFFFFFFFu) >= 0;
}

// 两列对应外孔和中枢。上排是选中框，下排是由列表悬停色着色的白色蒙版。
inline void DrawSocketFocus(int cx, int cy, bool isCenter, bool selected, std::uint32_t hoverColor, int diameter)
{
    const bool hd = HdSocket(diameter);
    const int width = hd ? 120 : 88, height = hd ? 110 : 80;
    const int left = isCenter ? width : 0;
    const auto draw = [&](int top, std::uint32_t color) {
        const render::PngRectangle source{left, top, left + width, top + height};
        render::DrawPngImage(hd ? L"effects/arcane-ui/socket-selection-hd.png" : L"effects/arcane-ui/socket-selection.png", &source,
            cx - width / 2, cy - height / 2, width, height, color, 223);
    };
    if (hoverColor) draw(height, hoverColor);
    if (selected) draw(0, 0xFFFFFFFFu);
}

// The face leaves room for the caller's high-contrast level label.
inline std::array<float, 4> LockedSocketLabelBounds(int socketDiameter)
{
    const float scale = std::max(1, socketDiameter) / 53.0f;
    return {-14.0f * scale, -2.0f * scale, 14.0f * scale, 11.0f * scale};
}

// 图集中只有金边、蓝色底图和高亮蒙版，开孔和锁孔共用。锁头单独绘制。
inline void DrawSocketBezel(int cx, int cy, int diameter, int ring, std::uint32_t routeAccent)
{
    constexpr int nativeSize = 53;
    constexpr int sourceSize = 212;
    constexpr render::PngImageStyle smooth{};
    const int x = cx - diameter / 2, y = cy - diameter / 2;
    std::uint32_t accent = routeAccent;
    if (ring == 4) accent = 0xFF8BD38Bu;
    else if (ring == 5) accent = 0xFFE27971u;
    else if (ring == 1 && accent == 0) accent = 0xFFE4C182u;
    else if (ring == 3 && accent == 0) accent = 0xFF80BBBEu;

    const auto draw = [&](const wchar_t* atlas, int size, const render::PngImageStyle* style) {
        // The upper tile is the base and the lower tile recolors the same rim.
        const render::PngRectangle well{0, 0, size, size};
        const render::PngRectangle rim{0, size, size, 2 * size};
        if (accent)
            render::DrawPngImage(atlas, &rim, x, y, diameter, diameter, accent, 223, nullptr, style);
        return render::DrawPngImage(atlas, &well, x, y, diameter, diameter, 0xFFFFFFFFu, 223, nullptr, style);
    };
    if (diameter == HdOuterDiameter && draw(L"effects/arcane-ui/locked-bezel-73.png", HdOuterDiameter, nullptr) >= 0) return;
    if (diameter == nativeSize && draw(L"effects/arcane-ui/locked-bezel-53.png", nativeSize, nullptr) >= 0) return;
    if (draw(L"effects/arcane-ui/locked-bezel-212.png", sourceSize, &smooth) >= 0) return;
    DrawFallbackSocket(cx, cy, diameter, ring, routeAccent);
}

inline std::int32_t DrawLockedSocket(int cx, int cy, int diameter, int ring, std::uint32_t routeAccent = 0)
{
    const int d = std::max(1, diameter);
    if (d == HdOuterDiameter) {
        // 第五格是独立的锁和空白等级牌，仅在未开孔时覆盖金边底座。
        const render::PngRectangle lock{400,0,500,100};
        const auto result = render::DrawPngImage(HdCoreAtlas, &lock, cx-50, cy-50, 100,100,0xFFFFFFFFu,223);
        if (result >= 0) {
            DrawSocketBezel(cx, cy, d, ring, routeAccent);
            return result;
        }
    }
    const float scale = d / 53.0f;
    const float c = static_cast<float>(d / 2);
    const auto at = [=](float offset) { return c + offset * scale; };
    const int edge = std::max(1, static_cast<int>(std::lround(scale * 2.0f)));
    constexpr std::uint32_t brass = 0xFF967548u;
    constexpr std::uint32_t gold = 0xFFE1C083u;
    constexpr std::uint32_t glint = 0xFFFFE9B5u;
    constexpr std::uint32_t shade = 0xFF795B32u;
    constexpr std::uint32_t face = 0xFFF2E6C9u;

    std::vector<render::CanvasShape> shapes;
    shapes.reserve(9);

    const auto shackle = [&](float radius, std::uint32_t color, int thickness) {
        render::CanvasShape shape;
        shape.type = render::CanvasShapeType::PathBorder;
        shape.color = color;
        shape.thickness = thickness;
        shape.points.push_back({at(-radius), at(-3.0f)});
        constexpr int segments = 24;
        for (int i = 0; i <= segments; ++i) {
            const float angle = 3.14159265f * (1.0f + static_cast<float>(i) / segments);
            shape.points.push_back({at(radius * std::cos(angle)), at(-9.0f + radius * std::sin(angle))});
        }
        shape.points.push_back({at(radius), at(-3.0f)});
        shapes.push_back(std::move(shape));
    };
    shackle(7.2f, shade, edge + 2);
    shackle(7.2f, gold, edge);
    shackle(6.4f, glint, 1);

    const auto roundedFace = [&](float left, float top, float right, float bottom, float radius, std::uint32_t color) {
        render::CanvasShape shape;
        shape.type = render::CanvasShapeType::Path;
        shape.color = color;
        const float cornerX[]{right - radius, right - radius, left + radius, left + radius};
        const float cornerY[]{top + radius, bottom - radius, bottom - radius, top + radius};
        for (int corner = 0; corner < 4; ++corner) {
            for (int i = 0; i <= 6; ++i) {
                const float angle = (corner - 1 + i / 6.0f) * 1.57079633f;
                shape.points.push_back({at(cornerX[corner] + radius * std::cos(angle)),
                    at(cornerY[corner] + radius * std::sin(angle))});
            }
        }
        shape.triangles.reserve(3 * shape.points.size());
        for (std::size_t i = 0; i < shape.points.size(); ++i) {
            shape.triangles.push_back({at((left + right) * 0.5f), at((top + bottom) * 0.5f)});
            shape.triangles.push_back(shape.points[i]);
            shape.triangles.push_back(shape.points[(i + 1) % shape.points.size()]);
        }
        shapes.push_back(std::move(shape));
    };

    roundedFace(-17.0f, -4.0f, 17.0f, 15.0f, 4.0f, 0xB8101B27u);
    roundedFace(-16.0f, -5.0f, 16.0f, 14.0f, 4.0f, shade);
    roundedFace(-15.0f, -4.0f, 15.0f, 12.5f, 3.0f, gold);
    roundedFace(-14.0f, -2.0f, 14.0f, 11.0f, 2.0f, face);
    shapes.push_back(detail::Line(at(-11.0f), at(-3.5f), at(11.0f), at(-3.5f), glint, 1));
    shapes.push_back(detail::Line(at(-10.0f), at(12.0f), at(10.0f), at(12.0f), brass, 1));
    // Same-layer commands paint in reverse, so the bezel goes into the queue last.
    const auto result = render::DrawCanvasClipped(cx - d / 2, cy - d / 2, d, d, 223, shapes);
    DrawSocketBezel(cx, cy, d, ring, routeAccent);
    return result;
}

} // namespace cg::ui::arcaneDialSkin

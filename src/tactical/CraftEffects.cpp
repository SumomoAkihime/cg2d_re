#include "cg/tactical/CraftPresentation.hpp"

#include "cg/render/Canvas.hpp"
#include "cg/render/SpatialEffects.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <initializer_list>
#include <numbers>
#include <span>
#include <system_error>
#include <utility>

namespace cg::tactical::craft {
namespace {

constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
constexpr float kUp = 0.866025404f;
constexpr wchar_t kWhite[] = L"effects/arcane-spatial/white.png";

float Unit(float x) { return std::clamp(x, 0.0f, 1.0f); }
float Ease(float x) { return x * (2.0f - x); }
float Phase(float x) { return x - std::floor(x); }

// x/y 是脚点的投影，h 是沿战场竖轴的离地高度。箭轨和碎片直接在此空间取样。
struct Point {
    float x, y, h = 0.0f;
    Point operator+(Point b) const { return {x + b.x, y + b.y, h + b.h}; }
    Point operator-(Point b) const { return {x - b.x, y - b.y, h - b.h}; }
    Point operator*(float scale) const { return {x * scale, y * scale, h * scale}; }
    float screenY() const { return y - kUp * h; }
};

Point Foot(ViewPoint p) { return {p.x, p.y}; }
Point Direction(float angle) { return {std::cos(angle), std::sin(angle)}; }
Point Normal(Point d) { return {-d.y, d.x}; }
Point Raised(Point p, float height) { p.h += height; return p; }

struct Ink {
    float r, g, b, a;
    Ink fade(float factor) const { return {r, g, b, a * Unit(factor)}; }
    Ink light(float t) const { return {r + (1 - r) * t, g + (1 - g) * t, b + (1 - b) * t, a}; }
};

Ink Color(std::uint32_t value)
{
    const auto channel = [value](int shift) { return static_cast<float>((value >> shift) & 255u) / 255.0f; };
    return {channel(16), channel(8), channel(0), channel(24)};
}

struct Vertex { Point p; Ink color; };

// 每层一次提交。即便四层同时用满，也不超过全局空间顶点预算的 1/8。
struct Mesh {
    std::uint8_t layer;
    std::size_t limit;
    std::vector<Vertex> vertices;

    void tri(Vertex a, Vertex b, Vertex c)
    {
        if (vertices.size() + 3 > limit) return;
        vertices.push_back(a);
        vertices.push_back(b);
        vertices.push_back(c);
    }

    void band(Vertex a, Vertex b, Vertex c, Vertex d)
    {
        tri(a, b, c);
        tri(c, b, d);
    }

    void canvas(const EffectFrame& f) const
    {
        // Canvas 没有顶点色，取三角形重心色。仍沿用相同的投影、轨迹和场景裁切。
        std::vector<render::CanvasShape> shapes;
        for (std::size_t i = 0; i < vertices.size(); i += 3) {
            const auto a = vertices[i].color, b = vertices[i + 1].color, c = vertices[i + 2].color;
            const auto channel = [](float sum) { return static_cast<std::uint32_t>(Unit(sum / 3) * 255 + 0.5f); };
            const auto alpha = channel(a.a + b.a + c.a);
            if (!alpha) continue;
            const auto color = (alpha << 24) | (channel(a.r + b.r + c.r) << 16)
                | (channel(a.g + b.g + c.g) << 8) | channel(a.b + b.b + c.b);
            if (shapes.empty() || shapes.back().color != color) {
                auto& shape = shapes.emplace_back();
                shape.type = render::CanvasShapeType::Path;
                shape.color = color;
            }
            for (auto j = i; j < i + 3; ++j) {
                const auto p = vertices[j].p;
                shapes.back().triangles.push_back({p.x, p.screenY()});
            }
        }
        const render::CanvasRectangle clip {static_cast<std::int16_t>(f.left), static_cast<std::int16_t>(f.top),
            static_cast<std::int16_t>(f.right), static_cast<std::int16_t>(f.bottom)};
        // 同层队列按入队序号倒序绘制。
        for (std::size_t end = shapes.size(); end > 0;) {
            const auto count = std::min<std::size_t>(end, 512);
            end -= count;
            static_cast<void>(render::DrawCanvasClipped(0, 0, f.right, f.bottom, layer,
                std::span<const render::CanvasShape>(shapes).subspan(end, count), &clip));
        }
    }

    void submit(const EffectFrame& f) const
    {
        if (vertices.empty()) return;
        static const bool hasWhite = [] {
            std::error_code ec;
            return std::filesystem::is_regular_file(kWhite, ec) && std::filesystem::file_size(kWhite, ec) > 0 && !ec;
        }();
        if (hasWhite && render::SpatialEffectsAvailable()) {
            render::SpatialBatch batch;
            batch.clip = {f.left, f.top, f.right, f.bottom};
            batch.vertices.reserve(vertices.size());
            for (const auto& [p, ink] : vertices) {
                auto& v = batch.vertices.emplace_back();
                // 屏幕平面用相机基向量反投影，避免高分辨率下靠屏幕边缘的点穿过远裁面。
                v.position = {p.x, p.h - kUp * p.y, 0.5f * p.y};
                v.uv = {0.5f, 0.5f};
                v.color = {ink.r, ink.g, ink.b, ink.a};
            }
            auto& draw = batch.draws.emplace_back();
            draw.texture = kWhite;
            draw.count = static_cast<std::uint32_t>(vertices.size());
            draw.depthTest = false;
            draw.blend = layer == 6 ? render::SpatialBlend::Alpha : render::SpatialBlend::Additive;
            if (render::QueueSpatialEffect(std::move(batch), layer)) return;
        }
        canvas(f);
    }
};

// 细长的菱形光锥；同一脊线两侧亮度不同，便于辨认方向。
void Ray(Mesh& m, Point from, Point to, float width, Ink ink)
{
    const Point d = to - from;
    const auto length = std::hypot(d.x, d.screenY());
    if (length < 0.1f) return;
    const auto side = Point{-d.screenY(), d.x} * (width / length);
    const auto spine = from + d * 0.28f;
    const Vertex start {from, ink.light(0.65f)}, tip {to, ink.fade(0)};
    const Vertex center {spine, ink.light(0.35f)};
    for (const float sign : {-1.0f, 1.0f}) {
        const Vertex edge {spine + side * sign, ink.fade(0)};
        m.tri(start, center, edge);
        m.tri(center, tip, edge);
    }
}

void Glow(Mesh& m, Point center, float radius, Ink ink)
{
    Point prev = center + Point{radius, 0};
    for (int i = 1; i <= 16; ++i) {
        const auto next = center + Direction(kTurn * static_cast<float>(i) / 16) * radius;
        m.tri({center, ink.light(0.48f)}, {prev, ink.fade(0)}, {next, ink.fade(0)});
        prev = next;
    }
}

void Ring(Mesh& m, Point center, float radius, float width, Ink ink)
{
    Point prev {1, 0};
    for (int i = 1; i <= 28; ++i) {
        Point next = Direction(kTurn * static_cast<float>(i) / 28);
        next.y *= 0.5f;
        const auto inner = [&](Point d) -> Vertex { return {center + d * (radius - width), ink.fade(0)}; };
        const auto edge = [&](Point d) -> Vertex { return {center + d * radius, ink.light(0.25f)}; };
        m.band(inner(prev), edge(prev), inner(next), edge(next));
        prev = next;
    }
}

// 带高亮边的实线在较小缩放下也能看清，与仅用于速度感的渐隐光锥分开。
void Stroke(Mesh& mesh, Point from, Point to, float width, Ink ink)
{
    const auto delta = to - from;
    const float length = std::hypot(delta.x, delta.screenY());
    if (length < 0.1f) return;
    const auto edge = Point{-delta.screenY(), delta.x} * (std::max(0.6f, width * 0.5f) / length);
    mesh.band({from - edge, ink}, {from + edge, ink.light(0.45f)},
        {to - edge, ink}, {to + edge, ink.light(0.45f)});
}

void Shield(Mesh& mesh, Point foot, float size, float t, Ink ink, bool flash)
{
    const float rise = flash ? 1 : Ease(Unit(t * 3.8f));
    ink = ink.fade((flash ? 1 : Unit(t * 7)) * Unit((1 - t) * 3.8f));
    const auto p = [&](float x, float y) { return foot + Point{x * size, 0, y * size * rise}; };
    const std::array<Point, 6> rim {p(0, 1.92f), p(0.76f, 1.66f), p(0.62f, 0.72f),
        p(0, 0.20f), p(-0.62f, 0.72f), p(-0.76f, 1.66f)};
    const auto middle = p(0, 1.15f);
    for (std::size_t i = 0; i < rim.size(); ++i) {
        const auto a = rim[i], b = rim[(i + 1) % rim.size()];
        const auto inside = [&](Point x) { return middle + (x - middle) * 0.82f; };
        mesh.band({a, ink.light(0.74f)}, {inside(a), ink.fade(0.34f)},
            {b, ink.light(0.74f)}, {inside(b), ink.fade(0.34f)});
        mesh.tri({inside(a), ink.fade(0.04f)}, {inside(b), ink.fade(0.04f)}, {middle, ink.fade(i < 3 ? 0.3f : 0.18f)});
        if (flash) {
            const auto edge = a + (b - a) * Ease(t);
            Glow(mesh, edge, size * 0.34f, ink.fade(1 - t));
        }
    }
    Stroke(mesh, p(0, 1.66f), p(0, 0.53f), size * 0.07f, ink.light(0.47f));
    Stroke(mesh, p(-0.38f, 1.32f), p(0.38f, 1.32f), size * 0.07f, ink);
}

struct Painter {
    const EffectFrame& f;
    Mesh veil {6, 768, {}}, ground {8, 9000, {}}, wake {9, 3000, {}}, light {13, 19000, {}};

    void charge(Point foot, float t, float radius, int count, Ink ink, float angle)
    {
        const auto center = Raised(foot, 28 * f.zoom);
        const float pulse = Unit(t * 6) * Unit((1 - t) * 5);
        ink = ink.fade(pulse);
        Ring(ground, foot, radius * (0.94f - 0.48f * t), radius * 0.09f, ink.fade(0.72f));
        Glow(light, center, radius * (0.28f + 0.32f * t), ink.fade(0.53f));
        for (int i = 0; i < count; ++i) {
            const auto n = static_cast<float>(i);
            const auto u = Phase(t + n * 0.618034f);
            const auto d = Direction(angle + kTurn * n / static_cast<float>(count)
                + (f.reducedMotion ? 0.0f : 1.35f * u));
            const Point orbit {d.x, 0.46f * d.y, 0.48f * std::sin(2.4f * n + u)};
            const auto p = center + orbit * (radius * (1.06f - Ease(u)));
            Ray(light, p, p + orbit * (0.32f * radius), 1.8f * f.zoom, ink.fade(std::sin(u * kTurn * 0.5f)));
        }
    }

    void slash(Point center, float t, float radius, int count, Ink ink, float angle)
    {
        const auto d = Direction(angle), side = Normal(d);
        for (int i = 0; i < std::min(count, 3); ++i) {
            const auto index = static_cast<float>(i);
            const float u = (t - index * 0.09f) / (1 - index * 0.09f);
            if (u < 0) continue;
            const float head = f.reducedMotion ? 1 : Ease(Unit(u * 2.6f));
            const float tail = f.reducedMotion ? 0 : Unit((u - 0.28f) / 0.72f);
            const auto color = ink.fade((1 - 0.25f * index) * Unit((1 - u) * 1.8f));
            const auto offset = side * (radius * (0.12f * index + 0.14f * u));
            std::array<Vertex, 4> previous {};
            for (int j = 0; j <= 24; ++j) {
                const float v = static_cast<float>(j) / 24;
                const float s = 2 * (tail + (head - tail) * v) - 1;
                const float profile = 4 * v * (1 - v);
                const auto p = center + offset + (d * s + side * (0.52f * s * s - 0.22f)) * radius;
                const auto w = side * (radius * profile * (i ? 0.058f : 0.12f));
                const std::array<Vertex, 4> strip {{
                    {p - w * 1.6f, color.fade(0)}, {p - w * 0.28f, color.fade(0.74f)},
                    {p, color.light(0.85f)}, {p + w * 0.34f, color.fade(0)}
                }};
                if (j) for (std::size_t k = 1; k < strip.size(); ++k)
                    light.band(previous[k - 1], previous[k], strip[k - 1], strip[k]);
                previous = strip;
            }
        }
    }

    void trail(Point center, float t, float length, int count, Ink ink, float angle)
    {
        const auto d = Direction(angle);
        const float pulse = Unit(t * 6) * Unit((1 - t) * 4);
        for (int i = 0; i < count; ++i) {
            const float n = static_cast<float>(i);
            const float spread = (n + 0.5f) / static_cast<float>(count) - 0.5f;
            const auto head = center + Normal(d) * (spread * 38 * f.zoom)
                - d * (length * 0.21f * Phase(n * 0.61f + t));
            const auto tail = head - d * (length * (0.58f + 0.42f * Phase(n * 0.38f)));
            Ray(wake, head, tail, (i % 2 ? 1.2f : 2.8f) * f.zoom, ink.fade(pulse));
        }
    }

    void shatter(Point center, float t, float radius, int count, Ink ink, float angle)
    {
        // 初帧仍能辨认出原咏唱环；随后各段沿自己的切线旋开、下坠。
        const float step = kTurn / static_cast<float>(count);
        const float fly = Ease(t) * (f.reducedMotion ? 0.26f : 1.0f);
        ink = ink.fade(1 - t * t);
        for (int i = 0; i < count; ++i) {
            const float n = static_cast<float>(i);
            const auto radial = Direction(angle + n * step);
            const auto axis = Direction(angle + n * step + (i % 2 ? -1 : 1) * fly * (0.4f + Phase(0.73f * n)));
            const auto p = Raised(center + radial * (radius * (0.57f + fly * (0.32f + Phase(n * 0.62f)))),
                radius * fly * (0.60f - t * 1.02f));
            const auto side = Normal(axis) * (radius * (0.27f - 0.12f * t) * step);
            const auto edge = axis * (0.096f * radius);
            light.band({p - side, ink.light(0.35f)}, {p - side - edge, ink.fade(0.18f)},
                {p + side, ink.light(0.8f)}, {p + side - edge * 1.7f, ink.fade(0.12f)});
            light.tri({p, ink}, {p + edge * 0.65f, ink.light(0.8f)}, {p + side, ink.fade(0)});
        }
    }

    void volley(const Cue& cue, int targets, int count, Ink ink)
    {
        if (!targets) return;
        const int total = std::max(targets, count);
        const float duration = static_cast<float>(cue.end - cue.begin);
        const float elapsed = static_cast<float>(f.time - cue.begin);
        const float first = std::clamp(static_cast<float>(f.recipe.impact - cue.begin), 1.0f, duration);
        const auto source = Raised(Foot(f.origin), 33 * f.zoom);
        for (int i = 0; i < total; ++i) {
            auto end = Foot(f.targets[static_cast<std::size_t>(i % targets)]);
            const float n = static_cast<float>(i);
            // 第一轮与各自脚下的波纹同步，余箭按序错开，单目标也不会叠成一支。
            const float stagger = i < targets ? 0.0f
                : static_cast<float>(i - targets + 1) / static_cast<float>(total - targets);
            // 直接箭逐一对应物理接触；余箭扫过固定落区，由外向内收拢，不增添受击。
            const bool sweep = f.groundVolley && i >= targets;
            if (sweep) {
                auto offset = Direction(kTurn * Phase(n * 0.618034f));
                offset.y *= 0.75f;
                end = Foot(f.target) + offset * ((12 + 62 * (1 - stagger)) * f.zoom);
            }
            const float land = first + (duration - first) * 0.85f * stagger;
            const float start = first * (0.31f * stagger + 0.12f * Phase(n * 0.618034f));
            const float t = (elapsed - start) / (land - start);
            if (t <= 0) continue;
            if (t >= 1) {
                const auto u = (elapsed - land) / std::min(125.0f, std::max(1.0f, duration - land));
                if (sweep || !f.hit || f.missed.test(static_cast<std::size_t>(i % targets)) || u >= 1) continue;
                for (const float sign : {-1.0f, 1.0f})
                    Ray(light, end, Raised(end + Point{sign * (3 + 8 * u) * f.zoom, 0}, 17 * u * f.zoom),
                        1.8f * f.zoom, ink.fade(1 - u));
                continue;
            }
            const auto sample = [&](float v) {
                const auto arc = VolleyArc(cue, i, v, f.reducedMotion);
                return source + (end - source) * v + Point{arc.lateral, 0, arc.height} * f.zoom;
            };
            // 余光沿已飞过的抛物线展开，起射瞬间不把整支箭倒画到人物身后。
            const auto tip = sample(t);
            const auto delta = tip - sample(std::max(0.0f, t - 0.012f));
            const float heading = std::atan2(delta.screenY(), delta.x);
            const auto d = Direction(heading), side = Normal(d);
            const float scale = f.zoom * Unit(t * 13);
            const auto shaft = tip - d * (25 * scale);
            Point previous = tip;
            for (int j = 1; j <= 4; ++j) {
                const float u = static_cast<float>(j) * 0.25f;
                const auto next = sample(std::max(0.0f, t - 0.18f * u));
                const auto offset = side * (2.5f * scale);
                const auto a = ink.fade(0.38f * (1.25f - u)), b = ink.fade(0.38f * (1 - u));
                light.band({previous - offset, a}, {previous + offset, a}, {next - offset, b}, {next + offset, b});
                previous = next;
            }
            Ray(light, tip, shaft, 1.35f * f.zoom, ink.light(0.44f));
            const auto base = tip - d * (8 * scale);
            light.tri({tip, ink.light(0.9f)}, {base - side * (3 * scale), ink},
                {base + side * (3 * scale), ink.light(0.45f)});
            for (const float sign : {-1.0f, 1.0f})
                light.tri({shaft, ink}, {shaft + d * (7 * scale), ink.light(0.4f)},
                    {shaft + side * (sign * 2.5f * scale), ink.fade(0.18f)});
        }
    }

    void burst(Point center, float t, float radius, int count, Ink ink, float angle)
    {
        const auto u = Ease(t);
        Glow(light, center, radius * (0.48f + 0.32f * u), ink.fade((1 - u) * 0.76f));
        for (int i = 0; i < count; ++i) {
            const auto n = static_cast<float>(i);
            const auto d = Direction(angle + kTurn * (n + 0.35f * Phase(n * 0.37f)) / static_cast<float>(count));
            const auto length = radius * (i % 2 ? 0.46f + Phase(n * 0.62f) * 0.34f : 1);
            Ray(light, center + d * (length * u * 0.69f), center + d * (length * (0.23f + u * 0.9f)),
                (i % 2 ? 0.041f : 0.078f) * radius * (1 - 0.65f * t), ink.fade(1 - t * t));
        }
    }

    void banner(Point foot, float t, float size, Ink ink)
    {
        // 旗杆、枪尖和两片收尾的飘带先后展开。只沿局部坐标摆动，减弱动态时定帧。
        const auto base = foot + Point{-0.28f * size, 0};
        const float spread = f.reducedMotion ? 1 : Ease(Unit(t * 3.5f));
        const float wave = f.reducedMotion ? 0 : t * kTurn;
        const auto top = Raised(base, size * (0.93f + 0.20f * spread));
        ink = ink.fade(Unit(t * 7) * Unit((1 - t) * 4));
        const Point pole {size * 0.017f, 0};
        light.band({base - pole, ink.fade(0)}, {base + pole, ink.fade(0)}, {top - pole, ink}, {top + pole, ink.light(0.8f)});
        light.tri({Raised(top, size * 0.12f), ink.light(1)}, {top - pole * 3, ink}, {top + pole * 3, ink});
        Glow(light, top, size * 0.16f, ink.fade(0.6f));
        const auto edge = [&](float u, float v) {
            const float fold = std::sin(u * 6 - wave);
            const float split = Unit((u - 0.61f) * 2.56f);
            const float x = u * 0.82f - split * (1 - std::abs(2 * v - 1)) * 0.21f;
            return top + Point{x * size * spread, 0, size * (-0.05f - v * 0.42f + u * (fold * 0.07f - 0.09f))};
        };
        for (int i = 0; i < 16; ++i) {
            const float a = i / 16.0f, b = (i + 1) / 16.0f;
            const auto cloth = ink.fade(0.35f + 0.14f * std::cos(a * 6 - wave));
            for (const auto side : {0.0f, 1.0f}) {
                const float inset = std::lerp(side, 0.5f, 0.14f);
                light.band({edge(a, side), ink.light(0.4f)}, {edge(a, inset), cloth},
                    {edge(b, side), ink.light(0.4f)}, {edge(b, inset), cloth});
                light.band({edge(a, inset), cloth}, {edge(a, 0.5f), cloth.light(0.45f)},
                    {edge(b, inset), cloth}, {edge(b, 0.5f), cloth.light(0.45f)});
            }
        }
    }

    void crest(Point foot, float t, float size, Ink ink)
    {
        // 剑与盾分居脚点两侧，保留中间给人物；剑锋、盾面和内脊的亮度分层。
        ink = ink.fade(Unit(t * 6) * Unit((1 - t) * 4));
        const auto base = Raised(foot, size * (0.25f + (f.reducedMotion ? 0.38f : 0.38f * Ease(Unit(t * 2)))));
        const auto p = [&](float x, float y) { return base + Point{x * size, y * size}; };
        const auto bright = ink.light(0.85f);
        const auto dark = ink.fade(0.41f);
        const Vertex tip {p(-0.55f, -0.91f), bright}, hilt {p(-0.99f, 0.22f), ink};
        light.tri(tip, {p(-1.07f, 0), bright}, hilt);
        light.tri(tip, {p(-0.79f, 0.11f), dark}, hilt);
        light.band({p(-1.26f, 0.04f), bright}, {p(-1.29f, 0.14f), ink},
            {p(-0.69f, 0.26f), bright}, {p(-0.72f, 0.36f), ink});
        light.band({p(-1.04f, 0.20f), ink}, {p(-0.94f, 0.24f), ink},
            {p(-1.16f, 0.53f), bright}, {p(-1.06f, 0.57f), bright});
        const std::array<Point, 6> rim {p(0.82f, -0.67f), p(1.28f, -0.50f), p(1.19f, 0.12f),
            p(0.82f, 0.51f), p(0.45f, 0.12f), p(0.36f, -0.50f)};
        const auto middle = p(0.82f, -0.15f);
        for (std::size_t i = 0; i < rim.size(); ++i) {
            const auto a = rim[i], b = rim[(i + 1) % rim.size()];
            const auto inside = [&](Point x) { return Vertex{middle + (x - middle) * 0.77f, dark}; };
            light.band({a, bright}, inside(a), {b, bright}, inside(b));
            light.tri(inside(a), inside(b), {middle, i < 3 ? dark : ink.light(0.3f)});
        }
        Glow(light, middle, size * 0.28f, bright);
    }

    void wind(Point foot, float t, float size, Ink ink)
    {
        const auto from = Raised(Foot(f.origin), 24 * f.zoom);
        const float head = f.reducedMotion ? 1 : Ease(Unit(t * 1.6f));
        const float tail = f.reducedMotion ? 0 : Unit((t - 0.32f) * 1.7f);
        const auto d = foot - from;
        const auto side = Normal(d) * (size / std::max(1.0f, std::hypot(d.x, d.y)));
        ink = ink.fade(Unit(t * 6) * Unit((1 - t) * 4));
        const auto point = [&](float v) {
            const float u = std::lerp(tail, head, v);
            return Raised(from + d * u + side * (0.15f * std::sin(u * kTurn)), size * u * (1 - u) * 2.0f);
        };
        for (int i = 0; i < 12; ++i) {
            const float a = i / 12.0f, b = (i + 1) / 12.0f;
            const auto strip = [&](float v) { return point(v) + side * (0.15f * v); };
            light.band({point(a), ink.light(0.5f).fade(a)}, {strip(a), ink.fade(0)},
                {point(b), ink.light(0.5f).fade(b)}, {strip(b), ink.fade(0)});
        }
        Glow(light, point(1), 0.29f * size, ink);
        if (t > 0.43f) Ring(ground, foot, size * Ease((t - 0.43f) / 0.57f), 3 * f.zoom, ink);
    }

    void pin(Point foot, float t, float size, Ink ink)
    {
        const float u = f.reducedMotion ? 1 : Ease(Unit(t * 5));
        ink = ink.fade(Unit((1 - t) * 3));
        const auto tip = Raised(foot, (1 - u) * size);
        const auto head = Raised(tip + Point{size * 0.36f, 0}, size * 1.14f);
        Stroke(light, head, tip, 2.3f * f.zoom, ink);
        const auto cross = Point{size * 0.18f, size * 0.05f};
        Stroke(light, head - cross, head + cross, 3.8f * f.zoom, ink.light(0.55f));
        Glow(light, tip, size * 0.43f, ink.fade(1 - t));
        Ring(ground, foot, size * (0.88f - 0.31f * u), 2.8f * f.zoom, ink);
        for (int i = 0; i < 4; ++i) {
            auto d = Direction(kTurn * i / 4 + 0.76f);
            d.y *= 0.5f;
            Ray(ground, foot + d * (size * 0.38f), foot + d * size, 2.1f * f.zoom, ink);
        }
    }

    void march(Point foot, float t, float size, Ink ink)
    {
        // 前后两道鞋尖形箭纹，依次亮起并消散，不制造实际位移。
        for (int i = 0; i < 2; ++i) {
            const float u = (t - 0.21f * i) / (1.0f - 0.21f * i);
            if (u < 0) continue;
            const auto color = ink.fade(Unit(u * 8) * Unit((1 - u) * 3));
            const auto tip = foot + Point{0, size * (0.19f - 0.54f * i - (f.reducedMotion ? 0 : Ease(u) * 0.45f))};
            for (const float side : {-1.0f, 1.0f}) {
                const auto end = tip + Point{side * size * 0.79f, size * 0.40f};
                Stroke(ground, tip, end, 2.6f * f.zoom, color);
                Ray(ground, tip, end, 5.3f * f.zoom, color.fade(0.7f));
            }
        }
    }

    void armor(Point center, float t, float size, Ink ink)
    {
        const float open = f.reducedMotion ? 0.09f : Ease(Unit(t * 2.4f)) * 0.21f;
        ink = ink.fade(Unit(t * 8) * Unit((1 - t) * 3));
        for (float side : {-1.0f, 1.0f}) {
            const auto p = [&](float x, float y) { return center + Point{side * (x + open) * size, y * size}; };
            const std::array<Point, 6> shell {p(0, -0.53f), p(0.39f, -0.77f), p(0.82f, -0.35f),
                p(0.55f, -0.13f), p(0.39f, 0.52f), p(0.03f, 0.68f)};
            for (std::size_t i = 1; i < shell.size(); ++i)
                Stroke(light, shell[i - 1], shell[i], 1.7f * f.zoom, ink.light(0.46f).fade(0.69f));
            const auto crack = [&](float x, float y) { return p(0, y) + Point{x * size, 0}; };
            const std::array<Point, 5> seam {crack(0, -0.53f), crack(-0.12f, -0.12f), crack(0.11f, 0.03f),
                crack(-0.07f, 0.27f), crack(0.03f, 0.68f)};
            for (std::size_t i = 1; i < seam.size(); ++i)
                Stroke(light, seam[i - 1], seam[i], 2.4f * f.zoom, ink);
        }
        Glow(light, center, size * 0.61f, ink.fade(1 - t));
    }

    void fissure(Point foot, float t, float size, Ink ink, float direction)
    {
        const auto d = Direction(direction), side = Normal(d);
        const float reach = f.reducedMotion ? 1 : Ease(Unit(t * 2.6f));
        ink = ink.fade(Unit((1 - t) * 2.4f));
        for (const float sign : {-1.0f, 1.0f}) {
            auto prev = foot;
            for (int i = 1; i <= 7; ++i) {
                const auto n = static_cast<float>(i);
                const auto point = foot + (d * (n / 7) + side * (sign * (n * 0.027f + Phase(n * 0.62f) * 0.18f)))
                    * (size * reach);
                Stroke(veil, prev, point, 5.7f * f.zoom, Ink{0.12f, 0.06f, 0.02f, ink.a});
                Stroke(ground, prev, point, (3.6f - 0.34f * n) * f.zoom, ink.fade(1 - n * 0.085f));
                if (i % 2 == 0)
                    Ray(ground, point, point + (d * 0.16f + side * (sign * 0.21f)) * size, 2.2f * f.zoom, ink);
                prev = point;
            }
        }
    }

    void palm(Point center, float t, float size, Ink ink)
    {
        ink = ink.fade(Unit(t * 8) * Unit((1 - t) * 2));
        const float spread = size * (f.reducedMotion ? 0.80f : 0.31f + 0.67f * Ease(t));
        for (int i = 0; i < 24; ++i) {
            const auto a = Direction(kTurn * i / 24), b = Direction(kTurn * (i + 1) / 24);
            Stroke(light, center + a * spread, center + b * spread, size * 0.075f * (1 - t), ink);
        }
        Glow(light, center, size * 0.40f, ink.fade(0.68f));
        for (int i = -2; i <= 2; ++i) {
            const float x = static_cast<float>(i) * 0.10f;
            const auto p = center + Point{x, 0.01f} * size;
            Stroke(light, p, center + Point{x * 1.6f, -0.46f + (i == -2 ? 0.28f : std::abs(x) * 0.6f)} * size,
                2.3f * f.zoom, ink.fade(1 - t));
        }
    }

    void smoke(Point foot, float t, float size, int count, Ink ink)
    {
        // 低位烟缕在人物后方；不改人物透明度，不遮盖状态和生命。
        const float reach = f.reducedMotion ? 0.72f : Ease(Unit(t * 1.65f));
        for (int i = 0; i < count; ++i) {
            const float a = kTurn * i / count + (f.reducedMotion ? 0 : 1.2f * t);
            const float pulse = Unit(t * 6) * Unit((1 - t) * 2.3f);
            auto p = foot;
            for (int j = 1; j <= 9; ++j) {
                const float u = j / 9.0f;
                auto d = Direction(a + u * 1.21f);
                d.y *= 0.48f;
                const auto next = Raised(foot + d * (size * u * reach), size * u * 0.19f);
                const float width = size * (0.24f - 0.14f * u);
                const auto color = ink.fade(pulse * (1 - 0.56f * u));
                Stroke(veil, p, next, width, Ink{0.11f, 0.09f, 0.26f, color.a * 0.67f});
                Ray(wake, p, next + d * (size * 0.27f), width * 0.68f, color.fade(0.70f));
                p = next;
            }
        }
    }

    void knife(const Cue& cue, Point foot, float size, Ink ink)
    {
        const float u = static_cast<float>(f.time - cue.begin) / (f.recipe.impact - cue.begin);
        if (u >= 1) return;
        const auto origin = Raised(Foot(f.origin), 31 * f.zoom);
        const auto delta = Raised(foot, 25 * f.zoom) - origin;
        const auto head = origin + delta * u;
        const auto d = Direction(std::atan2(delta.screenY(), delta.x)), side = Normal(d);
        const float length = std::min(size, u * std::hypot(delta.x, delta.screenY()));
        const auto base = head - d * (length * 0.64f);
        Ray(light, head, origin + delta * std::max(0.0f, u - 0.57f), size * 0.085f, ink);
        for (const float sign : {-1.0f, 1.0f})
            light.tri({head, ink.light(1)}, {base, ink}, {base + side * (sign * length * 0.12f), ink.fade(0.45f)});
        Stroke(light, base, head - d * length, 2.4f * f.zoom, ink.light(0.65f));
    }

    void prayer(Point foot, float t, float size, int count, Ink ink)
    {
        const float open = f.reducedMotion ? 1 : Ease(Unit(t * 2.6f));
        ink = ink.fade(Unit(t * 5) * Unit((1 - t) * 3.8f));
        for (int i = 0; i < count; ++i) {
            const float spread = (static_cast<float>(i) + 0.5f) / count - 0.5f;
            const auto base = foot + Point{spread * size, 0};
            const auto tip = Raised(base, size * (1.92f - 1.35f * std::abs(spread)) * open);
            Ray(wake, base, tip, size * 0.23f, ink.fade(0.65f));
            const auto star = base + (tip - base) * (f.reducedMotion ? 0.72f : Phase(t * 0.85f + i * 0.38f));
            Glow(light, star, size * 0.11f, ink);
            for (const auto axis : {Point{0.16f, 0}, Point{0, 0.22f}})
                Stroke(light, star - axis * size, star + axis * size, 1.1f * f.zoom, ink.light(0.73f));
        }
    }

    void shadow(Point foot, float t, float size, Ink ink, bool bind)
    {
        const float close = f.reducedMotion ? 1 : Ease(Unit(t * 1.8f));
        ink = ink.fade(Unit(t * 5) * Unit((1 - t) * 2.6f));
        const float radius = size * (1.24f - (bind ? 0.54f : 0.43f) * close);
        Ring(ground, foot, radius, 2.6f * f.zoom, ink);
        for (int i = 0; i < 4; ++i) {
            const auto p = [&](float angle, float scale) {
                auto d = Direction(kTurn * i / 4 + angle);
                d.y *= 0.54f;
                return foot + d * (scale * radius);
            };
            if (!bind) {
                veil.tri({foot, {0.06f, 0.02f, 0.13f, ink.a * 0.78f}},
                    {p(0, 1.10f), ink.fade(0.05f)}, {p(kTurn / 4, 1.10f), ink.fade(0.05f)});
                for (const float sign : {-1.0f, 1.0f})
                    Stroke(ground, p(0, 0.32f), p(sign * 0.27f, 1.17f), 1.9f * f.zoom, ink);
            } else {
                const auto a = p(0, 1.25f), b = Raised(p(kTurn / 4, 0.43f), radius * 0.66f * close);
                Stroke(wake, a, b, 2.1f * f.zoom, ink);
                Glow(light, a, size * 0.18f, ink);
            }
        }
    }

    // 正面圆环用于胸口冲击，区别于投在地面的椭圆波纹。
    void halo(Point center, float t, float radius, int count, Ink ink)
    {
        for (int i = 0; i < std::min(count, 3); ++i) {
            const float wait = i * 0.21f;
            if (t < wait) continue;
            const float u = (t - wait) / (1 - wait);
            const float r = radius * (0.13f + 0.87f * Ease(u));
            const auto edge = ink.fade((1 - u) * (i ? 0.72f : 1));
            auto prev = Point{1, 0};
            for (int j = 1; j <= 32; ++j) {
                const auto next = Direction(j * kTurn / 32);
                const auto v = [&](Point d, bool outer) -> Vertex {
                    return {center + d * (outer ? r : r * (0.68f + 0.23f * u)), outer ? edge : edge.fade(0)};
                };
                light.band(v(prev, false), v(prev, true), v(next, false), v(next, true));
                prev = next;
            }
        }
    }

    void lance(Point foot, float t, float radius, Ink ink)
    {
        const float rise = Unit(2.25f * t), fall = Ease(Unit((t - 0.45f) * 6));
        const auto butt = Raised(foot, (0.31f + rise * 0.33f) * (1 - fall) * radius);
        const auto tip = Raised(butt, 1.46f * radius);
        const auto shaft = ink.fade(Unit(t * 5) * Unit((1 - t) * 5));
        Stroke(light, butt, tip, 2.1f * f.zoom, shaft);
        Ray(light, tip, Raised(tip, 0.43f * radius), radius * 0.11f, shaft.light(0.7f));
        if (t < 0.57f) return;
        const float u = (t - 0.57f) / 0.43f;
        // 地格的四个正交方向投影为两条相交的斜线。四面半盾是阵形，不代表额外受益者。
        for (float x : {-1.0f, 1.0f}) for (float y : {-0.5f, 0.5f}) {
            const auto p = foot + Point{x, y} * (radius * (0.25f + Ease(u) * 0.52f));
            Stroke(ground, foot, p, 1.9f * f.zoom, shaft.fade(0.76f));
            Shield(light, p, radius * 0.34f, u, ink, false);
        }
    }

    void fistWave(const Cue& cue, float radius, Ink ink)
    {
        const int hitAt = f.recipe.impact;
        const bool follow = f.time >= hitAt && (f.second.x != f.target.x || f.second.y != f.target.y);
        if (f.time >= hitAt && !follow) return;
        const float u = static_cast<float>(f.time - (follow ? hitAt : cue.begin))
            / (follow ? f.recipe.secondImpact - hitAt : hitAt - cue.begin);
        if (u >= 1) return;
        const auto from = Raised(Foot(follow ? f.target : f.origin), 28 * f.zoom);
        const auto delta = Foot(follow ? f.second : f.target) - Foot(follow ? f.target : f.origin);
        const auto head = from + delta * u;
        const auto dir = Direction(std::atan2(delta.y, delta.x));
        const auto side = Normal(dir);
        for (float n : {-1.0f, 0.0f, 1.0f}) {
            const auto stripe = head + side * (radius * 0.23f * n);
            Ray(light, stripe, stripe - dir * (radius * (n == 0 ? 2.6f : 1.7f)), radius * 0.17f, ink);
        }
        Glow(light, head, radius * 0.57f, ink);
    }

    void relief(Point center, float t, float radius, Ink ink, float impact)
    {
        const auto source = Raised(Foot(f.target), 34 * f.zoom);
        const auto delta = center - source;
        const float u = Unit(t / impact);
        const float heading = std::atan2(delta.screenY(), delta.x);
        const auto d = Direction(heading - (1 - u) * 1.58f);
        const auto side = Normal(d);
        const auto head = source + delta * u + side * (std::sin(0.5f * kTurn * u) * radius * 0.46f);
        const auto blade = ink.fade(Unit(t * 7) * Unit((1 - t) * 2));
        const auto tail = head - d * (radius * 0.75f);
        for (const float sign : {-1.0f, 1.0f})
            light.tri({head, blade.light(0.9f)}, {tail, blade.fade(0)},
                {tail + d * (0.31f * radius) + side * (0.11f * radius * sign), blade});
        Ray(light, head, tail - d * (radius * 0.63f), radius * 0.13f, blade);
    }

    void sever(Point center, float t, float radius, Ink ink)
    {
        const float u = Ease(Unit((t - 0.24f) * 1.45f));
        ink = ink.fade(Unit((1 - t) * 2.4f));
        for (float sign : {-1.0f, 1.0f}) {
            const auto crack = center + Point{sign, 0.64f} * (u * radius * 0.6f);
            const auto middle = crack + Point{0.22f * sign, -0.19f * (1 - u)} * radius;
            Stroke(light, crack, middle, f.zoom * 2.2f, ink.light(0.5f));
            Stroke(light, middle, crack + Point{sign, -0.4f * u} * radius, f.zoom * 2.2f, ink);
        }
    }

    void siphon(Point foot, float t, float radius, int count, Ink ink)
    {
        const auto start = Raised(Foot(f.target), 26 * f.zoom);
        const auto delta = Raised(foot, 31 * f.zoom) - start;
        const auto side = Normal(Direction(std::atan2(delta.screenY(), delta.x)));
        for (int i = 0; i < std::min(count, 4); ++i) {
            const auto p = [&](float u) {
                const float arc = 4 * u * (1 - u);
                return Raised(start + delta * u + side * (arc * (i - 1) * radius * 0.63f), arc * radius * 1.4f);
            };
            const auto head = p(t);
            Ray(light, head, p(std::max(0.0f, t - 0.35f)), radius * 0.32f, ink);
            Glow(light, head, radius * 0.54f, ink);
        }
    }

    void feather(Point foot, float t, float radius, int count, Ink ink, float impact)
    {
        const float u = Unit(t / impact), v = Unit((t - impact) / (1 - impact));
        ink = ink.fade(Unit(t * 6) * Unit((1 - t) * 3));
        for (int i = 0; i < count; ++i) {
            const float n = static_cast<float>(i) / count;
            const float angle = kTurn * (n + (f.reducedMotion ? 0 : t * 0.26f));
            const auto d = Direction(angle);
            const auto base = foot + Point{d.x, d.y * 0.5f} * (radius * (1.06f - 0.84f * Ease(u) + v * 0.32f));
            const auto center = Raised(base, radius * (0.1f + (0.85f + 0.35f * Phase(i * 0.74f)) * v));
            const auto tip = center + Point{d.x * 0.17f, -0.24f} * radius;
            Stroke(light, center, tip, 1.2f * f.zoom, ink.light(0.55f));
            for (float sign : {-1.0f, 1.0f}) {
                const auto edge = center + (tip - center) * 0.52f + Point{sign * radius * 0.06f, 0};
                light.tri({center, ink.fade(0.2f)}, {edge, ink}, {tip, ink.light(0.8f)});
            }
        }
    }

    void leaf(Point foot, float t, float radius, Ink ink, float impact)
    {
        const float u = Unit(t / impact), v = Unit((t - impact) / (1 - impact));
        const auto source = Raised(Foot(f.origin), 31 * f.zoom);
        const auto end = Raised(foot, 27 * f.zoom);
        const auto center = Raised(source + (end - source) * u, 3.2f * u * (1 - u) * radius);
        if (v > 0) {
            const float r = radius * (0.35f + 0.65f * Ease(Unit(v * 3.4f)));
            const auto edge = ink.fade(Unit((1 - v) * 3.5f));
            for (int i = 0; i < 12; ++i) {
                const auto point = [&](int j) { return center + Direction(kTurn * j / 12) * r; };
                light.tri({center, edge.fade(0.04f)}, {point(i), edge.fade(0.23f)}, {point(i + 1), edge.fade(0.13f)});
                Stroke(light, point(i), point(i + 1), f.zoom * 1.55f, edge);
            }
        }
        const float angle = (u - 1) * (f.reducedMotion ? 0.0f : kTurn) - 1.08f;
        const auto d = Direction(angle), side = Normal(d);
        const float size = radius * (0.32f + 0.2f * Ease(v));
        const auto a = center - d * size, b = center + d * size;
        const auto paper = ink.fade(Unit((1 - v) * 2.5f));
        for (float sign : {-1.0f, 1.0f}) {
            const auto edge = center + side * (sign * 0.45f * size);
            light.tri({a, paper}, {edge, paper.fade(sign < 0 ? 0.8f : 0.27f)}, {b, paper.light(0.6f)});
        }
        Stroke(light, a, b, f.zoom * 1.12f, paper.light(0.6f));
    }

    void orb(const Cue& cue, Point foot, float radius, Ink ink)
    {
        const float u = static_cast<float>(f.time - cue.begin) / (f.recipe.impact - cue.begin);
        if (u >= 1) return;
        const auto from = Raised(Foot(f.origin), 31 * f.zoom);
        const auto delta = Raised(foot, 25 * f.zoom) - from;
        const auto head = from + delta * u;
        Ray(light, head, from + delta * std::max(0.0f, u - 0.44f), radius * 0.56f, ink.fade(0.72f));
        Glow(light, head, radius * 1.6f, ink);
        Glow(light, head, radius * 0.84f, ink.light(0.8f));
        for (float n : {0.0f, 0.25f, 0.50f, 0.75f})
            Ray(light, head, head + Direction(n * kTurn) * (radius * 1.8f), radius * 0.22f, ink);
    }

    // 四系使用不同轮廓，洞察在低饱和度与弱动态模式下仍可凭形状辨认。
    void symbol(Point center, float r, int element, Ink ink)
    {
        const auto path = [&](std::initializer_list<Point> points) {
            auto previous = points.begin();
            for (auto next = previous + 1; next != points.end(); ++next) {
                Stroke(light, center + *previous * r, center + *next * r, std::max(1.2f, r * 0.21f), ink);
                previous = next;
            }
        };
        switch (element) {
        case 1:
            path({{-1, 0.7f}, {-0.2f, -0.83f}, {0.22f, -0.12f}, {0.46f, -0.48f}, {1, 0.7f}, {-1, 0.7f}});
            break;
        case 2:
            path({{0, -1}, {-0.64f, 0}, {-0.63f, 0.44f}, {0, 0.87f}, {0.63f, 0.44f}, {0.64f, 0}, {0, -1}});
            path({{-0.22f, 0.24f}, {0, 0.43f}, {0.23f, 0.24f}});
            break;
        case 3:
            path({{0, 0.94f}, {-0.75f, 0.38f}, {-0.59f, -0.53f}, {-0.17f, -0.08f},
                {0.13f, -1}, {0.74f, 0.05f}, {0.58f, 0.64f}, {0, 0.94f}});
            break;
        case 4:
            path({{-0.98f, -0.19f}, {0.39f, -0.19f}, {0.74f, -0.48f}, {0.5f, -0.8f}, {0.13f, -0.76f}});
            path({{-0.76f, 0.22f}, {0.69f, 0.22f}, {0.92f, 0.56f}, {0.56f, 0.81f}, {0.3f, 0.66f}});
            break;
        }
    }

    void prism(Point center, float t, float radius, Ink ink)
    {
        const float gather = Ease(Unit((t - 0.4f) * 3.2f));
        const float pulse = Unit(t * 6) * Unit((1 - t) * 5);
        for (int n = 1; n <= kResonanceSchoolCount; ++n) {
            const float angle = n * (kTurn / kResonanceSchoolCount) + (f.reducedMotion ? 0 : Ease(t) * 3.2f);
            const auto dir = Direction(angle);
            const bool chosen = f.variant.element == n;
            const auto hue = Color(kElementHue[n]).fade(ink.a * pulse * (chosen ? 1 : 1 - gather));
            const auto p = center + Point{dir.x, dir.y * 0.54f} * (radius * (1 - gather));
            const float size = radius * (0.23f + (chosen ? 0.24f * gather : 0));
            const auto top = p + Point{0, -size}, bottom = p + Point{0, size};
            for (float sign : {-1.0f, 1.0f}) {
                const auto facet = p + Point{sign * size * 0.67f, -0.1f * size};
                light.tri({top, hue.light(0.63f)}, {facet, hue.fade(0.87f)}, {bottom, hue.fade(0.15f)});
                Stroke(light, top, facet, 1.3f * f.zoom, hue);
                Stroke(light, bottom, facet, 1.1f * f.zoom, hue);
            }
            Glow(light, p, size * 1.75f, hue.fade(0.5f));
        }
    }

    void pillar(Point foot, float t, float radius, Ink ink, float impact)
    {
        const float u = Unit(t / impact), v = Unit((t - impact) / (1 - impact));
        const float size = radius * (0.65f + 0.35f * Ease(u));
        const float rise = radius * (f.reducedMotion ? 3.3f : 5.2f);
        const auto base = Raised(foot, rise * (1 - Ease(u)));
        const auto top = Raised(foot, rise * (1 - 0.3f * v));
        ink = ink.fade(Unit(t * 5) * Unit((1 - t) * 2.2f));
        // 宽光面在人物图层后，前层仅留细光点；友军不会被前景光柱遮掉。
        for (float sign : {-1.0f, 1.0f}) {
            const auto edge = Point{sign * size, 0};
            wake.band({base, ink.fade(0.83f)}, {base + edge, ink.fade(0)},
                {top, ink.fade(0.25f)}, {top + edge * 0.54f, ink.fade(0)});
            Stroke(wake, base + edge * 0.65f, top + edge * 0.36f, f.zoom * 1.6f, ink.fade(0.83f));
        }
        Ring(ground, foot, size, 3.2f * f.zoom, ink);
        if (v > 0) Glow(ground, foot, size * 1.4f, ink.fade(1 - v));
    }

    void mantle(Point foot, float t, float radius, Ink ink)
    {
        if (f.variant.form == 0) return;
        const auto center = Raised(foot, 28 * f.zoom);
        const bool ally = f.recipe.id == kReturnOriginTech;
        if (f.variant.form == 1 && ally) {
            slash(center, t, radius, 1, ink, -0.78f);
            return;
        }
        const float sweep = Ease(Unit(t * 2.2f));
        const float fade = Unit((1 - t) * 2.4f);
        if (f.variant.form == 1) {
            Point previous = center;
            for (int i = 0; i <= 24; ++i) {
                const float u = i / 24.0f;
                const float angle = 0.3f + u * (f.reducedMotion ? 4.4f : 4.4f * sweep);
                const auto d = Direction(angle);
                const auto p = center + Point{d.x * (0.57f + 0.61f * u), d.y * 0.32f + 0.66f - 1.5f * u} * radius;
                if (i) Ray(light, p, previous, radius * (0.31f - 0.24f * u), ink.fade(fade * (1 - 0.39f * u)));
                previous = p;
            }
        } else {
            const float aperture = 1.33f - 0.58f * sweep;
            for (int i = 0; i < 2; ++i) {
                const auto p = Raised(foot, (i ? 20.0f : 35.0f) * f.zoom);
                Ring(light, p, aperture * radius * (i ? 0.86f : 1), radius * 0.10f, ink.fade(fade));
            }
        }
    }

    void dissolve(Point foot, float t, float radius, int count, Ink ink)
    {
        for (int i = 0; i < count; ++i) {
            const auto d = Direction(kTurn * i / count);
            const auto p = foot + Point{d.x, d.y * 0.5f} * radius * (0.74f + 0.5f * t);
            const auto q = Raised(p, radius * t * (0.42f + 0.84f * Phase(i * 0.39f)));
            Ray(light, q, p, radius * 0.13f, ink.fade(1 - t));
            Glow(light, q, radius * 0.18f, ink.fade(1 - t));
        }
    }

    void scatter(Point foot, float t, float radius, int count, Ink ink)
    {
        const auto delta = foot - Foot(f.origin);
        const auto side = Normal(Direction(std::atan2(delta.y, delta.x)));
        for (int i = 0; i < count; ++i) {
            const float u = Unit(t - 0.22f * (1 - t) * Phase(i * 0.62f));
            const auto head = Foot(f.origin) + delta * u + side * (radius * 4 * u * (1 - u) * (2 * Phase(i * 0.57f) - 1));
            Ray(ground, head, head - delta * std::min(u, 0.26f), radius * 0.27f, ink);
            Glow(ground, head, radius * 0.43f, ink);
        }
    }

    void lens(Point center, float t, float radius, Ink ink, float impact)
    {
        const float sweep = Unit(t / impact);
        const bool reveal = t >= impact && f.variant.affinity > 0;
        const bool neutral = f.variant.affinity == 15;
        const float fade = Unit(t * 9) * Unit((1 - t) * 5);
        center = Raised(center, 28 * f.zoom);
        const auto glass = center + Point{radius * (f.reducedMotion ? 0 : 1.43f * sweep - 0.75f), 0};
        const float r = radius * 0.39f;
        for (int i = 0; i < 24; ++i) {
            const auto a = glass + Direction(kTurn * i / 24) * r;
            const auto b = glass + Direction(kTurn * (i + 1) / 24) * r;
            Stroke(light, a, b, 2.1f * f.zoom, ink.fade(fade));
        }
        Stroke(light, glass + Point{0.72f, 0.72f} * r, glass + Point{1.62f, 1.62f} * r,
            3.3f * f.zoom, ink.fade(fade));
        for (int bit = 0; bit < 4; ++bit) {
            const auto p = center + Point{(bit - 1.5f) * radius * 0.60f, 0};
            const bool locked = reveal && (f.variant.affinity & (1 << bit));
            const auto hue = Color(neutral && reveal ? kElementHue[0] : kElementHue[bit + 1]);
            symbol(p, radius * 0.192f, bit + 1, hue.fade(fade * (!reveal || locked ? 1 : 0.18f)));
            if (locked && !neutral) {
                Stroke(light, p + Point{-0.21f, 0.32f} * radius, p + Point{0.21f, 0.32f} * radius,
                    1.8f * f.zoom, hue.fade(fade));
                Glow(light, p, radius * 0.32f, hue.fade(fade * 0.5f));
            }
        }
    }

    void exposure(Point center, float t, float radius, Ink ink)
    {
        for (int i = 0; i < 2; ++i) {
            const auto tip = center + Point{0, radius * (0.24f + 0.7f * i + 0.52f * Ease(t))};
            for (float sign : {-1.0f, 1.0f}) Stroke(light, tip,
                tip + Point{sign * 0.43f, -0.38f} * radius, f.zoom * 2.3f, ink.fade(Unit((1 - t) * 3)));
        }
    }

    void warningEdge(float t, float width, Ink ink)
    {
        const auto& edges = f.variant.boundary;
        const float end = (f.reducedMotion ? 1 : Ease(Unit(t * 1.8f))) * static_cast<float>(edges.size());
        for (std::size_t i = 0; i < edges.size() && static_cast<float>(i) < end; ++i) {
            const float u = Unit(end - static_cast<float>(i));
            const auto a = Foot(edges[i][0]);
            const auto b = a + (Foot(edges[i][1]) - a) * u;
            Stroke(ground, a, b, std::clamp(width, 1.5f, 4.0f), ink.fade(Unit((1 - t) * 3)));
            if (!f.reducedMotion && u < 1) Glow(ground, b, 5.0f * f.zoom, ink);
        }
    }

    void twinShield(Point foot, float t, float radius, Ink ink)
    {
        const auto p = Raised(foot, (48.0f + 7.0f * Ease(t)) * f.zoom);
        for (float sign : {-1.0f, 1.0f}) {
            const auto hue = sign < 0 ? ink : Color(0xffffd47bu).fade(ink.a);
            Shield(light, p + Point{sign * radius * 0.6f, 0}, radius * 0.82f, t, hue, false);
        }
    }

    void shade(float t, Ink ink)
    {
        const float l = static_cast<float>(f.left), r = static_cast<float>(f.right);
        const float top = static_cast<float>(f.top), b = static_cast<float>(f.bottom);
        ink = ink.fade(Unit(t * 10) * Unit((1 - t) * 6));
        const std::array<Point, 4> corners {{{l, top}, {r, top}, {r, b}, {l, b}}};
        const Vertex center {{(l + r) * 0.5f, (top + b) * 0.5f}, ink.fade(0.58f)};
        for (std::size_t i = 0; i < corners.size(); ++i)
            veil.tri(center, {corners[i], ink}, {corners[(i + 1) % corners.size()], ink});
    }

    void paint(const Cue& cue)
    {
        if (f.time < cue.begin || f.time >= cue.end) return;
        if (cue.trigger == Trigger::Hit && (!f.hit || (cue.anchor == Anchor::Target && !f.primaryHit))) return;
        if (cue.trigger == Trigger::SecondHit && !f.secondHit) return;
        if ((cue.trigger == Trigger::Interrupt || cue.shape == Shape::Shatter) && !(f.hit && f.interrupted)) return;
        const float t = static_cast<float>(f.time - cue.begin) / static_cast<float>(cue.end - cue.begin);
        const float radius = cue.size * f.zoom;
        auto hue = cue.color;
        if (f.variant.element >= 1 && f.variant.element <= kResonanceSchoolCount)
            hue = (hue & 0xff000000u) | (kElementHue[f.variant.element] & 0x00ffffffu);
        else if (f.variant.form >= 1 && f.variant.form <= 2)
            hue = (hue & 0xff000000u) | (kFormHue[f.variant.form] & 0x00ffffffu);
        const auto ink = Color(cue.shape == Shape::Veil ? cue.color : hue).fade(f.reducedMotion ? 0.60f : 1);
        const int count = std::clamp(f.reducedMotion ? (cue.count + 1) / 2 : cue.count, 1, 32);
        const int targets = static_cast<int>(std::min<std::size_t>(f.targets.size(), kBattleSlots));
        const float angle = cue.angle * (kTurn / 360);
        if (cue.shape == Shape::Veil) { shade(t, ink); return; }
        if (cue.shape == Shape::Volley) { volley(cue, targets, count, ink); return; }
        const int instances = cue.anchor == Anchor::Group ? targets : cue.anchor == Anchor::Allies
            ? static_cast<int>(std::min<std::size_t>(f.allies.size(), kBattleSlots))
            : cue.anchor == Anchor::Triggers ? static_cast<int>(std::min<std::size_t>(f.triggers.size(), kBattleSlots)) : 1;
        for (int i = 0; i < instances; ++i) {
            if (cue.anchor == Anchor::Group && cue.trigger == Trigger::Hit && f.missed.test(static_cast<std::size_t>(i))) continue;
            const auto foot = Foot(cue.anchor == Anchor::Group ? f.targets[static_cast<std::size_t>(i)]
                : cue.anchor == Anchor::Triggers ? f.triggers[static_cast<std::size_t>(i)]
                : cue.anchor == Anchor::Allies ? f.allies[static_cast<std::size_t>(i)] : cue.anchor == Anchor::Second ? f.second
                : cue.anchor == Anchor::Actor ? f.actor : cue.anchor == Anchor::Origin ? f.origin : f.target);
            const auto center = Raised(foot, 28 * f.zoom);
            const auto aim = cue.anchor == Anchor::Group || cue.anchor == Anchor::Second || cue.anchor == Anchor::Triggers
                ? foot : Foot(f.target);
            const auto direction = std::atan2(aim.y - f.origin.y, aim.x - f.origin.x);
            const float impact = static_cast<float>(f.recipe.impact - cue.begin) / (cue.end - cue.begin);
            switch (cue.shape) {
            case Shape::Charge: charge(foot, t, radius, count, ink, angle); break;
            case Shape::Slash: slash(center, t, radius, count, ink, direction + angle); break;
            case Shape::Trail: trail(center, t, radius, count, ink, direction + angle); break;
            case Shape::Shatter: shatter(center, t, radius, count, ink, angle); break;
            case Shape::Burst: burst(center, t, radius, count, ink, angle); break;
            case Shape::Banner: banner(foot, t, radius, ink); break;
            case Shape::Crest: crest(foot, t, radius, ink); break;
            case Shape::Wind: wind(foot, t, radius, ink); break;
            case Shape::Pin: pin(foot, t, radius, ink); break;
            case Shape::March: march(foot, t, radius, ink); break;
            case Shape::Shield: Shield(light, foot, radius, t, ink, false); break;
            case Shape::Armor: armor(center, t, radius, ink); break;
            case Shape::Fissure: fissure(foot, t, radius, ink, direction); break;
            case Shape::Palm: palm(center, t, radius, ink); break;
            case Shape::Smoke: smoke(foot, t, radius, count, ink); break;
            case Shape::Knife: knife(cue, foot, radius, ink); break;
            case Shape::Prayer: prayer(foot, t, radius, count, ink); break;
            case Shape::Sigil: shadow(foot, t, radius, ink, false); break;
            case Shape::Bind: shadow(foot, t, radius, ink, true); break;
            case Shape::Lance: lance(foot, t, radius, ink); break;
            case Shape::FistWave: fistWave(cue, radius, ink); break;
            case Shape::Relief: relief(center, t, radius, ink, impact); break;
            case Shape::Sever: sever(center, t, radius, ink); break;
            case Shape::Siphon: siphon(foot, t, radius, count, ink); break;
            case Shape::Feather: feather(foot, t, radius, count, ink, impact); break;
            case Shape::Leaf: leaf(foot, t, radius, ink, impact); break;
            case Shape::Orb: orb(cue, foot, radius, ink); break;
            case Shape::Halo: halo(center, t, radius, count, ink); break;
            case Shape::Prism: prism(center, t, radius, ink); break;
            case Shape::Pillar: pillar(foot, t, radius, ink, impact); break;
            case Shape::Mantle: mantle(foot, t, radius, ink); break;
            case Shape::Dissolve: dissolve(foot, t, radius, count, ink); break;
            case Shape::Scatter: scatter(foot, t, radius, count, ink); break;
            case Shape::Lens: lens(center, t, radius, ink, impact); break;
            case Shape::Exposure: exposure(center, t, radius, ink); break;
            case Shape::WarningEdge: warningEdge(t, radius, ink); break;
            case Shape::TwinShield: twinShield(foot, t, radius, ink); break;
            case Shape::Ripple:
                for (int j = 0; j < std::min(count, 3); ++j) {
                    const float delay = static_cast<float>(j) * 0.32f;
                    if (t < delay) continue;
                    const auto u = (t - delay) / (1 - delay);
                    Ring(ground, foot, radius * (0.16f + 0.84f * Ease(u)),
                        radius * (0.15f - 0.10f * u), ink.fade((1 - u) * (j ? 0.67f : 1)));
                }
                break;
            case Shape::Veil:
            case Shape::Volley: break;
            }
        }
    }
};

} // namespace

void DrawEffects(const EffectFrame& frame)
{
    if (frame.right <= frame.left || frame.bottom <= frame.top || !(frame.zoom > 0) || !std::isfinite(frame.zoom)) return;
    Painter painter {frame};
    for (const auto& cue : frame.recipe.cues) painter.paint(cue);
    painter.veil.submit(frame);
    painter.ground.submit(frame);
    painter.wake.submit(frame);
    painter.light.submit(frame);
}

void DrawLeafBreak(ViewPoint feet, int elapsed, int left, int top, int right, int bottom, float zoom, bool reduced)
{
    if (elapsed < 0 || elapsed >= 390 || right <= left || bottom <= top || !(zoom > 0)) return;
    static const Recipe flash {};
    const EffectFrame frame {flash, elapsed, left, top, right, bottom, zoom, reduced, true, false, feet, feet, feet, {}};
    Mesh mesh {13, 360, {}};
    const float t = elapsed / 390.0f, r = 33 * zoom;
    const auto center = Raised(Foot(feet), 27 * zoom);
    const auto ink = Color(0xffc7f7eau).fade((1 - t) * (reduced ? 0.62f : 1));
    for (int i = 0; i < 12; ++i) {
        const auto d = Direction(kTurn * (i + 0.5f) / 12);
        const auto offset = d * (Ease(t) * r * (reduced ? 0.15f : 0.48f + 0.37f * Phase(i * 0.62f)));
        const auto a = center + offset + Direction(kTurn * i / 12) * r;
        const auto b = center + offset + Direction(kTurn * (i + 1) / 12) * r;
        const auto c = center + offset + d * (r * (0.24f + Phase(i * 0.35f) * 0.52f));
        mesh.tri({a, ink.fade(0.56f)}, {b, ink.fade(0.31f)}, {c, ink.fade(0.05f)});
        Stroke(mesh, a, b, 1.8f * zoom, ink);
        Stroke(mesh, a, c, 1.2f * zoom, ink.fade(0.7f));
    }
    mesh.submit(frame);
}

void DrawOathFlash(ViewPoint feet, int elapsed, int left, int top, int right, int bottom, float zoom, bool reduced)
{
    if (elapsed < 0 || elapsed >= 320 || right <= left || bottom <= top || !(zoom > 0)) return;
    static const Recipe flash {};
    const EffectFrame frame {flash, elapsed, left, top, right, bottom, zoom, reduced, true, false, feet, feet, feet, {}};
    Mesh mesh {13, 480, {}};
    Shield(mesh, Foot(feet), zoom * 32, elapsed / 320.0f,
        Color(0xff90e5ffu).fade(reduced ? 0.65f : 1.0f), !reduced);
    mesh.submit(frame);
}

} // namespace cg::tactical::craft

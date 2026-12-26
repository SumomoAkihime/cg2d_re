#include "cg/tactical/CraftPresentation.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace cg::tactical::craft {
namespace {

float Blend(int time, int from, int to)
{
    const float t = std::clamp(static_cast<float>(time - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

template<class T>
std::size_t Segment(const std::vector<T>& keys, int time)
{
    // 两端关键帧在加载时检查；即使跳帧也直接定位，绝不按帧累加位移。
    const auto next = std::ranges::upper_bound(keys, time, {}, &T::at);
    return static_cast<std::size_t>(std::clamp<int>(static_cast<int>(next - keys.begin()) - 1,
        0, static_cast<int>(keys.size()) - 2));
}

ViewPoint Mix(ViewPoint a, ViewPoint b, float t)
{
    return {std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t)};
}

} // namespace

ArcSample VolleyArc(const Cue& cue, int arrow, float fraction, bool reducedMotion)
{
    const float n = static_cast<float>(arrow);
    const auto fract = [](float x) { return x - std::floor(x); };
    const float height = cue.size * (0.84f + 0.30f * fract(n * 0.38f)) * (reducedMotion ? 0.40f : 1.0f);
    const float factor = 4.0f * fraction * (1.0f - fraction);
    const float angle = cue.angle * (std::numbers::pi_v<float> / 180.0f);
    return {height * (0.15f * std::cos(angle) + 0.38f * (fract(0.73f * n) - 0.5f)) * factor,
        height * factor};
}

bool Triggered(const Playback& track, Trigger trigger)
{
    if (trigger == Trigger::SecondHit) return track.secondHit;
    if (trigger == Trigger::Hit && (track.tech == kGaleSlashTech || track.tech == kPiercingFistTech)) return track.primaryHit;
    return trigger == Trigger::Always || (track.hit && (trigger == Trigger::Hit || track.interrupted));
}

// 实战由物理轨道给出接触时刻。只拉伸起手，余效以正常演出速率采样。
int ActionTime(const Playback& track, int elapsed, float rate)
{
    if (elapsed < track.start) return -1;
    if (elapsed < track.contact)
        return static_cast<int>(static_cast<std::int64_t>(elapsed - track.start) * track.recipe->impact
            / (track.contact - track.start));
    if (track.secondContact > track.contact) {
        if (elapsed < track.secondContact)
            return track.recipe->impact + (elapsed - track.contact) * (track.recipe->secondImpact - track.recipe->impact)
                / (track.secondContact - track.contact);
        return track.recipe->secondImpact + static_cast<int>((elapsed - track.secondContact) / rate);
    }
    return track.recipe->impact + static_cast<int>((elapsed - track.contact) / rate);
}

int CueTime(const Playback& track, int at, float rate)
{
    if (at < track.recipe->impact)
        return track.start + static_cast<int>(static_cast<std::int64_t>(at) * (track.contact - track.start)
            / track.recipe->impact);
    if (track.secondContact > track.contact) {
        if (at < track.recipe->secondImpact)
            return track.contact + (at - track.recipe->impact) * (track.secondContact - track.contact)
                / (track.recipe->secondImpact - track.recipe->impact);
        return track.secondContact + static_cast<int>(std::ceil((at - track.recipe->secondImpact) * rate));
    }
    return track.contact + static_cast<int>(std::ceil((at - track.recipe->impact) * rate));
}

MotionSample SampleMotion(const Playback& track, int time)
{
    const auto& keys = track.recipe->motion;
    const auto index = Segment(keys, time);
    const auto& from = keys[index];
    const auto& to = keys[index + 1];
    const float t = Blend(time, from.at, to.at);
    const auto aim = track.recipe->secondImpact > 0
        ? Mix(track.aim, track.second, Blend(time, track.recipe->impact, track.recipe->secondImpact)) : track.aim;
    auto point = Mix(track.origin, aim, std::lerp(from.forward, to.forward, t));
    const float dx = aim.x - track.origin.x;
    const float dy = aim.y - track.origin.y;
    const float sideways = 40.0f * std::lerp(from.side, to.side, t) / std::max(1.0f, std::hypot(dx, dy));
    point.x -= dy * sideways;
    point.y += dx * sideways - std::lerp(from.lift, to.lift, t);
    // 同一动作的多个轨迹拐点共用一个姿势起点，避免每个拐点都重播首帧。
    auto first = index, last = index + 1;
    while (first && keys[first - 1].pose == from.pose) --first;
    while (last + 1 < keys.size() && keys[last].pose == from.pose) ++last;
    return {point, from.pose, keys[first].at, keys[last].at};
}

CameraSample SampleCamera(const Playback& track, ViewPoint actor, float normalZoom,
    int width, int height, bool reducedMotion)
{
    // 示警的取景由被冻结的落区决定，准备者可能远在画面以外。
    const bool warning = track.tech == kEarlyWarningTech && !track.variant.boundary.empty();
    auto low = warning ? track.variant.boundary.front()[0] : track.aim, high = low;
    const auto include = [&](ViewPoint p) {
        low.x = std::min(low.x, p.x);
        low.y = std::min(low.y, p.y);
        high.x = std::max(high.x, p.x);
        high.y = std::max(high.y, p.y);
    };
    for (const auto& edge : track.variant.boundary) { include(edge[0]); include(edge[1]); }
    for (const auto point : track.targets) include(point);
    for (const auto point : track.allies) include(point);
    for (const auto point : track.triggers) include(point);
    if (track.tech == kPiercingFistTech && track.secondContact > 0) include(track.second);
    if (reducedMotion || track.tech == kOathGuardTech || track.tech == kSacredSwapTech || track.tech == kPiercingFistTech) include(track.origin);
    const auto group = Mix(low, high, 0.5f);
    const float fit = std::min(std::max(1, width - 150) / (high.x - low.x + 108.0f),
        std::max(1, height - 60) / (high.y - low.y + 165.0f));
    if (reducedMotion) return {group, std::clamp(fit, 0.20f, normalZoom), 0.0f};
    const auto shot = [&](const Shot& key) -> CameraSample {
        const float zoom = std::clamp(key.zoom * normalZoom, 0.20f, 3.5f);
        switch (key.anchor) {
        case Anchor::Allies:
            if (warning && !track.allies.empty()) {
                auto lo = track.allies.front(), hi = lo;
                for (const auto p : track.allies) {
                    lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y);
                    hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y);
                }
                const float cover = std::min(std::max(1, width - 150) / (hi.x - lo.x + 108.0f),
                    std::max(1, height - 60) / (hi.y - lo.y + 175.0f));
                return {Mix(lo, hi, 0.5f), std::clamp(cover, 0.20f, zoom), key.shake};
            }
            [[fallthrough]];
        case Anchor::Group: return {group, std::clamp(fit, 0.20f, zoom), key.shake};
        case Anchor::Flight: {
            // 首箭和机位使用相同的发射高度、离地弧线及横偏；落地前转成群体构图。
            for (const auto& cue : track.recipe->cues) {
                if ((cue.shape != Shape::Volley && cue.shape != Shape::Knife && cue.shape != Shape::Orb)
                    || key.at < cue.begin || key.at > track.recipe->impact) continue;
                const float t = std::clamp(static_cast<float>(track.time - cue.begin)
                    / (track.recipe->impact - cue.begin), 0.0f, 1.0f);
                auto focus = Mix(track.origin, track.targets.empty() ? track.aim : track.targets.front(), t);
                if (cue.shape == Shape::Knife || cue.shape == Shape::Orb) {
                    focus.y -= 0.866025404f * std::lerp(31.0f, 25.0f, t);
                    return {focus, zoom, key.shake};
                }
                const auto arc = VolleyArc(cue, 0, t, false);
                focus.x += arc.lateral;
                focus.y -= 0.866025404f * (33.0f * (1.0f - t) + arc.height);
                return {focus, zoom, key.shake};
            }
            return {group, std::clamp(fit, 0.20f, zoom), 0};
        }
        case Anchor::Actor:
            if (track.tech == kGaleSlashTech && key.at > track.recipe->impact && !track.allies.empty())
                return {group, std::clamp(fit, 0.20f, zoom), key.shake};
            return {actor, zoom, key.shake};
        case Anchor::Second: return {track.second, zoom, key.shake};
        case Anchor::Target:
            if (track.tech == kBladeStormTech && key.at >= track.recipe->impact)
                return {group, std::clamp(fit, 0.20f, zoom), key.shake};
            return {track.aim, zoom, key.shake};
        default: return {track.origin, zoom, key.shake};
        }
    };
    const auto& keys = track.recipe->shots;
    const auto index = Segment(keys, track.time);
    const auto a = shot(keys[index]), b = shot(keys[index + 1]);
    const float t = Blend(track.time, keys[index].at, keys[index + 1].at);
    const bool landed = track.tech != kGaleSlashTech && track.tech != kPiercingFistTech ? track.hit
        : track.recipe->secondImpact && track.time >= track.recipe->secondImpact ? track.secondHit : track.primaryHit;
    return {Mix(a.focus, b.focus, t), std::lerp(a.zoom, b.zoom, t),
        landed && track.time >= track.recipe->impact ? std::lerp(a.shake, b.shake, t) : 0.0f};
}

} // namespace cg::tactical::craft

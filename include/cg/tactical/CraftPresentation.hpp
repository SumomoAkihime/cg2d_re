#pragma once

#include "cg/tactical/TacticalBattleView.hpp"

#include <array>
#include <bitset>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cg::tactical::craft {

enum class Shape { Charge, Slash, Trail, Shatter, Volley, Ripple, Burst, Veil, Banner, Crest, Wind,
    Pin, March, Shield, Armor, Fissure, Palm, Smoke, Knife, Prayer, Sigil, Bind,
    Lance, FistWave, Relief, Sever, Siphon, Feather, Leaf, Orb, Halo,
    Prism, Pillar, Mantle, Dissolve, Scatter, Lens, Exposure, WarningEdge, TwinShield };
enum class Anchor { Origin, Actor, Target, Group, Flight, Second, Allies, Triggers };
enum class Trigger { Always, Hit, Interrupt, SecondHit };
enum class Pose { Idle, Ready, Rush, Strike, Shoot, Cast, Guard };

struct Motion {
    int at;
    float forward, side, lift; // 目的方向插值、横向格、离地像素
    Pose pose;
};
struct Shot {
    int at;
    Anchor anchor;
    float zoom, shake;
};
struct Cue {
    Shape shape;
    Anchor anchor;
    Trigger trigger;
    int begin, end, count;
    float size, angle;
    std::uint32_t color; // AARRGGBB
};
struct Sound {
    int at, id;
    Anchor anchor;
    Trigger trigger;
};
struct Recipe {
    int id = 0, duration = 0, impact = 0, titleBegin = 0, titleEnd = 0;
    std::wstring label;
    std::vector<Motion> motion;
    std::vector<Shot> shots;
    std::vector<Cue> cues;
    std::vector<Sound> sounds;
    int secondImpact = 0;
};

// 地、水、火、风、时、空、幻按协议序号取同一套颜色，选区、元素符号及实际落点共用。
inline constexpr int kResonanceSchoolCount = 7;
inline constexpr std::array<std::uint32_t, kResonanceSchoolCount + 1> kElementHue {
    0xfff0f4ffu, 0xffecb455u, 0xff69c7ffu, 0xffff7052u, 0xff7de893u,
    0xffae88ffu, 0xff59f1dfu, 0xffff89cdu};
inline constexpr std::array<std::uint32_t, 3> kFormHue {0xfff0f4ffu, 0xffff604au, 0xff62e5d9u};
using WarningEdge = std::array<ViewPoint, 2>;
struct Variant {
    int element = 0, form = 0, affinity = 0;
    std::vector<WarningEdge> boundary;
};

// 屏幕坐标为角色脚底；投影和轨道取样由战斗视图统一完成。
struct EffectFrame {
    const Recipe& recipe;
    int time;
    int left, top, right, bottom;
    float zoom;
    bool reducedMotion, hit, interrupted;
    ViewPoint origin, actor, target;
    std::vector<ViewPoint> targets;
    ViewPoint second {};
    std::vector<ViewPoint> allies;
    std::bitset<kBattleSlots> missed; // 下标对应投影落点，未命中仍有飞行轨迹。
    bool primaryHit = true, secondHit = false, groundVolley = false;
    std::vector<ViewPoint> triggers;
    Variant variant;
};

struct Impact {
    std::size_t contact;
    int hpAfter, change;
};

inline constexpr int kBloodCostAt = 200, kSoulDrainAt = 1160, kFistSecondAt = 868;

struct Playback {
    const Recipe* recipe = nullptr;
    std::uint64_t lease = 0, wave = 0, revision = 0, sequence = 0;
    int actor = -1, target = -1, start = 0, contact = 0, time = -1;
    float clock = 0.0f;
    bool hit = false, interrupted = false;
    ViewPoint origin, aim;
    std::vector<ViewPoint> targets;
    int tech = 0, secondContact = 0, supportAt = -1, costAt = -1, revivalCell = -1;
    bool primaryHit = true, secondHit = false;
    ViewPoint second {};
    std::vector<ViewPoint> allies;
    std::bitset<kBattleSlots> missed;
    std::vector<Impact> impacts; // 只读服务端分段结果；并不修改战斗快照。
    std::vector<ViewPoint> triggers;
    std::vector<int> triggerUnits;
    Variant variant;
};

struct MotionSample {
    ViewPoint point;
    Pose pose;
    int begin, end;
};
struct CameraSample {
    ViewPoint focus;
    float zoom, shake;
};
struct ArcSample {
    float lateral, height;
};

ArcSample VolleyArc(const Cue& cue, int arrow, float fraction, bool reducedMotion);
MotionSample SampleMotion(const Playback& track, int time);
CameraSample SampleCamera(const Playback& track, ViewPoint actor, float normalZoom,
    int width, int height, bool reducedMotion);
bool Triggered(const Playback& track, Trigger trigger);
int ActionTime(const Playback& track, int elapsed, float rate);
int CueTime(const Playback& track, int at, float rate);

const Recipe* Find(int id);
const Recipe& FindJob(int tech, bool followup);
std::wstring_view Label(int id);
bool CanPreview(session::ClientSession& session, int id);
bool Preview(session::ClientSession& session, int id);
void DrawEffects(const EffectFrame& frame);
void DrawLeafBreak(ViewPoint feet, int elapsed, int left, int top, int right, int bottom, float zoom, bool reduced);
void DrawOathFlash(ViewPoint feet, int elapsed, int left, int top, int right, int bottom, float zoom, bool reduced);

} // namespace cg::tactical::craft

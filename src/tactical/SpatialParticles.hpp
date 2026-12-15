#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cg::tactical::spatial::particles {

using Vec = std::array<float,3>;
using Color = std::array<float,4>;

enum class CurveKind : std::uint8_t { Position, Rotation, Scale, Orbit };
struct VectorKey {
    std::uint32_t flags = 0, at = 0;
    Vec low {}, high {};
};
struct ColorKey {
    std::uint32_t at = 0;
    std::uint16_t spread = 0;
    Color value {};
};
struct Connection {
    std::uint8_t kind = 0, target = 0, repeats = 0, count = 0, trigger = 0, anchor = 0;
    float start = 0, period = 0, variance = 0, initialClock = 0;
};
struct Node {
    bool enabled = false, drawable = false, screenTexture = false;
    std::uint8_t geometry = 0, mode = 0;
    std::uint16_t material = 0, uvMode = 0;
    std::uint32_t flags = 0, flags100 = 0;
    int model = -1;
    std::wstring texture;
    std::array<float,6> corners {};
    std::array<float,4> uv {};
    std::array<std::vector<VectorKey>,4> curves;
    std::array<std::vector<ColorKey>,2> colors;
    std::array<Connection,8> connections {};
    Vec rotation {}, noiseAmplitude {}, noiseLow {}, noiseHigh {};
    std::array<std::uint16_t,3> noisePhase {};
    float lifetime = 0, gravity = 0, bounce = 0, velocityLow = 0, velocityHigh = 0, trailDuration = 0;
    std::array<float,2> uvSpeed {};
    std::uint32_t uvPeriod = 0;
    std::uint8_t lastUvFrame = 0, resetUvFrame = 0;
    std::uint16_t sound = 0;
};
struct Effect {
    std::string name;
    std::uint16_t flags = 0;
    std::array<int,2> children {-1,-1};
    std::array<Node,16> nodes;
};
struct Library {
    std::vector<Effect> effects;
    std::vector<std::string> missing;
};

// 原EF与模型名表集中读取，路径、节点、连接、曲线及所有实际数值均有界。
Library Load(const std::filesystem::path& path, std::size_t modelCount);

struct Context {
    std::vector<Vec> targets;
    std::size_t selected = 0;
    Vec fallbackTarget {};
    float bodyHeight = 1.5f;
    float rootHeight = 0;
    float finishAt = -1;
    float flightDuration = 0;
    bool operator==(const Context&) const = default;
};
struct TrailPoint {
    Vec left {}, right {};
    Color color {};
    float age = 0;
};
struct Pose {
    const Node* node = nullptr;
    Vec position {}, parentPosition {}, scale {}, rotation {}, motion {};
    Color color {}, secondary {};
    std::array<float,2> uvOffset {};
    float age = 0;
    std::uint8_t randomByte = 0;
    std::span<const Vec> ribbonNoise;
    bool hasParent = false, active = false;
    std::span<const TrailPoint> trail;
};
struct SoundEvent {
    std::uint16_t sound = 0;
    float at = 0;
    Vec position {};
    bool screen = false;
};

Vec TransformPoint(const Pose& pose, Vec point);
Vec TransformNormal(const Pose& pose, Vec normal);

// 状态由本次动作持有，同一时刻的前后层读取同一快照，回退时钟按相同种子重建。
class Scene {
public:
    Scene(const Library& library, int effect, Context context, std::uint32_t seed);
    ~Scene();
    Scene(Scene&&) noexcept;
    Scene& operator=(Scene&&) noexcept;
    const std::vector<Pose>& Sample(double milliseconds);
    const std::vector<SoundEvent>& Sounds() const;
    std::optional<Vec> FlightFocus() const;
private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace cg::tactical::spatial::particles

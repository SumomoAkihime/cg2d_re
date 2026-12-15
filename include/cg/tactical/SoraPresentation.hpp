#pragma once

#include "cg/render/PngImage.hpp"
#include <array>
#include <cstdint>
#include <string>
#include <memory>
#include <optional>
#include <vector>

namespace cg::tactical::sora {

// ARCANEFX02：以下身份只决定本地表现；资格、命中和结果仍来自同一行动。
enum class Anchor : std::uint8_t { Target, Projectile, Caster, Location, Area, Screen, Center, Recipients };
enum class Scope : std::uint8_t { Target, Action, Area };
enum class Layer : std::uint8_t { Ground, Behind, Front, Screen };
enum class Presentation : std::uint8_t { Target, Projectile, Area, Global };
class NativePlayback;
struct NativeRecipient {
    int unit = -1;
    std::array<float,2> point {};
};
struct NativeInput {
    std::array<float,2> origin {}, fallbackTarget {};
    std::vector<NativeRecipient> targets;
    int selected = -1;
    float scale = 1;
    std::array<float,2> camera {};
    float cameraZoom = 1;
};
struct Frame { int sprite = -1; int duration = 0; };
struct HeightKey { float at = 0.0f; float height = 0.0f; };
struct ScaleKey { int at = 0; float x = 1.0f, y = 1.0f; };
struct Track {
    int sprite = -1;
    int spatialClip = -1;
    int spatialSide = 1;
    int at = 0;
    int duration = 0;
    int arrival = 0;
    float width = 0.0f, height = 0.0f;
    bool projectile = false; // 兼容既有弹道消费者，与 anchor 同源。
    bool beam = false;
    bool native = false;
    int nativeRecipient = -1;
    Anchor anchor = Anchor::Target;
    Scope scope = Scope::Target;
    Layer layer = Layer::Front;
    bool grounded = true; // 旧目录轨迹已含身体高度偏移，缺省保留脚底锚。
    bool followAnchor = true;
    bool fitArea = false;
    std::array<float, 2> from {}, to {}, scale {}, rotation {};
    std::array<float, 2> scaleX {1.0f, 1.0f}, scaleY {1.0f, 1.0f};
    std::array<int, 2> fade {};
    std::vector<std::uint32_t> colors;
    std::vector<int> colorTimes;
    std::vector<ScaleKey> scaleCurve;
    std::vector<Frame> frames;
    std::vector<HeightKey> heightCurve;
};
struct Sound {
    std::wstring path;
    int duration = 0;
    int volume = 100;
    int nativeNumber = -1;
};
struct SoundCue { int sound = -1; int at = 0; std::optional<std::array<float,2>> point; };
struct Recipe {
    int tech = -1;
    bool native = false;
    Presentation presentation = Presentation::Target;
    int windup = 0;
    int impactDelay = 0;
    std::vector<int> tracks;
    std::vector<int> recipientImpacts;
    std::vector<SoundCue> sounds;
};

// 明确读取 UTF-8 schema 1/2/3/4；缺失或格式异常时整批退回已有本服表现。
void Preload();
std::shared_ptr<NativePlayback> CreateNativePlayback(std::uint64_t seed);
const Recipe* FindRecipe(int tech, int recipients = 1);
const Track* FindTrack(int index);
const Sound* FindSound(int index);
// 返回未乘镜头缩放的本地偏移，镜头与绘制共享同一高度/运动采样。
std::array<float,2> TrackOffset(const Track& track, int elapsed, int duration);
// 原生弹道与绘制共享动作缓存，返回未乘镜头缩放的世界投影点。
std::optional<std::array<float,2>> NativeTrackFocus(int index, int elapsed, int duration,
    const NativeInput& input, NativePlayback& playback);
std::vector<SoundCue> NativeTrackSounds(int index, int previous, int elapsed, int duration,
    const NativeInput& input, NativePlayback& playback);
// layer 由世界层按共同深度顺序选择；默认值保持旧调用行为。
bool DrawTrack(int index, int elapsed, int duration, float x, float y, float zoom,
    double direction, const render::PngRectangle& clip, std::uint8_t layer = 12, float beamLength = 0,
    NativePlayback* playback = nullptr, const NativeInput* input = nullptr);

} // namespace cg::tactical::sora

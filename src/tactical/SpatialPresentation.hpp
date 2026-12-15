#pragma once

#include "cg/render/SpatialEffects.hpp"
#include "cg/tactical/SoraPresentation.hpp"
#include "SpatialParticles.hpp"
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cg::tactical::spatial {

enum class Anchor { Target, Caster, Projectile, Area, Location, Center, Recipients };
enum class Scope { Target, Action, Area };
struct Clip {
    int at = 0, duration = 0, arrival = 0;
    Anchor anchor = Anchor::Target;
    Scope scope = Scope::Target;
    bool grounded = true;
    bool faceMotion = false;
    bool fitArea = false;
    bool followAnchor = true;
    bool beam = false;
    bool native = false;
    int nativeRecipient = -1;
    float width = 192, height = 256;
};
struct SoundCue { int number = 0, at = 0; std::array<float,2> point {}; };
struct Recipe {
    int windup = 0, impactDelay = 0;
    bool native = false;
    std::vector<int> clips;
    std::vector<int> recipientImpacts;
    std::vector<SoundCue> sounds;
};

const Recipe* FindRecipe(int tech, int recipients = 1);
const Clip* FindClip(int index);
const std::string& CatalogError();
const std::vector<sora::Sound>& NativeSoundAssets();
std::vector<SoundCue> NativeSoundCues(int index, int previous, int elapsed, int duration,
    const sora::NativeInput& input, sora::NativePlayback& playback);
std::optional<std::array<float,2>> NativeFocus(int index, int elapsed, int duration,
    const sora::NativeInput& input, sora::NativePlayback& playback);
bool BuildNativeBatches(int index, int elapsed, int duration, const sora::NativeInput& input,
    sora::NativePlayback& playback, std::vector<render::SpatialBatch>& batches);
// 只采样动作时钟，重复绘制和跳帧不推进粒子状态。
bool BuildBatch(int index, int elapsed, int duration, render::SpatialBatch& batch, float direction = 0, float beamLength = 0);

} // namespace cg::tactical::spatial

namespace cg::tactical::sora {
class NativePlayback {
public:
    struct CachedScene {
        spatial::particles::Context context;
        std::unique_ptr<spatial::particles::Scene> scene;
        bool failed = false;
    };
    explicit NativePlayback(std::uint64_t value) : seed(value) {}
    std::uint64_t seed;
    std::map<std::pair<int,int>,CachedScene> scenes;
};
} // namespace cg::tactical::sora

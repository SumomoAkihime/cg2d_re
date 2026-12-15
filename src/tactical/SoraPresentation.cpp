// UTF-8；ARCANEFX02：有界分层/锚点/序列，战斗目标、命中与伤害继续由原行动消息决定。
#include "cg/tactical/SoraPresentation.hpp"
#include "cg/core/m_log.hpp"
#include "SpatialPresentation.hpp"
#include "cg/render/SpatialEffects.hpp"

#include <yaml-cpp/yaml.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <map>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace cg::tactical::sora {
namespace {
using Json = YAML::Node;

struct Sprite {
    std::wstring path;
    render::PngRectangle rectangle {};
    render::PngImageStyle style {};
    std::uint32_t color = 0xffffffffu;
    std::array<float, 2> canvas {}, trim {}, pivot {};
};
struct Catalog {
    std::vector<Sprite> sprites;
    std::vector<Track> tracks;
    std::vector<Sound> sounds;
    std::map<int,int> nativeSounds;
    std::map<int, Recipe> recipes;
    std::map<std::pair<int,int>, Recipe> spatialRecipes;
    bool ready = false;
};

void Require(bool value) { if (!value) throw std::runtime_error("invalid arcane presentation catalog"); }
int Integer(const Json& value, int minimum, int maximum)
{
    Require(value.IsScalar());
    const auto number = value.as<std::int64_t>();
    Require(number >= minimum && number <= maximum);
    return static_cast<int>(number);
}
float Number(const Json& value, float minimum, float maximum)
{
    Require(value.IsScalar());
    const auto number = value.as<float>();
    Require(std::isfinite(number) && number >= minimum && number <= maximum);
    return number;
}
std::array<float, 2> Pair(const Json& value, float minimum, float maximum)
{
    Require(value.IsSequence() && value.size() == 2);
    return {Number(value[0], minimum, maximum), Number(value[1], minimum, maximum)};
}
template<class T>
T EnumValue(const Json& value, T fallback, std::initializer_list<std::pair<std::string_view, T>> choices)
{
    if (!value) return fallback;
    Require(value.IsScalar());
    const auto name = value.as<std::string>();
    for (const auto& [key, result] : choices) if (name == key) return result;
    throw std::runtime_error("invalid arcane presentation enum");
}
std::wstring AssetPath(const Json& value, std::string_view extension)
{
    const auto name = value.as<std::string>();
    Require(name.size() > extension.size() && name.size() <= 64 && name.ends_with(extension));
    Require(name.find("..") == std::string::npos && std::all_of(name.begin(),name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.';
    }));
    const auto path = std::wstring(L"effects/arcane-sora/") + std::wstring(name.begin(),name.end());
    Require(std::filesystem::is_regular_file(path));
    const auto size = std::filesystem::file_size(path);
    Require(size > 0 && size <= 8 * 1024 * 1024);
    return path;
}
Catalog LoadCatalog()
{
    Catalog catalog;
    try {
        // 新目录独立命名，旧运行程序继续读取未改动的 schema 2。
        std::filesystem::path path(L"effects/arcane-sora/catalog-refined-v4.json");
        if (!std::filesystem::is_regular_file(path)) path = L"effects/arcane-sora/catalog-spatial-v3.json";
        if (!std::filesystem::is_regular_file(path)) path = L"effects/arcane-sora/catalog.json";
        Require(std::filesystem::is_regular_file(path) && std::filesystem::file_size(path) <= 2 * 1024 * 1024);
        std::ifstream input(path, std::ios::binary); // yaml-cpp 明确按 UTF-8 解码 JSON。
        Require(input.good());
        const auto data = YAML::Load(input);
        const auto schema = Integer(data["schema"],1,4);
        const auto& sprites = data["sprites"];
        Require(sprites.IsSequence() && sprites.size() > 0 && sprites.size() <= 2048);
        for (const auto& item : sprites) {
            Sprite sprite;
            sprite.path = AssetPath(item["file"], ".png");
            const auto& rectangle = item["rect"];
            Require(rectangle.IsSequence() && rectangle.size() == 4);
            for (std::size_t i=0; i<4; ++i) sprite.rectangle[i] = Integer(rectangle[i],0,2048);
            Require(sprite.rectangle[2] > sprite.rectangle[0] && sprite.rectangle[3] > sprite.rectangle[1]);
            if (schema == 1) {
                sprite.style.blend = item["additive"].as<bool>() ? render::PngImageBlend::Additive : render::PngImageBlend::Alpha;
            } else {
                const auto blend = item["blend"].as<std::string>();
                Require(blend == "alpha" || blend == "additive" || blend == "multiply");
                sprite.style.blend = blend == "additive" ? render::PngImageBlend::Additive :
                    blend == "multiply" ? render::PngImageBlend::Multiply : render::PngImageBlend::Alpha;
            }
            sprite.style.flipX = item["flip_x"].as<bool>();
            sprite.style.flipY = item["flip_y"].as<bool>();
            const auto color = item["color"].as<std::uint64_t>();
            Require(color <= 0xffffffffu);
            sprite.color = static_cast<std::uint32_t>(color);
            const float croppedWidth = static_cast<float>(sprite.rectangle[2] - sprite.rectangle[0]);
            const float croppedHeight = static_cast<float>(sprite.rectangle[3] - sprite.rectangle[1]);
            sprite.canvas = item["canvas"] ? Pair(item["canvas"],1,2048) : std::array<float,2>{croppedWidth,croppedHeight};
            sprite.trim = item["trim"] ? Pair(item["trim"],0,2048) : std::array<float,2>{};
            sprite.pivot = item["pivot"] ? Pair(item["pivot"],-2048,4096)
                : std::array<float,2>{sprite.canvas[0]*0.5f,sprite.canvas[1]*0.5f};
            Require(sprite.trim[0]+croppedWidth <= sprite.canvas[0] && sprite.trim[1]+croppedHeight <= sprite.canvas[1]);
            catalog.sprites.push_back(std::move(sprite));
        }
        const auto& tracks = data["tracks"];
        Require(tracks.IsSequence() && tracks.size() > 0 && tracks.size() <= 4096);
        for (const auto& item : tracks) {
            Track track;
            track.sprite = Integer(item["sprite"],0,static_cast<int>(catalog.sprites.size())-1);
            track.at = Integer(item["at"],-2000,2000);
            track.duration = Integer(item["duration"],20,4000);
            track.arrival = item["arrival"] ? Integer(item["arrival"],-2000,2000) : 0;
            track.width = Number(item["width"],1,600);
            track.height = Number(item["height"],1,600);
            track.anchor = EnumValue<Anchor>(item["anchor"],Anchor::Target,{
                {"target",Anchor::Target},{"projectile",Anchor::Projectile},{"caster",Anchor::Caster},
                {"location",Anchor::Location},{"area",Anchor::Area},{"screen",Anchor::Screen}});
            track.projectile = track.anchor == Anchor::Projectile;
            track.scope = EnumValue<Scope>(item["scope"],Scope::Target,{
                {"target",Scope::Target},{"action",Scope::Action},{"area",Scope::Area}});
            track.layer = EnumValue<Layer>(item["layer"],Layer::Front,{
                {"ground",Layer::Ground},{"behind",Layer::Behind},{"front",Layer::Front},{"screen",Layer::Screen}});
            track.grounded = item["grounded"] ? item["grounded"].as<bool>() : true;
            track.followAnchor = item["follow"] ? item["follow"].as<bool>() : true;
            track.fitArea = item["fit_area"] ? item["fit_area"].as<bool>() : false;
            // 一次区域效果只能绑定稳定区域；弹体沿每个真实受体，不吞并多发。
            Require(!track.projectile || track.scope == Scope::Target);
            Require(!track.fitArea || track.anchor == Anchor::Area || track.anchor == Anchor::Location);
            Require(track.anchor != Anchor::Screen || (track.scope == Scope::Action && track.layer == Layer::Screen));
            track.from = Pair(item["from"],-600,600);
            track.to = Pair(item["to"],-600,600);
            track.scale = Pair(item["scale"],0.01f,4);
            track.rotation = Pair(item["rotate"],-1440,1440);
            if (item["scale_x"]) track.scaleX = Pair(item["scale_x"],0.01f,4);
            if (item["scale_y"]) track.scaleY = Pair(item["scale_y"],0.01f,4);
            const auto& fade = item["fade"];
            Require(fade.IsSequence() && fade.size() == 2);
            track.fade = {Integer(fade[0],0,track.duration),Integer(fade[1],0,track.duration)};
            if (item["colors"]) {
                const auto& colors = item["colors"];
                Require(colors.IsSequence() && colors.size() > 0 && colors.size() <= 4);
                for (const auto& value : colors) {
                    const auto color = value.as<std::uint64_t>();
                    Require(color <= 0xffffffffu);
                    track.colors.push_back(static_cast<std::uint32_t>(color));
                }
            }
            if (item["color_times"]) {
                const auto& times = item["color_times"];
                Require(times.IsSequence() && times.size() == track.colors.size());
                int previous = -1;
                for (const auto& value : times) {
                    const int at = Integer(value,0,track.duration);
                    Require(at > previous);
                    track.colorTimes.push_back(at);
                    previous = at;
                }
                Require(!track.colorTimes.empty() && track.colorTimes.front() == 0);
            }
            if (item["scale_curve"]) {
                const auto& keys = item["scale_curve"];
                Require(keys.IsSequence() && keys.size() > 0 && keys.size() <= 8);
                int previous = -1;
                for (const auto& key : keys) {
                    const int at = Integer(key["at"],0,track.duration);
                    Require(at > previous);
                    track.scaleCurve.push_back({at,Number(key["x"],0,4),Number(key["y"],0,4)});
                    previous = at;
                }
                Require(track.scaleCurve.front().at == 0);
            }
            if (item["frames"]) {
                const auto& frames = item["frames"];
                Require(frames.IsSequence() && frames.size() > 0 && frames.size() <= 128);
                int frameTime = 0;
                const auto& reference = catalog.sprites[static_cast<std::size_t>(track.sprite)];
                for (const auto& frame : frames) {
                    const int selected = Integer(frame["sprite"],0,static_cast<int>(catalog.sprites.size())-1);
                    const int duration = Integer(frame["duration"],1,4000);
                    const auto& sprite = catalog.sprites[static_cast<std::size_t>(selected)];
                    Require(sprite.canvas == reference.canvas && sprite.pivot == reference.pivot);
                    frameTime += duration;
                    Require(frameTime <= 4000);
                    track.frames.push_back({selected,duration});
                }
                Require(frameTime == track.duration);
            }
            if (item["height_curve"]) {
                const auto& curve = item["height_curve"];
                Require(curve.IsSequence() && curve.size() >= 2 && curve.size() <= 8);
                float previous = -1.0f;
                for (const auto& key : curve) {
                    const float at = Number(key["at"],0,1);
                    Require(at > previous);
                    track.heightCurve.push_back({at,Number(key["height"],-600,600)});
                    previous = at;
                }
                Require(track.heightCurve.front().at == 0.0f && track.heightCurve.back().at == 1.0f);
            }
            catalog.tracks.push_back(std::move(track));
        }
        const auto& sounds = data["sounds"];
        Require(sounds.IsSequence() && sounds.size() > 0 && sounds.size() <= 256);
        for (const auto& item : sounds) catalog.sounds.push_back({AssetPath(item["file"],".wav"),
            Integer(item["duration"],1,20000),Integer(item["volume"],0,127)});
        const auto& recipes = data["recipes"];
        Require(recipes.IsSequence() && recipes.size() >= 8 && recipes.size() <= 128);
        Require(schema >= 2 || recipes.size() == 8);
        for (const auto& item : recipes) {
            const int tech = Integer(item["tech"],96000,96127);
            Recipe recipe;
            recipe.tech = tech;
            recipe.windup = item["windup"] ? Integer(item["windup"],0,2000) : 0;
            recipe.impactDelay = item["impact_delay"] ? Integer(item["impact_delay"],0,2000) : 0;
            recipe.presentation = EnumValue<Presentation>(item["presentation"],Presentation::Target,{
                {"target",Presentation::Target},{"projectile",Presentation::Projectile},
                {"area",Presentation::Area},{"global",Presentation::Global}});
            const auto& selected = item["tracks"];
            Require(selected.IsSequence() && selected.size() > 0 && selected.size() <= 128);
            for (const auto& track : selected) {
                const int index = Integer(track,0,static_cast<int>(catalog.tracks.size())-1);
                Require(std::find(recipe.tracks.begin(),recipe.tracks.end(),index) == recipe.tracks.end());
                recipe.tracks.push_back(index);
            }
            const auto& cues = item["sounds"];
            Require(cues.IsSequence() && cues.size() <= 64);
            for (const auto& cue : cues) recipe.sounds.push_back({Integer(cue["sound"],0,static_cast<int>(catalog.sounds.size())-1),
                Integer(cue["at"],-2000,2000)});
            Require(catalog.recipes.emplace(tech,std::move(recipe)).second);
        }
        for (int tech = 96000; tech <= 96007; ++tech) Require(catalog.recipes.contains(tech));
        for (const auto& sound : spatial::NativeSoundAssets()) {
            Require(catalog.nativeSounds.emplace(sound.nativeNumber,static_cast<int>(catalog.sounds.size())).second);
            catalog.sounds.push_back(sound);
        }
        for (const auto& [tech,legacy] : catalog.recipes) {
            const auto* primary = spatial::FindRecipe(tech);
            if (!primary) continue;
            for (int recipients=primary->native ? 0 : 1; recipients<=(primary->native ? 20 : 1); ++recipients) {
                const auto* source = spatial::FindRecipe(tech,recipients);
                Require(source != nullptr);
                auto recipe = legacy;
                recipe.native = source->native;
                recipe.windup = source->windup;
                recipe.impactDelay = source->impactDelay;
                recipe.recipientImpacts = source->recipientImpacts;
                recipe.tracks.clear();
                if (source->native) {
                    recipe.sounds.clear();
                    for (const auto& cue : source->sounds) {
                        const auto sound = catalog.nativeSounds.find(cue.number);
                        Require(sound!=catalog.nativeSounds.end());
                        recipe.sounds.push_back({sound->second,cue.at});
                    }
                }
                // 主音效随新的原节点起点，命中音效仍对齐同一服务端结果时刻。
                if (!source->native && !recipe.sounds.empty() && !source->clips.empty()) {
                    const auto* firstClip = spatial::FindClip(source->clips.front());
                    if (firstClip) recipe.sounds.front().at = firstClip->at;
                }
                for (const int index : source->clips) {
                    const auto* clip = spatial::FindClip(index);
                    Require(clip != nullptr);
                    for (const int side : {-1,1}) {
                        Track track;
                        track.spatialClip = index;
                        track.spatialSide = side;
                        track.native = clip->native;
                        track.nativeRecipient = clip->nativeRecipient;
                        track.at = clip->at;
                        track.duration = clip->duration;
                        track.arrival = clip->arrival;
                        track.anchor = clip->anchor == spatial::Anchor::Caster ? Anchor::Caster
                            : clip->anchor == spatial::Anchor::Projectile ? Anchor::Projectile
                            : clip->anchor == spatial::Anchor::Area ? Anchor::Area
                            : clip->anchor == spatial::Anchor::Location ? Anchor::Location
                            : clip->anchor == spatial::Anchor::Center ? Anchor::Center
                            : clip->anchor == spatial::Anchor::Recipients ? Anchor::Recipients : Anchor::Target;
                        track.projectile = track.anchor == Anchor::Projectile;
                        track.beam = clip->beam;
                        track.followAnchor = clip->followAnchor;
                        track.grounded = clip->native || (clip->grounded && tech != 96036);
                        track.scope = clip->scope == spatial::Scope::Action ? Scope::Action
                            : clip->scope == spatial::Scope::Area ? Scope::Area : Scope::Target;
                        track.layer = side < 0 ? Layer::Behind : Layer::Front;
                        track.width = clip->width; track.height = clip->height; track.scale = {1,1};
                        track.fitArea = clip->fitArea;
                        recipe.tracks.push_back(static_cast<int>(catalog.tracks.size()));
                        catalog.tracks.push_back(std::move(track));
                    }
                }
                catalog.spatialRecipes.emplace(std::pair{tech,recipients},std::move(recipe));
            }
        }
        if (!spatial::CatalogError().empty())
            m_log_iw(L"[arcane-3d] 空间目录无效，魔法沿已有表现。%hs\n",spatial::CatalogError().c_str());
        catalog.ready = true;
    } catch (const std::exception&) {
        m_log_iw(L"[arcane-fx] 原版魔法资源缺失或目录无效，沿用本服表现：effects/arcane-sora/\n");
    }
    return catalog;
}
const Catalog& GetCatalog() { static const Catalog catalog = LoadCatalog(); return catalog; }
} // namespace

void Preload() { static_cast<void>(GetCatalog()); }

std::shared_ptr<NativePlayback> CreateNativePlayback(std::uint64_t seed)
{
    return std::make_shared<NativePlayback>(seed);
}

const Recipe* FindRecipe(int tech, int recipients)
{
    if (tech < 96000 || tech > 96127) return nullptr;
    const auto& catalog = GetCatalog();
    if (catalog.ready && render::SpatialEffectsAvailable()) {
        const auto spatial = catalog.spatialRecipes.find({tech,std::clamp(recipients,0,20)});
        if (spatial != catalog.spatialRecipes.end()) return &spatial->second;
        const auto legacySpatial = catalog.spatialRecipes.find({tech,1});
        if (legacySpatial != catalog.spatialRecipes.end() && !legacySpatial->second.native) return &legacySpatial->second;
    }
    const auto found = catalog.recipes.find(tech);
    return catalog.ready && found != catalog.recipes.end() ? &found->second : nullptr;
}
const Track* FindTrack(int index)
{
    const auto& catalog = GetCatalog();
    return catalog.ready && index >= 0 && static_cast<std::size_t>(index) < catalog.tracks.size() ? &catalog.tracks[static_cast<std::size_t>(index)] : nullptr;
}
const Sound* FindSound(int index)
{
    const auto& catalog = GetCatalog();
    return catalog.ready && index >= 0 && static_cast<std::size_t>(index) < catalog.sounds.size() ? &catalog.sounds[static_cast<std::size_t>(index)] : nullptr;
}
std::array<float,2> TrackOffset(const Track& track, int elapsed, int duration)
{
    const float progress = duration > 0 ? std::clamp(static_cast<float>(elapsed)/duration,0.0f,1.0f) : 0.0f;
    float elevation = 0.0f;
    for (std::size_t i = 1; i < track.heightCurve.size(); ++i) {
        const auto& first = track.heightCurve[i-1];
        const auto& second = track.heightCurve[i];
        if (progress <= second.at) {
            elevation = std::lerp(first.height,second.height,(progress-first.at)/(second.at-first.at));
            break;
        }
    }
    return {std::lerp(track.from[0],track.to[0],progress),std::lerp(track.from[1],track.to[1],progress)-elevation};
}

std::optional<std::array<float,2>> NativeTrackFocus(int index, int elapsed, int duration,
    const NativeInput& input, NativePlayback& playback)
{
    const auto* track = FindTrack(index);
    if (!track || !track->native) return std::nullopt;
    return spatial::NativeFocus(track->spatialClip,elapsed,duration,input,playback);
}

std::vector<SoundCue> NativeTrackSounds(int index, int previous, int elapsed, int duration,
    const NativeInput& input, NativePlayback& playback)
{
    std::vector<SoundCue> result;
    const auto* track = FindTrack(index);
    if (!track || !track->native) return result;
    for (const auto& cue : spatial::NativeSoundCues(track->spatialClip,previous,elapsed,duration,input,playback)) {
        const auto sound = GetCatalog().nativeSounds.find(cue.number);
        if (sound!=GetCatalog().nativeSounds.end()) result.push_back({sound->second,cue.at,cue.point});
    }
    return result;
}

bool DrawTrack(int index, int elapsed, int duration, float x, float y, float zoom,
    double direction, const render::PngRectangle& clip, std::uint8_t layer, float beamLength,
    NativePlayback* playback, const NativeInput* input)
{
    const auto* track = FindTrack(index);
    if (!track || elapsed < 0 || elapsed >= duration || duration <= 0 || zoom <= 0) return false;
    if (track->spatialClip >= 0) {
        if (track->native) {
            if (!playback || !input) return false;
            std::vector<render::SpatialBatch> batches;
            if (!spatial::BuildNativeBatches(track->spatialClip,elapsed,duration,*input,*playback,batches)) return false;
            for (auto& batch : batches) {
                batch.x = x; batch.y = y; batch.zoom = zoom;
                batch.clip = clip; batch.side = track->spatialSide;
            }
            // 世界队列同层倒序绘制，先提交较近的拆分批次。
            std::ranges::reverse(batches);
            return render::QueueSpatialEffects(std::move(batches),layer);
        }
        render::SpatialBatch batch;
        batch.x = x; batch.y = y; batch.zoom = zoom;
        batch.clip = clip; batch.side = track->spatialSide;
        if (!spatial::BuildBatch(track->spatialClip,elapsed,duration,batch,static_cast<float>(direction),beamLength)) return false;
        return batch.draws.empty() || render::QueueSpatialEffect(std::move(batch),layer);
    }
    const float progress = static_cast<float>(elapsed) / duration;
    const float clock = progress * track->duration;
    int selected = track->sprite;
    int frameEnd = 0;
    for (const auto& frame : track->frames) {
        frameEnd += frame.duration;
        selected = frame.sprite;
        if (clock < static_cast<float>(frameEnd)) break;
    }
    const auto& sprite = GetCatalog().sprites[static_cast<std::size_t>(selected)];
    const float fade = std::min(track->fade[0] ? std::clamp(clock / track->fade[0],0.0f,1.0f) : 1.0f,
        track->fade[1] ? std::clamp((track->duration-clock) / track->fade[1],0.0f,1.0f) : 1.0f);
    const float scale = std::lerp(track->scale[0],track->scale[1],progress) * zoom;
    const auto offset = TrackOffset(*track,elapsed,duration);
    x += offset[0] * zoom;
    y += offset[1] * zoom;
    float keyX = 1.0f, keyY = 1.0f;
    if (!track->scaleCurve.empty()) {
        const auto next = std::ranges::find_if(track->scaleCurve,
            [clock](const ScaleKey& key) { return key.at > clock; });
        const auto& prior = next == track->scaleCurve.begin() ? *next : *(next - 1);
        keyX = prior.x; keyY = prior.y;
        if (next != track->scaleCurve.end()) {
            const float amount = (clock - static_cast<float>(prior.at)) / static_cast<float>(next->at - prior.at);
            keyX = std::lerp(prior.x,next->x,amount);
            keyY = std::lerp(prior.y,next->y,amount);
        }
    }
    const float canvasWidth = track->width*scale*std::lerp(track->scaleX[0],track->scaleX[1],progress)*keyX;
    const float canvasHeight = track->height*scale*std::lerp(track->scaleY[0],track->scaleY[1],progress)*keyY;
    if (canvasWidth < 0.01f || canvasHeight < 0.01f) return true;
    const float croppedWidth = static_cast<float>(sprite.rectangle[2]-sprite.rectangle[0]);
    const float croppedHeight = static_cast<float>(sprite.rectangle[3]-sprite.rectangle[1]);
    const float drawnWidth = canvasWidth*croppedWidth/sprite.canvas[0];
    const float drawnHeight = canvasHeight*croppedHeight/sprite.canvas[1];
    auto style = sprite.style;
    style.angle = direction + std::lerp(track->rotation[0],track->rotation[1],progress);
    // 裁切后仍绕统一原点旋转；上下半环、透明裁边和序列换帧不会跳锚。
    const float centerX = (sprite.trim[0]+croppedWidth*0.5f-sprite.pivot[0])*canvasWidth/sprite.canvas[0]*(style.flipX ? -1.0f : 1.0f);
    const float centerY = (sprite.trim[1]+croppedHeight*0.5f-sprite.pivot[1])*canvasHeight/sprite.canvas[1]*(style.flipY ? -1.0f : 1.0f);
    const double angle = style.angle*3.14159265358979323846/180.0;
    x += static_cast<float>(centerX*std::cos(angle)-centerY*std::sin(angle));
    y += static_cast<float>(centerX*std::sin(angle)+centerY*std::cos(angle));
    std::uint32_t tint = sprite.color;
    if (!track->colors.empty()) {
        float key = progress * static_cast<float>(track->colors.size()-1);
        if (!track->colorTimes.empty()) {
            std::size_t colorIndex = 0;
            while (colorIndex + 1 < track->colorTimes.size() && clock >= track->colorTimes[colorIndex + 1]) ++colorIndex;
            key = static_cast<float>(colorIndex);
            if (colorIndex + 1 < track->colorTimes.size())
                key += (clock - static_cast<float>(track->colorTimes[colorIndex]))
                    / static_cast<float>(track->colorTimes[colorIndex + 1] - track->colorTimes[colorIndex]);
        }
        const auto first = std::min(static_cast<std::size_t>(key),track->colors.size()-1);
        const auto second = std::min(first+1,track->colors.size()-1);
        tint = 0;
        for (int shift : {0,8,16,24}) {
            const auto value = std::lerp(static_cast<float>((track->colors[first] >> shift) & 255u),
                static_cast<float>((track->colors[second] >> shift) & 255u),key-static_cast<float>(first));
            tint |= static_cast<std::uint32_t>(std::lround(value)) << shift;
        }
    }
    // ONE+ONE 以RGB调制淡化，DESTCOLOR/ZERO沿原RGB色曲线。
    std::uint32_t color = static_cast<std::uint32_t>(std::lround((tint >> 24)*fade)) << 24;
    for (int shift : {0,8,16}) {
        const auto channel = (tint >> shift) & 255u;
        color |= static_cast<std::uint32_t>(std::lround(channel*(style.blend == render::PngImageBlend::Additive ? fade : 1.0f))) << shift;
    }
    // 按共同边界取整，而不是分别四舍五入片段尺寸，避免半环之间一像素裂缝。
    const int left = static_cast<int>(std::lround(x-drawnWidth*0.5f));
    const int top = static_cast<int>(std::lround(y-drawnHeight*0.5f));
    const int width = std::max(1,static_cast<int>(std::lround(x+drawnWidth*0.5f))-left);
    const int height = std::max(1,static_cast<int>(std::lround(y+drawnHeight*0.5f))-top);
    return render::DrawPngImage(sprite.path.c_str(),&sprite.rectangle,left,top,width,height,
        color,layer,&clip,&style) >= 0;
}
} // namespace cg::tactical::sora

// UTF-8。原导力魔法节点离线转换，运行时保留三维几何和连续关键帧。
#include "SpatialPresentation.hpp"
#include "SpatialModel.hpp"
#include <yaml-cpp/yaml.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <numbers>
#include <stdexcept>

namespace cg::tactical::spatial {
namespace {
using Vec = std::array<float,3>;
using Color = std::array<float,4>;
using Json = YAML::Node;
struct Key { int at; Vec position, rotation, scale; Color color; };
struct Mesh { std::vector<std::array<float,8>> vertices; std::vector<std::uint16_t> indices; };
struct Particle {
    int at = 0, duration = 0, geometry = 0, mesh = -1, model = -1;
    bool solid = false;
    bool ground = false;
    float geometryUnits = 1, positionUnits = 1;
    std::array<float,6> corners {};
    std::array<float,4> uv {};
    std::wstring texture;
    render::SpatialBlend blend = render::SpatialBlend::Alpha;
    std::vector<Key> keys;
};
struct ClipData {
    Clip clip;
    std::vector<Particle> particles;
    int effect = -1;
    Vec position {}, rotation {}, scale {1,1,1};
    float units = 32;
    float sourceDuration = 0, finishAt = -1, flightDuration = 0;
    int selected = 0;
    bool body = false;
};
struct Catalog {
    std::vector<Mesh> meshes;
    std::vector<model::Model> models;
    particles::Library effects;
    std::vector<ClipData> clips;
    std::vector<sora::Sound> sounds;
    std::map<std::pair<int,int>,Recipe> recipes;
    std::string error;
};
void Require(bool condition) { if (!condition) throw std::runtime_error("invalid spatial catalog field"); }
int Integer(const Json& node, int low, int high)
{
    const auto value = node.as<std::int64_t>();
    Require(value >= low && value <= high);
    return static_cast<int>(value);
}
float Number(const Json& node, float low, float high)
{
    const float value = node.as<float>();
    Require(std::isfinite(value) && value >= low && value <= high);
    return value;
}
template<std::size_t N> std::array<float,N> Array(const Json& node, float low, float high)
{
    Require(node.IsSequence() && node.size() == N);
    std::array<float,N> value {};
    for (std::size_t index=0; index<N; ++index) value[index] = Number(node[index],low,high);
    return value;
}
void Sequence(const Json& node, std::size_t maximum)
{
    Require(node.IsSequence() && node.size() > 0 && node.size() <= maximum);
}
Catalog Load()
{
    Catalog result;
    std::string stage = "catalog-v4.json";
    try {
        std::filesystem::path path(L"effects/arcane-spatial/catalog-v4.json");
        int generation = 4;
        if (!std::filesystem::is_regular_file(path)) {
            path = L"effects/arcane-spatial/catalog-v3.json"; stage = "catalog-v3.json"; generation = 3;
        }
        if (!std::filesystem::is_regular_file(path)) {
            path = L"effects/arcane-spatial/catalog-v2.json"; stage = "catalog-v2.json"; generation = 2;
        }
        if (!std::filesystem::is_regular_file(path)) {
            path = L"effects/arcane-spatial/catalog-v1.json"; stage = "catalog-v1.json"; generation = 1;
        }
        Require(std::filesystem::is_regular_file(path) && std::filesystem::file_size(path) <= 8*1024*1024);
        std::ifstream input(path,std::ios::binary); // YAML 以 UTF-8 解码 JSON。
        const auto data = YAML::Load(input);
        Require(Integer(data["schema"],1,3) == (generation == 4 ? 3 : generation == 3 ? 2 : 1));
        if (generation >= 3) {
            stage = "models-v1.bin";
            Require(data["model_pack"].as<std::string>() == "models-v1.bin");
            result.models = model::Load(path.parent_path()/L"models-v1.bin");
        }
        if (generation == 4) {
            stage = "effects-v1.bin";
            Require(data["effect_pack"].as<std::string>() == "effects-v1.bin");
            result.effects = particles::Load(path.parent_path()/L"effects-v1.bin",result.models.size());
            stage = "sound_assets";
            Sequence(data["sound_assets"],128);
            std::map<int,bool> numbers;
            for (const auto& item : data["sound_assets"]) {
                const auto filename = item["file"].as<std::string>();
                Require(filename.ends_with(".wav") && filename.size()<=64 && filename.find("..") == std::string::npos
                    && std::ranges::all_of(filename,[](char c) {
                        return (c>='a' && c<='z') || (c>='0' && c<='9') || c=='_' || c=='.';
                    }));
                const auto root = item["root"].as<std::string>();
                Require(root=="sora" || root=="spatial");
                const auto directory = root=="sora" ? path.parent_path().parent_path()/L"arcane-sora" : path.parent_path();
                const auto file = directory/std::wstring(filename.begin(),filename.end());
                Require(std::filesystem::is_regular_file(file) && std::filesystem::file_size(file)>0
                    && std::filesystem::file_size(file)<=8*1024*1024);
                sora::Sound sound {file.generic_wstring(),Integer(item["duration"],1,20000),Integer(item["volume"],0,127),
                    Integer(item["number"],1,32767)};
                Require(numbers.emplace(sound.nativeNumber,true).second);
                result.sounds.push_back(std::move(sound));
            }
        }
        Sequence(data["meshes"],16);
        for (const auto& item : data["meshes"]) {
            stage = "mesh " + std::to_string(result.meshes.size());
            Mesh mesh;
            Sequence(item["vertices"],8192);
            for (const auto& vertex : item["vertices"]) mesh.vertices.push_back(Array<8>(vertex,-16,16));
            Sequence(item["indices"],32768);
            for (const auto& index : item["indices"])
                mesh.indices.push_back(static_cast<std::uint16_t>(Integer(index,0,static_cast<int>(mesh.vertices.size())-1)));
            Require(mesh.indices.size()%3 == 0);
            result.meshes.push_back(std::move(mesh));
        }
        Sequence(data["clips"],generation==4 ? 16384 : 2048);
        std::size_t totalParticles = 0, totalKeys = 0;
        for (const auto& item : data["clips"]) {
            const auto clipStage = "clip " + std::to_string(result.clips.size());
            stage = clipStage;
            ClipData selected;
            selected.clip.at = Integer(item["at"],-120000,120000);
            selected.clip.duration = Integer(item["duration"],1,120000);
            selected.clip.arrival = Integer(item["arrival"],-120000,120000);
            const auto anchor = item["anchor"].as<std::string>();
            Require(anchor == "target" || anchor == "caster" || anchor == "projectile" || anchor == "area"
                || (generation==4 && (anchor == "location" || anchor == "center" || anchor == "recipients")));
            selected.clip.anchor = anchor == "caster" ? Anchor::Caster
                : anchor == "projectile" ? Anchor::Projectile
                : anchor == "area" ? Anchor::Area : anchor == "location" ? Anchor::Location
                : anchor == "center" ? Anchor::Center : anchor == "recipients" ? Anchor::Recipients : Anchor::Target;
            selected.clip.scope = selected.clip.anchor == Anchor::Caster ? Scope::Action
                : selected.clip.anchor == Anchor::Area ? Scope::Area : Scope::Target;
            if (item["scope"]) {
                const auto scope = item["scope"].as<std::string>();
                Require(scope == "target" || scope == "action" || scope == "area");
                selected.clip.scope = scope == "action" ? Scope::Action : scope == "area" ? Scope::Area : Scope::Target;
            }
            selected.clip.grounded = item["grounded"] ? item["grounded"].as<bool>() : true;
            selected.clip.followAnchor = item["follow_anchor"] ? item["follow_anchor"].as<bool>() : true;
            selected.clip.beam = item["beam"] ? item["beam"].as<bool>() : false;
            selected.clip.faceMotion = item["face_motion"] ? item["face_motion"].as<bool>() : false;
            selected.clip.fitArea = item["fit_area"] ? item["fit_area"].as<bool>() : false;
            if (item["width"]) selected.clip.width = Number(item["width"],1,4096);
            if (item["height"]) selected.clip.height = Number(item["height"],1,4096);
            if (generation == 4) {
                selected.clip.native = true;
                selected.effect = Integer(item["effect"],0,static_cast<int>(result.effects.effects.size())-1);
                selected.sourceDuration = Number(item["source_duration"],0.000001f,120000);
                selected.finishAt = Number(item["finish_at"],-1,120000);
                selected.flightDuration = Number(item["flight_duration"],0,120000);
                selected.selected = Integer(item["selected"],0,20);
                selected.clip.nativeRecipient = Integer(item["recipient"],-1,19);
                selected.position = Array<3>(item["position"],-4096,4096);
                selected.rotation = Array<3>(item["rotation"],-36000,36000);
                selected.scale = Array<3>(item["scale"],0.000001f,1024);
                selected.units = Number(item["units"],0.000001f,64);
                selected.body = item["body"].as<bool>();
                result.clips.push_back(std::move(selected));
                continue;
            }
            Sequence(item["particles"],256);
            totalParticles += item["particles"].size();
            Require(totalParticles <= 4096);
            for (const auto& row : item["particles"]) {
                stage = clipStage + "/particle " + std::to_string(selected.particles.size());
                Particle particle;
                particle.at = Integer(row["at"],0,selected.clip.duration-1);
                particle.duration = Integer(row["duration"],1,6000);
                Require(particle.at + particle.duration <= selected.clip.duration);
                particle.geometry = Integer(row["geometry"],0,15);
                Require(particle.geometry == 0 || particle.geometry == 1 || particle.geometry == 3
                    || particle.geometry == 4 || particle.geometry == 5 || particle.geometry == 7 || particle.geometry == 8
                    || particle.geometry == 9 || particle.geometry == 10 || particle.geometry == 13 || particle.geometry == 15);
                particle.mesh = Integer(row["mesh"],-1,static_cast<int>(result.meshes.size())-1);
                particle.model = row["model"] ? Integer(row["model"],-1,static_cast<int>(result.models.size())-1) : -1;
                Require(particle.geometry == 10 || particle.model < 0);
                Require(particle.geometry != 10 || particle.mesh >= 0 || particle.model >= 0);
                particle.solid = row["solid"] ? row["solid"].as<bool>() : particle.geometry == 10;
                particle.ground = row["ground"].as<bool>();
                particle.geometryUnits = Number(row["geometry_units"],0.000001f,4096);
                particle.positionUnits = Number(row["position_units"],0.000001f,64);
                particle.corners = Array<6>(row["corners"],-4096,4096);
                Require(particle.geometry != 8 || (particle.corners[2] >= 1.0f/24 && particle.corners[2] <= 16));
                particle.uv = Array<4>(row["uv"],0,1);
                const auto name = row["texture"].as<std::string>();
                Require(name.size()>4 && name.size()<=64 && name.ends_with(".png") && name.find("..") == std::string::npos
                    && std::ranges::all_of(name,[](char c) { return (c>='a' && c<='z') || (c>='0' && c<='9') || c=='_' || c=='.'; }));
                const auto texture = path.parent_path() / name;
                Require(std::filesystem::is_regular_file(texture) && std::filesystem::file_size(texture) <= 8*1024*1024);
                particle.texture = texture.wstring();
                const auto blend = row["blend"].as<std::string>();
                Require(blend == "alpha" || blend == "additive" || blend == "multiply");
                particle.blend = blend == "additive" ? render::SpatialBlend::Additive
                    : blend == "multiply" ? render::SpatialBlend::Multiply : render::SpatialBlend::Alpha;
                Sequence(row["keys"],32);
                totalKeys += row["keys"].size();
                Require(totalKeys <= 65536);
                for (const auto& key : row["keys"]) {
                    const int at = Integer(key["at"],0,particle.duration);
                    Require(particle.keys.empty() ? at == 0 : at > particle.keys.back().at);
                    particle.keys.push_back({at,Array<3>(key["position"],-4096,4096),Array<3>(key["rotation"],-36000,36000),
                        Array<3>(key["scale"],-1024,1024),Array<4>(key["color"],0,1)});
                }
                selected.particles.push_back(std::move(particle));
            }
            result.clips.push_back(std::move(selected));
        }
        stage = "recipes";
        Sequence(data["recipes"],generation==4 ? 82*21 : 82);
        for (const auto& item : data["recipes"]) {
            const int tech = Integer(item["tech"],96000,96081);
            const int recipients = generation==4 ? Integer(item["recipients"],0,20) : 1;
            Recipe recipe;
            recipe.native = generation == 4;
            recipe.windup = Integer(item["windup"],0,2000);
            recipe.impactDelay = Integer(item["impact_delay"],0,generation==4 ? 120000 : 3000);
            if (generation==4) {
                const auto& impacts = item["recipient_impacts"];
                Require(impacts.IsSequence() && impacts.size()==static_cast<std::size_t>(recipients));
                for (const auto& impact : impacts) recipe.recipientImpacts.push_back(Integer(impact,0,120000));
                const auto& sounds = item["sounds"];
                Require(sounds.IsSequence() && sounds.size()<=64);
                for (const auto& cue : sounds) recipe.sounds.push_back({Integer(cue["number"],1,32767),
                    Integer(cue["at"],-120000,120000)});
            }
            if (generation==4 && recipients==0) Require(item["clips"].IsSequence() && item["clips"].size()<=128);
            else Sequence(item["clips"],128);
            for (const auto& index : item["clips"])
                recipe.clips.push_back(Integer(index,0,static_cast<int>(result.clips.size())-1));
            Require(result.recipes.emplace(std::pair{tech,recipients},std::move(recipe)).second);
        }
        Require(result.recipes.size() == (generation==4 ? 82u*21 : generation==3 ? 82u : generation==2 ? 9u : 3u));
        Require(result.recipes.contains({96000,1}) && result.recipes.contains({96006,1}) && result.recipes.contains({96036,1}));
    } catch (const std::exception& error) {
        result.meshes.clear(); result.models.clear(); result.effects = {}; result.clips.clear(); result.sounds.clear(); result.recipes.clear();
        result.error = stage + " / " + error.what();
    }
    return result;
}
const Catalog& Data() { static const Catalog data = Load(); return data; }
Vec Add(Vec first, Vec second)
{
    for (std::size_t i=0; i<3; ++i) first[i] += second[i];
    return first;
}
Vec Rotate(Vec point, Vec degrees)
{
    constexpr float radians = std::numbers::pi_v<float>/180;
    const float yaw = degrees[0]*radians, pitch = degrees[1]*radians, roll = degrees[2]*radians;
    point = {point[0]*std::cos(roll)-point[1]*std::sin(roll),point[0]*std::sin(roll)+point[1]*std::cos(roll),point[2]};
    point = {point[0],point[1]*std::cos(pitch)-point[2]*std::sin(pitch),point[1]*std::sin(pitch)+point[2]*std::cos(pitch)};
    return {point[0]*std::cos(yaw)+point[2]*std::sin(yaw),point[1],-point[0]*std::sin(yaw)+point[2]*std::cos(yaw)};
}
Key Sample(const Particle& particle, float clock)
{
    const auto next = std::ranges::find_if(particle.keys,[clock](const Key& key) { return key.at > clock; });
    if (next == particle.keys.end()) return particle.keys.back();
    if (next == particle.keys.begin()) return *next;
    const auto& previous = *(next-1);
    const float amount = (clock-previous.at)/(next->at-previous.at);
    Key result = previous;
    for (std::size_t i=0; i<3; ++i) {
        result.position[i] = std::lerp(previous.position[i],next->position[i],amount);
        result.rotation[i] = std::lerp(previous.rotation[i],next->rotation[i],amount);
        result.scale[i] = std::lerp(previous.scale[i],next->scale[i],amount);
    }
    for (std::size_t i=0; i<4; ++i) result.color[i] = std::lerp(previous.color[i],next->color[i],amount);
    return result;
}

bool Geometry(const Particle& particle, const Key& key, float clock, float direction, float beamLength,
    render::SpatialBatch& batch, const particles::Pose* pose = nullptr)
{
    const auto first = batch.vertices.size();
    const bool billboard = pose ? (pose->node->flags&0x10)!=0 : particle.geometry == 0 && !particle.ground;
    Vec translation = key.position;
    for (auto& value : translation) value *= particle.positionUnits;
    const auto vertex = [&](Vec point, std::array<float,2> uv, Vec normal = {}, Color tint = {1,1,1,1}, bool transformed = false) {
        if (!transformed) {
            if (pose) {
                point = particles::TransformPoint(*pose,point);
                for (auto& value : point) value *= particle.geometryUnits;
            } else {
                for (std::size_t i=0; i<3; ++i) point[i] *= key.scale[i]*particle.geometryUnits;
                if (billboard) {
                    const float angle = key.rotation[2]*std::numbers::pi_v<float>/180;
                    const float x = point[0]*std::cos(angle)-point[1]*std::sin(angle);
                    const float y = point[0]*std::sin(angle)+point[1]*std::cos(angle);
                    point = {x,y*0.866025404f,-y*0.5f};
                } else point = Rotate(point,key.rotation);
                point = Add(point,translation);
            }
        }
        if (pose) for (std::size_t axis=0; axis<2; ++axis) uv[axis] += pose->uvOffset[axis];
        auto color = key.color;
        for (std::size_t i=0; i<4; ++i) color[i] *= tint[i];
        if (particle.geometry == 10 && (particle.model < 0 || particle.solid)) {
            if (pose) normal = particles::TransformNormal(*pose,normal);
            else if (particle.model >= 0) {
                for (std::size_t axis=0; axis<3; ++axis)
                    normal[axis] = std::abs(key.scale[axis]) > 0.000001f ? normal[axis]/key.scale[axis] : 0;
                const float length = std::hypot(normal[0],normal[1],normal[2]);
                if (length > 0.000001f) for (auto& value : normal) value /= length;
            }
            if (!pose) normal = Rotate(normal,key.rotation);
            const float light = std::clamp(0.5f+0.5f*(-normal[0]*0.4f+normal[1]*0.8f+normal[2]*0.4f),0.3f,1.0f);
            for (std::size_t i=0; i<3; ++i) color[i] *= light;
        }
        const float split = billboard ? translation[2] : point[2];
        batch.vertices.push_back({point,uv,color,split,pose ? pose->secondary : Color{}});
    };
    const auto quad = [&](const std::array<Vec,4>& points, const std::array<std::array<float,2>,4>& uv) {
        // 原三角带交替连接上下边，展开后保留其正面绕序。
        const bool reverse = pose && (particle.geometry==1 || particle.geometry==3 || particle.geometry==4
            || particle.geometry==5 || particle.geometry==8 || particle.geometry==9);
        const std::array<int,6> order = !pose ? std::array<int,6>{0,1,2,0,2,3}
            : reverse ? std::array<int,6>{0,3,1,1,3,2} : std::array<int,6>{0,1,3,3,1,2};
        for (const int index : order) vertex(points[index],uv[index]);
    };
    const auto& uv = particle.uv;
    const auto& corner = particle.corners;
    if (particle.geometry == 10 && particle.model >= 0) {
        const auto& selected = Data().models[static_cast<std::size_t>(particle.model)];
        const auto frames = pose ? model::SampleFramesAt(selected,pose->age*0.03f)
            : model::SampleFrames(selected,clock/particle.duration);
        if (frames.empty()) return false;
        std::size_t required = 0;
        for (const auto& mesh : selected.meshes)
            for (const auto& part : mesh.parts) required += part.count;
        if (required > 65535-batch.vertices.size()) return false;
        for (const auto& mesh : selected.meshes) {
            const auto posed = model::SampleMesh(mesh,frames);
            if (posed.empty()) return false;
            for (const auto& part : mesh.parts) {
                const auto begin = static_cast<std::uint32_t>(batch.vertices.size());
                for (std::uint32_t index=0; index<part.count; ++index) {
                    const auto& value = posed[mesh.indices[part.first+index]];
                    auto tint = value.color;
                    for (std::size_t axis=0; axis<4; ++axis) tint[axis] *= part.color[axis];
                    if (particle.blend != render::SpatialBlend::Alpha) tint[3] = 1;
                    vertex(value.position,value.uv,value.normal,tint);
                }
                batch.draws.push_back({part.texture,begin,part.count,particle.blend,particle.solid,part.repeat});
            }
        }
        return true;
    }
    if (particle.geometry == 10) {
        const auto& mesh = Data().meshes[static_cast<std::size_t>(particle.mesh)];
        for (const auto index : mesh.indices) {
            const auto& value = mesh.vertices[index];
            vertex({value[0],value[1],value[2]},{value[6],value[7]},{value[3],value[4],value[5]});
        }
    } else if (particle.geometry == 4 || particle.geometry == 5) {
        // 46CA50使用球面前六层，46CE30使用原46CD70的七层圆台带。
        const int rows = particle.geometry == 4 ? 6 : 7;
        for (int row=0; row<rows; ++row) {
            for (int segment=0; segment<24; ++segment) {
                const auto point = [&](int column, int edge) -> Vec {
                    const float angle = -column*15.0f*std::numbers::pi_v<float>/180;
                    const float latitude = (row+edge)*15.0f*std::numbers::pi_v<float>/180;
                    const float radius = std::sin(latitude)*0.5f;
                    const float y = particle.geometry == 4 ? corner[1]*(-std::cos(latitude)*0.5f)+corner[4]
                        : pose ? -1.0f+static_cast<float>(row+edge)*2.0f/13.0f : static_cast<float>(edge);
                    return {std::sin(angle)*radius,y,std::cos(angle)*radius};
                };
                const auto texture = [&](int column, int edge) {
                    return std::array<float,2>{std::lerp(uv[0],uv[2],static_cast<float>(column)/24),
                        std::lerp(uv[3],uv[1],static_cast<float>(row+edge)/rows)};
                };
                quad({point(segment,0),point(segment+1,0),point(segment+1,1),point(segment,1)},
                    {texture(segment,0),texture(segment+1,0),texture(segment+1,1),texture(segment,1)});
            }
        }
    } else if (particle.geometry == 13) {
        // 原46D4C0为六角扇面，中心颜色向零Alpha边界过渡。
        for (int segment=0; segment<6; ++segment) {
            vertex({0,0,0},{0.005f,0.005f});
            for (int edge=0; edge<2; ++edge) {
                const float angle = -(segment+edge)*std::numbers::pi_v<float>/3;
                vertex({std::sin(angle)*0.5f,0,std::cos(angle)*0.5f},{0.005f,-0.005f},{},{1,1,1,0});
            }
        }
    } else if (particle.geometry == 15 && pose) {
        // 原46DAF0按长度细分，分别绘制X/Y带，叠加正弦弧、10组扰动与绕轴旋转。
        if (!pose->hasParent) return true;
        const Vec start = pose->parentPosition;
        const Vec end = pose->position;
        Vec forward {end[0]-start[0],end[1]-start[1],end[2]-start[2]};
        const float length = std::hypot(forward[0],forward[1],forward[2]);
        if (length<=0.0001f) return true;
        for (auto& component : forward) component /= length;
        Vec right {forward[2],0,-forward[0]};
        const float horizontal = std::hypot(right[0],right[2]);
        if (horizontal>0.0001f) for (auto& component : right) component /= horizontal;
        else right = {1,0,0};
        const Vec up {forward[1]*right[2]-forward[2]*right[1],
            forward[2]*right[0]-forward[0]*right[2],forward[0]*right[1]-forward[1]*right[0]};
        const int segments = std::min(23,static_cast<int>(length)+1);
        const auto noiseFrame = (static_cast<unsigned>(pose->age)+static_cast<unsigned>(pose->randomByte)*100u)/100u%10u;
        const float twist = key.rotation[2]*std::numbers::pi_v<float>/180;
        const auto point = [&](int step, const Vec& axis, float width) {
            const float amount = static_cast<float>(step)/segments;
            Vec offset {};
            for (std::size_t component=0; component<3; ++component)
                offset[component] = forward[component]*length*amount+axis[component]*width;
            offset[1] += std::sin(amount*std::numbers::pi_v<float>)*key.rotation[0];
            if (step>0 && step<segments) {
                const auto& noise = pose->ribbonNoise[noiseFrame*24u+static_cast<unsigned>(step)];
                for (std::size_t component=0; component<3; ++component) offset[component] += noise[component]*corner[2];
            }
            const float along = offset[0]*forward[0]+offset[1]*forward[1]+offset[2]*forward[2];
            const Vec crossed {forward[1]*offset[2]-forward[2]*offset[1],
                forward[2]*offset[0]-forward[0]*offset[2],forward[0]*offset[1]-forward[1]*offset[0]};
            for (std::size_t component=0; component<3; ++component)
                offset[component] = (offset[component]*std::cos(twist)+crossed[component]*std::sin(twist)
                    +forward[component]*along*(1-std::cos(twist))+start[component])*particle.geometryUnits;
            return offset;
        };
        for (std::size_t plane=0; plane<2; ++plane) {
            const float firstWidth = corner[plane]*key.scale[plane];
            const float secondWidth = corner[plane+3]*key.scale[plane];
            if (firstWidth==0 && secondWidth==0) continue;
            const auto& axis = plane==0 ? right : up;
            for (int segment=0; segment<segments; ++segment) {
                const std::array<Vec,4> points {point(segment,axis,firstWidth),point(segment,axis,secondWidth),
                    point(segment+1,axis,secondWidth),point(segment+1,axis,firstWidth)};
                const float u0 = std::lerp(uv[0],uv[2],static_cast<float>(segment)/segments);
                const float u1 = std::lerp(uv[0],uv[2],static_cast<float>(segment+1)/segments);
                const std::array<std::array<float,2>,4> texture {{{u0,uv[1]},{u0,uv[3]},{u1,uv[3]},{u1,uv[1]}}};
                constexpr int order[] {0,1,3,3,1,2};
                for (const int index : order) vertex(points[index],texture[index],{},{1,1,1,1},true);
            }
        }
    } else if (particle.geometry == 15) {
        // 原46DAF0以父变换原点和当前粒子位置生成带状几何。
        Vec start {};
        const Vec end = translation;
        if (pose && pose->hasParent) {
            start = pose->parentPosition;
            for (auto& value : start) value *= particle.geometryUnits;
        } else if (!pose && beamLength > 0) {
            const float angle = direction*std::numbers::pi_v<float>/180;
            start = {-std::cos(angle)*beamLength,0,-std::sin(angle)*beamLength*2};
        }
        const Vec delta {end[0]-start[0],end[1]-start[1],end[2]-start[2]};
        const float length = std::sqrt(delta[0]*delta[0]+delta[1]*delta[1]+delta[2]*delta[2]);
        if (length > 0.0001f) {
            Vec side {-delta[2],0,delta[0]};
            float sideLength = std::hypot(side[0],side[2]);
            if (sideLength <= 0.0001f) { side = {1,0,0}; sideLength = 1; }
            for (auto& value : side) value /= sideLength;
            const float width = std::max(0.001f,std::abs(corner[3]-corner[0])*std::abs(key.scale[0])*particle.geometryUnits)*0.5f;
            constexpr int segments = 23;
            for (int segment=0; segment<segments; ++segment) {
                const auto point = [&](int step, float sign) -> Vec {
                    const float amount = static_cast<float>(step)/segments;
                    return {std::lerp(start[0],end[0],amount)+side[0]*width*sign,
                        std::lerp(start[1],end[1],amount),
                        std::lerp(start[2],end[2],amount)+side[2]*width*sign};
                };
                const float u0 = std::lerp(uv[0],uv[2],static_cast<float>(segment)/segments);
                const float u1 = std::lerp(uv[0],uv[2],static_cast<float>(segment+1)/segments);
                const std::array<Vec,4> points {point(segment,-1),point(segment+1,-1),point(segment+1,1),point(segment,1)};
                const std::array<std::array<float,2>,4> texture {{{u0,uv[1]},{u1,uv[1]},{u1,uv[3]},{u0,uv[3]}}};
                constexpr int order[] {0,1,2,0,2,3};
                for (const int index : order) vertex(points[index],texture[index],{},{1,1,1,1},true);
            }
        }
    } else if (particle.geometry == 7) {
        // 原 46BE70 为两片相互垂直的空间面片，第二片交换 X/Z。
        const std::array<std::array<float,2>,4> texture {{{uv[0],uv[1]},{uv[2],uv[1]},{uv[2],uv[3]},{uv[0],uv[3]}}};
        std::array<Vec,4> points {{{corner[0],corner[1],corner[2]},{corner[3],corner[1],corner[2]},
            {corner[3],corner[4],corner[2]},{corner[0],corner[4],corner[2]}}};
        quad(points,texture);
        for (auto& point : points) std::swap(point[0],point[2]);
        quad(points,texture);
    } else if (particle.geometry == 8) {
        // 原 46D060 / 46C6E0 为每圈24段的螺旋带，U、直径和高度沿角度递增。
        const float total = corner[2]*24;
        const int segments = static_cast<int>(total);
        for (int segment=0; segment<segments; ++segment) {
            const auto point = [&](int step, bool upper) -> Vec {
                const float angle = (360.0f-step*15.0f)*std::numbers::pi_v<float>/180;
                const float diameter = std::lerp(corner[0],corner[3],step/total);
                return {std::sin(angle)*diameter*0.5f,step*corner[4]+(upper ? corner[1] : 0),
                    std::cos(angle)*diameter*0.5f};
            };
            const float u0 = std::lerp(uv[0],uv[2],segment/total);
            const float u1 = std::lerp(uv[0],uv[2],(segment+1)/total);
            quad({point(segment,false),point(segment+1,false),point(segment+1,true),point(segment,true)},
                {{{u0,uv[3]},{u1,uv[3]},{u1,uv[1]},{u0,uv[1]}}});
        }
    } else if (particle.geometry == 0) {
        std::array<Vec,4> points {{{corner[0],corner[1],corner[2]},{corner[3],corner[1],corner[2]},
            {corner[3],corner[4],corner[5]},{corner[0],corner[4],corner[5]}}};
        if (particle.ground) for (auto& point : points) point = {point[0],0,-point[1]};
        quad(points,{{{uv[0],uv[1]},{uv[2],uv[1]},{uv[2],uv[3]},{uv[0],uv[3]}}});
    } else {
        // 原 46C770 为 24 段圆台，46C990 为 13 层球面，46D270 为地面环。
        const int rows = particle.geometry == 3 ? 13 : 1;
        for (int row=0; row<rows; ++row) {
            const float t0 = static_cast<float>(row)/rows, t1 = static_cast<float>(row+1)/rows;
            for (int segment=0; segment<24; ++segment) {
                const float s0 = static_cast<float>(segment)/24, s1 = static_cast<float>(segment+1)/24;
                const auto point = [&](float s, float t) -> Vec {
                    const float angle = (pose ? -s : s)*2*std::numbers::pi_v<float>;
                    if (particle.geometry == 3) {
                        if (!pose) {
                            const float latitude = (t-0.5f)*std::numbers::pi_v<float>;
                            return {std::cos(angle)*std::cos(latitude),std::sin(latitude),std::sin(angle)*std::cos(latitude)};
                        }
                        const float latitude = t*13*15*std::numbers::pi_v<float>/180;
                        if (t>=1) return {0,0,0};
                        const float radius = std::sin(latitude)*0.5f;
                        return {std::sin(angle)*radius,-std::cos(latitude)*0.5f,std::cos(angle)*radius};
                    }
                    const float radius = std::lerp(corner[3],corner[0],t)*(pose || particle.geometry==9 ? 0.5f : 1.0f);
                    const float y = particle.geometry == 9 ? 0 : std::lerp(corner[4],corner[1],t);
                    return pose ? Vec{std::sin(angle)*radius,y,std::cos(angle)*radius}
                        : Vec{std::cos(angle)*radius,y,std::sin(angle)*radius};
                };
                const auto texture = [&](float s, float t) {
                    return std::array<float,2>{std::lerp(uv[0],uv[2],s),std::lerp(uv[3],uv[1],t)};
                };
                quad({point(s0,t0),point(s1,t0),point(s1,t1),point(s0,t1)},
                    {texture(s0,t0),texture(s1,t0),texture(s1,t1),texture(s0,t1)});
            }
        }
    }
    if (batch.vertices.size() > first)
        batch.draws.push_back({particle.texture,static_cast<std::uint32_t>(first),
            static_cast<std::uint32_t>(batch.vertices.size()-first),particle.blend,particle.solid});
    return true;
}
struct NativeSample {
    const ClipData& data;
    particles::Scene& scene;
    const std::vector<particles::Pose>& poses;
    Vec root;
    std::uint64_t group;
};
NativeSample SampleNative(int index, int elapsed, int duration, const sora::NativeInput& input,
    sora::NativePlayback& playback)
{
    const auto* clip = FindClip(index);
    Require(clip && clip->native && elapsed>=0 && elapsed<duration && duration>0
        && std::isfinite(input.scale) && input.scale>0 && input.targets.size()<=20
        && input.selected>=0 && static_cast<std::size_t>(input.selected)<std::max<std::size_t>(1,input.targets.size())
        && std::isfinite(input.cameraZoom) && input.cameraZoom>0
        && std::ranges::all_of(input.camera,[](float value) { return std::isfinite(value); }));
    const auto& data = Data().clips[static_cast<std::size_t>(index)];
    const float units = data.units*input.scale;
    const float bodyHeight = 24.0f/(units*0.866025404f);
    Vec root = data.position;
    if (data.body) root[1] += bodyHeight;
    const auto local = [&](const std::array<float,2>& point) {
        Vec value {(point[0]-input.origin[0])/units,0,(point[1]-input.origin[1])*2/units};
        for (std::size_t axis=0; axis<3; ++axis) value[axis] -= root[axis];
        value = Rotate(value,{-data.rotation[0],0,0});
        value = Rotate(value,{0,-data.rotation[1],0});
        value = Rotate(value,{0,0,-data.rotation[2]});
        for (std::size_t axis=0; axis<3; ++axis) value[axis] /= data.scale[axis];
        return value;
    };
    particles::Context context;
    for (const auto& target : input.targets) context.targets.push_back(local(target.point));
    context.selected = static_cast<std::size_t>(data.selected);
    context.fallbackTarget = local(input.fallbackTarget);
    context.bodyHeight = bodyHeight/data.scale[1];
    context.rootHeight = root[1]/data.scale[1];
    context.finishAt = data.finishAt;
    context.flightDuration = data.flightDuration;
    const auto mixed = playback.seed ^ (static_cast<std::uint64_t>(index+1)*0x9e3779b97f4a7c15ull)
        ^ (static_cast<std::uint64_t>(input.selected+1)*0xbf58476d1ce4e5b9ull);
    auto& cached = playback.scenes[{index,input.selected}];
    if (cached.context!=context) {
        cached.context = context;
        cached.scene.reset();
        cached.failed = false;
    }
    Require(!cached.failed);
    try {
        if (!cached.scene) cached.scene = std::make_unique<particles::Scene>(Data().effects,data.effect,std::move(context),
            static_cast<std::uint32_t>(mixed^(mixed>>32)));
        const auto& poses = cached.scene->Sample(static_cast<double>(elapsed)*data.sourceDuration/duration);
        return {data,*cached.scene,poses,root,mixed|1ull};
    } catch (const std::exception&) {
        cached.scene.reset();
        cached.failed = true;
        throw;
    }
}
std::array<float,2> NativeWorldPoint(const NativeSample& sample, Vec point, const sora::NativeInput& input)
{
    const auto& data = sample.data;
    for (std::size_t axis=0; axis<3; ++axis) point[axis] *= data.scale[axis];
    point = Add(Rotate(point,data.rotation),sample.root);
    const float units = data.units*input.scale;
    return {input.origin[0]+point[0]*units,input.origin[1]+(point[2]*0.5f-point[1]*0.866025404f)*units};
}
} // namespace

const Recipe* FindRecipe(int tech, int recipients)
{
    const auto found = Data().recipes.find({tech,std::clamp(recipients,0,20)});
    if (found==Data().recipes.end() && recipients!=1) {
        const auto legacy = Data().recipes.find({tech,1});
        return legacy==Data().recipes.end() || legacy->second.native ? nullptr : &legacy->second;
    }
    return found == Data().recipes.end() ? nullptr : &found->second;
}
const Clip* FindClip(int index)
{
    return index>=0 && static_cast<std::size_t>(index)<Data().clips.size() ? &Data().clips[static_cast<std::size_t>(index)].clip : nullptr;
}
const std::string& CatalogError() { return Data().error; }
const std::vector<sora::Sound>& NativeSoundAssets() { return Data().sounds; }
std::vector<SoundCue> NativeSoundCues(int index, int previous, int elapsed, int duration,
    const sora::NativeInput& input, sora::NativePlayback& playback)
{
    std::vector<SoundCue> result;
    try {
        const auto sample = SampleNative(index,elapsed,duration,input,playback);
        for (const auto& sound : sample.scene.Sounds()) {
            const int at = static_cast<int>(std::lround(sound.at*duration/sample.data.sourceDuration));
            if (at>previous && at<=elapsed) result.push_back({sound.sound,at,
                sound.screen ? input.camera : NativeWorldPoint(sample,sound.position,input)});
        }
    } catch (const std::exception&) {
        result.clear();
    }
    return result;
}
std::optional<std::array<float,2>> NativeFocus(int index, int elapsed, int duration,
    const sora::NativeInput& input, sora::NativePlayback& playback)
{
    const auto* clip = FindClip(index);
    if (!clip || !clip->native || duration<=0 || elapsed<0 || elapsed>=duration) return std::nullopt;
    const auto& data = Data().clips[static_cast<std::size_t>(index)];
    if (data.flightDuration*duration/data.sourceDuration<240) return std::nullopt;
    try {
        const auto sample = SampleNative(index,elapsed,duration,input,playback);
        auto point = sample.scene.FlightFocus();
        if (!point) return std::nullopt;
        return NativeWorldPoint(sample,*point,input);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}
bool BuildNativeBatches(int index, int elapsed, int duration, const sora::NativeInput& input,
    sora::NativePlayback& playback, std::vector<render::SpatialBatch>& batches)
{
    batches.clear();
    const auto* clip = FindClip(index);
    if (!clip || !clip->native || elapsed<0 || elapsed>=duration || duration<=0
        || !std::isfinite(input.scale) || input.scale<=0 || input.targets.size()>20
        || input.selected<0 || static_cast<std::size_t>(input.selected)>=std::max<std::size_t>(1,input.targets.size())) return false;
    try {
        const auto sample = SampleNative(index,elapsed,duration,input,playback);
        const auto& data = sample.data;
        const auto& root = sample.root;
        const auto& poses = sample.poses;
        std::vector<const particles::Pose*> visible;
        for (const auto& pose : poses) visible.push_back(&pose);
        std::ranges::stable_sort(visible,[&data](const particles::Pose* first, const particles::Pose* second) {
            const auto solid = [](const particles::Pose* pose) {
                const auto material = pose->node->material;
                return !(material&0x400) && ((material&2) || !(material&(4|0x40)));
            };
            const bool firstScreen = (first->node->flags&0x10000)!=0, secondScreen = (second->node->flags&0x10000)!=0;
            if (firstScreen!=secondScreen) return !firstScreen;
            if (solid(first)!=solid(second)) return solid(first);
            const auto depth = [&data](const particles::Pose* pose) {
                auto point = pose->position;
                for (std::size_t axis=0; axis<3; ++axis) point[axis] *= data.scale[axis];
                point = Rotate(point,data.rotation);
                return point[2]*0.866025404f+point[1]*0.5f;
            };
            return depth(first)<depth(second);
        });
        std::size_t vertices = 0;
        const auto append = [&](render::SpatialBatch particle, const particles::Pose& pose, bool trailDraw = false) {
            if (particle.vertices.empty()) return;
            Require(particle.vertices.size()<=65535 && particle.draws.size()<=1024);
            vertices += particle.vertices.size();
            Require(vertices<=262144);
            for (auto& vertex : particle.vertices) {
                if (pose.node->flags&0x10000) {
                    // 原相机前方5单位的节点适配为随视口居中的等像素平面。
                    auto point = vertex.position;
                    for (std::size_t axis=0; axis<3; ++axis)
                        point[axis] = (point[axis]-pose.position[axis]*data.units)/(input.scale*input.cameraZoom);
                    point[0] += (input.camera[0]-input.origin[0])/input.scale;
                    point[1] -= (input.camera[1]-input.origin[1])/(input.scale*0.866025404f);
                    // 保留屏幕投影，把相机平面放在统一的前景深度。
                    const float screenY = point[2]*0.5f-point[1]*0.866025404f;
                    point[1] = -screenY*0.866025404f+1024.0f;
                    point[2] = screenY*0.5f+2048.0f*0.866025404f;
                    vertex.position = point;
                    vertex.split = 1;
                    continue;
                }
                auto point = vertex.position;
                for (std::size_t axis=0; axis<3; ++axis) point[axis] = point[axis]/data.units*data.scale[axis];
                point = Add(Rotate(point,data.rotation),root);
                for (auto& value : point) value *= data.units;
                vertex.position = point;
                if (pose.node->flags&0x10) {
                    auto center = pose.position;
                    for (std::size_t axis=0; axis<3; ++axis) center[axis] *= data.scale[axis];
                    vertex.split = (Rotate(center,data.rotation)[2]+root[2])*data.units;
                } else vertex.split = point[2];
            }
            for (auto& draw : particle.draws) {
                draw.sceneTexture = !trailDraw && pose.node->screenTexture;
                draw.repeat = !draw.sceneTexture && (trailDraw || pose.node->geometry!=10 || draw.repeat);
                draw.depthTest = trailDraw || (pose.node->material&0x20)==0;
                draw.solid = !trailDraw && (pose.node->material&0x400)==0;
                draw.cull = (trailDraw || pose.node->geometry==15 || (pose.node->material&0x800)) ? render::SpatialCull::None
                    : (pose.node->material&0x8000) ? render::SpatialCull::Clockwise : render::SpatialCull::CounterClockwise;
            }
            const bool screenOverlay = (pose.node->flags&0x10000)!=0;
            if (batches.empty() || batches.back().screenOverlay!=screenOverlay
                || batches.back().vertices.size()+particle.vertices.size()>65535
                || batches.back().draws.size()+particle.draws.size()>1024) batches.emplace_back();
            auto& batch = batches.back();
            batch.screenOverlay = screenOverlay;
            const auto first = static_cast<std::uint32_t>(batch.vertices.size());
            batch.vertices.insert(batch.vertices.end(),particle.vertices.begin(),particle.vertices.end());
            for (auto& draw : particle.draws) {
                draw.first += first;
                if (!batch.draws.empty()) {
                    auto& previous = batch.draws.back();
                    if (previous.first+previous.count==draw.first && previous.texture==draw.texture
                        && previous.blend==draw.blend && previous.solid==draw.solid && previous.repeat==draw.repeat
                        && previous.depthTest==draw.depthTest && previous.sceneTexture==draw.sceneTexture
                        && previous.cull==draw.cull) {
                        previous.count += draw.count;
                        continue;
                    }
                }
                batch.draws.push_back(std::move(draw));
            }
        };
        for (const auto* pose : visible) {
            const auto& node = *pose->node;
            Particle particle;
            particle.geometry = node.geometry; particle.model = node.model;
            particle.texture = node.texture; particle.corners = node.corners; particle.uv = node.uv;
            particle.geometryUnits = data.units; particle.positionUnits = data.units;
            particle.blend = (node.material&2) ? render::SpatialBlend::Alpha
                : (node.material&4) ? render::SpatialBlend::Additive
                : (node.material&0x40) ? render::SpatialBlend::Multiply : render::SpatialBlend::Alpha;
            particle.solid = node.geometry==10 && particle.blend==render::SpatialBlend::Alpha && !(node.material&0x400);
            Key key {0,pose->position,pose->rotation,pose->scale,pose->color};
            render::SpatialBatch body;
            // 零RGB加色仍可能写入深度，仅无深度贡献时省略。
            const bool blackAdditive = particle.blend==render::SpatialBlend::Additive
                && (node.material&(0x20|0x400))!=0
                && pose->color[0]==0 && pose->color[1]==0 && pose->color[2]==0
                && pose->secondary[0]==0 && pose->secondary[1]==0 && pose->secondary[2]==0;
            if (pose->active && pose->color[3]>0 && !blackAdditive) {
                Require(Geometry(particle,key,pose->age,0,0,body,pose));
            }
            append(std::move(body),*pose);
            if (pose->trail.size()<2) continue;
            render::SpatialBatch trail;
            for (std::size_t segment=1; segment<pose->trail.size(); ++segment) {
                constexpr std::size_t order[] {0,1,2,0,2,3};
                const auto& previous = pose->trail[segment-1];
                const auto& current = pose->trail[segment];
                const std::array<particles::Vec,4> points {previous.left,current.left,current.right,previous.right};
                const std::array<particles::Color,4> colors {previous.color,current.color,current.color,previous.color};
                const std::array<float,4> ages {previous.age,current.age,current.age,previous.age};
                for (const auto corner : order) {
                    auto color = colors[corner];
                    color[3] *= std::clamp(1-ages[corner]/node.trailDuration,0.0f,1.0f);
                    auto point = points[corner];
                    for (auto& value : point) value *= data.units;
                    const std::array<float,2> uv {corner<2 ? node.uv[0] : node.uv[2],node.uv[3]};
                    trail.vertices.push_back({point,uv,color,point[2]});
                }
            }
            trail.draws.push_back({node.texture,0,static_cast<std::uint32_t>(trail.vertices.size()),
                render::SpatialBlend::Additive,false,true});
            append(std::move(trail),*pose,true);
        }
        for (auto& batch : batches) batch.depthGroup = sample.group;
        return true;
    } catch (const std::exception&) {
        batches.clear();
        return false;
    }
}
bool BuildBatch(int index, int elapsed, int duration, render::SpatialBatch& batch, float direction, float beamLength)
{
    const auto* clip = FindClip(index);
    if (!clip || elapsed < 0 || elapsed >= duration || duration <= 0 || (!std::isfinite(direction) || !std::isfinite(beamLength) || beamLength < 0 || beamLength > 16384)) return false;
    const auto& data = Data().clips[static_cast<std::size_t>(index)];
    const float clock = static_cast<float>(elapsed)*clip->duration/duration;
    struct Visible { const Particle* particle; Key key; float depth; float clock; };
    std::vector<Visible> visible;
    for (const auto& particle : data.particles) {
        if (clock < particle.at || clock >= particle.at+particle.duration) continue;
        auto key = Sample(particle,clock-particle.at);
        // 弹道角度来自屏幕顺时针坐标，空间面片采用右手系 Y 向上。
        if (clip->faceMotion && particle.geometry == 0 && !particle.ground) key.rotation[2] -= direction;
        if (key.color[3] <= 0) continue;
        visible.push_back({&particle,key,key.position[2]*0.866025404f+key.position[1]*0.5f,clock-particle.at});
    }
    std::ranges::stable_sort(visible,[](const Visible& first, const Visible& second) {
        const bool firstSolid = first.particle->solid, secondSolid = second.particle->solid;
        if (firstSolid != secondSolid) return firstSolid;
        return first.depth < second.depth;
    });
    batch.vertices.clear(); batch.draws.clear();
    for (const auto& item : visible) {
        if (!Geometry(*item.particle,item.key,item.clock,direction,beamLength,batch) || batch.vertices.size() > 65535) {
            batch.vertices.clear(); batch.draws.clear(); return false;
        }
    }
    return true;
}

} // namespace cg::tactical::spatial

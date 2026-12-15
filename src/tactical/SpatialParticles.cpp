// UTF-8。原EF八槽发射图、父子粒子、连续曲线及固定动作时钟重放。
#include "SpatialParticles.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <map>
#include <numbers>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace cg::tactical::spatial::particles {
namespace {
constexpr double kStep = 1000.0/60.0;
constexpr std::size_t kParticleLimit = 32768;
constexpr double kClockLimit = 120000;
constexpr float kCosTilt = 0.866025404f;

void Require(bool condition)
{
    if (!condition) throw std::runtime_error("invalid spatial particle data");
}
bool Finite(const Vec& vector)
{
    return std::ranges::all_of(vector,[](float value) { return std::isfinite(value); });
}
Vec Add(Vec first, const Vec& second)
{
    for (std::size_t axis=0; axis<3; ++axis) first[axis] += second[axis];
    return first;
}
Vec Subtract(Vec first, const Vec& second)
{
    for (std::size_t axis=0; axis<3; ++axis) first[axis] -= second[axis];
    return first;
}
Vec Normalize(Vec value)
{
    const float length = std::hypot(value[0],value[1],value[2]);
    if (length > 0.000001f) for (auto& component : value) component /= length;
    return value;
}
Vec Cross(const Vec& first, const Vec& second)
{
    return {first[1]*second[2]-first[2]*second[1],first[2]*second[0]-first[0]*second[2],
        first[0]*second[1]-first[1]*second[0]};
}
Vec Rotate(Vec point, const Vec& degrees)
{
    constexpr float radians = std::numbers::pi_v<float>/180;
    const float yaw=degrees[0]*radians, pitch=degrees[1]*radians, roll=degrees[2]*radians;
    point = {point[0]*std::cos(roll)-point[1]*std::sin(roll),
        point[0]*std::sin(roll)+point[1]*std::cos(roll),point[2]};
    point = {point[0],point[1]*std::cos(pitch)-point[2]*std::sin(pitch),
        point[1]*std::sin(pitch)+point[2]*std::cos(pitch)};
    return {point[0]*std::cos(yaw)+point[2]*std::sin(yaw),point[1],
        -point[0]*std::sin(yaw)+point[2]*std::cos(yaw)};
}
Vec Oriented(const Pose& pose, Vec point, bool normal)
{
    const auto& node = *pose.node;
    point = Rotate(point,node.rotation);
    for (std::size_t axis=0; axis<3; ++axis) {
        if (normal) point[axis] = std::abs(pose.scale[axis]) > 0.000001f ? point[axis]/pose.scale[axis] : 0;
        else point[axis] *= pose.scale[axis];
    }
    if (node.flags&0x10) {
        Vec rotation = pose.rotation;
        if (node.flags100&0x10) {
            const float x=pose.motion[0], y=pose.motion[2]*0.5f-pose.motion[1]*kCosTilt;
            rotation = {0,0,180};
            if (std::hypot(x,y)>0.000001f) rotation[2] = -90-std::atan2(y,x)*180/std::numbers::pi_v<float>;
        }
        point = Rotate(point,rotation);
        return {point[0],point[1]*kCosTilt+point[2]*0.5f,-point[1]*0.5f+point[2]*kCosTilt};
    }
    if (node.flags&0x1000) return Rotate(point,{0,pose.rotation[1]+10,pose.rotation[2]});
    point = Rotate(point,pose.rotation);
    if (node.flags&0x10000)
        return {point[0],point[1]*kCosTilt+point[2]*0.5f,-point[1]*0.5f+point[2]*kCosTilt};
    if (((node.flags100&0x10) || (node.flags&0x8000))
        && std::hypot(pose.motion[0],pose.motion[1],pose.motion[2])>0.000001f) {
        auto forward = Normalize(pose.motion);
        if ((node.flags100&0x10)==0) for (auto& value : forward) value = -value;
        Vec right = Normalize(Cross({0,1,0},forward));
        if (std::hypot(right[0],right[1],right[2])<=0.000001f) right = {1,0,0};
        const auto up = Cross(forward,right);
        return {point[0]*right[0]+point[1]*up[0]+point[2]*forward[0],
            point[0]*right[1]+point[1]*up[1]+point[2]*forward[1],
            point[0]*right[2]+point[1]*up[2]+point[2]*forward[2]};
    }
    return point;
}

class Reader {
public:
    explicit Reader(const std::filesystem::path& path) : input_(path,std::ios::binary)
    {
        Require(input_.is_open());
        remaining_ = static_cast<std::size_t>(std::filesystem::file_size(path));
        Require(remaining_>=16 && remaining_<=16*1024*1024);
    }
    void Bytes(char* destination, std::size_t count)
    {
        Require(count<=remaining_);
        input_.read(destination,static_cast<std::streamsize>(count));
        Require(input_.good());
        remaining_ -= count;
    }
    std::uint32_t Unsigned()
    {
        std::array<unsigned char,4> raw {};
        Bytes(reinterpret_cast<char*>(raw.data()),raw.size());
        return static_cast<std::uint32_t>(raw[0]) | (static_cast<std::uint32_t>(raw[1])<<8)
            | (static_cast<std::uint32_t>(raw[2])<<16) | (static_cast<std::uint32_t>(raw[3])<<24);
    }
    std::string Name()
    {
        const auto length = Unsigned();
        Require(length>0 && length<=64);
        std::string result(length,'\0');
        Bytes(result.data(),result.size());
        Require(result.find("..") == std::string::npos && std::ranges::all_of(result,[](char value) {
            return (value>='a' && value<='z') || (value>='0' && value<='9') || value=='_' || value=='.';
        }));
        return result;
    }
    bool Finished() const { return remaining_==0; }
private:
    std::ifstream input_;
    std::size_t remaining_ = 0;
};

using RawEffect = std::array<std::uint8_t,0x4bd0>;
std::uint32_t Unsigned(std::span<const std::uint8_t> raw, std::size_t at)
{
    Require(at<=raw.size() && raw.size()-at>=4);
    return static_cast<std::uint32_t>(raw[at]) | (static_cast<std::uint32_t>(raw[at+1])<<8)
        | (static_cast<std::uint32_t>(raw[at+2])<<16) | (static_cast<std::uint32_t>(raw[at+3])<<24);
}
std::uint16_t Short(std::span<const std::uint8_t> raw, std::size_t at)
{
    Require(at<=raw.size() && raw.size()-at>=2);
    return static_cast<std::uint16_t>(raw[at] | (static_cast<unsigned>(raw[at+1])<<8));
}
float Number(std::span<const std::uint8_t> raw, std::size_t at, float low=-4096, float high=4096)
{
    const auto value = std::bit_cast<float>(Unsigned(raw,at));
    Require(std::isfinite(value) && value>=low && value<=high);
    return value;
}
Vec Vector(std::span<const std::uint8_t> raw, std::size_t at, float limit=4096)
{
    return {Number(raw,at,-limit,limit),Number(raw,at+4,-limit,limit),Number(raw,at+8,-limit,limit)};
}
std::string FixedName(std::span<const std::uint8_t> raw, std::size_t at, std::size_t length)
{
    Require(at<=raw.size() && length<=raw.size()-at);
    std::string result;
    bool ended = false;
    for (std::size_t index=0; index<length; ++index) {
        const auto value = raw[at+index];
        if (value==0) { ended=true; break; }
        Require((value>='a' && value<='z') || (value>='A' && value<='Z')
            || (value>='0' && value<='9') || value=='_' || value=='.');
        result.push_back(static_cast<char>(value>='A' && value<='Z' ? value-'A'+'a' : value));
    }
    Require(ended && result.find("..") == std::string::npos);
    return result;
}
std::wstring Texture(const std::filesystem::path& root, const std::string& reference, bool& missing)
{
    const auto name = reference.empty() ? std::string("white.png") : std::filesystem::path(reference).stem().string()+".png";
    auto path = root/name;
    missing = !std::filesystem::is_regular_file(path);
    if (missing) {
        Require(name == "m_zin2_1.png");
        // 原4432B0保留加载失败的NULL槽，4B1560继续按顶点颜色绘制。
        path = root/L"white.png";
    }
    Require(std::filesystem::is_regular_file(path) && std::filesystem::file_size(path)>0
        && std::filesystem::file_size(path)<=8*1024*1024);
    return path.wstring();
}
std::vector<VectorKey> ReadCurve(std::span<const std::uint8_t> raw, std::size_t at, std::size_t countAt, float limit=4096)
{
    const auto count = raw[countAt];
    Require(count<=4);
    std::vector<VectorKey> result;
    for (std::size_t index=0; index<count; ++index) {
        const auto offset = at+index*36;
        VectorKey key {Unsigned(raw,offset),Unsigned(raw,offset+4),Vector(raw,offset+12,limit),Vector(raw,offset+24,limit)};
        Require(key.flags<=255 && key.at<=120000 && (result.empty() || key.at>=result.back().at));
        result.push_back(key);
    }
    return result;
}
std::vector<ColorKey> ReadColors(std::span<const std::uint8_t> raw, std::size_t at, std::size_t countAt)
{
    const auto count = raw[countAt];
    Require(count<=4);
    std::vector<ColorKey> result;
    for (std::size_t index=0; index<count; ++index) {
        const auto offset = at+index*16;
        ColorKey key;
        key.at = Unsigned(raw,offset+4);
        key.spread = Short(raw,offset+8);
        key.value = {raw[offset+13]/255.0f,raw[offset+14]/255.0f,raw[offset+15]/255.0f,raw[offset+12]/255.0f};
        Require(key.at<=120000 && (result.empty() || key.at>=result.back().at));
        result.push_back(key);
    }
    return result;
}
Node ReadNode(const RawEffect& effect, std::size_t index, const std::map<std::string,int>& models,
    const std::filesystem::path& root, std::vector<std::string>& missing, const std::string& effectName)
{
    const std::span<const std::uint8_t> raw(effect.data()+0x64+index*0x3f4,0x3f4);
    Node node;
    node.enabled = (raw[0x54]&2)!=0;
    if (!node.enabled) return node;
    node.material = Short(raw,0x4e); node.flags = Unsigned(raw,0x58); node.flags100 = Unsigned(raw,0x100);
    node.geometry = raw[0x5c]; node.mode = raw[0xd4];
    Require(node.geometry==0 || node.geometry==1 || node.geometry==3 || node.geometry==4 || node.geometry==5
        || node.geometry==7 || node.geometry==8 || node.geometry==9 || node.geometry==10 || node.geometry==13 || node.geometry==15);
    Require(node.mode==0 || node.mode==1 || node.mode==3 || node.mode==4 || node.mode==6);
    node.lifetime = Number(raw,0x60,0,120000);
    node.gravity = Number(raw,0xcc); node.bounce = Number(raw,0xd8);
    node.velocityLow = Number(raw,0xc4); node.velocityHigh = Number(raw,0xc8);
    node.trailDuration = Number(raw,0x68,0,120000);
    node.rotation = Vector(raw,0x6c); node.noiseAmplitude = Vector(raw,0x78);
    node.noiseLow = Vector(raw,0x8c); node.noiseHigh = Vector(raw,0x98);
    node.noisePhase = {Short(raw,0x84),Short(raw,0x86),Short(raw,0x88)};
    node.curves[0] = ReadCurve(raw,0x104,0x194); node.curves[1] = ReadCurve(raw,0x198,0x228,36000);
    node.curves[2] = ReadCurve(raw,0x22c,0x2bc,1024); node.curves[3] = ReadCurve(raw,0x2c0,0x350,36000);
    node.colors[0] = ReadColors(raw,0x354,0x394); node.colors[1] = ReadColors(raw,0x398,0x3d8);
    for (std::size_t axis=0; axis<6; ++axis) node.corners[axis] = Number(raw,0x24+axis*4);
    for (std::size_t axis=0; axis<4; ++axis) node.uv[axis] = Number(raw,0x3c+axis*4,0,1);
    Require(node.geometry!=8 || (node.corners[2]>=1.0f/24 && node.corners[2]<=16));
    node.uvMode = Short(raw,0x3dc); Require(node.uvMode<=2);
    node.uvSpeed = {Number(raw,0x3e0),Number(raw,0x3e4)};
    node.uvPeriod = Unsigned(raw,0x3e8); Require(node.uvPeriod<=120000);
    node.lastUvFrame = raw[0x3f0]; node.resetUvFrame = raw[0x3f1];
    node.sound = Short(raw,0xfc);
    node.screenTexture = (node.material&0x2000)!=0;
    const bool hidden = (node.material&1)!=0;
    bool absent = false;
    if (node.geometry==10) {
        const auto reference = FixedName(raw,0x11,16);
        const auto model = models.find(reference);
        Require(model!=models.end());
        node.model = model->second;
        node.texture = Texture(root,"",absent);
    } else {
        Require(raw[0x21]<4);
        node.texture = Texture(root,hidden || node.screenTexture ? "" : FixedName(effect,raw[0x21]*16,16),absent);
    }
    node.drawable = !hidden;
    if (absent) missing.push_back(effectName+"/"+std::to_string(index)+"/m_zin2_1.bmp");
    for (std::size_t slot=0; slot<8; ++slot) {
        const auto offset = 0x3fa4+index*0xc0+slot*0x18;
        const std::span<const std::uint8_t> connection(effect.data()+offset,0x18);
        auto& edge = node.connections[slot];
        edge.kind=connection[0]; edge.target=connection[1]; edge.repeats=connection[2]; edge.count=connection[3];
        if (!edge.repeats || !edge.count) continue;
        Require(edge.kind<=1 && edge.target<(edge.kind ? 2 : 16));
        edge.start=Number(connection,4,0,120000); edge.period=Number(connection,8,0,120000);
        edge.variance=Number(connection,12,0,120000); edge.trigger=connection[16]; edge.anchor=connection[17];
        edge.initialClock=Number(connection,20,0,120000);
        Require(edge.trigger<=2 && (edge.anchor==0 || edge.anchor==1 || edge.anchor==2 || edge.anchor==3 || edge.anchor==5 || edge.anchor==6));
    }
    return node;
}

class Random {
public:
    explicit Random(std::uint32_t seed) : state_(seed) {}
    std::uint32_t Next() { state_=state_*0x015a4e35u+1u; return (state_>>16)&0x7fffu; }
    std::uint32_t Bounded(std::uint32_t count) { return count ? Next()%count : 0; }
    float Between(float low, float high) { return low+(high-low)*static_cast<float>(Bounded(100))*0.01f; }
    Vec Vector(const Vec& low, const Vec& high)
    {
        return {Between(low[0],high[0]),Between(low[1],high[1]),Between(low[2],high[2])};
    }
private:
    std::uint32_t state_;
};
struct VectorState {
    std::size_t index = 0;
    double phase = 0, inverse = 0;
    Vec start {}, end {}, current {};
};
struct ColorState {
    std::size_t index = 0;
    double phase = 0, inverse = 0;
    Color current {};
};
struct EmitterState { double elapsed = 0; std::uint8_t count = 0; bool started = false; };
struct Instance {
    int effect = -1, node = -1, parent = -1;
    unsigned ordinal = 0;
    std::uint8_t randomByte = 0;
    bool active = true, emittersActive = true;
    double age = 0, bounceAge = 0, duration = 0, lifePhase = 0;
    Vec origin {}, world {}, previous {}, noisePhase {}, noiseAmplitude {}, noiseSpeed {};
    std::array<VectorState,4> curves;
    std::array<ColorState,2> colors;
    std::array<EmitterState,8> emitters;
    std::array<float,2> uv {};
    std::uint32_t uvRemaining = 0;
    unsigned uvFrame = 0;
    float velocity = 0;
    double trailClock = 0;
    std::vector<TrailPoint> trail;
};
struct Birth { int effect, node, parent; Vec origin; unsigned ordinal; };
} // namespace

Library Load(const std::filesystem::path& path, std::size_t modelCount)
{
    Reader reader(path);
    std::array<char,8> magic {};
    reader.Bytes(magic.data(),magic.size());
    Require(std::string_view(magic.data(),magic.size())=="ARCEFN01" && reader.Unsigned()==1);
    const auto models = reader.Unsigned();
    Require(models==modelCount && models>0 && models<=128);
    std::map<std::string,int> references;
    for (std::uint32_t index=0; index<models; ++index) {
        const auto name = reader.Name();
        Require(name.ends_with(".x") && references.emplace(name,static_cast<int>(index)).second);
    }
    const auto count = reader.Unsigned();
    Require(count>0 && count<=256);
    Library result;
    std::map<std::string,bool> names;
    result.effects.reserve(count);
    for (std::uint32_t index=0; index<count; ++index) {
        Effect effect;
        effect.name = reader.Name();
        Require(effect.name.ends_with("._ef") && names.emplace(effect.name,true).second);
        for (auto& child : effect.children) {
            child = std::bit_cast<std::int32_t>(reader.Unsigned());
            Require(child>=-1 && child<static_cast<int>(count));
        }
        RawEffect raw {};
        reader.Bytes(reinterpret_cast<char*>(raw.data()),raw.size());
        effect.flags = Short(raw,0x60);
        for (std::size_t node=0; node<16; ++node)
            effect.nodes[node] = ReadNode(raw,node,references,path.parent_path(),result.missing,effect.name);
        Require(effect.nodes[0].enabled);
        result.effects.push_back(std::move(effect));
    }
    Require(reader.Finished());
    // 原包的实际连接是有向无环图，拒绝未知循环，保护初始化时的零时刻发射。
    std::vector<std::uint8_t> visits(result.effects.size()*16,0);
    const auto visit = [&](auto&& self, int effectIndex, int nodeIndex) -> void {
        const auto identity = static_cast<std::size_t>(effectIndex)*16+static_cast<std::size_t>(nodeIndex);
        Require(visits[identity]!=1);
        if (visits[identity]==2) return;
        visits[identity]=1;
        const auto& effect = result.effects[static_cast<std::size_t>(effectIndex)];
        const auto& node = effect.nodes[static_cast<std::size_t>(nodeIndex)];
        if (node.enabled) for (const auto& edge : node.connections) {
            if (!edge.count || !edge.repeats) continue;
            if (edge.kind==0) self(self,effectIndex,edge.target);
            else if (effect.children[edge.target]>=0) self(self,effect.children[edge.target],0);
        }
        visits[identity]=2;
    };
    for (std::size_t index=0; index<result.effects.size(); ++index) visit(visit,static_cast<int>(index),0);
    return result;
}

Vec TransformPoint(const Pose& pose, Vec point)
{
    point = Add(Oriented(pose,point,false),pose.position);
    if (pose.node->flags&8) point = Add(point,{0,0.175f,0.35f*kCosTilt});
    return point;
}
Vec TransformNormal(const Pose& pose, Vec normal)
{
    return Normalize(Oriented(pose,normal,true));
}

struct Scene::State {
    const Library& library;
    int root;
    Context context;
    std::uint32_t seed;
    Random random;
    std::uint32_t tick = 0;
    double clock = 0;
    bool finishing = false;
    bool snapshotReady = false;
    std::vector<Instance> instances;
    std::vector<Pose> poses;
    std::vector<SoundEvent> sounds;
    std::array<Vec,240> ribbonNoise {};

    State(const Library& source, int effect, Context parameters, std::uint32_t initialSeed)
        : library(source), root(effect), context(std::move(parameters)), seed(initialSeed), random(initialSeed)
    {
        Require(effect>=0 && static_cast<std::size_t>(effect)<library.effects.size());
        Require(context.targets.size()<=20 && context.selected<=20);
        Require(std::isfinite(context.bodyHeight) && context.bodyHeight>=0 && context.bodyHeight<=4096
            && std::isfinite(context.rootHeight) && std::abs(context.rootHeight)<=4096);
        Require(std::isfinite(context.finishAt) && context.finishAt>=-1 && context.finishAt<=kClockLimit
            && std::isfinite(context.flightDuration) && context.flightDuration>=0 && context.flightDuration<=kClockLimit);
        for (const auto& target : context.targets) Require(Finite(target));
        Require(Finite(context.fallbackTarget));
        // 原46B230预生成10组、每组24个[-0.4,0.4)扰动点。
        Random ribbonRandom(seed);
        for (auto& point : ribbonNoise) point = ribbonRandom.Vector({-0.4f,-0.4f,-0.4f},{0.4f,0.4f,0.4f});
        instances.reserve(256);
        Spawn({root,0,-1,{0,0,0},0});
    }
    const Node& Definition(const Instance& instance) const
    {
        return library.effects[static_cast<std::size_t>(instance.effect)].nodes[static_cast<std::size_t>(instance.node)];
    }
    Vec Target(std::size_t index, bool body) const
    {
        // 原序号越界时返回原角色0，战棋上下文提供对应角色的位置。
        auto result = index<context.targets.size() ? context.targets[index] : context.fallbackTarget;
        if (body) result[1] += context.bodyHeight;
        return result;
    }
    Vec VectorValue(Instance& instance, std::size_t kind, std::size_t index, unsigned ordinal)
    {
        auto& curve = instance.curves[kind];
        const auto& key = Definition(instance).curves[kind][index];
        if (kind==0 && (key.flags&2)) {
            const float radius = random.Between(key.low[2],key.high[2]);
            const float y = random.Between(key.low[1],key.high[1]);
            const float angle = random.Between(key.low[0],key.high[0])*static_cast<float>(instance.ordinal)*std::numbers::pi_v<float>/180;
            return {std::sin(angle)*radius,y,std::cos(angle)*radius};
        }
        auto result = random.Vector(key.low,key.high);
        if (kind==0) {
            if (key.flags&0x44) return Add(result,Target((key.flags&0x40) ? context.selected : instance.ordinal,(key.flags&0x80)==0));
            for (std::size_t axis=0; axis<3; ++axis)
                if (key.flags&(8u<<axis)) result[axis] = random.Between(key.low[axis],key.high[axis])*static_cast<float>(instance.ordinal);
            if (key.flags&1) result = Add(result,Subtract(curve.current,instance.origin));
            return Add(result,instance.origin);
        }
        if (kind==2) {
            if (key.flags&2) result = {result[0],result[0],result[0]};
        } else {
            const std::array<unsigned,3> masks {2,4,kind==1 ? 8u : 16u};
            for (std::size_t axis=0; axis<3; ++axis)
                if (key.flags&masks[axis]) result[axis] *= static_cast<float>(ordinal);
        }
        return (key.flags&1) ? Add(result,curve.current) : result;
    }
    void SetupVector(Instance& instance, std::size_t kind, bool first)
    {
        auto& curve = instance.curves[kind];
        const auto& node = Definition(instance);
        const auto& keys = node.curves[kind];
        if (keys.empty()) return;
        const unsigned ordinal = first ? instance.ordinal : 0;
        curve.start = first ? VectorValue(instance,kind,0,ordinal) : curve.end;
        if (!first && kind==0 && node.gravity!=0) curve.start[1] = -context.rootHeight;
        if (first) curve.current = curve.start;
        curve.end = curve.index+1<keys.size() ? VectorValue(instance,kind,curve.index+1,ordinal) : curve.start;
        double duration = curve.index+1<keys.size() ? keys[curve.index+1].at-keys[curve.index].at : 0;
        if ((node.mode==1 || node.mode==4) && duration>0 && (kind==0 || kind==3)) {
            if (kind==0) {
                const auto delta = Subtract(curve.start,curve.end);
                duration = context.flightDuration>0 ? context.flightDuration
                    : std::hypot(delta[0],delta[1],delta[2])*node.lifetime;
                instance.duration = duration;
                instance.lifePhase = 0;
            } else duration = instance.duration;
        }
        curve.phase = 0;
        curve.inverse = duration>0 ? 1/duration : 0;
    }
    void SetupColor(Instance& instance, std::size_t kind)
    {
        auto& curve = instance.colors[kind];
        const auto& keys = Definition(instance).colors[kind];
        if (keys.empty()) return;
        curve.current = keys[std::min(curve.index,keys.size()-1)].value;
        curve.phase=0; curve.inverse=0;
        if (curve.index+1<keys.size()) {
            const auto& first = keys[curve.index];
            const auto& second = keys[curve.index+1];
            const double duration = second.at-first.at+random.Bounded(second.spread);
            if (duration>0) curve.inverse = 1/duration;
        }
    }
    void AdvanceVector(Instance& instance, std::size_t kind, double elapsed)
    {
        auto& curve = instance.curves[kind];
        const auto& keys = Definition(instance).curves[kind];
        if (keys.size()>1 && curve.index<keys.size()) {
            curve.phase += elapsed*curve.inverse;
            if (curve.phase>=1) {
                curve.phase=1;
                ++curve.index;
                if (curve.index+1<keys.size()) SetupVector(instance,kind,false);
                else curve.start=curve.end;
            }
        }
        const auto amount = static_cast<float>(curve.phase);
        for (std::size_t axis=0; axis<3; ++axis) curve.current[axis] = std::lerp(curve.start[axis],curve.end[axis],amount);
    }
    void AdvanceColor(Instance& instance, std::size_t kind, double elapsed)
    {
        auto& curve = instance.colors[kind];
        const auto& keys = Definition(instance).colors[kind];
        if (keys.size()<2 || curve.index+1>=keys.size()) return;
        curve.phase += elapsed*curve.inverse;
        if (curve.phase>=1) { ++curve.index; SetupColor(instance,kind); }
        if (curve.index+1<keys.size()) for (std::size_t axis=0; axis<4; ++axis) {
            const float value = std::lerp(keys[curve.index].value[axis],keys[curve.index+1].value[axis],static_cast<float>(curve.phase));
            curve.current[axis] = std::floor(std::clamp(value,0.0f,1.0f)*255)/255;
        }
    }
    void Uv(Instance& instance, double elapsed)
    {
        const auto& node = Definition(instance);
        if (node.uvMode==1) {
            const double frame = instance.bounceAge*0.1;
            for (std::size_t axis=0; axis<2; ++axis)
                instance.uv[axis] = static_cast<float>(std::trunc(frame)*node.uvSpeed[axis]-std::trunc(frame*node.uvSpeed[axis]));
        } else if (node.uvMode==2) {
            if (!node.uvPeriod) return;
            const auto delta = static_cast<std::uint32_t>(elapsed);
            if (instance.uvRemaining>delta) { instance.uvRemaining-=delta; return; }
            instance.uvRemaining=node.uvPeriod;
            const float width=node.uv[2]-node.uv[0], height=node.uv[3]-node.uv[1];
            if (width==0 || height==0) return;
            instance.uv[0] += width;
            if (instance.uv[0]>=1) { instance.uv[0]=0; instance.uv[1]+=height; }
            const int columns = static_cast<int>(1/width);
            if (columns<=0) return;
            const int frame = static_cast<int>(instance.uv[0]/width)+static_cast<int>(instance.uv[1]/height)*columns;
            if (frame>node.lastUvFrame) instance.uv = {static_cast<float>(node.resetUvFrame%columns)*width,
                static_cast<float>(node.resetUvFrame/columns)*height};
        } else instance.uv = {(node.uv[2]-node.uv[0])*static_cast<float>(instance.uvFrame),0};
    }
    bool Position(Instance& instance)
    {
        const auto& node = Definition(instance);
        auto point = instance.curves[0].current;
        if (instance.active) for (std::size_t axis=0; axis<3; ++axis) {
            if (instance.noiseSpeed[axis]!=0) {
                const auto degrees = static_cast<int>(instance.age*instance.noiseSpeed[axis])%360;
                const float angle = static_cast<float>(degrees)*std::numbers::pi_v<float>/180+instance.noisePhase[axis];
                point[axis] += std::sin(angle)*instance.noiseAmplitude[axis];
            }
        }
        instance.curves[0].current = point;
        const bool collision = Gravity(instance);
        instance.world = Rotate(instance.curves[0].current,instance.curves[3].current);
        if (instance.parent>=0) {
            const auto& parent = instances[static_cast<std::size_t>(instance.parent)];
            if (node.mode==6) instance.world = parent.world;
            else if (node.mode==3) instance.world = Add(instance.world,parent.world);
        }
        Require(Finite(instance.world));
        return collision;
    }
    Pose MakePose(const Instance& instance) const
    {
        Pose result;
        result.node=&Definition(instance); result.position=instance.world;
        result.scale=instance.curves[2].current; result.rotation=instance.curves[1].current;
        result.motion=Subtract(instance.world,instance.previous);
        result.color=instance.colors[0].current; result.secondary=instance.colors[1].current;
        if ((result.node->material&2)==0 && (result.node->material&(4|0x40))) result.color[3]=1;
        result.uvOffset=instance.uv; result.age=static_cast<float>(instance.age);
        result.hasParent=instance.parent>=0;
        result.active=instance.active;
        result.parentPosition=result.hasParent ? instances[static_cast<std::size_t>(instance.parent)].world : Vec{};
        result.trail=instance.trail;
        result.randomByte=instance.randomByte; result.ribbonNoise=ribbonNoise;
        return result;
    }
    void Trail(Instance& instance, double elapsed)
    {
        const auto& node = Definition(instance);
        if ((node.flags&0x40)==0 || node.trailDuration<=0) return;
        for (auto& point : instance.trail) point.age += static_cast<float>(elapsed);
        std::erase_if(instance.trail,[&node](const TrailPoint& point) { return point.age>=node.trailDuration; });
        if (!instance.active) return;
        instance.trailClock += elapsed;
        if (!instance.trail.empty() && instance.trailClock<40) return;
        instance.trailClock=0;
        const auto pose = MakePose(instance);
        if (instance.trail.size()>=128) instance.trail.erase(instance.trail.begin());
        instance.trail.push_back({TransformPoint(pose,{-0.5f,0,0}),TransformPoint(pose,{0.5f,0,0}),pose.color,0});
    }
    bool Gravity(Instance& instance)
    {
        const auto& node = Definition(instance);
        if (node.gravity==0 || !instance.active) return false;
        const float seconds = static_cast<float>(instance.bounceAge)*0.001f;
        float y = instance.curves[0].start[1]+seconds*instance.velocity-0.5f*node.gravity*seconds*seconds;
        bool collision = false;
        if (node.bounce!=0 && y+context.rootHeight<0) {
            y=-context.rootHeight; instance.curves[0].start[1]=y; instance.bounceAge=0;
            instance.velocity=seconds*node.gravity*node.bounce; collision=true;
            if (node.flags100&0x800) instance.active=false;
        }
        instance.curves[0].current[1]=y;
        return collision;
    }
    void AdvanceInstance(std::size_t index, double elapsed)
    {
        auto& instance = instances[index];
        const auto& node = Definition(instance);
        instance.age+=elapsed; instance.bounceAge+=elapsed;
        instance.previous=instance.world;
        bool collision = false;
        if (instance.active) {
            const float previousY=instance.curves[0].current[1];
            for (const std::size_t kind : {0u,2u,1u,3u}) AdvanceVector(instance,kind,elapsed);
            for (std::size_t kind=0; kind<2; ++kind) AdvanceColor(instance,kind,elapsed);
            if (instance.duration>0) {
                instance.lifePhase+=elapsed/instance.duration;
                if (instance.lifePhase>=1) {
                    instance.lifePhase=1; instance.active=false;
                    for (auto& curve : instance.curves) curve.current=curve.end;
                    // 原4AF7D3同时将缩放末值写入旋转当前值，结束发射的子节点继承该值。
                    instance.curves[1].current=instance.curves[2].end;
                    if (node.gravity!=0) instance.curves[0].current[1]=previousY;
                }
            }
            if ((node.mode==3 || node.mode==6) && instance.parent>=0 && node.lifetime==0) {
                const auto& parent = instances[static_cast<std::size_t>(instance.parent)];
                instance.lifePhase=parent.lifePhase; instance.active=parent.active;
            }
            collision=Position(instance);
            Uv(instance,elapsed);
        }
        Trail(instance,elapsed);
        if (!instance.emittersActive) return;
        std::vector<Birth> births;
        bool continuing = false;
        for (std::size_t slot=0; slot<8; ++slot) {
            const auto& edge = node.connections[slot];
            if (!edge.count || !edge.repeats) continue;
            auto& emitter = instance.emitters[slot];
            emitter.elapsed+=elapsed;
            const auto repeats = edge.repeats==254 ? static_cast<unsigned>(context.targets.size()) : edge.repeats;
            const auto previousCount = emitter.count;
            if (previousCount!=255 && previousCount>=repeats) continue;
            bool emit = false;
            if (edge.trigger==2) {
                if (instance.lifePhase>=1) { emitter.count=static_cast<std::uint8_t>(repeats); emit=true; }
            } else if (edge.trigger==1) {
                if (instance.lifePhase>=1) emitter.count=static_cast<std::uint8_t>(repeats);
                emit=collision;
            } else if (instance.bounceAge>=edge.start) {
                if (!emitter.started || emitter.elapsed>=random.Between(edge.period,edge.period+edge.variance)) {
                    emitter.started=true; emitter.elapsed=0; emit=true;
                }
            }
            if (emit) {
                for (unsigned item=0; item<edge.count; ++item) {
                    Birth birth {instance.effect,edge.target,static_cast<int>(index),instance.world,item+previousCount};
                    if (edge.anchor==1) birth.origin={0,0,0};
                    else if (edge.anchor==2 || edge.anchor==3 || edge.anchor==5)
                        birth.origin=Target(edge.anchor==5 ? context.selected : previousCount,edge.anchor!=3);
                    if (edge.kind) {
                        birth.effect=library.effects[static_cast<std::size_t>(instance.effect)].children[edge.target];
                        birth.node=0; birth.parent=-1;
                        if (birth.effect<0) continue;
                    }
                    births.push_back(birth);
                }
                emitter.count=static_cast<std::uint8_t>(emitter.count+1u);
            }
            if (edge.repeats!=255 || instance.active) continuing=true;
        }
        instance.emittersActive=continuing;
        // Spawn可扩展实例数组，此后不再持有或访问上面的实例引用。
        for (const auto& birth : births) Spawn(birth);
    }
    void Spawn(const Birth& birth)
    {
        const auto& node = library.effects[static_cast<std::size_t>(birth.effect)].nodes[static_cast<std::size_t>(birth.node)];
        if (!node.enabled) return;
        Require(instances.size()<kParticleLimit);
        Instance instance;
        if (finishing) { instance.emittersActive=false; instance.active=node.lifetime>0; }
        instance.effect=birth.effect; instance.node=birth.node; instance.parent=birth.parent;
        instance.origin=birth.origin; instance.ordinal=birth.ordinal&0xffu; instance.duration=node.lifetime;
        instance.uvFrame=random.Bounded(static_cast<unsigned>(node.lastUvFrame)+1);
        instance.randomByte=static_cast<std::uint8_t>(random.Bounded(256));
        if (birth.parent>=0) instance.curves[1].current=instances[static_cast<std::size_t>(birth.parent)].curves[1].current;
        // 初始化顺序沿4AD440，随机预取顺序对相同种子的重放保持一致。
        SetupVector(instance,0,true); SetupVector(instance,1,true);
        SetupVector(instance,2,true); SetupVector(instance,3,true);
        SetupColor(instance,0); SetupColor(instance,1);
        if (node.mode==1 || node.mode==4) {
            const auto delta = Subtract(instance.curves[0].start,instance.curves[0].end);
            instance.duration = context.flightDuration>0 ? context.flightDuration
                : std::hypot(delta[0],delta[1],delta[2])*node.lifetime;
            const double inverse = instance.duration>0 ? 1/instance.duration : 0;
            instance.curves[1].inverse = inverse; instance.curves[2].inverse = inverse;
            for (auto& color : instance.colors) color.inverse = inverse;
        }
        instance.velocity=random.Between(node.velocityLow,node.velocityHigh);
        for (std::size_t axis=0; axis<3; ++axis) instance.noisePhase[axis]=static_cast<float>(random.Bounded(node.noisePhase[axis]));
        for (std::size_t axis=0; axis<3; ++axis) instance.noiseAmplitude[axis]=random.Between(-node.noiseAmplitude[axis],node.noiseAmplitude[axis]);
        instance.noiseSpeed=random.Vector(node.noiseLow,node.noiseHigh);
        instance.world=instance.curves[0].current;
        for (std::size_t slot=0; slot<8; ++slot) instance.emitters[slot].elapsed=node.connections[slot].initialClock;
        const auto index = instances.size();
        instances.push_back(std::move(instance));
        AdvanceInstance(index,0);
        if (node.sound!=0 && node.sound!=65535) sounds.push_back({node.sound,static_cast<float>(clock),instances[index].world,(node.flags&0x10000)!=0});
    }
    void Finish()
    {
        finishing = true;
        snapshotReady = false;
        for (auto& instance : instances) {
            instance.emittersActive = false;
            const auto& node = Definition(instance);
            if (node.lifetime==0) {
                const bool followsParent = (node.mode==3 || node.mode==6) && instance.parent>=0
                    && instances[static_cast<std::size_t>(instance.parent)].active;
                instance.active = instance.active && followsParent;
            }
        }
    }
    void Advance(double milliseconds)
    {
        if (!finishing && context.finishAt==0) Finish();
        const auto target = static_cast<std::uint32_t>(std::floor(milliseconds/kStep+0.000001));
        if (tick<target) snapshotReady = false;
        while (tick<target) {
            ++tick;
            clock=tick*kStep;
            if (!finishing && context.finishAt>=0 && clock>=context.finishAt) Finish();
            const auto count = instances.size();
            for (std::size_t index=0; index<count; ++index) {
                const auto& instance = instances[index];
                if (instance.active || instance.emittersActive || !instance.trail.empty()) AdvanceInstance(index,kStep);
            }
        }
    }
    void Snapshot()
    {
        poses.clear();
        snapshotReady = true;
        for (const auto& instance : instances) {
            const auto& node = Definition(instance);
            const bool scale = std::ranges::any_of(instance.curves[2].current,[](float value) { return std::abs(value)>0.000001f; });
            if (node.drawable && ((instance.active && scale) || !instance.trail.empty())) poses.push_back(MakePose(instance));
        }
    }
};

Scene::Scene(const Library& library, int effect, Context context, std::uint32_t seed)
    : state_(std::make_unique<State>(library,effect,std::move(context),seed)) {}
Scene::~Scene() = default;
Scene::Scene(Scene&&) noexcept = default;
Scene& Scene::operator=(Scene&&) noexcept = default;
const std::vector<Pose>& Scene::Sample(double milliseconds)
{
    Require(std::isfinite(milliseconds) && milliseconds>=0 && milliseconds<=kClockLimit);
    if (milliseconds+0.000001<state_->clock)
        state_=std::make_unique<State>(state_->library,state_->root,state_->context,state_->seed);
    state_->Advance(milliseconds);
    if (!state_->snapshotReady) state_->Snapshot();
    return state_->poses;
}
const std::vector<SoundEvent>& Scene::Sounds() const { return state_->sounds; }
std::optional<Vec> Scene::FlightFocus() const
{
    Vec center {};
    std::size_t count = 0;
    for (const auto& instance : state_->instances) {
        const auto mode = state_->Definition(instance).mode;
        if (!instance.active || (mode!=1 && mode!=4) || instance.duration<=0) continue;
        center = Add(center,instance.world);
        ++count;
    }
    if (count==0) return std::nullopt;
    for (auto& component : center) component /= static_cast<float>(count);
    return center;
}

} // namespace cg::tactical::spatial::particles

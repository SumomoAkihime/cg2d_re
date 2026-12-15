// UTF-8。X3网格、层级曲线和双骨骼蒙皮的有界数据读取与确定性采样。
#include "SpatialModel.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <string_view>

namespace cg::tactical::spatial::model {
namespace {
void Require(bool value)
{
    if (!value) throw std::runtime_error("invalid spatial model pack");
}
void Account(std::size_t count, std::size_t& total, std::size_t limit)
{
    Require(count <= limit-total);
    total += count;
}
class Reader {
public:
    explicit Reader(const std::filesystem::path& path)
        : input_(path,std::ios::binary), root_(path.parent_path())
    {
        Require(input_.is_open());
        remaining_ = static_cast<std::size_t>(std::filesystem::file_size(path));
        Require(remaining_ > 16 && remaining_ <= 32*1024*1024);
    }
    void Bytes(char* destination, std::size_t count)
    {
        Require(count <= remaining_);
        input_.read(destination,static_cast<std::streamsize>(count));
        Require(input_.good());
        remaining_ -= count;
    }
    std::uint32_t Unsigned()
    {
        std::array<unsigned char,4> data {};
        Bytes(reinterpret_cast<char*>(data.data()),data.size());
        return static_cast<std::uint32_t>(data[0]) | (static_cast<std::uint32_t>(data[1])<<8)
            | (static_cast<std::uint32_t>(data[2])<<16) | (static_cast<std::uint32_t>(data[3])<<24);
    }
    int Signed() { return std::bit_cast<std::int32_t>(Unsigned()); }
    std::uint16_t Index()
    {
        std::array<unsigned char,2> data {};
        Bytes(reinterpret_cast<char*>(data.data()),data.size());
        return static_cast<std::uint16_t>(data[0] | (static_cast<unsigned>(data[1])<<8));
    }
    std::uint32_t Count(std::uint32_t maximum)
    {
        const auto value = Unsigned();
        Require(value <= maximum);
        return value;
    }
    bool Boolean()
    {
        const auto value = Count(1);
        return value != 0;
    }
    float Number(float low, float high)
    {
        const auto value = std::bit_cast<float>(Unsigned());
        Require(std::isfinite(value) && value >= low && value <= high);
        return value;
    }
    template<std::size_t N> std::array<float,N> Values(float low, float high)
    {
        std::array<float,N> result {};
        for (auto& value : result) value = Number(low,high);
        return result;
    }
    std::wstring Texture()
    {
        const auto size = Count(64);
        Require(size > 4);
        std::string name(size,'\0');
        Bytes(name.data(),name.size());
        Require(name.ends_with(".png") && name.find("..") == std::string::npos
            && std::ranges::all_of(name,[](char value) {
                return (value >= 'a' && value <= 'z') || (value >= '0' && value <= '9')
                    || value == '_' || value == '.';
            }));
        const auto path = root_/name;
        Require(std::filesystem::is_regular_file(path) && std::filesystem::file_size(path) <= 8*1024*1024);
        return path.wstring();
    }
    bool Finished() const { return remaining_ == 0; }
    std::size_t frames = 0, keys = 0, vertices = 0, indices = 0;
private:
    std::ifstream input_;
    std::filesystem::path root_;
    std::size_t remaining_ = 0;
};

template<std::size_t N> std::vector<Key<N>> Curve(Reader& reader, float duration)
{
    const auto count = reader.Count(4096);
    Account(count,reader.keys,131072);
    std::vector<Key<N>> result;
    result.reserve(count);
    for (std::uint32_t index=0; index<count; ++index) {
        Key<N> key;
        key.at = reader.Number(0,duration);
        Require(result.empty() || key.at > result.back().at);
        key.value = reader.Values<N>(-4096,4096);
        result.push_back(key);
    }
    return result;
}
Mesh ReadMesh(Reader& reader, std::size_t frameCount)
{
    Mesh mesh;
    mesh.frame = reader.Signed();
    Require(mesh.frame >= 0 && static_cast<std::size_t>(mesh.frame) < frameCount);
    const auto vertexCount = reader.Count(8192);
    Require(vertexCount > 0);
    Account(vertexCount,reader.vertices,131072);
    mesh.vertices.reserve(vertexCount);
    for (std::uint32_t index=0; index<vertexCount; ++index) {
        Vertex vertex;
        vertex.position = reader.Values<3>(-4096,4096);
        vertex.normal = reader.Values<3>(-16,16);
        vertex.uv = reader.Values<2>(-4096,4096);
        vertex.color = reader.Values<4>(0,1);
        vertex.bones = {reader.Signed(),reader.Signed()};
        vertex.weight = std::clamp(reader.Number(-0.00001f,1.00001f),0.0f,1.0f);
        mesh.vertices.push_back(vertex);
    }
    const auto indexCount = reader.Count(196608);
    Require(indexCount > 0 && indexCount%3 == 0);
    Account(indexCount,reader.indices,524288);
    mesh.indices.reserve(indexCount);
    for (std::uint32_t index=0; index<indexCount; ++index) {
        const auto value = reader.Index();
        Require(value < mesh.vertices.size());
        mesh.indices.push_back(value);
    }
    const auto boneCount = reader.Count(256);
    mesh.bones.reserve(boneCount);
    for (std::uint32_t index=0; index<boneCount; ++index) {
        Bone bone;
        bone.frame = reader.Signed();
        Require(bone.frame >= 0 && static_cast<std::size_t>(bone.frame) < frameCount);
        bone.offset = reader.Values<16>(-4096,4096);
        mesh.bones.push_back(bone);
    }
    for (const auto& vertex : mesh.vertices) {
        if (mesh.bones.empty()) Require(vertex.bones[0] == -1 && vertex.bones[1] == -1);
        else {
            for (std::size_t index=0; index<2; ++index) {
                const float weight = index == 0 ? vertex.weight : 1-vertex.weight;
                if (weight <= 0) continue;
                Require(vertex.bones[index] >= 0 && static_cast<std::size_t>(vertex.bones[index]) < mesh.bones.size());
            }
        }
    }
    const auto partCount = reader.Count(128);
    Require(partCount > 0);
    for (std::uint32_t index=0; index<partCount; ++index) {
        Part part;
        part.first = reader.Count(indexCount);
        part.count = reader.Count(indexCount);
        Require(part.count > 0 && part.count%3 == 0 && part.first <= indexCount-part.count);
        part.texture = reader.Texture();
        part.color = reader.Values<4>(0,1);
        part.repeat = reader.Boolean();
        mesh.parts.push_back(std::move(part));
    }
    return mesh;
}
Matrix Identity()
{
    return {1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
}
Matrix Multiply(const Matrix& first, const Matrix& second)
{
    Matrix result {};
    for (std::size_t row=0; row<4; ++row)
        for (std::size_t column=0; column<4; ++column)
            for (std::size_t axis=0; axis<4; ++axis)
                result[row*4+column] += first[row*4+axis]*second[axis*4+column];
    return result;
}
Vec Transform(const Vec& point, const Matrix& matrix, bool position)
{
    Vec result {};
    for (std::size_t axis=0; axis<3; ++axis)
        result[axis] = point[0]*matrix[axis]+point[1]*matrix[4+axis]+point[2]*matrix[8+axis]
            + (position ? matrix[12+axis] : 0);
    return result;
}
Vec Normalize(Vec value)
{
    const float length = std::sqrt(value[0]*value[0]+value[1]*value[1]+value[2]*value[2]);
    if (length > 0.000001f) for (auto& component : value) component /= length;
    return value;
}
Matrix NormalMatrix(const Matrix& matrix)
{
    const float a=matrix[0], b=matrix[1], c=matrix[2], d=matrix[4], e=matrix[5], f=matrix[6];
    const float g=matrix[8], h=matrix[9], i=matrix[10];
    const float determinant = a*(e*i-f*h)+b*(f*g-d*i)+c*(d*h-e*g);
    if (std::abs(determinant) < 0.00000001f) return Identity();
    return {(e*i-f*h)/determinant,(f*g-d*i)/determinant,(d*h-e*g)/determinant,0,
        (c*h-b*i)/determinant,(a*i-c*g)/determinant,(b*g-a*h)/determinant,0,
        (b*f-c*e)/determinant,(c*d-a*f)/determinant,(a*e-b*d)/determinant,0,0,0,0,1};
}

template<std::size_t N> std::array<float,N> Sample(const std::vector<Key<N>>& keys, float clock,
    const std::array<float,N>& fallback)
{
    if (keys.empty()) return fallback;
    const auto next = std::upper_bound(keys.begin(),keys.end(),clock,
        [](float at, const Key<N>& key) { return at < key.at; });
    if (next == keys.begin()) return next->value;
    if (next == keys.end()) return keys.back().value;
    const auto& previous = *(next-1);
    const float amount = (clock-previous.at)/(next->at-previous.at);
    std::array<float,N> result {};
    for (std::size_t index=0; index<N; ++index) result[index] = std::lerp(previous.value[index],next->value[index],amount);
    return result;
}
Color UnitQuaternion(Color value)
{
    float length = 0;
    for (const float component : value) length += component*component;
    if (length <= 0.00000001f) return {0,0,0,1};
    for (auto& component : value) component /= std::sqrt(length);
    return value;
}
Color Rotation(const std::vector<Key<4>>& keys, float clock)
{
    if (keys.empty()) return {0,0,0,1};
    const auto next = std::upper_bound(keys.begin(),keys.end(),clock,
        [](float at, const Key<4>& key) { return at < key.at; });
    if (next == keys.begin()) return UnitQuaternion(next->value);
    if (next == keys.end()) return UnitQuaternion(keys.back().value);
    const auto& previous = *(next-1);
    const float amount = (clock-previous.at)/(next->at-previous.at);
    const auto first = UnitQuaternion(previous.value);
    auto second = UnitQuaternion(next->value);
    float dot = 0;
    for (std::size_t index=0; index<4; ++index) dot += first[index]*second[index];
    if (dot < 0) {
        for (auto& component : second) component = -component;
        dot = -dot;
    }
    float firstWeight = 1-amount, secondWeight = amount;
    if (dot < 0.9995f) {
        const float angle = std::acos(std::clamp(dot,0.0f,1.0f));
        firstWeight = std::sin((1-amount)*angle)/std::sin(angle);
        secondWeight = std::sin(amount*angle)/std::sin(angle);
    }
    Color result {};
    for (std::size_t index=0; index<4; ++index) result[index] = first[index]*firstWeight+second[index]*secondWeight;
    return UnitQuaternion(result);
}
Matrix Local(const Frame& frame, float clock)
{
    if (!frame.animated) return frame.bind;
    const auto position = Sample<3>(frame.position,clock,{0,0,0});
    const auto scale = Sample<3>(frame.scale,clock,{1,1,1});
    const auto quaternion = Rotation(frame.rotation,clock);
    const float x=quaternion[0], y=quaternion[1], z=quaternion[2], w=quaternion[3];
    // 原45BEE0先平移，再左乘旋转和缩放，结果为S*R*T。
    return {(1-2*y*y-2*z*z)*scale[0],(2*x*y+2*z*w)*scale[0],(2*x*z-2*y*w)*scale[0],0,
        (2*x*y-2*z*w)*scale[1],(1-2*x*x-2*z*z)*scale[1],(2*y*z+2*x*w)*scale[1],0,
        (2*x*z+2*y*w)*scale[2],(2*y*z-2*x*w)*scale[2],(1-2*x*x-2*y*y)*scale[2],0,
        position[0],position[1],position[2],1};
}
bool Finite(const Matrix& matrix)
{
    return std::ranges::all_of(matrix,[](float value) { return std::isfinite(value); });
}
} // namespace

std::vector<Model> Load(const std::filesystem::path& path)
{
    Reader reader(path);
    std::array<char,8> magic {};
    reader.Bytes(magic.data(),magic.size());
    Require(std::string_view(magic.data(),magic.size()) == "ARC3DM01" && reader.Unsigned() == 1);
    const auto count = reader.Count(128);
    Require(count > 0);
    std::vector<Model> models;
    models.reserve(count);
    for (std::uint32_t index=0; index<count; ++index) {
        Model model;
        model.duration = reader.Number(0,6000);
        const auto frameCount = reader.Count(128);
        Require(frameCount > 0);
        Account(frameCount,reader.frames,4096);
        for (std::uint32_t frameIndex=0; frameIndex<frameCount; ++frameIndex) {
            Frame frame;
            frame.parent = reader.Signed();
            Require(frame.parent >= -1 && frame.parent < static_cast<int>(frameIndex));
            frame.animated = reader.Boolean();
            frame.bind = reader.Values<16>(-4096,4096);
            frame.position = Curve<3>(reader,model.duration);
            frame.rotation = Curve<4>(reader,model.duration);
            frame.scale = Curve<3>(reader,model.duration);
            for (const auto& key : frame.rotation) {
                float length = 0;
                for (const float value : key.value) length += value*value;
                Require(length > 0.00000001f);
            }
            model.frames.push_back(std::move(frame));
        }
        const auto meshCount = reader.Count(128);
        Require(meshCount > 0);
        std::size_t drawVertices = 0;
        for (std::uint32_t meshIndex=0; meshIndex<meshCount; ++meshIndex) {
            auto mesh = ReadMesh(reader,model.frames.size());
            for (const auto& part : mesh.parts) Account(part.count,drawVertices,65535);
            model.meshes.push_back(std::move(mesh));
        }
        models.push_back(std::move(model));
    }
    Require(reader.Finished());
    return models;
}
std::vector<Matrix> SampleFrames(const Model& model, float progress)
{
    if (!std::isfinite(progress)) return {};
    return SampleFramesAt(model,std::clamp(progress,0.0f,1.0f)*model.duration);
}
std::vector<Matrix> SampleFramesAt(const Model& model, float clock)
{
    if (!std::isfinite(clock)) return {};
    clock = std::clamp(clock,0.0f,model.duration);
    std::vector<Matrix> result;
    result.reserve(model.frames.size());
    for (const auto& frame : model.frames) {
        auto matrix = Local(frame,clock);
        if (frame.parent >= 0) matrix = Multiply(matrix,result[static_cast<std::size_t>(frame.parent)]);
        if (!Finite(matrix)) return {};
        result.push_back(matrix);
    }
    return result;
}
std::vector<Vertex> SampleMesh(const Mesh& mesh, const std::vector<Matrix>& frames)
{
    if (frames.empty()) return {};
    std::vector<Matrix> transforms, normals;
    if (mesh.bones.empty()) transforms.push_back(frames[static_cast<std::size_t>(mesh.frame)]);
    else {
        transforms.reserve(mesh.bones.size());
        for (const auto& bone : mesh.bones) transforms.push_back(Multiply(bone.offset,frames[static_cast<std::size_t>(bone.frame)]));
    }
    normals.reserve(transforms.size());
    for (const auto& matrix : transforms) {
        if (!Finite(matrix)) return {};
        normals.push_back(NormalMatrix(matrix));
    }
    std::vector<Vertex> result;
    result.reserve(mesh.vertices.size());
    for (const auto& source : mesh.vertices) {
        Vertex vertex = source;
        vertex.position = {}; vertex.normal = {};
        const std::size_t influences = mesh.bones.empty() ? 1u : 2u;
        for (std::size_t index=0; index<influences; ++index) {
            const float weight = mesh.bones.empty() ? 1 : index == 0 ? source.weight : 1-source.weight;
            if (weight <= 0) continue;
            const auto bone = mesh.bones.empty() ? 0u : static_cast<std::size_t>(source.bones[index]);
            const auto position = Transform(source.position,transforms[bone],true);
            const auto normal = Transform(source.normal,normals[bone],false);
            for (std::size_t axis=0; axis<3; ++axis) {
                vertex.position[axis] += position[axis]*weight;
                vertex.normal[axis] += normal[axis]*weight;
            }
        }
        if (!std::ranges::all_of(vertex.position,[](float value) { return std::isfinite(value); })
            || !std::ranges::all_of(vertex.normal,[](float value) { return std::isfinite(value); })) return {};
        vertex.normal = Normalize(vertex.normal);
        result.push_back(vertex);
    }
    return result;
}

} // namespace cg::tactical::spatial::model

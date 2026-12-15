#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace cg::tactical::spatial::model {

using Vec = std::array<float,3>;
using Color = std::array<float,4>;
using Matrix = std::array<float,16>;
template<std::size_t N> struct Key { float at = 0; std::array<float,N> value {}; };
struct Frame {
    int parent = -1;
    bool animated = false;
    Matrix bind {};
    std::vector<Key<3>> position, scale;
    std::vector<Key<4>> rotation;
};
struct Vertex {
    Vec position {}, normal {};
    std::array<float,2> uv {};
    Color color {1,1,1,1};
    std::array<int,2> bones {-1,-1};
    float weight = 1;
};
struct Bone { int frame = -1; Matrix offset {}; };
struct Part {
    std::uint32_t first = 0, count = 0;
    std::wstring texture;
    Color color {1,1,1,1};
    bool repeat = false;
};
struct Mesh {
    int frame = -1;
    std::vector<Vertex> vertices;
    std::vector<std::uint16_t> indices;
    std::vector<Bone> bones;
    std::vector<Part> parts;
};
struct Model {
    float duration = 0;
    std::vector<Frame> frames;
    std::vector<Mesh> meshes;
};

// 数据由已核准的X3离线转换，逐字段读取小端数并验证资源边界。
std::vector<Model> Load(const std::filesystem::path& path);
std::vector<Matrix> SampleFrames(const Model& model, float progress);
std::vector<Matrix> SampleFramesAt(const Model& model, float clock);
std::vector<Vertex> SampleMesh(const Mesh& mesh, const std::vector<Matrix>& frames);

} // namespace cg::tactical::spatial::model

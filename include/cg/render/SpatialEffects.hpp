#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace cg::render {

enum class SpatialBlend : std::uint8_t { Alpha, Additive, Multiply };
enum class SpatialCull : std::uint8_t { None, Clockwise, CounterClockwise };

// 坐标为本地三维像素，Y 向上、Z 朝向战场近侧。split 为角色深度平面的有符号距离。
struct SpatialVertex {
    std::array<float, 3> position {};
    std::array<float, 2> uv {};
    std::array<float, 4> color {1, 1, 1, 1};
    float split = 0;
    std::array<float,4> secondary {};
};
struct SpatialDraw {
    std::wstring texture;
    std::uint32_t first = 0, count = 0;
    SpatialBlend blend = SpatialBlend::Alpha;
    bool solid = false;
    bool repeat = false;
    bool depthTest = true;
    bool sceneTexture = false;
    SpatialCull cull = SpatialCull::None;
};
struct SpatialBatch {
    std::vector<SpatialVertex> vertices;
    std::vector<SpatialDraw> draws;
    std::array<std::int32_t, 4> clip {};
    float x = 0, y = 0, zoom = 1;
    int side = 1;
    std::uint64_t depthGroup = 0;
    std::uint32_t frame = 0;
    bool screenOverlay = false;
};

// 帧快照由渲染层拥有，重复消费及后台会话均沿既有队列生命周期。
bool QueueSpatialEffect(SpatialBatch batch, std::uint8_t layer);
bool QueueSpatialEffects(std::vector<SpatialBatch> batches, std::uint8_t layer);
bool SpatialEffectsAvailable() noexcept;
void ReleaseSpatialEffectBatches() noexcept;

} // namespace cg::render

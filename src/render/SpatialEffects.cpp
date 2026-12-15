#include "SpatialEffectsInternal.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/platform/MainLoop.hpp"
#include <array>
#include <utility>

namespace cg::render {
namespace {
std::array<SpatialBatch,MAX_QUEUE_SIZE> gBatches;
std::uint32_t gBatchFrame = 0;
std::size_t gFrameVertices = 0;
}

void ReleaseSpatialEffectBatches() noexcept
{
    for (auto& batch : gBatches) batch = {};
    gFrameVertices = 0;
}
bool QueueSpatialEffect(SpatialBatch batch, std::uint8_t layer)
{
    if (!SpatialEffectsAvailable()) return false;
    if (gBatchFrame != platform::gFrameCount) {
        ReleaseSpatialEffectBatches();
        gBatchFrame = platform::gFrameCount;
    }
    if (batch.vertices.empty()) return true;
    if (batch.vertices.size() > 65535 || gFrameVertices + batch.vertices.size() > 262144) return false;
    const auto index = DrawGraphic(0,0,batch.screenOverlay ? 14 : layer,-2,0,nullptr);
    if (index < 0) return false;
    batch.frame = platform::gFrameCount;
    gFrameVertices += batch.vertices.size();
    gBatches[static_cast<std::size_t>(index)] = std::move(batch);
    auto& record = gGraphicQueue.pending.records[static_cast<std::size_t>(index)];
    record.batchType = GraphicBatch_SpatialEffect;
    record.reference.spatial = &gBatches[static_cast<std::size_t>(index)];
    return true;
}
bool QueueSpatialEffects(std::vector<SpatialBatch> batches, std::uint8_t layer)
{
    if (!SpatialEffectsAvailable()) return false;
    if (gBatchFrame != platform::gFrameCount) {
        ReleaseSpatialEffectBatches();
        gBatchFrame = platform::gFrameCount;
    }
    std::size_t vertices = 0, count = 0;
    for (const auto& batch : batches) {
        if (batch.vertices.empty()) continue;
        if (batch.vertices.size() > 65535 || vertices + batch.vertices.size() > 262144) return false;
        vertices += batch.vertices.size();
        ++count;
    }
    if (gFrameVertices + vertices > 262144 || count > MAX_QUEUE_SIZE - gGraphicQueue.count) return false;
    for (auto& batch : batches)
        if (!QueueSpatialEffect(std::move(batch),layer)) return false;
    return true;
}
void DrawSpatialEffectBatch(const SpatialBatch& batch)
{
    static_cast<void>(DrawGpuSpatialEffect(batch));
}

} // namespace cg::render

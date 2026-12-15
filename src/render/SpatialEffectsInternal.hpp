#pragma once
#include "cg/render/SpatialEffects.hpp"

namespace cg::render {
bool DrawGpuSpatialEffect(const SpatialBatch& batch) noexcept;
void DrawSpatialEffectBatch(const SpatialBatch& batch);
}

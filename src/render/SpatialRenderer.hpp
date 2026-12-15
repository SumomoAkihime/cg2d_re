#pragma once

#include "cg/render/SpatialEffects.hpp"
#include <memory>

struct ID3D11Device;
struct ID3D11Texture2D;

namespace cg::render {

// SDL 设备上的独立 deferred context，每次执行恢复 immediate context 的完整状态。
class SpatialRenderer final {
public:
    SpatialRenderer();
    ~SpatialRenderer();
    bool Create(ID3D11Device* device) noexcept;
    bool Draw(ID3D11Texture2D* target, const SpatialBatch& batch) noexcept;
    bool Available() const noexcept;
    long LastResult() const noexcept;
    void Destroy() noexcept;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    long result_ = 0;
};

} // namespace cg::render

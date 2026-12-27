#pragma once

#include "cg/render/GraphicCacheState.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/PngImage.hpp"
#include "cg/resource/AnimationRuntime.hpp"
#include "cg/resource/GraphicInfo.hpp"
#include "cg/resource/GraphicRead.hpp"
#include "../resource/AnimationRuntimeState.hpp"

#include <algorithm>
#include <cstdint>

namespace cg::ui::petVisual {

inline void Icon(int x, int y, int index, int size)
{
    const render::PngRectangle src{index * 32, 0, (index + 1) * 32, 32};
    render::DrawPngImage(L"effects/arcane-ui/battle-icons.png", &src, x, y, size, size, 0xFFFFFFFFu, 224);
}

// 从角色图档借用一帧站姿，不创建场景对象，也不跨帧保存动画缓存中的指针。
inline bool Sprite(int graphic, int x, int y, int width, int height)
{
    if (graphic < 100000 || width <= 0 || height <= 0) return false;
    const auto index = resource::animation::GetIndex_45B400(static_cast<std::uint32_t>(graphic - 100000));
    if (index < 0) return false;
    const resource::animation::detail::ActionEntry* action = nullptr;
    if (!resource::animation::ResolveAnimationAction(index, 4, 0, action) || !action ||
        !action->frameCount || !action->frames) return false;
    const auto frame = action->frames[0];
    const auto* info = resource::gGraphicInfo.Find(frame.graphicIndex);
    if (!info || info->w <= 0 || info->h <= 0) return false;
    render::GraphicDescriptor16 descriptor {};
    descriptor.color = 0xFFFFFFFFu;
    descriptor.paletteIndex = resource::ResolveAnimationPalette(action->paletteIndex, static_cast<std::uint32_t>(graphic));
    descriptor.mixFlags = static_cast<std::uint8_t>(action->revert & 0x0F);
    const float scale = std::min(static_cast<float>(width) / info->w, static_cast<float>(height) / info->h);
    return render::DrawZoomedGraphic(x + (width - info->w * scale) * 0.5f,
        y + (height - info->h * scale) * 0.5f, scale, 224, static_cast<std::int32_t>(frame.graphicIndex), descriptor) >= 0;
}

} // namespace cg::ui::petVisual

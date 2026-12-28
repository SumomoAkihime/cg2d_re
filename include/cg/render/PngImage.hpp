#pragma once

#include <array>
#include <cstdint>

namespace cg::world { struct PlayerItemRecord; }

namespace cg::render {
struct GraphicDescriptor16;
// 回路图标使用左上坐标，盘面、背包和拖动图标共用原作七属性图集。
std::int32_t DrawArcaneCrystalIcon(std::int32_t itemTemplate, std::int32_t x, std::int32_t y,
    std::int32_t size, std::uint8_t layer, std::uint32_t color = 0xFFFFFFFFu, bool smooth = false);

std::int32_t DrawArcaneFragmentIcon(std::int32_t school, std::int32_t x, std::int32_t y,
    std::int32_t size, std::uint8_t layer, std::uint32_t color = 0xFFFFFFFFu, bool smooth = false);
// 物品中心坐标，回路与七属性碎片使用独立图标。
std::int32_t DrawItemIcon(const world::PlayerItemRecord&, std::int32_t x, std::int32_t y,
    std::uint8_t layer, const GraphicDescriptor16* descriptor = nullptr);

// L07：MapEx拥有的可更新像素图；绘制队列独立持有当帧纹理引用。
struct PixelImage;
PixelImage* CreatePixelImage(std::int32_t width, std::int32_t height);
bool UpdatePixelImage(PixelImage* image, const std::uint32_t* pixels, std::int32_t width, std::int32_t height);
void ReleasePixelImage(PixelImage* image);
// 按当前独立调色板和镜像截取单帧，保留透明通道；调用方用 ReleasePixelImage 释放。
PixelImage* CreateGrayscaleGraphic(std::int32_t imageNo, const GraphicDescriptor16& descriptor);

// R04：源区域及目标裁剪统一为 left/top/right/bottom；不暴露 SDK 对象。
using PngRectangle = std::array<std::int32_t, 4>;
// BMUI01：资源图形序号按指定尺寸缩放/裁剪，复用图形缓存与像素图队列；失败返回负值。
std::int32_t DrawGraphicImage(std::int32_t imageNo,
    std::int32_t x, std::int32_t y, std::int32_t width, std::int32_t height,
    std::uint8_t layer, const PngRectangle* clipRectangle = nullptr, std::uint32_t color = 0xFFFFFFFFu);
// BMUI01：源图坐标的透明像素查询；资源缺失或越界返回false，不暴露后端表面。
bool IsGraphicImageTransparent(std::int32_t imageNo, std::int32_t x, std::int32_t y);

// BMUI02：立即将资源图源矩形按当前调色板合成至不透明ARGB像素面；不使用主场景队列。
// x/y对应source左上角，支持图形缓存的全部纹理节点；失败由生成器保留旧块并重试。
bool CompositeGraphicPixels(std::int32_t imageNo, const PngRectangle& source,
    std::int32_t x, std::int32_t y, std::uint32_t* pixels, std::int32_t width, std::int32_t height);

std::int32_t DrawPixelImage(PixelImage* image,
    std::int32_t x, std::int32_t y, std::int32_t width, std::int32_t height,
    std::uint32_t color, std::uint8_t layer, const PngRectangle* clipRectangle = nullptr);

// ARCANEFX01：原贴图的普通 Alpha／ONE+ONE 加色；旋转和翻转属于这一帧的批次。
enum class PngImageBlend : std::uint8_t { Alpha, Additive, Multiply };
struct PngImageStyle {
    PngImageBlend blend = PngImageBlend::Alpha;
    double angle = 0.0;
    bool flipX = false;
    bool flipY = false;
};

// 以宽字符文件路径加载 PNG，进入现有层序队列；空源区域表示完整图片。
// 以宽字符文件路径加载 PNG/GIF，进入现有层序队列；空源区域表示完整图片。
// GIF 逐帧播放；loopTimes 为 0 时无限循环，大于 0 时播满该次数后停止。
// standFrame 决定停止后停留的帧：-1 不显示、0 首帧、1 尾帧。
// animStartTick 为调用方自己的动画起点（0 表示沿用缓存条目起点），保证有限次数按元素独立计时。
// 失败 -1，队列失败透传原返回，成功返回队列索引；color 为 0xAARRGGBB。
std::int32_t DrawPngImage(
    const wchar_t* path, const PngRectangle* sourceRectangle,
    std::int32_t x, std::int32_t y, std::int32_t width, std::int32_t height,
    std::uint32_t color, std::uint8_t layer, const PngRectangle* clipRectangle = nullptr,
    const PngImageStyle* style = nullptr,
    std::int32_t loopTimes = 0, std::int32_t standFrame = 1, std::uint64_t animStartTick = 0);

} // namespace cg::render

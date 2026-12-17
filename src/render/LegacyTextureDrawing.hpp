#pragma once

#include <array>
#include <cstdint>
#include <span>

struct SDL_Surface;
struct SDL_PixelFormatDetails;

namespace cg::render {

struct TextureSurface;
struct LegacyTextureDevice;

// 原 RECT 的四项 S32，顺序为 left/top/right/bottom；缓存使用同一数值顺序。
using TextureRectangle = std::array<std::int32_t, 4>;

// 普通整图与索引图集共用同一套低 S16 坐标、翻转和屏幕裁剪规则。
bool ClipIntegerTexture(std::int32_t x, std::int32_t y, TextureRectangle& source,
    std::uint8_t mixFlags, TextureRectangle& destination) noexcept;
// 图像按原顺序合成；两套字形仅写各自的目标，避免重复叠字。
enum class TexturePass { Scene, LogicalGlyph, DisplayGlyph };
std::uint32_t BeginGpuText() noexcept;
void DiscardGpuDisplayBack() noexcept;
void CaptureGpuDisplayTemp() noexcept;

// OPA01：原生贴图按设备门禁处理；模式1/2忽略整体Alpha、跳过加法效果，保留色键抠空。
std::int32_t RenderLegacyImageTexture(
    TextureSurface* surface, const TextureRectangle& source,
    const TextureRectangle& destination, std::uint8_t mixFlags, std::uint32_t color,
    bool linearSampling = false);

// R03/R04／GRT01：整图源矩形直接交给 GPU 缩放、翻转与混合。
// 采样逐次提交，默认最近邻；仅缩放战斗蒙版显式开启线性采样。
std::int32_t RenderImageTexture(
    TextureSurface* surface, const TextureRectangle& source,
    const TextureRectangle& destination, std::uint8_t mixFlags, std::uint32_t color,
    bool linearSampling = false, TexturePass pass = TexturePass::Scene);

// R08：纯色三角形的render私有顶点，同一三角形三点颜色相同。
struct ColorVertex {
    float x;
    float y;
    std::uint32_t color; // 0xAARRGGBB。
};

// 裁剪到实际 GPU Back，不改变 legacy 纹理绑定和混合字段。
std::int32_t RenderColorTriangles(
    std::span<const ColorVertex> vertices, const TextureRectangle& clipRectangle);
std::int32_t RenderColorRectangle(const TextureRectangle& rectangle, std::uint32_t color);

// 原 renderer 的共享值；查询须借用 RendererResources 的唯一存储。
struct LegacyTextureState {
    std::int16_t width;            // +B8：纹理采样分母，不是请求块宽。
    std::int16_t height;           // +BA。
    std::int32_t textureDrawingEnabled;  // +BC：OPA01原生混合/填充门禁，模式1/2关闭，模式3/4按ARGB格式启用。
    std::uint32_t textureCaps;     // +B4：bit1 幂次方、bit5 正方形限制。
    std::uint32_t pixelBitCount;   // +68：native 格式查询结果。
};

// 原 FVF=0x144 顶点；四点按左上、右上、右下、左下提交。
struct LegacyTextureVertex {
    float x;
    float y;
    float z;
    float rhw;
    std::uint32_t color;
    float u;
    float v;
};

// 原三个矩形入口实际使用的 blend 数值。
enum class LegacyTextureBlend : std::uint32_t {
    Zero = 1,
    One = 2,
    SourceAlpha = 5,
    InverseSourceAlpha = 6,
    DestinationColor = 9
};

// GRT01：后端唯一 GPU Back；保持队列提交顺序，CPU 消费者显式同步。
bool DrawGpuTexture(
    TextureSurface* surface, const std::array<float, 4>& source,
    const std::array<float, 4>& destination, std::uint32_t color,
    LegacyTextureBlend sourceBlend, LegacyTextureBlend destinationBlend,
    bool linearSampling = false, TexturePass pass = TexturePass::Scene, double angle = 0.0, const TextureRectangle* clip = nullptr) noexcept;
bool DrawGpuTriangles(std::span<const ColorVertex> vertices, const TextureRectangle& clip) noexcept;
bool ClearGpuBack(std::uint32_t color) noexcept;
bool SynchronizeBackToCpu() noexcept;
void MarkCpuBackModified() noexcept;

// 只读借用 RendererResources 的唯一成员，不补空 owner 或默认能力。
const LegacyTextureState& GetLegacyTextureState();
// 原 dwStage@62A648；由 Init 探测后发布，销毁不重置。
extern std::uint32_t gLegacyTextureStage;

// 私有 native 设备持有绑定引用和场景状态，借用 Back；不能替代 +9C 接口。
LegacyTextureDevice* CreateLegacyTextureDevice(
    const SDL_PixelFormatDetails* format, SDL_Surface* back) noexcept;
void DestroyLegacyTextureDevice(LegacyTextureDevice* device) noexcept;
// 帧边界重定向唯一 CPU Back；保留绑定的资产纹理和设备状态。
void RebindLegacyTextureBack(LegacyTextureDevice* device, SDL_Surface* back) noexcept;
// 查询 ARGB 上传格式；配置对应 Init 的透明度与 viewport 阶段。
const SDL_PixelFormatDetails* GetLegacyTextureDeviceFormat(LegacyTextureDevice* device) noexcept;
[[nodiscard]] bool EnableLegacyTextureColorKey(LegacyTextureDevice* device) noexcept;
[[nodiscard]] bool ConfigureLegacyTexturePipeline(LegacyTextureDevice* device) noexcept;
// RendererResources 持有同一设备；创建成功才发布，销毁必须先于 Back。
[[nodiscard]] bool CreateRendererTextureDevice() noexcept;
void ReleaseRendererTextureDevice() noexcept;
// 独立 +9C 接口槽，设备释放之后、SDL presenter 之前释放。
void ReleaseRendererTextureInterface() noexcept;
LegacyTextureDevice* GetRendererTextureDevice() noexcept;
// DrawAllQueued 的 native 场景边界；失败不改变入场状态，GPU 提交保持原顺序。
std::int32_t BeginLegacyTextureScene(LegacyTextureDevice* device) noexcept;
std::int32_t EndLegacyTextureScene(LegacyTextureDevice* device) noexcept;
// 原 native Set/GetTexture 边界；查询成功返回的一份引用须 ReleaseTextureSurface。
std::int32_t BindLegacyTexture(
    LegacyTextureDevice* device, std::uint32_t stage, TextureSurface* surface) noexcept;
std::int32_t QueryLegacyTexture(
    LegacyTextureDevice* device, std::uint32_t stage, TextureSurface** surface) noexcept;

// legacy 四顶点适配为 GPU 源／目标矩形，不再执行 CPU POINT/WRAP 采样。
// 顺序为 source blend、destination blend、按共享 stage 绑面、绘制。
// 前三段失败不成为额外门禁；同步借用顶点并透传最后的完整 W32 状态。
std::int32_t SubmitLegacyTextureFan(
    TextureSurface* surface, const std::array<LegacyTextureVertex, 4>& vertices,
    LegacyTextureBlend sourceBlend, LegacyTextureBlend destinationBlend);
// 仅在 render 后端同步借用；Back 销毁/重建后失效，公开接口不暴露 SDL 类型。
SDL_Surface* GetCpuBackSdlSurface() noexcept;
// 原 case 6 的无色键 BltFast；保留 caller 原矩形，不附加波纹 helper 的范围门禁。
bool BlitTempRectangleToBack(
    std::int32_t destinationX, std::int32_t destinationY,
    const TextureRectangle& source) noexcept;
// 源色键写入唯一 Back，不做颜色调制；目标尺寸不同则执行原 Blt 缩放。
std::int32_t BlitTextureToBack(
    TextureSurface* surface, const TextureRectangle& source,
    const TextureRectangle& destination, bool alphaBlend = false);

// 原 44C9A0：两次接口检查、S16 裁剪及空纹理四顶点；透传完整返回位型。
std::uint32_t FillRect_44C9A0(
    std::int16_t left, std::int16_t right, std::int16_t top, std::int16_t bottom,
    std::uint32_t color, std::uint8_t mixFlags);

// 原 44D520：完整 S32 坐标实参，交集/位移取低 S16，负值门禁保原宽度；矩形为值副本。
std::int32_t RenderTextureToSurface_44D520(
    std::int32_t x, std::int32_t y, TextureRectangle rectangle,
    TextureSurface* surface, std::int32_t imageNo, std::int16_t paletteIndex,
    std::uint8_t mixFlags, std::uint32_t color);

// 原 44DA90：F32 局部/F64 中间计算及 S64 截断；不回写输入矩形。
std::int32_t RenderTexture_44DA90(
    std::int16_t x, std::int16_t y, const TextureRectangle* rectangle,
    float scaleX, float scaleY, TextureSurface* surface,
    std::int32_t imageNo, std::int16_t paletteIndex,
    std::uint8_t mixFlags, std::uint32_t color);

} // namespace cg::render

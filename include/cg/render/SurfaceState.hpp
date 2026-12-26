#pragma once

#include <Windows.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace cg::session { class ClientSession; }

namespace cg::render {

struct TextureSurface;

// RHM01/R02：查询既有启动尺寸；CPU Back、缓存、输入和呈现共用同一逻辑画布。
std::int32_t GetCpuSurfaceWidth() noexcept;
std::int32_t GetCpuSurfaceHeight() noexcept;
std::size_t GetCpuSurfacePitchPixels() noexcept;
std::size_t GetCpuSurfacePitchBytes() noexcept;
std::size_t GetCpuSurfacePixelCount() noexcept;

// 原 renderer 初始化与缓存构建的底层资源阶段；不代替父函数的其他副作用。
bool CreateCpuBackSurface() noexcept;
bool CreateCpuAutoMapSurface() noexcept;
bool CreateCpuTempSurface() noexcept;
// 原 523228 的独立回退：使用 MakeSurface，实际尺寸可能大于请求的逻辑宽高。
bool CreateCpuTempSurfaceFallback() noexcept;
bool BuildCpuSurfaceBuffers() noexcept;
// 分阶段创建 Back/Temp/AutoMap/GPU 帧纹理；失败不替换任何现有 CPU owner。
bool ResizeRendererFrameResources(int width, int height) noexcept;
void FinishRendererResize(bool commit) noexcept;
bool CanResizeRenderer() noexcept;

// 原 44C436–44C45B 与 44C4E5–44C4F8 的两个销毁阶段；
// 父函数在二者之间还须释放设备、调色板等资源。
void DestroyCpuCacheSurfaces() noexcept;
void DestroyCpuBackSurface() noexcept;

// CPU 镜像的非拥有视图；GPU 绘制后像素消费者须先显式同步，未创建时返回空。
std::span<const std::uint32_t> ReadCpuBackPixels() noexcept;

// 原 4512C0／GRT01：按当次 0x00RRGGBB 清屏，SDL 后端的成功与失败分别映射到 S_OK 和 E_FAIL。
HRESULT ClearSurface_4512C0(std::uint32_t backgroundColor) noexcept;

// 原 452840：一次锁定同一 Back，按 world 活动链绘制 kind 1/2/3/4 后解锁。
std::int32_t DrawMapEffects32_452840(session::ClientSession& session);
// 原 453580 的已批准 32 位分支；8/16/24 位分派不进入本线实现。
std::int32_t DrawMapEffects_453580(session::ClientSession& session);

// 原 44F330/44FC20：地图窗投影到同一 AutoMap；零色色键写入 Alpha 后混合至 Back。
std::int32_t DrawIndexedAutoMap32_44F330(
    std::int32_t x, std::int32_t y, const std::uint8_t* source,
    std::int32_t width, std::int32_t height);
// 原函数：0x0044FC20。
std::int32_t DrawColorAutoMap32_44FC20(
    std::int32_t x, std::int32_t y, const std::uint32_t* source,
    std::int32_t width, std::int32_t height);
// 原色深分派入口；本线仅承接已批准的 32 位路径，源只在本次调用内借用。
// 原函数：0x0044F5C0。
std::int32_t DrawIndexedAutoMap_44F5C0(
    std::int32_t x, std::int32_t y, const std::uint8_t* source,
    std::int32_t width, std::int32_t height);
// 原函数：0x0044FEB0。
std::int32_t DrawColorAutoMap_44FEB0(
    std::int32_t x, std::int32_t y, const std::uint32_t* source,
    std::int32_t width, std::int32_t height);

// 原 Back→Temp 的 BltFast：空源 RECT 复制完整 Back，不拉伸或使用色键。
// 复制成功返回 0，资源不可用、目标过小、同步或复制失败返回 -1。
int CopyBackToTemp() noexcept;

// 同一Temp的非拥有指针；同步使用，不延长其生命周期。
extern TextureSurface* gCpuTempSurface;

// 原直接BltFast的native边界：同步借源，不裁剪/改写矩形，保留完整S32坐标。
// 无色键、混合或缩放；不同于4535B0的上层裁剪及低S16入口。
// 无效或越界矩形整次失败，不传入要求预裁剪的SDL低层拷贝。
bool BlitSurfaceRectangleToBack(
    std::int32_t destinationX, std::int32_t destinationY,
    const std::array<std::int32_t, 4>& rectangle, TextureSurface* source) noexcept;

// 原4535B0：按renderer逻辑尺寸原位裁剪源RECT，然后无色键复制至Back。
// 完全离屏返回0且不改RECT；native复制成功/失败返回0/-1。
std::int32_t BlitSurfaceToBack_4535B0(
    std::int16_t x, std::int16_t y,
    std::array<std::int32_t, 4>& rectangle, TextureSurface* source) noexcept;

// 将 Temp 的半开源矩形同步复制到 Back，不混合、不缩放、不使用色键。
// 调用方必须先裁剪到当前逻辑画布边界；内部采用 Temp 的实际行距。
// 非法或空请求不复制并返回 false。
bool BlitTempToBack(
    std::int32_t destinationX,
    std::int32_t destinationY,
    std::int32_t sourceLeft,
    std::int32_t sourceTop,
    std::int32_t sourceRight,
    std::int32_t sourceBottom) noexcept;

} // namespace cg::render

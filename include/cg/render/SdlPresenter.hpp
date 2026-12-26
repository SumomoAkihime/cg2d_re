#pragma once

#include <Windows.h>

#include <string>

#include <cstdint>
#include <array>
#include <memory>
#include <span>

struct SDL_Surface;
struct SDL_Texture;
struct SDL_Vertex;

namespace cg::session { class ClientSession; }

namespace cg::render {

struct TextureSurface;
struct ColorVertex;
struct SpatialBatch;
enum class LegacyTextureBlend : std::uint32_t;
enum class TexturePass;

// GRT01：SDL3 GPU Back、整图绘制与最终帧提交边界。
// 全部操作及析构仅限主线程；外部窗口必须存活至 Destroy 成功或本对象析构。
// 首次初始化 SDL VIDEO 的线程须由调用者保证为主线程，且为外部窗口所属线程。
// 持有资源时在错误线程析构会终止进程，调用者须在主线程完成销毁。
class SdlPresenter final {
public:
    SdlPresenter() noexcept;
    ~SdlPresenter();

    SdlPresenter(const SdlPresenter&) = delete;
    SdlPresenter& operator=(const SdlPresenter&) = delete;
    SdlPresenter(SdlPresenter&&) = delete;
    SdlPresenter& operator=(SdlPresenter&&) = delete;

    // 包装当前线程创建的有效 Win32 窗口；width/height 是帧尺寸，不修改原生窗口尺寸。
    // driver 必须显式传入：nullptr 交由 SDL 选择，非空字符串原样传给 SDL。
    // 已创建时返回 false 并保留当前实例；其他失败不留下部分创建的资源。
    [[nodiscard]] bool Create(
        HWND nativeWindow, int width, int height, const char* driver) noexcept;
    [[nodiscard]] bool ResizeFrame(int width, int height) noexcept;
    void FinishResize(bool commit) noexcept;

    // 呈现 GPU Back；纯 CPU 调用或 CPU 标脏时先上传 0x00RRGGBB 镜像。
    // 已有 GPU 绘制不会被未更新的 CPU 镜像覆盖，游戏底图放大可用 DoG 2× 或 PixelArt。
    // pitchBytes 须为正、为 4 的倍数且至少 width * 4；允许行间 padding。
    // pixels 须覆盖至最后一行的最后一个像素，不要求末行尾部 padding。
    // 调用期间源数据须有效且不被并发修改，本类不保留 pixels 的引用。
    [[nodiscard]] bool Present(std::span<const std::uint32_t> pixels, int pitchBytes) noexcept;
    void PrepareSceneTextures(double remainingMs) noexcept;
    [[nodiscard]] bool DrawIndexedGeometry(SDL_Texture* texture, std::span<const SDL_Vertex> vertices) noexcept;
    // 窗口曝光或标题状态变化时复用最近完成的游戏帧，不读写正在绘制的 Back。
    [[nodiscard]] bool RepaintWindow() noexcept;

    // 高清文字及过场共用同一时刻的显示目标。
    [[nodiscard]] std::uint32_t BeginText() noexcept;
    void DiscardDisplayBack() noexcept;
    void CaptureDisplayTemp() noexcept;
    // GRT01：源／目标为 left/top/right/bottom；反向源边界表达翻转。
    [[nodiscard]] bool DrawTexture(
        TextureSurface* surface, const std::array<float, 4>& source,
        const std::array<float, 4>& destination, std::uint32_t color,
        LegacyTextureBlend sourceBlend, LegacyTextureBlend destinationBlend, bool linearSampling,
        TexturePass pass = {}, double angle = 0.0, const std::array<std::int32_t, 4>* clip = nullptr) noexcept;
    [[nodiscard]] bool DrawTriangles(
        std::span<const ColorVertex> vertices, const std::array<std::int32_t, 4>& clip) noexcept;
    [[nodiscard]] bool DrawSpatial(const SpatialBatch& batch) noexcept;
    [[nodiscard]] bool SpatialAvailable() const noexcept;
    [[nodiscard]] bool ClearFrame(std::uint32_t color) noexcept;
    // 仅实际 CPU 像素消费者使用；常规绘制不回读 Back。
    [[nodiscard]] bool ReadFrame(std::span<std::uint32_t> pixels, int pitchBytes) noexcept;
    // 仅回读最近完整成帧的游戏纹理；调用方保证该帧与本轮会话匹配。
    // 返回独立 SDL_Surface，调用方负责 SDL_DestroySurface。
    [[nodiscard]] SDL_Surface* ReadCompletedFrame() noexcept;
    // Reads the SDL client-window composition into an independent surface without presenting it.
    [[nodiscard]] SDL_Surface* ReadWindowComposition() noexcept;
    void MarkCpuFrameModified() noexcept;

    // front原生失效检测；未创建返回false，已发布实例的失败锁存至Destroy。
    // 仅查询输出与设备事件/提交失败，不泵消息、不呈现或清除全局lost。
    [[nodiscard]] bool IsLost() noexcept;

    // 可重复销毁；不销毁外部原生窗口，不清除 LastError。
    // 有资源时若不在主线程，返回 false 并保留资源，须回到主线程销毁。
    [[nodiscard]] bool Destroy() noexcept;

    // 对象持有的最近错误；Create/Present 成功后清空，销毁后仍可读取。
    // 指针有效至本对象析构，后续操作可改写内容；过长诊断截断至缓冲区容量。
    [[nodiscard]] const wchar_t* LastError() const noexcept;

private:
    friend void RefreshHdOverlay() noexcept;
    struct Impl;

    // 仅实现文件持有 SDL 资源；诊断独立保存，避免失败清理覆盖错误。
    std::unique_ptr<Impl> impl_;
    std::wstring lastError_;

    // 返回 false 并保存阶段及原因；诊断路径不分配内存。
    bool Fail(const wchar_t* operation, std::wstring_view detail) noexcept;
    bool FailSdl(const wchar_t* operation) noexcept;
    bool PrepareGpuFrame() noexcept;
    std::uint32_t PrepareDisplay(std::uint32_t dpi, bool reconstruct) noexcept;
    bool DrawWindowComposition(SDL_Texture* target, bool present) noexcept;
};

// 原 628FC8：所有绘制消费者共享的完整 W32 帧槽，Flip 每次翻转。
extern std::uint32_t gFrameParity628FC8;

// Renderer::Init/Destroy 的单一 SDL 后端边界；原生窗口由平台持有。
[[nodiscard]] bool CreateRendererPresenter() noexcept;
[[nodiscard]] bool ResizeRendererPresenter(int width, int height) noexcept;
void FinishPresenterResize(bool commit) noexcept;
[[nodiscard]] bool DestroyRendererPresenter() noexcept;
[[nodiscard]] const wchar_t* RendererPresenterLastError() noexcept;
void RepaintSessionWindow() noexcept;

// 原 44C560／GRT01：呈现 GPU Back，返回是否完成，失败置 lost，随后无条件翻转帧槽。
bool Flip_44C560();
void PrepareNextSceneTextures(double remainingMs) noexcept;

// 主线程读取独立游戏纹理，需由调用方在本轮 Flip 成功后立即使用。
[[nodiscard]] SDL_Surface* ReadCompletedGameFrame() noexcept;
[[nodiscard]] SDL_Surface* ReadClientWindowComposition() noexcept;

// 原 453E80：原序写入已排好行的 BGR24 BMP；失败保留部分文件，返回 0/1。
std::int32_t SaveScreenshotBitmap_453E80(
    const std::uint8_t* pixels, std::int32_t width, std::int32_t height, const wchar_t* path);

// 原 453760：沿桌面 GDI 路径从游戏区域的屏幕原点截取 640x480，不包含标题。
void TakeScreenshot_453760(session::ClientSession& session);

// 原 503C80：U32 旧 tick+500 门槛；截图返回后再采样并发布，返回实际 tick。
std::uint32_t TakeScreenshotThrottled_503C80(session::ClientSession& session);

// 原 44C3C0：节点、缓存面、设备、接口、调色板、Back、SDL 呈现器与 renderer owner。
void RendererDestroy_44C3C0() noexcept;

// 原4536D0、44C6B0：设备状态检测；保留原节点/面检查次序。
int IsLost_4536D0();
int TestCooperativeLevel_44C6B0();

} // namespace cg::render

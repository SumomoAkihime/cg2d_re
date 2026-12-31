#include "cg/render/SdlPresenter.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/text/Encoding.hpp"
#include "cg/core/m_log.hpp"
#include <ctime>
#include <string>
#include "cg/platform/LegacyWindow.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/platform/Startup.hpp"
#include "cg/render/RendererResources.hpp"
#include "cg/render/SurfaceState.hpp"
#include "cg/render/SceneTextureUploads.hpp"
#include "cg/resource/HdOverlay.hpp"

#include "Anime4K.hpp"
#include "GraphicDxCacheState.hpp"
#include "HdSprites.hpp"
#include "IndexedSpriteAtlas.hpp"
#include "LegacyTextureDrawing.hpp"
#include "PngImageInternal.hpp"
#include "SpatialRenderer.hpp"
#include "SpatialEffectsInternal.hpp"
#include <d3d11.h>
#include "../world/ChatHistory.hpp"
#include "../platform/SessionWindow.hpp"

#include <SDL3/SDL.h>

#include <Windows.h>

#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <exception> // 原0x00540A5C：MSVC std::terminate；原数组包装已无消费者。
#include <format>
#include <limits>
#include <new>
#include <utility>
#include <algorithm>
#include <cmath>
#include <vector>
#include <cstdio> // 原CRT：0x0053B1D0、0x0053B2F1；直接沿MSVC文件流。 // 原格式化／扫描接口：0x0053B304；直接沿MSVC CRT。
#include <cerrno> // 原CRT接口：0x01085FE0、0x0053C654；原参数／返回合同由直接调用承接。
#include <direct.h>

#if !defined(SDL_PLATFORM_WIN32)
#error "SdlPresenter 仅支持 Win32 窗口。"
#endif

namespace cg::render {

static_assert(sizeof(HWND) == 8, "SdlPresenter 要求 64 位原生窗口引用。");
static_assert(sizeof(std::uint32_t) == 4, "SdlPresenter 要求每像素 4 字节。");

static SdlPresenter gRendererPresenter;

// 原截图专用槽，仅在 453760/503C80 发布，不复用渲染源掩码或其他计时器。
static std::uint32_t gScreenshotRedMask62A64C = 0; // 原全局：0x0062A64C。
static std::uint32_t gScreenshotGreenMask62A650 = 0; // 原全局：0x0062A650。
static std::uint32_t gScreenshotBlueMask62A654 = 0; // 原全局：0x0062A654。

// 初始化资源前先提交不透明黑底，不等待loading循环的首帧。
static bool PresentInitialBlackFrame(SDL_Renderer* const renderer) noexcept
{
    return SDL_SetRenderTarget(renderer, nullptr)
        && SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255)
        && SDL_RenderClear(renderer)
        && SDL_RenderPresent(renderer);
}

std::uint32_t gFrameParity628FC8 = 0; // 原全局：0x00628FC8。

struct SdlPresenter::Impl {
    // 只记录本次 SDL_InitSubSystem 成功获得的 VIDEO 引用。
    bool videoInitialized {false};
    // 创建窗口期间的临时属性组；成功包装后立即释放。
    SDL_PropertiesID windowProperties = 0;
    // 外部窗口的 SDL wrapper，本类不拥有对应的原生窗口。
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SpatialRenderer spatial;
    IndexedSpriteAtlas spriteAtlas;
    SDL_Texture* texture = nullptr;
    SDL_Texture* backTarget = nullptr; // GRT01：整帧合成的持久 GPU Back。
    SDL_Texture* displayBack = nullptr; // 按需展开，不参与 CPU 回读。
    SDL_Texture* displayTemp = nullptr; // 与最近一次成功的逻辑 Back -> Temp 同步。
    UINT tempDpi = 0;
    bool tempHasText = false;
    struct TempCopy { SDL_FRect source, destination; };
    std::array<TempCopy, 128> tempCopies;
    std::size_t tempCopyCount = 0;
    std::unique_ptr<Anime4K> anime4K;
    bool anime4KUnavailable = false;
    SDL_Texture* uiLayer = nullptr; // 高清文字之后的连续贴图，按逻辑尺寸合成。
    bool uiLayerUnavailable = false;
    bool uiPending = false;
    bool backHasText = false;
    UINT displayDpi = 0; // 0 表示当前只有逻辑 Back 有效。
    HWND nativeWindow = nullptr; // 借用外部窗口，不参与销毁。
    SDL_Texture* completedGame = nullptr; // 窗口重绘只读取已完成帧，不能提前展示正在绘制的 Back。
    std::unique_ptr<HdSprites> hd;
    SDL_Texture* normalBack = nullptr;
    SDL_Texture* normalCompleted = nullptr;
    SDL_Texture* previousCompleted = nullptr;
    SDL_Texture* previousBack = nullptr;
    SDL_Texture* previousUpload = nullptr;

    void DropDisplayLayers() noexcept
    {
        InvalidateDisplay();
        tempDpi = 0;
        tempHasText = false;
        backHasText = false;
        anime4K.reset();
        anime4KUnavailable = uiLayerUnavailable = false;
        if (uiLayer) SDL_DestroyTexture(std::exchange(uiLayer, nullptr));
        if (displayTemp) SDL_DestroyTexture(std::exchange(displayTemp, nullptr));
        if (displayBack) SDL_DestroyTexture(std::exchange(displayBack, nullptr));
    }
    SDL_Texture* caption = nullptr;
    platform::SessionCaptionAssets* captionAssets = nullptr; // 标题字形和图标子纹理与本设备同寿命。
    std::uint64_t captionRevision = 0;
    int captionWidth = 0;
    int captionHeight = 0;
    bool cpuModified = true;
    bool gpuModified = false;
    bool gpuDrawing = false;
    // 最终帧的固定尺寸，与外部窗口实际输出尺寸相互独立。
    int width = 0;
    int height = 0;
    SDL_WindowID windowId = 0;
    bool watchingEvents {false};
    // 观察器可能在其他线程执行；只发布失效，不接触资源或上层状态。
    std::atomic<bool> resourcesLost {false};

    bool EnsureFrame(SDL_Texture*& frame, const int w, const int h) noexcept
    {
        if (frame && frame->w == w && frame->h == h) return true;
        SDL_Texture* next = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
            SDL_TEXTUREACCESS_TARGET, w, h);
        if (!next) return false;
        if (!SDL_SetTextureBlendMode(next, SDL_BLENDMODE_NONE)
            || !SDL_SetTextureScaleMode(next, SDL_SCALEMODE_NEAREST)) {
            SDL_DestroyTexture(next);
            return false;
        }
        if (frame) SDL_DestroyTexture(frame);
        frame = next;
        return true;
    }

    SDL_FRect DisplayRect(const SDL_FRect& rect) const noexcept
    {
        // 取整两端边界而非原点和宽度，保证相邻转场条带共用同一条边。
        const auto pixel = [this](float edge) {
            return static_cast<float>(MulDiv(static_cast<int>(edge), static_cast<int>(displayDpi), USER_DEFAULT_SCREEN_DPI));
        };
        const float left = pixel(rect.x);
        const float top = pixel(rect.y);
        return {left, top, pixel(rect.x + rect.w) - left, pixel(rect.y + rect.h) - top};
    }

    void InvalidateDisplay() noexcept
    {
        uiPending = false;
        tempCopyCount = 0;
        displayDpi = 0;
    }

    bool EnsureUiLayer() noexcept
    {
        if (uiLayer) return true;
        if (uiLayerUnavailable) return false;
        if (EnsureFrame(uiLayer, width, height)) return true;
        SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "DPI UI layer -> individual textures: %s", SDL_GetError());
        uiLayerUnavailable = true;
        return false;
    }

    bool EnsureAnime4K() noexcept
    {
        if (hd || !platform::gAnime4K || anime4KUnavailable) return false;
        if (anime4K) return true;
        anime4K.reset(new (std::nothrow) Anime4K);
        if (anime4K && EnsureUiLayer()
            && anime4K->Initialize(renderer, backTarget, uiLayer)) return true;
        SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Anime4K -> PixelArt: %s",
            anime4K ? SDL_GetError() : "out of memory");
        anime4K.reset();
        anime4KUnavailable = true;
        return false;
    }

    bool DrawAnime4K(const bool ui) noexcept
    {
        // 两种输入共用一张 2x 结果，先让 SDL 消费上一轮输出。
        if (!SDL_FlushRenderer(renderer) || resourcesLost.load(std::memory_order_relaxed)) return false;
        SDL_Texture* const image = anime4K->Dispatch(ui);
        return SDL_SetTextureBlendMode(image, ui ? SDL_BLENDMODE_BLEND_PREMULTIPLIED : SDL_BLENDMODE_NONE)
            && SDL_RenderTexture(renderer, image, nullptr, nullptr);
    }

    bool FlushUi() noexcept
    {
        if (!std::exchange(uiPending, false)) return true;
        if (!SDL_SetRenderTarget(renderer, displayBack) || !SDL_SetRenderScale(renderer, 1.0f, 1.0f)) return false;
        if (anime4K) return DrawAnime4K(true);
        // PixelArt 在边界仍会插值。整层只采样一次，避免分别过滤相邻贴图的透明边。
        return SDL_SetTextureScaleMode(uiLayer, SDL_SCALEMODE_PIXELART)
            && SDL_SetTextureBlendMode(uiLayer, SDL_BLENDMODE_BLEND_PREMULTIPLIED)
            && SDL_RenderTexture(renderer, uiLayer, nullptr, nullptr);
    }

    bool FlushTempCopies() noexcept
    {
        // 逐行转场可能连续提交数百次，分批切换目标，避免逐行刷新 SDL 或临时分配。
        const auto count = std::exchange(tempCopyCount, 0);
        if (!count) return true;
        if (!SDL_SetRenderTarget(renderer, displayBack) || !SDL_SetRenderScale(renderer, 1.0f, 1.0f)) return false;
        for (std::size_t i = 0; i < count; ++i) {
            const auto& copy = tempCopies[i];
            if (!SDL_RenderTexture(renderer, displayTemp, &copy.source, &copy.destination)) return false;
        }
        return true;
    }

    bool SelectUiLayer() noexcept
    {
        // 条带与贴图不可跨批重排。普通混合写入透明底后，结果已经是预乘颜色。
        if (!FlushTempCopies() || !SDL_SetRenderTarget(renderer, uiLayer)) return false;
        if (uiPending) return true;
        uiPending = SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0) && SDL_RenderClear(renderer);
        return uiPending;
    }

    bool FlushDisplayLayers() noexcept
    {
        return FlushUi() && FlushTempCopies();
    }

    bool SelectDisplay(const bool logicalCoordinates) noexcept
    {
        // SDL 的 scale 和 clip 属于各自渲染目标。高清字形已换算过像素，不能再次缩放。
        return FlushDisplayLayers() && SDL_SetRenderTarget(renderer, displayBack)
            && SDL_SetRenderScale(renderer,
                logicalCoordinates ? static_cast<float>(displayBack->w) / width : 1.0f,
                logicalCoordinates ? static_cast<float>(displayBack->h) / height : 1.0f);
    }

    bool CopyFrame(SDL_Texture* source, SDL_Texture* target, const bool reconstruct = true) noexcept
    {
        if (source == displayBack && !FlushDisplayLayers()) return false;
        const bool enlarge = source->w < target->w || source->h < target->h;
        if (!SDL_SetRenderTarget(renderer, target) || !SDL_SetRenderScale(renderer, 1.0f, 1.0f)) return false;
        // 只重建未叠字的逻辑画面。高清帧复制、带字回退及窗口重绘不重复处理。
        if (reconstruct && enlarge && source == backTarget && !backHasText && EnsureAnime4K()) {
            return DrawAnime4K(false);
        }
        return SDL_SetTextureScaleMode(source, enlarge ? SDL_SCALEMODE_PIXELART : SDL_SCALEMODE_NEAREST)
            && SDL_RenderTexture(renderer, source, nullptr, nullptr);
    }

    static bool SDLCALL ObserveRenderEvent(void* userdata, SDL_Event* event) noexcept
    {
        auto* const state = static_cast<Impl*>(userdata);
        if ((event->type == SDL_EVENT_RENDER_DEVICE_RESET
                || event->type == SDL_EVENT_RENDER_DEVICE_LOST)
            && event->render.windowID == state->windowId) {
            state->resourcesLost.store(true, std::memory_order_relaxed);
        }
        return true;
    }

    // 只在资源挂载和设备重建时切换。保留原目标，高清分配失败时原画可立即继续。
    void DisableHd() noexcept
    {
        if (!hd) return;
        hd.reset();
        SDL_SetRenderTarget(renderer, nullptr);
        SDL_DestroyTexture(backTarget);
        if (completedGame) SDL_DestroyTexture(completedGame);
        backTarget = std::exchange(normalBack, nullptr);
        completedGame = std::exchange(normalCompleted, nullptr);
        cpuModified = true;
        gpuModified = false;
        gpuDrawing = false;
    }

    bool UploadCpu(const void* pixels, const int pitch) const noexcept
    {
        const SDL_FRect rect{0, 0, static_cast<float>(width), static_cast<float>(height)};
        return SDL_UpdateTexture(texture, nullptr, pixels, pitch) && SDL_RenderTexture(renderer, texture, nullptr, &rect);
    }

    ~Impl()
    {
        DisableHd();
        if (watchingEvents) {
            SDL_RemoveEventWatch(ObserveRenderEvent, this);
        }
        spatial.Destroy();
        platform::ReleaseSessionCaptionAssets(captionAssets);
        if (previousCompleted) SDL_DestroyTexture(previousCompleted);
        if (previousBack) SDL_DestroyTexture(previousBack);
        if (previousUpload) SDL_DestroyTexture(previousUpload);
        anime4K.reset();
        if (uiLayer) SDL_DestroyTexture(uiLayer);
        if (caption) SDL_DestroyTexture(caption);
        if (completedGame) SDL_DestroyTexture(completedGame);
        if (displayTemp) SDL_DestroyTexture(displayTemp);
        if (displayBack) SDL_DestroyTexture(displayBack);
        if (texture != nullptr) {
            SDL_DestroyTexture(texture);
        }
        if (backTarget != nullptr) {
            SDL_DestroyTexture(backTarget);
        }
        if (renderer != nullptr) {
            spriteAtlas.Detach();
            ReleaseRendererGpuTextures(renderer);
            SDL_DestroyRenderer(renderer);
        }
        if (window != nullptr) {
            SDL_DestroyWindow(window);
        }
        if (windowProperties != 0) {
            SDL_DestroyProperties(windowProperties);
        }
        if (videoInitialized) {
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
        }
    }
};

void RefreshHdOverlay() noexcept
{
    auto* state = gRendererPresenter.impl_.get();
    if (!state) return;
    state->InvalidateDisplay();
    state->anime4K.reset();
    state->DisableHd();
    if (!resource::RuntimeGraphicsReady() || !state->spriteAtlas.Owns(state->renderer)) return;
    auto* renderer = state->renderer;
    try {
        auto sprites = HdSprites::Load(renderer);
        if (!sprites) return;
        // 两张 2 倍目标合计最多 64 MiB；CPU Back 和输入坐标始终按原游戏尺寸。
        if (static_cast<std::uint64_t>(state->width) * state->height > 2097152) {
            m_log_iw(L"高清渲染目标超过预算，使用原画。\n");
            return;
        }
        using Target = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;
        const auto create = [&]() {
            return Target{SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET,
                state->width * 2, state->height * 2), SDL_DestroyTexture};
        };
        auto back = create();
        auto completed = state->completedGame ? create() : Target{nullptr, SDL_DestroyTexture};
        const auto initialize = [&](SDL_Texture* texture, const float scale) {
            return texture && SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE)
                && SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST)
                && SDL_SetRenderTarget(renderer, texture) && SDL_SetRenderScale(renderer, scale, scale)
                && SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer);
        };
        const bool ready = initialize(back.get(), 2.f) && (!state->completedGame || initialize(completed.get(), 1.f));
        if (!SDL_SetRenderTarget(renderer, nullptr) || !ready) {
            m_log_iw(L"高清渲染目标创建失败，使用原画。\n");
            return;
        }
        state->normalBack = std::exchange(state->backTarget, back.release());
        state->normalCompleted = std::exchange(state->completedGame, completed.release());
        state->hd = std::move(sprites);
        const auto targetBytes = static_cast<std::uint64_t>(state->width) * state->height * 16;
        state->hd->Activate(state->completedGame ? 2 * targetBytes : targetBytes);
        RefreshHdSurfaceBindings();
        state->cpuModified = true;
        state->gpuModified = false;
        state->gpuDrawing = false;
        m_log_iw(L"hd2x.cghd 已启用，目标 %d×%d，图集和色表 %llu 字节。\n",
            state->width * 2, state->height * 2, GetHdSpriteStats().gpuBytes);
    } catch (const std::exception& error) {
        m_log_iw(L"hd2x.cghd 未启用，使用原画：%hs\n", error.what());
    }
}

SdlPresenter::SdlPresenter() noexcept = default;

SdlPresenter::~SdlPresenter()
{
    // 活跃资源不能在错误线程释放，也不能通过析构静默泄漏或调度窗口事件。
    if (!Destroy()) {
        std::terminate();
    }
}

bool SdlPresenter::Create(
    HWND nativeWindow, int width, int height, const char* driver) noexcept
{
    if (impl_ != nullptr) {
        return Fail(L"Create", L"实例已创建，须先调用 Destroy。");
    }
    if (nativeWindow == nullptr) {
        return Fail(L"Create", L"外部原生窗口引用不能为零。");
    }
    if (GetWindowThreadProcessId(nativeWindow, nullptr) != GetCurrentThreadId()) {
        return Fail(L"Create", L"外部窗口无效或不属于当前线程。");
    }
    if (!SDL_IsMainThread()) {
        return Fail(L"Create", L"必须在 SDL 主线程调用。");
    }
    if (width <= 0 || height <= 0) {
        return Fail(L"Create", L"帧宽度和高度必须为正。");
    }
    constexpr int bytesPerPixel = sizeof(std::uint32_t);
    if (width > (std::numeric_limits<int>::max)() / bytesPerPixel) {
        return Fail(L"Create", L"帧行字节数超出 SDL 的 int pitch 范围。");
    }
    if (driver != nullptr && driver[0] == '\0') {
        return Fail(L"Create", L"driver 不能为空字符串；自动选择须显式传 nullptr。");
    }

    // 完整创建后才发布 impl_；任一返回路径均由临时实例按逆序清理。
    std::unique_ptr<Impl> pending(new (std::nothrow) Impl);
    if (pending == nullptr) {
        return Fail(L"Create", L"分配呈现器状态失败。");
    }
    pending->width = width;
    pending->height = height;
    pending->nativeWindow = nativeWindow;
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        return FailSdl(L"SDL_InitSubSystem(VIDEO)");
    }
    pending->videoInitialized = true;

    // 拒绝 dummy/offscreen 等后端，避免其忽略原生窗口属性而新建窗口。
    const char* videoDriver = SDL_GetCurrentVideoDriver();
    if (videoDriver == nullptr) {
        return Fail(L"SDL_GetCurrentVideoDriver", L"VIDEO 初始化成功后仍没有活动的视频后端。");
    }
    if (std::strcmp(videoDriver, "windows") != 0) {
        return Fail(L"Create", L"当前 SDL VIDEO 后端不支持此 Win32 外部窗口包装。");
    }

    pending->windowProperties = SDL_CreateProperties();
    if (pending->windowProperties == 0) {
        return FailSdl(L"SDL_CreateProperties");
    }
    if (!SDL_SetPointerProperty(
            pending->windowProperties,
            SDL_PROP_WINDOW_CREATE_WIN32_HWND_POINTER,
            nativeWindow)) {
        return FailSdl(L"SDL_SetPointerProperty(WIN32_HWND)");
    }
    // SDL 3.4.8 的 DX11 透明缓冲使用 DISCARD，避开本机 flip 前台约 30 FPS。
    // XRGB8888、NONE 混合及 Alpha=255 清屏仍保证最终画面不透明，见呈现 SPEC。
    if (driver != nullptr && std::strcmp(driver, "direct3d11") == 0
        && !SDL_SetBooleanProperty(pending->windowProperties,
            SDL_PROP_WINDOW_CREATE_TRANSPARENT_BOOLEAN, true)) {
        return FailSdl(L"SDL_SetBooleanProperty(TRANSPARENT)");
    }
    pending->window = SDL_CreateWindowWithProperties(pending->windowProperties);
    if (pending->window == nullptr) {
        return FailSdl(L"SDL_CreateWindowWithProperties");
    }
    SDL_DestroyProperties(std::exchange(pending->windowProperties, 0));
    if ((SDL_GetWindowFlags(pending->window) & SDL_WINDOW_EXTERNAL) == 0) {
        return Fail(L"Create", L"SDL 未将窗口标记为外部窗口。");
    }
    pending->windowId = SDL_GetWindowID(pending->window);
    if (pending->windowId == 0) {
        return FailSdl(L"SDL_GetWindowID");
    }

    // deferred context 需要关闭 SDL 默认的 SINGLETHREADED 设备标志，全部绘制仍在主线程。
    SDL_SetHint(SDL_HINT_RENDER_DIRECT3D_THREADSAFE,"1");
    pending->renderer = SDL_CreateRenderer(pending->window, driver);
    if (pending->renderer == nullptr) {
        return FailSdl(L"SDL_CreateRenderer");
    }
    if (!PresentInitialBlackFrame(pending->renderer)) {
        return FailSdl(L"Present initial black frame");
    }
    pending->texture = SDL_CreateTexture(
        pending->renderer,
        SDL_PIXELFORMAT_XRGB8888,
        SDL_TEXTUREACCESS_STREAMING,
        width,
        height);
    if (pending->texture == nullptr) {
        return FailSdl(L"SDL_CreateTexture(XRGB8888, STREAMING)");
    }
    if (!SDL_SetTextureBlendMode(pending->texture, SDL_BLENDMODE_NONE)) {
        return FailSdl(L"SDL_SetTextureBlendMode(NONE)");
    }
    if (!SDL_SetTextureScaleMode(pending->texture, SDL_SCALEMODE_NEAREST)) {
        return FailSdl(L"SDL_SetTextureScaleMode(NEAREST)");
    }
    pending->backTarget = SDL_CreateTexture(
        pending->renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, width, height);
    if (pending->backTarget == nullptr
        || !SDL_SetTextureBlendMode(pending->backTarget, SDL_BLENDMODE_NONE)
        || !SDL_SetTextureScaleMode(pending->backTarget, SDL_SCALEMODE_NEAREST)) {
        return FailSdl(L"Create GPU Back");
    }
    if (!SDL_SetRenderTarget(pending->renderer, pending->backTarget)
        || !SDL_SetRenderDrawColor(pending->renderer, 0, 0, 0, 255)
        || !SDL_RenderClear(pending->renderer)
        || !SDL_SetRenderTarget(pending->renderer, nullptr)) {
        return FailSdl(L"Initialize opaque GPU Back");
    }
    if (nativeWindow == platform::gLegacyWindow) {
        if (!pending->EnsureFrame(pending->completedGame, width, height)
            || !SDL_SetRenderTarget(pending->renderer, pending->completedGame)
            || !SDL_SetRenderDrawColor(pending->renderer, 0, 0, 0, 255)
            || !SDL_RenderClear(pending->renderer)
            || !SDL_SetRenderTarget(pending->renderer, nullptr)) return FailSdl(L"Initialize completed game frame");
    }
    if (!SDL_AddEventWatch(Impl::ObserveRenderEvent, pending.get())) {
        return FailSdl(L"SDL_AddEventWatch");
    }
    pending->watchingEvents = true;

    auto* spatialDevice = static_cast<ID3D11Device*>(SDL_GetPointerProperty(
        SDL_GetRendererProperties(pending->renderer),SDL_PROP_RENDERER_D3D11_DEVICE_POINTER,nullptr));
    if (!pending->spatial.Create(spatialDevice)) {
        m_log_iw(L"[arcane-3d] 三维通道初始化失败，HRESULT=%08lX，沿已有表现。\n",
            static_cast<unsigned long>(pending->spatial.LastResult()));
    }
    impl_ = std::move(pending);
    impl_->spriteAtlas.Attach(impl_->renderer, *this);
    if (this == &gRendererPresenter) RefreshHdOverlay();
    if (impl_->completedGame && !RepaintWindow()) {
        impl_.reset();
        return false;
    }
    lastError_.clear();
    return true;
}

bool SdlPresenter::ResizeFrame(const int width, const int height) noexcept
{
    if (!SDL_IsMainThread() || !impl_ || width <= 0 || height <= 0
        || width > (std::numeric_limits<int>::max)() / 4
        || impl_->resourcesLost.load(std::memory_order_relaxed)) {
        return Fail(L"ResizeFrame", L"呈现器或帧尺寸无效。");
    }
    if (!impl_->completedGame || impl_->previousCompleted) return false;
    const SIZE physical = platform::SessionGameSize(platform::SessionGameDpi(impl_->nativeWindow));
    SDL_Texture* output = nullptr;
    if (!impl_->EnsureFrame(output, physical.cx, physical.cy)) return FailSdl(L"Resize display");
    using TextureOwner = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;
    TextureOwner completed(output, SDL_DestroyTexture);
    if (width == impl_->width && height == impl_->height) {
        if (!SDL_SetRenderTarget(impl_->renderer, nullptr)) return FailSdl(L"Unbind display");
        impl_->previousCompleted = std::exchange(impl_->completedGame, completed.release());
        impl_->InvalidateDisplay();
        impl_->tempDpi = 0;
        return true;
    }
    const auto makeTexture = [&](const SDL_PixelFormat format, const SDL_TextureAccess access) {
        TextureOwner texture(SDL_CreateTexture(impl_->renderer, format, access, width, height), SDL_DestroyTexture);
        if (texture && (!SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_NONE)
            || !SDL_SetTextureScaleMode(texture.get(), SDL_SCALEMODE_NEAREST))) texture.reset();
        return texture;
    };
    auto streaming = makeTexture(SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING);
    auto back = makeTexture(SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET);
    if (!streaming || !back) {
        return FailSdl(L"Allocate resized frame");
    }
    SDL_Texture* const previousTarget = SDL_GetRenderTarget(impl_->renderer);
    const auto clearTarget = [&](SDL_Texture* const target) {
        return SDL_SetRenderTarget(impl_->renderer, target)
            && SDL_SetRenderDrawColor(impl_->renderer, 0, 0, 0, 255)
            && SDL_RenderClear(impl_->renderer);
    };
    const bool initialized = clearTarget(back.get()) && (!completed || clearTarget(completed.get()));
    const bool restored = SDL_SetRenderTarget(impl_->renderer, previousTarget);
    if (!initialized || !restored) {
        if (!restored) impl_->resourcesLost.store(true, std::memory_order_relaxed);
        return FailSdl(L"Initialize resized frame");
    }
    // Anime4K 借用逻辑 Back 和 UI 层，先撤销借用，再交换目标。
    if (!SDL_SetRenderTarget(impl_->renderer, nullptr)) return FailSdl(L"Unbind old frame");
    impl_->DisableHd();
    impl_->DropDisplayLayers();
    impl_->previousUpload = std::exchange(impl_->texture, streaming.release());
    impl_->previousBack = std::exchange(impl_->backTarget, back.release());
    impl_->previousCompleted = std::exchange(impl_->completedGame, completed.release());
    impl_->width = width;
    impl_->height = height;
    impl_->cpuModified = true;
    impl_->gpuModified = false;
    impl_->gpuDrawing = false;
    lastError_.clear();
    return true;
}

void SdlPresenter::FinishResize(const bool commit) noexcept
{
    if (!impl_ || !impl_->previousCompleted) return;
    auto& state = *impl_;
    if (!commit) {
        if (!SDL_SetRenderTarget(state.renderer, nullptr)) state.resourcesLost.store(true);
        std::swap(state.completedGame, state.previousCompleted);
        state.InvalidateDisplay();
        state.tempDpi = 0;
        if (state.previousBack) {
            state.DropDisplayLayers();
            std::swap(state.texture, state.previousUpload);
            std::swap(state.backTarget, state.previousBack);
            state.width = state.backTarget->w;
            state.height = state.backTarget->h;
            state.gpuDrawing = state.gpuModified = false;
            state.cpuModified = true;
        }
    }
    SDL_DestroyTexture(std::exchange(state.previousCompleted, nullptr));
    const bool changedCanvas = state.previousBack != nullptr;
    if (state.previousBack) SDL_DestroyTexture(std::exchange(state.previousBack, nullptr));
    if (state.previousUpload) SDL_DestroyTexture(std::exchange(state.previousUpload, nullptr));
    if (changedCanvas && this == &gRendererPresenter) RefreshHdOverlay();
}

bool SdlPresenter::Present(std::span<const std::uint32_t> pixels, int pitchBytes) noexcept
{
    if (!SDL_IsMainThread()) {
        return Fail(L"Present", L"必须在 SDL 主线程调用。");
    }
    if (impl_ == nullptr) {
        return Fail(L"Present", L"实例尚未创建或已销毁。");
    }
    if (impl_->resourcesLost.load(std::memory_order_relaxed)) {
        return Fail(L"Present", L"呈现资源已失效，须销毁后重新创建。");
    }
    constexpr int bytesPerPixel = sizeof(std::uint32_t);
    if (pitchBytes <= 0 || pitchBytes % bytesPerPixel != 0) {
        return Fail(L"Present", L"pitchBytes 必须为正且为 4 的倍数。");
    }
    const auto pitchPixels = static_cast<std::size_t>(pitchBytes / bytesPerPixel);
    const auto rowPixels = static_cast<std::size_t>(impl_->width);
    if (pitchPixels < rowPixels) {
        return Fail(L"Present", L"pitchBytes 小于一行有效像素的字节数。");
    }
    if (pixels.data() == nullptr || pixels.size() < rowPixels) {
        return Fail(L"Present", L"pixels 不足以覆盖第一行有效像素。");
    }
    // 等价于 (height - 1) * pitchPixels + rowPixels <= pixels.size()，
    // 先减后除以避免乘加溢出，并允许省略最后一行的尾部 padding。
    const auto precedingRows = static_cast<std::size_t>(impl_->height - 1);
    if (precedingRows > (pixels.size() - rowPixels) / pitchPixels) {
        return Fail(L"Present", L"pixels 未覆盖到最后一行的最后一个有效像素。");
    }

    if (impl_->cpuModified || !impl_->gpuDrawing) {
        if (!SDL_SetRenderTarget(impl_->renderer, impl_->backTarget)
            || !impl_->UploadCpu(pixels.data(), pitchBytes)) {
            impl_->resourcesLost.store(true, std::memory_order_relaxed);
            return FailSdl(L"Upload CPU Back");
        }
        impl_->cpuModified = false;
        impl_->gpuModified = false;
        impl_->InvalidateDisplay();
    }
    if (impl_->completedGame) {
        // 完成帧只随 DPI 换尺寸，不随本帧有无文字反复分配。
        const UINT dpi = platform::SessionGameDpi(impl_->nativeWindow);
        const SIZE size = platform::SessionGameSize(dpi);
        if (impl_->displayDpi != dpi) impl_->InvalidateDisplay();
        SDL_Texture* const frame = impl_->displayDpi ? impl_->displayBack : impl_->backTarget;
        if (!impl_->EnsureFrame(impl_->completedGame, size.cx, size.cy)
            || !impl_->CopyFrame(frame, impl_->completedGame)) {
            impl_->resourcesLost.store(true, std::memory_order_relaxed);
            return FailSdl(L"Retain completed game frame");
        }
        if (dpi == USER_DEFAULT_SCREEN_DPI) {
            if (impl_->displayBack) SDL_DestroyTexture(std::exchange(impl_->displayBack, nullptr));
            if (impl_->displayTemp) SDL_DestroyTexture(std::exchange(impl_->displayTemp, nullptr));
            impl_->tempDpi = 0;
        }
    }
    return RepaintWindow();
}

bool SdlPresenter::RepaintWindow() noexcept
{
    if (!impl_) return true; // 启动/重建期间尚无可呈现帧。
    if (!SDL_IsMainThread()) return Fail(L"RepaintWindow", L"必须在 SDL 主线程调用。");
    if (IsIconic(impl_->nativeWindow)) return true;
    if (impl_->resourcesLost.load(std::memory_order_relaxed)) return false;
    return DrawWindowComposition(nullptr, true);
}

bool SdlPresenter::DrawWindowComposition(SDL_Texture* const target, const bool present) noexcept
{
    auto& state = *impl_;
    auto* const renderer = state.renderer;
    const auto fail = [&](const wchar_t* operation) {
        state.resourcesLost.store(true, std::memory_order_relaxed);
        return FailSdl(operation);
    };
    SDL_Texture* gameTexture = state.backTarget;
    SDL_FRect destination {};
    SDL_FRect title {};
    if (state.completedGame) {
        const RECT game = platform::SessionGameRect(state.nativeWindow);
        // Windows can deliver a repaint between restoring the caption and the game area.
        if (IsRectEmpty(&game)) return present;
        const int width = game.right + game.left; // 左右边框等宽。
        const int height = game.top;
        if (state.captionWidth != width || state.captionHeight != height) {
            if (state.caption) SDL_DestroyTexture(std::exchange(state.caption, nullptr));
            state.caption = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, width, height);
            if (!state.caption || !SDL_SetTextureBlendMode(state.caption, SDL_BLENDMODE_NONE)
                || !SDL_SetTextureScaleMode(state.caption, SDL_SCALEMODE_NEAREST)) return fail(L"Create window caption");
            state.captionWidth = width;
            state.captionHeight = height;
            state.captionRevision = 0;
        }
        const auto revision = platform::SessionCaptionRevision();
        if (state.captionRevision != revision) {
            if (!SDL_SetRenderTarget(renderer, state.caption)
                || !SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE)) return fail(L"Select window caption");
            try {
                if (!platform::DrawSessionCaption(state.nativeWindow, renderer, state.captionAssets)) {
                    state.resourcesLost.store(true, std::memory_order_relaxed);
                    return Fail(L"Draw window caption", L"窗口标题绘制或字体、图标上传失败。");
                }
            } catch (const std::bad_alloc&) {
                return Fail(L"Draw window caption", L"分配标题文本失败。");
            }
            state.captionRevision = revision;
        }
        gameTexture = state.completedGame;
        destination = {float(game.left), float(game.top), float(game.right - game.left), float(game.bottom - game.top)};
        const bool enlarge = gameTexture->w < game.right - game.left || gameTexture->h < game.bottom - game.top;
        if (!SDL_SetTextureScaleMode(gameTexture, enlarge ? SDL_SCALEMODE_PIXELART : SDL_SCALEMODE_NEAREST)) {
            return fail(L"Set completed frame sampling");
        }
        title = {0, 0, float(width), float(height)};
    }
    // 清屏颜色即三侧边框，标题与游戏分别输出，不向游戏截图或任一会话加入标题像素。
    if (!SDL_SetRenderTarget(renderer, target)
        || !SDL_SetRenderDrawColor(renderer, 74, 78, 82, 255)
        || !SDL_RenderClear(renderer)
        || !SDL_RenderTexture(renderer, gameTexture, nullptr, state.completedGame ? &destination : nullptr)
        || (state.caption && !SDL_RenderTexture(renderer, state.caption, nullptr, &title))
        || (present && !SDL_RenderPresent(renderer))) {
        return fail(present ? L"Present window composition" : L"Capture window composition");
    }
    if (impl_->resourcesLost.load(std::memory_order_relaxed)) {
        return Fail(L"Present", L"提交期间呈现设备已重置或丢失，须重新创建。");
    }
    lastError_.clear();
    return true;
}

void SdlPresenter::PrepareSceneTextures(const double remainingMs) noexcept
{
    if (impl_ && !impl_->resourcesLost.load(std::memory_order_relaxed)) {
        PrepareSceneTextureUploads(impl_->renderer, remainingMs);
    }
}

bool SdlPresenter::PrepareGpuFrame() noexcept
{
    if (impl_ == nullptr || impl_->resourcesLost.load(std::memory_order_relaxed)) {
        return Fail(L"GPU Back", L"呈现资源尚未创建或已经失效。");
    }
    if (!SDL_SetRenderTarget(impl_->renderer, impl_->backTarget)) {
        return FailSdl(L"SDL_SetRenderTarget(Back)");
    }
    if (impl_->cpuModified) {
        if (!impl_->UploadCpu(ReadCpuBackPixels().data(), static_cast<int>(GetCpuSurfacePitchBytes()))) {
            return FailSdl(L"Upload modified CPU Back");
        }
        impl_->cpuModified = false;
        impl_->gpuModified = false;
    }
    impl_->gpuDrawing = true;
    return true;
}

bool SdlPresenter::SpatialAvailable() const noexcept
{
    return impl_ && !impl_->resourcesLost.load(std::memory_order_relaxed) && impl_->spatial.Available();
}

bool SdlPresenter::DrawSpatial(const SpatialBatch& batch) noexcept
{
    if (!SpatialAvailable() || !PrepareGpuFrame()) return false;
    if (!SDL_FlushRenderer(impl_->renderer)) return FailSdl(L"Flush before spatial effects");
    auto* target = static_cast<ID3D11Texture2D*>(SDL_GetPointerProperty(
        SDL_GetTextureProperties(impl_->backTarget),SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER,nullptr));
    if (!impl_->spatial.Draw(target,batch)) {
        m_log_iw(L"[arcane-3d] 三维通道已停用，HRESULT=%08lX，后续动作沿已有表现。\n",
            static_cast<unsigned long>(impl_->spatial.LastResult()));
        return false;
    }
    impl_->InvalidateDisplay();
    impl_->gpuModified = true;
    return true;
}

std::uint32_t SdlPresenter::BeginText() noexcept
{
    if (!impl_ || !impl_->completedGame) return USER_DEFAULT_SCREEN_DPI;
    return PrepareDisplay(platform::SessionGameDpi(impl_->nativeWindow), true);
}

std::uint32_t SdlPresenter::PrepareDisplay(const std::uint32_t dpi, const bool reconstruct) noexcept
{
    auto& state = *impl_;
    if (state.displayDpi == dpi) return dpi;
    state.InvalidateDisplay();
    if (dpi == USER_DEFAULT_SCREEN_DPI) return dpi;
    const SIZE size = platform::SessionGameSize(dpi);
    if (!PrepareGpuFrame()
        || !state.EnsureFrame(state.displayBack, size.cx, size.cy)
        || !state.CopyFrame(state.backTarget, state.displayBack, reconstruct)) {
        state.resourcesLost.store(true, std::memory_order_relaxed);
        static_cast<void>(FailSdl(L"Prepare DPI display frame"));
        return USER_DEFAULT_SCREEN_DPI;
    }
    state.displayDpi = dpi;
    return dpi;
}

void SdlPresenter::DiscardDisplayBack() noexcept
{
    if (impl_) impl_->InvalidateDisplay();
}

void SdlPresenter::CaptureDisplayTemp() noexcept
{
    if (!impl_) return;
    auto& state = *impl_;
    state.tempDpi = 0;
    state.tempHasText = state.backHasText;
    if (!state.displayDpi) return;
    if (!state.EnsureFrame(state.displayTemp, state.displayBack->w, state.displayBack->h)
        || !state.CopyFrame(state.displayBack, state.displayTemp)) {
        SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "DPI Temp: %s", SDL_GetError());
        state.InvalidateDisplay();
        return;
    }
    state.tempDpi = state.displayDpi;
}

bool SdlPresenter::DrawTexture(
    TextureSurface* const surface, const std::array<float, 4>& source,
    const std::array<float, 4>& destination, const std::uint32_t color,
    const LegacyTextureBlend sourceBlend, const LegacyTextureBlend destinationBlend,
    const bool linearSampling, const TexturePass pass, const double angle, const std::array<std::int32_t, 4>* const clip) noexcept
{
    const bool fromTemp = pass == TexturePass::Scene && surface && surface == gCpuTempSurface
        && sourceBlend == LegacyTextureBlend::One && destinationBlend == LegacyTextureBlend::Zero;
    // 转场可能整帧没有新文字，首条回贴时直接展开底色，不再运行 DoG。
    if (fromTemp && impl_ && impl_->completedGame && !impl_->displayDpi && impl_->tempDpi) {
        const UINT dpi = platform::SessionGameDpi(impl_->nativeWindow);
        if (dpi == impl_->tempDpi) static_cast<void>(PrepareDisplay(dpi, false));
    }
    if (pass == TexturePass::DisplayGlyph) {
        if (!impl_ || !impl_->displayDpi || !impl_->SelectDisplay(false)) {
            return FailSdl(L"Select DPI glyph target");
        }
    } else if (!PrepareGpuFrame()) { return false; }
    SDL_BlendMode blend;
    if (sourceBlend == LegacyTextureBlend::One && destinationBlend == LegacyTextureBlend::Zero) {
        blend = SDL_BLENDMODE_NONE;
    } else if (sourceBlend == LegacyTextureBlend::One && destinationBlend == LegacyTextureBlend::One) {
        blend = SDL_BLENDMODE_ADD_PREMULTIPLIED;
    } else if (sourceBlend == LegacyTextureBlend::DestinationColor && destinationBlend == LegacyTextureBlend::Zero) {
        blend = SDL_BLENDMODE_MOD;
    } else {
        blend = SDL_BLENDMODE_BLEND;
    }
    auto sample = source;
    auto* const overlay = impl_->hd && surface ? GetHdSurfaceTexture(surface, sample) : nullptr;
    const bool mirror = pass == TexturePass::Scene && impl_->displayDpi != 0;
    const bool restoreTemp = fromTemp && mirror && impl_->tempDpi == impl_->displayDpi;
    const bool alphaTexture = surface != nullptr && blend == SDL_BLENDMODE_BLEND;
    const bool scaledOverlay = mirror && alphaTexture && impl_->displayDpi > USER_DEFAULT_SCREEN_DPI;
    const bool compositeUi = scaledOverlay
        && (impl_->EnsureAnime4K() || (!linearSampling && impl_->EnsureUiLayer()));
    // 无透明合成面时，逐张 PixelArt 也必须在插值前预乘，不能再用普通混合乘一次 Alpha。
    const bool premultiplyAlpha = !overlay && alphaTexture && (linearSampling || (scaledOverlay && !compositeUi));
    if (premultiplyAlpha) {
        blend = SDL_BLENDMODE_BLEND_PREMULTIPLIED;
    }
    const SDL_FRect output {std::min(destination[0], destination[2]),
        std::min(destination[1], destination[3]), std::abs(destination[2] - destination[0]),
        std::abs(destination[3] - destination[1])};
    const auto red = static_cast<std::uint8_t>(color >> 16);
    const auto green = static_cast<std::uint8_t>(color >> 8);
    const auto blue = static_cast<std::uint8_t>(color);
    const auto alpha = static_cast<std::uint8_t>(color >> 24);
    // 地图缓存回贴可不经清屏直接替换整面。局部回贴仍需保留原有高清字形。
    bool replacesBack = pass == TexturePass::Scene && blend == SDL_BLENDMODE_NONE
        && output.x == 0 && output.y == 0
        && output.w == static_cast<float>(impl_->width) && output.h == static_cast<float>(impl_->height)
        && !clip && !SDL_RenderClipEnabled(impl_->renderer);
    bool drawn;
    if (surface == nullptr) {
        const auto fill = [&] {
            return SDL_SetRenderDrawBlendMode(impl_->renderer, blend)
                && SDL_SetRenderDrawColor(impl_->renderer, red, green, blue, alpha)
                && SDL_RenderFillRect(impl_->renderer, &output);
        };
        drawn = fill() && (!mirror || replacesBack || (impl_->SelectDisplay(true) && fill()));
    } else {
        SDL_Texture* const texture = overlay ? overlay : GetTextureGpuTexture(surface, impl_->renderer, premultiplyAlpha);
        if (texture == nullptr) { return FailSdl(L"Upload image texture"); }
        const SDL_FRect input {std::min(sample[0], sample[2]), std::min(sample[1], sample[3]),
            std::abs(sample[2] - sample[0]), std::abs(sample[3] - sample[1])};
        // SDL 对无交集的源矩形也可返回成功，只有完整有效的输入才丢弃旧显示面。
        replacesBack = replacesBack && input.x >= 0 && input.y >= 0 && input.w > 0 && input.h > 0
            && input.x + input.w <= static_cast<float>(texture->w)
            && input.y + input.h <= static_cast<float>(texture->h);
        const bool flipX = (sample[2] < sample[0]) != (destination[2] < destination[0]);
        const bool flipY = (sample[3] < sample[1]) != (destination[3] < destination[1]);
        const auto flip = static_cast<SDL_FlipMode>(
            (flipX ? SDL_FLIP_HORIZONTAL : 0) | (flipY ? SDL_FLIP_VERTICAL : 0));
        // 预乘混合不再由硬件将RGB乘Alpha，全局透明度也须同步调制RGB。
        const auto colorAlpha = premultiplyAlpha ? static_cast<unsigned int>(alpha) : 255u;
        const auto modRed = static_cast<std::uint8_t>((red * colorAlpha + 127u) / 255u);
        const auto modGreen = static_cast<std::uint8_t>((green * colorAlpha + 127u) / 255u);
        const auto modBlue = static_cast<std::uint8_t>((blue * colorAlpha + 127u) / 255u);
        // 共享纹理可能随后用于普通绘制，每次提交均明确采样模式。
        const auto draw = [&](const SDL_ScaleMode sampling) {
            SDL_Rect previous {};
            const bool hadClip = clip && SDL_RenderClipEnabled(impl_->renderer);
            if (clip) {
                if (!SDL_GetRenderClipRect(impl_->renderer, &previous)) return false;
                const SDL_Rect rect {(*clip)[0], (*clip)[1], (*clip)[2]-(*clip)[0], (*clip)[3]-(*clip)[1]};
                if (rect.w <= 0 || rect.h <= 0) return true;
                if (!SDL_SetRenderClipRect(impl_->renderer, &rect)) return false;
            }
            const bool ok = SDL_SetTextureScaleMode(texture, texture->format == SDL_PIXELFORMAT_INDEX8 ? SDL_SCALEMODE_NEAREST : sampling)
                && SDL_RenderTextureRotated(impl_->renderer, texture, &input, &output, angle, nullptr, flip);
            return (!clip || SDL_SetRenderClipRect(impl_->renderer, hadClip ? &previous : nullptr)) && ok;
        };
        const auto logicalSampling = linearSampling ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST;
        drawn = SDL_SetTextureColorMod(texture, modRed, modGreen, modBlue)
            && SDL_SetTextureAlphaMod(texture, alpha)
            && SDL_SetTextureBlendMode(texture, blend)
            && draw(logicalSampling);
        if (drawn && restoreTemp) {
            drawn = impl_->FlushUi();
            if (drawn) {
                impl_->tempCopies[impl_->tempCopyCount++] = {impl_->DisplayRect(input), impl_->DisplayRect(output)};
                if (impl_->tempCopyCount == impl_->tempCopies.size()) drawn = impl_->FlushTempCopies();
            }
        } else if (drawn && mirror && !replacesBack) {
            if (compositeUi) {
                drawn = impl_->SelectUiLayer() && draw(logicalSampling);
            } else {
                drawn = impl_->SelectDisplay(true)
                    && draw(linearSampling ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_PIXELART);
            }
        }
    }
    if (!drawn) {
        if (impl_->displayDpi) impl_->resourcesLost.store(true, std::memory_order_relaxed);
        return FailSdl(L"Draw GPU rectangle");
    }
    if (pass != TexturePass::DisplayGlyph) impl_->gpuModified = true;
    if (replacesBack) {
        if (!restoreTemp) impl_->InvalidateDisplay();
        impl_->backHasText = false;
    }
    if (pass == TexturePass::LogicalGlyph || (fromTemp && impl_->tempHasText)) impl_->backHasText = true;
    return true;
}

bool SpatialEffectsAvailable() noexcept { return gRendererPresenter.SpatialAvailable(); }
bool DrawGpuSpatialEffect(const SpatialBatch& batch) noexcept { return gRendererPresenter.DrawSpatial(batch); }
bool SdlPresenter::DrawIndexedGeometry(SDL_Texture* const texture,
    const std::span<const SDL_Vertex> vertices) noexcept
{
    if (!PrepareGpuFrame()) return false;
    if (!SDL_RenderGeometry(impl_->renderer, texture, vertices.data(),
            static_cast<int>(vertices.size()), nullptr, 0)) return FailSdl(L"Draw indexed sprites");
    impl_->InvalidateDisplay();
    impl_->gpuModified = true;
    return true;
}

bool SdlPresenter::DrawTriangles(
    const std::span<const ColorVertex> vertices, const std::array<std::int32_t, 4>& clip) noexcept
{
    if (!PrepareGpuFrame()) { return false; }
    std::vector<SDL_Vertex> native;
    const std::size_t count = vertices.size() / 3 * 3;
    native.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        const auto& vertex = vertices[index];
        const auto color = vertices[index / 3 * 3].color;
        native.push_back({{vertex.x + 0.5f, vertex.y + 0.5f},
            {static_cast<std::uint8_t>(color >> 16) / 255.0f,
             static_cast<std::uint8_t>(color >> 8) / 255.0f,
             static_cast<std::uint8_t>(color) / 255.0f,
             static_cast<std::uint8_t>(color >> 24) / 255.0f}, {0, 0}});
    }
    const SDL_Rect rectangle {clip[0], clip[1], clip[2] - clip[0], clip[3] - clip[1]};
    const auto draw = [&] {
        SDL_Rect previous;
        const bool hadClip = SDL_RenderClipEnabled(impl_->renderer);
        if (!SDL_GetRenderClipRect(impl_->renderer, &previous)) return false;
        const bool drawn = SDL_SetRenderClipRect(impl_->renderer, &rectangle)
            && SDL_SetRenderDrawBlendMode(impl_->renderer, SDL_BLENDMODE_BLEND)
            && SDL_RenderGeometry(impl_->renderer, nullptr, native.data(), static_cast<int>(native.size()), nullptr, 0);
        return SDL_SetRenderClipRect(impl_->renderer, hadClip ? &previous : nullptr) && drawn;
    };
    if (!draw() || (impl_->displayDpi && (!impl_->SelectDisplay(true) || !draw()))) {
        if (impl_->displayDpi) impl_->resourcesLost.store(true, std::memory_order_relaxed);
        return FailSdl(L"Draw GPU triangles");
    }
    impl_->gpuModified = true;
    return true;
}

bool SdlPresenter::ClearFrame(const std::uint32_t color) noexcept
{
    if (impl_ == nullptr) { return Fail(L"Clear GPU Back", L"呈现器尚未创建。"); }
    if (!SDL_SetRenderTarget(impl_->renderer, impl_->backTarget)
        || !SDL_SetRenderDrawColor(impl_->renderer, static_cast<std::uint8_t>(color >> 16),
            static_cast<std::uint8_t>(color >> 8), static_cast<std::uint8_t>(color), 255)
        || !SDL_RenderClear(impl_->renderer)) {
        return FailSdl(L"Clear GPU Back");
    }
    impl_->gpuDrawing = true;
    impl_->cpuModified = false;
    impl_->gpuModified = true;
    impl_->backHasText = false;
    impl_->InvalidateDisplay();
    return true;
}

bool SdlPresenter::ReadFrame(std::span<std::uint32_t> pixels, const int pitchBytes) noexcept
{
    if (impl_ == nullptr) { return Fail(L"Read GPU Back", L"呈现器尚未创建。"); }
    if (!impl_->gpuModified) { return true; }
    if (!SDL_SetRenderTarget(impl_->renderer, impl_->backTarget)) { return FailSdl(L"Read GPU target"); }
    std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> captured {
        SDL_RenderReadPixels(impl_->renderer, nullptr), SDL_DestroySurface
    };
    if (captured && impl_->hd) {
        captured.reset(SDL_ScaleSurface(captured.get(), impl_->width, impl_->height, SDL_SCALEMODE_NEAREST));
    }
    if (captured == nullptr || !SDL_ConvertPixels(impl_->width, impl_->height,
            captured->format, captured->pixels, captured->pitch,
            SDL_PIXELFORMAT_XRGB8888, pixels.data(), pitchBytes)) {
        return FailSdl(L"Read GPU Back pixels");
    }
    impl_->gpuModified = false;
    return true;
}

SDL_Surface* SdlPresenter::ReadCompletedFrame() noexcept
{
    if (!SDL_IsMainThread() || !impl_ || !impl_->completedGame
        || impl_->resourcesLost.load(std::memory_order_relaxed)) return nullptr;

    auto* const renderer = impl_->renderer;
    auto* const previousTarget = SDL_GetRenderTarget(renderer);
    SDL_Surface* captured = nullptr;
    if (SDL_SetRenderTarget(renderer, impl_->completedGame)) {
        captured = SDL_RenderReadPixels(renderer, nullptr);
    }

    if (!SDL_SetRenderTarget(renderer, previousTarget)) {
        // 目标恢复失败须沿原设备恢复路径重建呈现器。
        impl_->resourcesLost.store(true, std::memory_order_relaxed);
        platform::gRendererLost = 1;
    }
    if (!captured) return nullptr;
    const auto size = platform::SessionGameSize(platform::SessionGameDpi(impl_->nativeWindow));
    if (impl_->resourcesLost.load(std::memory_order_relaxed)
        || captured->w != size.cx || captured->h != size.cy
        || impl_->width != GetCpuSurfaceWidth() || impl_->height != GetCpuSurfaceHeight()) {
        SDL_DestroySurface(captured);
        return nullptr;
    }
    return captured;
}

SDL_Surface* SdlPresenter::ReadWindowComposition() noexcept
{
    if (!SDL_IsMainThread() || !impl_ || !impl_->completedGame
        || impl_->resourcesLost.load(std::memory_order_relaxed)) return nullptr;
    auto& state = *impl_;
    auto* const renderer = state.renderer;
    int width = 0, height = 0;
    if (!SDL_GetRenderOutputSize(renderer, &width, &height) || width <= 0 || height <= 0) return nullptr;
    const auto previousTarget = SDL_GetRenderTarget(renderer);
    SDL_Texture* target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
        SDL_TEXTUREACCESS_TARGET, width, height);
    if (!target) return nullptr;
    SDL_Surface* captured = nullptr;
    const bool drawn = SDL_SetTextureBlendMode(target, SDL_BLENDMODE_NONE)
        && DrawWindowComposition(target, false);
    if (drawn) captured = SDL_RenderReadPixels(renderer, nullptr);
    if (!SDL_SetRenderTarget(renderer, previousTarget)) {
        state.resourcesLost.store(true, std::memory_order_relaxed);
        platform::gRendererLost = 1;
    }
    SDL_DestroyTexture(target);
    return captured;
}

void SdlPresenter::MarkCpuFrameModified() noexcept
{
    if (impl_ != nullptr) {
        impl_->cpuModified = true;
        impl_->gpuModified = false;
        impl_->InvalidateDisplay();
    }
}

std::uint32_t BeginGpuText() noexcept { return gRendererPresenter.BeginText(); }
void DiscardGpuDisplayBack() noexcept { gRendererPresenter.DiscardDisplayBack(); }
void CaptureGpuDisplayTemp() noexcept { gRendererPresenter.CaptureDisplayTemp(); }

bool DrawGpuTexture(TextureSurface* const surface, const std::array<float, 4>& source,
    const std::array<float, 4>& destination, const std::uint32_t color,
    const LegacyTextureBlend sourceBlend, const LegacyTextureBlend destinationBlend,
    const bool linearSampling, const TexturePass pass, const double angle, const std::array<std::int32_t, 4>* const clip) noexcept
{
    const bool drawn = gRendererPresenter.DrawTexture(
        surface, source, destination, color, sourceBlend, destinationBlend, linearSampling, pass, angle, clip);
    if (!drawn) { m_log_iw(L"[render] %ls\n", gRendererPresenter.LastError()); }
    return drawn;
}

bool DrawGpuTriangles(const std::span<const ColorVertex> vertices, const TextureRectangle& clip) noexcept
{
    const bool drawn = gRendererPresenter.DrawTriangles(vertices, clip);
    if (!drawn) { m_log_iw(L"[render] %ls\n", gRendererPresenter.LastError()); }
    return drawn;
}

bool ClearGpuBack(const std::uint32_t color) noexcept { return gRendererPresenter.ClearFrame(color); }

bool SynchronizeBackToCpu() noexcept
{
    SDL_Surface* const back = GetCpuBackSdlSurface();
    return back != nullptr && gRendererPresenter.ReadFrame(
        {static_cast<std::uint32_t*>(back->pixels), GetCpuSurfacePixelCount()}, back->pitch);
}

void MarkCpuBackModified() noexcept { gRendererPresenter.MarkCpuFrameModified(); }

bool SdlPresenter::IsLost() noexcept
{
    if (!impl_) return false;
    if (impl_->resourcesLost.load(std::memory_order_relaxed)) return true;
    const RECT game = platform::SessionGameRect(impl_->nativeWindow);
    if (IsIconic(impl_->nativeWindow) || (impl_->completedGame && IsRectEmpty(&game))) return false;
    int width;
    int height;
    if (!SDL_GetRenderOutputSize(impl_->renderer, &width, &height)) {
        impl_->resourcesLost.store(true, std::memory_order_relaxed);
        static_cast<void>(FailSdl(L"SDL_GetRenderOutputSize"));
    }
    return impl_->resourcesLost.load(std::memory_order_relaxed);
}

bool SdlPresenter::Destroy() noexcept
{
    if (impl_ == nullptr) {
        return true;
    }
    if (!SDL_IsMainThread()) {
        return Fail(L"Destroy", L"必须在 SDL 主线程释放活跃资源。");
    }
    impl_.reset();
    return true;
}

const wchar_t* SdlPresenter::LastError() const noexcept
{
    return lastError_.c_str();
}

bool SdlPresenter::Fail(const wchar_t* operation, std::wstring_view detail) noexcept
{
    lastError_ = operation;
    lastError_ += L": ";
    lastError_ += detail;
    return false;
}

bool SdlPresenter::FailSdl(const wchar_t* operation) noexcept
{
    const char* detail = SDL_GetError();
    return Fail(operation, detail[0] != '\0' ? cg::text::FromUtf8Wide(detail) : L"SDL 未提供详细错误。");
}

bool CreateRendererPresenter() noexcept
{
    return gRendererPresenter.Create(
        platform::gLegacyWindow, GetCpuSurfaceWidth(), GetCpuSurfaceHeight(), "direct3d11");
}

bool DestroyRendererPresenter() noexcept
{
    return gRendererPresenter.Destroy();
}

bool ResizeRendererPresenter(const int width, const int height) noexcept
{
    return gRendererPresenter.ResizeFrame(width, height);
}

void FinishPresenterResize(const bool commit) noexcept
{
    gRendererPresenter.FinishResize(commit);
}

const wchar_t* RendererPresenterLastError() noexcept
{
    return gRendererPresenter.LastError();
}

void RepaintSessionWindow() noexcept
{
    if (!gRendererPresenter.RepaintWindow()) platform::gRendererLost = 1;
}

// 原函数：0x0044C560。
bool Flip_44C560()
{
    const bool presented = gRendererPresenter.Present(
        ReadCpuBackPixels(), static_cast<int>(GetCpuSurfacePitchBytes()));
    if (!presented) {
        platform::gRendererLost = 1;
    }
    gFrameParity628FC8 = gFrameParity628FC8 == 0 ? 1u : 0u;
    CleanupPngImageCache();
    return presented;
}

void PrepareNextSceneTextures(const double remainingMs) noexcept
{
    gRendererPresenter.PrepareSceneTextures(remainingMs);
}

SDL_Surface* ReadCompletedGameFrame() noexcept
{
    return platform::gRendererLost == 0 ? gRendererPresenter.ReadCompletedFrame() : nullptr;
}

SDL_Surface* ReadClientWindowComposition() noexcept
{
    return platform::gRendererLost == 0 ? gRendererPresenter.ReadWindowComposition() : nullptr;
}

// 原函数：0x00453E80。
std::int32_t SaveScreenshotBitmap_453E80(
    const std::uint8_t* pixels, std::int32_t width, std::int32_t height, const wchar_t* path)
{
    static_assert(sizeof(BITMAPFILEHEADER) == 14);
    static_assert(offsetof(BITMAPFILEHEADER, bfSize) == 2);
    static_assert(offsetof(BITMAPFILEHEADER, bfOffBits) == 10);
    static_assert(sizeof(BITMAPINFOHEADER) == 40);
    static_assert(offsetof(BITMAPINFOHEADER, biHeight) == 8);
    static_assert(offsetof(BITMAPINFOHEADER, biBitCount) == 14);
    static_assert(offsetof(BITMAPINFOHEADER, biSizeImage) == 20);
    const std::int32_t pitch = (width * 3 + 3) & ~3;
    const std::int32_t absoluteHeight = height < 0 ? -height : height;
    BITMAPFILEHEADER fileHeader {};
    fileHeader.bfType = 0x4D42;
    fileHeader.bfSize = static_cast<DWORD>(pitch * absoluteHeight + 54);
    fileHeader.bfOffBits = 54;
    BITMAPINFOHEADER infoHeader {};
    infoHeader.biSize = 40;
    infoHeader.biWidth = width;
    infoHeader.biHeight = height;
    infoHeader.biPlanes = 1;
    infoHeader.biBitCount = 24;
    infoHeader.biCompression = BI_RGB;

    const HANDLE file = CreateFileW(
        path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return 0;
    }
    DWORD written;
    if (!WriteFile(file, &fileHeader, 14, &written, nullptr) || written != 14) {
        static_cast<void>(CloseHandle(file));
        return 0;
    }
    if (!WriteFile(file, &infoHeader, 40, &written, nullptr) || written != 40) {
        static_cast<void>(CloseHandle(file));
        return 0;
    }
    const DWORD pixelBytes = fileHeader.bfSize - fileHeader.bfOffBits;
    if (!WriteFile(file, pixels, pixelBytes, &written, nullptr) || written != pixelBytes) {
        static_cast<void>(CloseHandle(file));
        return 0;
    }
    static_cast<void>(CloseHandle(file));
    return 1;
}

// 原函数：0x00453760。
void TakeScreenshot_453760(session::ClientSession& session)
{
    const HWND window = platform::gLegacyWindow;
    const RECT game = platform::SessionGameRect(window);
    POINT origin {game.left, game.top};
    static_cast<void>(ClientToScreen(window, &origin));
    if (::_wmkdir(L"screenshot" /* 原常量参考：0x00556738。 */) != 0
        && errno != 17) {
        return;
    }
    __time64_t time;
    time = ::_time64(nullptr);
    const std::tm* const calendar = session.LocalTime(&time);
    std::wstring path;
    std::int32_t sequence = 0;
    for (; sequence < 1000; ++sequence) {
        const std::int32_t month = calendar->tm_mon;
        const std::int32_t day = calendar->tm_mday;
        const std::int32_t year = calendar->tm_year;
        path = std::format(L"screenshot\\CG{:02}{:02}{:02}_{:03}.bmp", year % 100, month + 1, day, sequence);
        std::FILE* const probe = _wfopen(path.c_str(), L"r" /* 原常量参考：0x00554908。 */);
        if (probe == nullptr) {
            break;
        }
        static_cast<void>(std::fclose(probe));
    }
    if (sequence >= 1000) {
        world::AppendChatMessage_44B050(session, L"今天已经不能存取更多的画面了。" /* 原常量参考：0x005566F4。 */, 4, 3);
        return;
    }
    if (GetHdSpriteStats().scale == 2 || game.right - game.left != GetCpuSurfaceWidth()) {
        // 与只读截图使用同一个完整帧。负高度的 BMP 按自顶向下行序保存，不受桌面遮挡和缩放影响。
        using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>;
        const Surface frame{ReadCompletedGameFrame(), SDL_DestroySurface};
        const Surface bgr{frame ? SDL_ConvertSurface(frame.get(), SDL_PIXELFORMAT_BGR24) : nullptr, SDL_DestroySurface};
        const bool saved = bgr && bgr->pitch == ((bgr->w * 3 + 3) & ~3)
            && SaveScreenshotBitmap_453E80(static_cast<const std::uint8_t*>(bgr->pixels),
                bgr->w, -bgr->h, path.c_str()) != 0;
        const auto message = saved ? std::format(L"画面已储存。({})", path)
                                   : std::format(L"画面储存失败。({})", path);
        world::AppendChatMessage_44B050(session, message, 4, 3);
        return;
    }
    if (GetLegacyTextureState().pixelBitCount == 32) {
        const std::uint32_t red = gRendererRedMask;
        const std::uint32_t green = gRendererGreenMask;
        const std::uint32_t blue = gRendererBlueMask;
        gScreenshotRedMask62A64C = red;
        gScreenshotGreenMask62A650 = green;
        gScreenshotBlueMask62A654 = blue;
    }

    // SDL 无桌面 Primary 锁；沿原 4539BC GDI 路径，不读取正在构帧的 CPU Back。
    const HDC desktop = GetDC(nullptr);
    BITMAPINFO bitmapInfo;
    bitmapInfo.bmiHeader = {};
    bitmapInfo.bmiHeader.biSize = 40;
    bitmapInfo.bmiHeader.biWidth = 640;
    bitmapInfo.bmiHeader.biHeight = 480;
    bitmapInfo.bmiHeader.biPlanes = 1;
    bitmapInfo.bmiHeader.biBitCount = 24;
    auto* const pixels = static_cast<std::uint8_t*>(std::malloc(0x12C000));
    const HDC compatible = CreateCompatibleDC(desktop);
    std::wstring message;
    if (compatible == nullptr) {
        message = std::format(L"画面储存失败(G1)。({})" /* 原常量参考：0x00556640。 */, path);
    } else {
        const HBITMAP bitmap = CreateCompatibleBitmap(desktop, 640, 480);
        if (bitmap == nullptr) {
            message = std::format(L"画面储存失败(G2)。({})" /* 原常量参考：0x0055661C。 */, path);
        } else {
            const HGDIOBJ previous = SelectObject(compatible, bitmap);
            // BVT01 仍截取左上角逻辑 640×480，不能只截放大后的左上部分。
            const UINT dpi = platform::SessionGameDpi(window);
            const bool captured = dpi == USER_DEFAULT_SCREEN_DPI
                ? BitBlt(compatible, 0, 0, 640, 480, desktop, origin.x, origin.y, SRCCOPY) != FALSE
                : SetStretchBltMode(compatible, HALFTONE) != 0
                    && SetBrushOrgEx(compatible, 0, 0, nullptr)
                    && StretchBlt(compatible, 0, 0, 640, 480, desktop, origin.x, origin.y,
                        MulDiv(640, dpi, USER_DEFAULT_SCREEN_DPI),
                        MulDiv(480, dpi, USER_DEFAULT_SCREEN_DPI), SRCCOPY);
            if (!captured) {
                message = std::format(L"画面储存失败(G3)。({})" /* 原常量参考：0x005565F8。 */, path);
            } else {
                static_cast<void>(SelectObject(compatible, previous));
                if (GetDIBits(compatible, bitmap, 0, 480, pixels, &bitmapInfo, DIB_RGB_COLORS) == 0) {
                    message = std::format(L"画面储存失败(G4)。({})" /* 原常量参考：0x005565D4。 */, path);
                } else {
                    static_cast<void>(DeleteObject(bitmap));
                    // 保留原成功支路的释放参数及失败残留，详见截图局部适配裁决。
                    static_cast<void>(ReleaseDC(platform::gLegacyWindow, compatible));
                    static_cast<void>(ReleaseDC(platform::gLegacyWindow, desktop));
                    if (SaveScreenshotBitmap_453E80(pixels, 640, 480, path.c_str()) != 0) {
                        message = std::format(L"画面已储存。({})" /* 原常量参考：0x005565BC。 */, path);
                    } else {
                        message = std::format(L"画面储存失败(7)。({})" /* 原常量参考：0x00556598。 */, path);
                    }
                }
            }
        }
    }
    world::AppendChatMessage_44B050(session, message, 4, 3);
    std::free(pixels);
}

// 原函数：0x00503C80。
std::uint32_t TakeScreenshotThrottled_503C80(session::ClientSession& session)
{
    static std::uint64_t lastScreenshotTick = 0; // 原全局：0x00D68A78。
    const std::uint64_t now = platform::ReadTickCount64();
    if (lastScreenshotTick + 500u > now) {
        return static_cast<std::uint32_t>(now);
    }
    TakeScreenshot_453760(session);
    const std::uint64_t completed = platform::ReadTickCount64();
    lastScreenshotTick = completed;
    return static_cast<std::uint32_t>(completed);
}

// 原函数：0x0044C3C0。
void RendererDestroy_44C3C0() noexcept
{
    if (!SDL_IsMainThread()) {
        return;
    }
    // 16 位专用 PALDATA 不属于当前 32 位 CPU 后端。
    ReleaseTextureNodeSurfaces_44C408();
    DestroyCpuCacheSurfaces();
    ReleaseRendererTextureDevice();
    ReleaseRendererTextureInterface();
    ReleaseRendererPaletteBinding();
    DestroyCpuBackSurface();
    if (!DestroyRendererPresenter()) {
        return; // 后端销毁失败时保留 owner，供主线程重试销毁。
    }
    ReleaseRendererResources();
}

// 原4536D0：每项检查后继续，节点数量动态重读；CPU锁定不等于lost。
int IsLost_4536D0()
{
    const std::int32_t initialCount = gTextureNodeCount;
    int lost = 0;
    if (initialCount > 0) {
        std::int32_t index = 0;
        TextureNode* node = gTextureNodes.data();
        for (;;) {
            TextureSurface* const surface = node->surface;
            if (surface != nullptr) {
                SDL_Surface* const native = GetTextureSdlSurface(surface);
                if (native == nullptr || native->pixels == nullptr) {
                    lost = 1;
                }
            }
            const std::int32_t currentCount = gTextureNodeCount;
            ++index;
            ++node;
            if (index >= currentCount) {
                break;
            }
        }
    }
    TextureSurface* const temp = cg::render::gCpuTempSurface;
    if (temp != nullptr) {
        SDL_Surface* const native = GetTextureSdlSurface(temp);
        if (native == nullptr || native->pixels == nullptr) {
            lost = 1;
        }
    }
    SDL_Surface* const back = GetCpuBackSdlSurface();
    if (back != nullptr && back->pixels == nullptr) {
        lost = 1;
    }
    if (gRendererPresenter.IsLost()) {
        return 1;
    }
    return lost;
}

// 原 44C6B0：DX 合作级别探测在 SDL 后端映射为可尝试重建的门禁。
int TestCooperativeLevel_44C6B0()
{
    const HWND window = platform::gLegacyWindow;
    const RECT game = platform::SessionGameRect(window);
    return window && SDL_IsMainThread() && !IsIconic(window)
        && GetWindowThreadProcessId(window, nullptr) == GetCurrentThreadId()
        && !IsRectEmpty(&game);
}

} // namespace cg::render

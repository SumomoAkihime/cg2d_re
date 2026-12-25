#pragma once

#include "SessionWindow.hpp"
#include "WindowProcedureState.hpp"
#include "cg/platform/WindowResolution.hpp"
#include "cg/resource/BinInput.hpp"
#include "cg/platform/LegacyWindow.hpp"
#include "cg/platform/Startup.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/session/ClientHost.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/render/GraphicCacheState.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/SurfaceState.hpp"
#include "cg/render/SdlPresenter.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/ui/WindowResolutionLayout.hpp"
#include "cg/world/SceneState.hpp"
#include "../resource/BinReload.hpp"
#include "../ui/WindowRuntimeState.hpp"
#include "../ui/WindowExtension.hpp"
#include "../world/WorldMapState.hpp"

#include <array>
#include <filesystem>
#include <memory>
#include <vector>

namespace cg::platform {

// 仅主循环持有。准备阶段不保存会话指针，允许会话列表在两次 Advance 之间变化。
class LiveResolution final {
    struct Position {
        int x, y;
        int windowX, windowY;
        std::uint32_t generation;
    };
    // 只备份随可见矩形改行跨度的四个平面，避免复制整份 CUT 和 AUT 数据。
    struct MapView {
        std::uint32_t id;
        std::int32_t floor, cachePathKey;
        std::int16_t xStart, yStart, xEnd, yEnd, spanX, spanY;
        std::uint16_t pending;
        decltype(world::MapDataRuntimeState::tiles) tiles, objects, hits, walkability;

        explicit MapView(const world::WorldMapRuntimeState& map, std::uint16_t reload)
            : id(map.mapId), floor(map.floor), cachePathKey(map.cachePathKey),
              xStart(map.xStart), yStart(map.yStart), xEnd(map.xEnd), yEnd(map.yEnd),
              spanX(map.spanX), spanY(map.spanY), pending(reload), tiles(map.data.tiles),
              objects(map.data.objects), hits(map.data.hits), walkability(map.data.walkability) {}

        void Restore(session::ClientSession& session) const noexcept
        {
            auto& scene = session.WorldScene();
            auto& map = scene.map;
            // 首帧可能已发生换图，不能把旧楼层的数据覆盖到新地图。
            if (map.mapId != id || map.floor != floor || map.cachePathKey != cachePathKey) {
                if (map.crypt && map.width && map.height) {
                    world::detail::UpdatePlayerMapWindow_468200(session, true);
                    scene.movement.mapWindowReloadPending = 1;
                }
                return;
            }
            map.xStart = xStart;
            map.yStart = yStart;
            map.xEnd = xEnd;
            map.yEnd = yEnd;
            map.spanX = spanX;
            map.spanY = spanY;
            map.data.tiles = tiles;
            map.data.objects = objects;
            map.data.hits = hits;
            map.data.walkability = walkability;
            scene.movement.mapWindowReloadPending |= pending;
        }
    };
    struct Layout {
        session::ClientSession* owner;
        std::unique_ptr<MapView> map;
        std::wstring path;
        std::array<Position, ui::detail::kWindowCount> positions;
        std::array<ui::detail::WindowSavedRecord, ui::detail::kSavedWindowCount> saved;
        struct ScriptPosition {
            std::weak_ptr<ui::WindowExtension> extension;
            int x, y;
        };
        std::vector<ScriptPosition> script;
    };

    const WindowResolution* target_ = nullptr;
    std::unique_ptr<resource::BinReload> bins_;
    std::vector<Layout> layouts_;
    RECT original_ {};
    bool resizing_ = false;
    bool canvas_ = false;

    void Reset() noexcept
    {
        layouts_.clear();
        bins_.reset();
        target_ = nullptr;
        resizing_ = false;
    }

    void Reject(const wchar_t* message)
    {
        CancelResolutionChange(*target_);
        Reset();
        ShowWideMessage(message, L"绘图设定", MB_OK | MB_ICONWARNING);
    }

    static void ApplyDimensions(const WindowResolution& choice) noexcept
    {
        gWindowWidth = choice.width;
        gWindowHeight = choice.height;
        gGameDpi = static_cast<std::uint32_t>(choice.dpi);
    }

    void Capture(session::ClientSession& session)
    {
        auto& scene = session.WorldScene();
        const auto extent = static_cast<std::size_t>(target_->height) + 1;
        auto& lines = scene.slideTransition.lines;
        lines.speed.reserve(extent);
        lines.x.reserve(extent);
        lines.y.reserve(extent);
        auto& layout = layouts_.emplace_back();
        layout.owner = &session;
        if ((scene.sceneType == 9 || scene.sceneType == 10) && scene.map.crypt
            && scene.map.width && scene.map.height) {
            layout.map = std::make_unique<MapView>(scene.map, scene.movement.mapWindowReloadPending);
        }
        auto& native = session.UiFrame().native;
        if (!native.savedSettingsPath.empty()) {
            const std::filesystem::path old(native.savedSettingsPath);
            layout.path = (old.parent_path().parent_path() /
                (std::to_wstring(target_->width) + L"x" + std::to_wstring(target_->height))
                / old.filename()).wstring();
            ui::detail::WindowRuntime_SaveSettings(session);
        }
        layout.saved = native.savedData.records;
        for (std::size_t i = 0; i < native.states.size(); ++i) {
            const auto& state = native.states[i];
            const auto* window = state.window;
            layout.positions[i] = {state.x, state.y, window ? window->x : 0,
                window ? window->y : 0, window ? window->generation : 0};
        }
        for (const auto& ext : session.UiFrame().extension.windows) {
            if (ext) layout.script.push_back({ext, ext->window.x, ext->window.y});
        }
    }

    void LayoutSessions(const WindowResolution& from, const bool restore)
    {
        for (auto& layout : layouts_) {
            auto& session = *layout.owner;
            auto& native = session.UiFrame().native;
            native.savedSettingsPath.swap(layout.path);
            ui::RelayoutAfterResolutionChange(session, from.width, from.height);
            world::InvalidateSessionViewport(session, from.width, from.height);
            if (!restore) continue;
            if (layout.map) layout.map->Restore(session);
            native.savedData.records = layout.saved;
            for (std::size_t i = 0; i < native.states.size(); ++i) {
                auto& state = native.states[i];
                const auto& before = layout.positions[i];
                if (state.window && state.window->generation != before.generation) continue;
                state.x = before.x;
                state.y = before.y;
                if (state.window) {
                    state.window->x = before.windowX;
                    state.window->y = before.windowY;
                }
            }
            for (const auto& pos : layout.script) {
                if (auto ext = pos.extension.lock()) {
                    ext->state.x = ext->window.x = pos.x;
                    ext->state.y = ext->window.y = pos.y;
                }
            }
        }
        world::InvalidateSessionBackground();
    }

    bool RestoreWindow(HWND window) const noexcept
    {
        ApplyDimensions(SelectedResolution());
        gWindowResizePhase = 0;
        return SetWindowPos(window, nullptr, original_.left, original_.top,
            original_.right - original_.left, original_.bottom - original_.top,
            SWP_NOACTIVATE | SWP_NOZORDER | SWP_FRAMECHANGED) != FALSE;
    }

    static void FlushQueues() noexcept
    {
        render::gGraphicQueue.count = 0;
        render::gTextQueue.count = 0;
        render::ResetGraphicCache_456D30();
        world::ResetMapDrawCacheCounts_46BD40();
    }

public:
    bool Switching() const noexcept { return resizing_; }

    void Advance(session::ClientHost& host)
    {
        const auto& requested = RequestedResolution();
        const auto& current = SelectedResolution();
        if (target_ && target_ != &requested) Reset();
        if (&requested == &current) return;
        target_ = &requested;
        const auto window = reinterpret_cast<HWND>(gLegacyWindow);
        if (gRendererLost || !window || IsIconic(window) || !gWindowActiveState || !render::CanResizeRenderer()) return;
        canvas_ = current.width != requested.width || current.height != requested.height;
        const UINT effective = requested.dpi > 0 ? static_cast<UINT>(requested.dpi) : GetDpiForWindow(window);
        if (!canvas_ && effective == SessionGameDpi(window)) {
            ApplyDimensions(requested);
            CompleteResolutionChange(requested);
            Reset();
            return;
        }
        try {
            if (canvas_ && !bins_) {
                const auto selection = resource::SelectBins(requested.width, requested.height);
                if (selection != resource::ActiveBins()) {
                    if (resource::RuntimePackMounted()) {
                        Reject(L"目标档位需要其他图档组，当前运行包不支持切换。");
                        return;
                    }
                    bins_ = std::make_unique<resource::BinReload>(selection);
                }
            }
            if (bins_) {
                const auto status = bins_->Advance();
                if (status == resource::BinReload::Result::Pending) return;
                if (status == resource::BinReload::Result::Failed) {
                    Reject(L"无法加载目标档位的资源，已保留原分辨率。");
                    return;
                }
            }
            // 原转场在背景模式 2 期间借用旧 Temp，各会话仍正常推进。
            for (auto& entry : host.Sessions()) {
                if (entry.initialized && entry.session.WorldScene().frameBackgroundMode == 2) return;
            }
            if (bins_ && !bins_->PrepareBindings(host)) {
                Reject(L"当前动画无法切换到目标资源，已保留原分辨率。");
                return;
            }
            if (canvas_) {
                layouts_.reserve(host.SessionCount());
                for (auto& entry : host.Sessions()) if (entry.initialized) Capture(entry.session);
            }
        } catch (const std::exception&) {
            Reject(L"无法准备画面资源，已保留原分辨率。");
            return;
        }
        if (!GetWindowRect(window, &original_)) {
            Reject(L"无法取得当前窗口位置。");
            return;
        }
        // WM_SIZE 同步校正须看到目标尺寸。在新帧成功前菜单仍指向已确认档位。
        ApplyDimensions(requested);
        if (!ResizeSessionGameArea(window, original_) || IsIconic(window) || gRendererLost
            || !render::ResizeRendererFrameResources(requested.width, requested.height)) {
            if (!RestoreWindow(window)) gRendererLost = 1;
            Reject(L"画面切换失败，正在恢复原分辨率。");
            return;
        }
        FlushQueues();
        if (bins_) bins_->Publish();
        resizing_ = true;
        if (canvas_) {
            LayoutSessions(current, false);
            // 地图和战斗共用可见矩形。后台会话也必须在本帧业务推进前改用新跨度。
            try {
                for (const auto& layout : layouts_) {
                    if (layout.map && !world::PrepareResizedMap(*layout.owner)) {
                        Finish(host, false);
                        return;
                    }
                }
            } catch (const std::exception&) {
                Finish(host, false);
                return;
            }
        }
        gLastRenderDt = static_cast<double>(ReadTickCount64());
        gCatchUpCount = 1;
    }

    void Finish(session::ClientHost& host, const bool presented, const bool advanced = false)
    {
        if (!resizing_) return;
        render::FinishRendererResize(presented);
        if (presented) {
            CompleteResolutionChange(*target_);
            Reset();
            return;
        }
        FlushQueues();
        if (!RestoreWindow(reinterpret_cast<HWND>(gLegacyWindow))) gRendererLost = 1;
        if (bins_) {
            if (advanced && !bins_->RestoreBindings(host)) gRendererLost = 1;
            bins_->Publish();
        }
        if (canvas_) LayoutSessions(*target_, true);
        if (!gRendererLost) render::RepaintSessionWindow();
        Reject(gRendererLost ? L"画面切换失败，正在恢复显示设备。" : L"画面切换失败，已恢复原分辨率。");
    }
};

} // namespace cg::platform

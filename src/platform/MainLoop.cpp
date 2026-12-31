#include "cg/network/CgConnection.hpp"
#include "cg/automation/ClientAutomation.hpp"
#include "cg/platform/AutomationInput.hpp"
#include "cg/platform/GamepadInput.hpp"
#include "cg/ui/GamepadTextEntry.hpp"
#include "cg/ui/GamepadNpcMenu.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/session/ClientHost.hpp"
#include "../scene/login/LoginStateDependencies.hpp"
#include <format>
#include "StartupNative.hpp"
#include "cg/script/LuaRuntime.hpp"
#include "ClientShutdown.hpp"
#include "MainLoopDependencies.hpp"
#include "SessionWindow.hpp"
#include "WindowProcedureState.hpp"
#include "../world/MapPrefetch.hpp"
#include "cg/render/SdlPresenter.hpp"
#include "LiveResolution.hpp"

#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/network/NetworkRuntime.hpp"
#include "cg/platform/LegacyCursor.hpp"
#include "cg/platform/LegacyWindow.hpp"
#include "cg/platform/KeyState.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/platform/Startup.hpp"
#include "cg/platform/CommandOptions.hpp"
#include "cg/platform/WindowResolution.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/SurfaceState.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/text/Encoding.hpp"
#include "cg/world/GameTime.hpp"
#include "cg/world/SceneState.hpp"
#include "../world/WorldMapState.hpp"

#include <array>
#include <algorithm>
#include <bit>
#include <cstdint>

#include "cg/core/vm.h"

namespace cg::platform {

std::uint8_t gSupportedRenderMode = 0; // 原全局：0x00628FEA。
std::int32_t gRendererLost = 0; // 原全局：0x0062B064。

double gLastRenderDt = 0; // 原全局：0x0073ECC8。
double gFrameThreshold = 1000.0 / 60.0; // 原全局：0x005590E8。
double gFrameIncrement = 1000.0 / 60.0; // 原全局：0x005590F0。
std::uint32_t gCatchUpCount = 1; // 原全局：0x005590F8。
std::uint32_t gFrameCount = 3; // 原全局：0x0058B7E4。
std::int32_t gPendingPaletteReload = 0; // 原全局：0x0062A65C。

__declspec(noinline)
static void UpdateFpsBuckets(float& fps, std::size_t& frameIndex, std::array<std::uint32_t, 3>& frameCounts)
{
    VM_LIGHT_START
    fps = static_cast<float>(frameCounts[0] + frameCounts[1] + frameCounts[2])
        / static_cast<float>(frameCounts.size());
    frameIndex = (frameIndex + 1) % frameCounts.size();
    frameCounts[frameIndex] = 0;
    VM_LIGHT_END
}

// CTM01/A11：参考UIExt::DrawFps，按实际提交帧统计三秒桶，沿现有文本队列绘制。
static void UpdateFrameDiagnostics([[maybe_unused]] session::ClientSession& session)
{
    static std::uint64_t previousTick = ReadTickCount64();
    static float fps = 0;
    static std::size_t frameIndex = 0;
    static std::array<std::uint32_t, 3> frameCounts {};
    VM_LIGHT_START
    const std::uint64_t now = ReadTickCount64();
    [[maybe_unused]] const std::uint64_t interval = now - previousTick;
    ++frameCounts[frameIndex];
    if (previousTick / 1000u != now / 1000u) {
        UpdateFpsBuckets(fps, frameIndex, frameCounts);
    }
    previousTick = now;
#ifdef MY_DEBUG
    if (IsClientDiagnosticsEnabled()) {
        std::wstring message;
        text::FormatTo(message, L"FPS: {:.2f} {} ms", fps, interval);
        static_cast<void>(render::DrawText2_456670(200, 3, 3, 1, 5, message, 0));
        text::FormatTo(message, L"M: {} S: {}", session.WorldScene().sceneType, session.WorldScene().sceneState);
        static_cast<void>(render::DrawText2_456670(200, 20, 3, 1, 5, message, 0));
    }
#endif
    VM_LIGHT_END
}

// 原函数：0x00458A40。
void ShowModeChange_458A40(session::ClientSession& session)
{
    render::ResetPendingGraphicQueue();
    cg::render::gTextQueue.count = 0;
    render::ResetGraphicCache_456D30();
    static_cast<void>(render::DrawText2_456670(
        250, 223, 3, 0, 0, L"正在改变描绘模式。", 0));
    cg::yobi::DrawNineGrid_49BE00(
        245310, 196, 180, 256, 96, 223, -1,
        std::bit_cast<std::int32_t>(std::uint32_t{0x80FFFFFF}),
        74, 54);
    render::SortTextures_520790();
    render::ClearSurface_4512C0(session.WorldScene().backgroundColor);
    render::gRenderQueueMode103CF10 = 0;
    render::DrawAllQueued_520DD0(session);
    render::gRenderQueueMode103CF10 = 1;
    render::ResetPendingGraphicQueue();
    cg::render::gTextQueue.count = 0;
    render::ResetGraphicCache_456D30();
    render::Flip_44C560();
}

// NSM01：每项完整消费共享工作区后才交给下一会话，业务来源始终显式传入。
static void AdvanceSessionFrame(session::ClientSession& session, const bool captureFrame)
{
    const bool isCurrent = cg::session::GetClientHost().CurrentSession() == &session;
    const bool wasMapScene = session.WorldScene().sceneType == 9;
    auto& connection = session.Connection();
    KeepAlive_457AB0(connection);
    world::UpdateGameTime(session, &session.WorldScene().gameTime.value);
    render::ResetPendingGraphicQueue();
    cg::render::gTextQueue.count = 0;
    render::ResetGraphicCache_456D30();
    world::ResetMapDrawCacheCounts_46BD40();
    if (connection.Active()) {
        const auto disconnect = connection.DisconnectState();
        if (disconnect == 1) {
            world::SetCurrentSceneType(session, 11);
            connection.DisconnectState() = 2;
        } else if (disconnect == 0) {
            const auto result = connection.Pump();
            if (result.terminated) {
                session.MarkDisconnected();
                connection.DisconnectState() = 1;
                const auto diagnostic = std::format(L"NETWORK CLOSED PHASE={} ERROR={} ENDPOINT={}",
                    static_cast<int>(result.terminal.phase), result.terminal.error, result.terminal.endpoint);
                static_cast<void>(login::detail::AppendSystemLog_44B5C0(diagnostic));
            }
        }
    }
    script::ProcessLuaSessionMessages(session);
    script::ProcessLuaMouseWheel(session);
    UpdateAudioAndSkipMciClose_52CD30(session, -1);
    world::Update(session);
    script::UpdateLuaScene(session);
    if (isCurrent) {
        ui::DrawGamepadNpcMenu(session);
        ui::DrawGamepadTextEntry(session);
    }
    if (isCurrent && wasMapScene && session.WorldScene().sceneType != 9) {
        world::detail::InvalidateMapPrefetch();
    }
    if (gWindowActiveState != 0 || !isCurrent) {
        UpdateCursor_506E00(session);
        render::SortTextures_520790();
        UpdateQueuedTextAndGraphicHover_507140(session);
    } else if (captureFrame) {
        // 仅恢复离屏帧需要的绘制顺序，不恢复失焦时关闭的鼠标和悬停处理。
        render::SortTextures_520790();
    }
    if (isCurrent) {
        render::UpdatePalette_450BB0();
    }
    if (gWindowActiveState != 0 || !isCurrent) {
        cg::yobi::UpdateMapEnvironmentEffects_449160(session);
    }
    ClearKeyFlags_459760(session);
}

// 当前项独占宿主等待、追帧与呈现帧号，原两处continue只结束这一项。
static bool FinishCurrentSessionFrame(session::ClientSession& session, const bool presentationReady,
    const bool captureFrame, const bool switching)
{
    const auto getTickCount = &ReadTickCount64;
    const RECT gameArea = SessionGameRect(gLegacyWindow);
    const bool canPresent = !IsIconic(gLegacyWindow) && !IsRectEmpty(&gameArea);
    if (!canPresent || (!switching && session.WorldScene().forceRender == 0)) {
        const std::int32_t windowActiveState = gWindowActiveState;
        // Advance the game while the window has no presentable output.
        if (!canPresent || (windowActiveState == 0 && !captureFrame)) {
            auto tick = getTickCount();
            // 原 x87 非“大于”包含 unordered，不能改成 <=。
            while (!(static_cast<double>(tick) > gLastRenderDt)) {
                Sleep(1);
                if (gPendingPaletteReload == 1) {
                    auto* palette = render::GetRendererPalette(render::gRenderer);
                    render::SetPaletteEntries(palette, 0, 0, 256, render::gPalette);
                    gPendingPaletteReload = 0;
                }
                tick = getTickCount();
            }
            const double deadline = gFrameIncrement + gLastRenderDt;
            gCatchUpCount = 1;
            gLastRenderDt = deadline;
            return false;
        }
        if (windowActiveState == 1) {
            gWindowActiveState = 2;
        }
        const double threshold = gFrameThreshold + gLastRenderDt;
        const auto tick = getTickCount();
        if (!captureFrame && static_cast<double>(tick) > threshold) {
            const std::uint32_t catchUpCount = gCatchUpCount;
            if (std::bit_cast<std::int32_t>(catchUpCount) < 20) {
                const double deadline = gFrameIncrement + gLastRenderDt;
                gCatchUpCount = catchUpCount + 1u;
                gLastRenderDt = deadline;
                return false;
            }
        }
    }

    const std::int32_t clearMode = session.WorldScene().frameBackgroundMode;
    session.WorldScene().forceRender = 0;
    if (clearMode == 0) {
        render::ClearSurface_4512C0(session.WorldScene().backgroundColor);
    } else if (clearMode == 3) {
        ApplyScreenShake_423640(session);
    }
    if (presentationReady) {
        UpdateFrameDiagnostics(session);
    }
    render::DrawAllQueued_520DD0(session);
    world::CopyWorldProjectionState_468FF0(session);
    const bool frameReady = presentationReady && render::Flip_44C560();

    auto tick = getTickCount();
    if (frameReady && !captureFrame && gWindowActiveState != 0 && !gRendererLost
        && gCatchUpCount == 1 && session.WorldScene().sceneType == 9) {
        render::PrepareNextSceneTextures(gLastRenderDt - static_cast<double>(tick));
        tick = getTickCount();
    }
    while (!(static_cast<double>(tick) > gLastRenderDt)) {
        Sleep(1);
        tick = getTickCount();
    }
    if (gPendingPaletteReload == 1) {
        auto* palette = render::GetRendererPalette(render::gRenderer);
        render::SetPaletteEntries(palette, 0, 0, 256, render::gPalette);
        gPendingPaletteReload = 0;
    }
    const double deadline = gFrameIncrement + gLastRenderDt;
    const std::uint32_t frame = gFrameCount;
    gCatchUpCount = 1;
    gFrameCount = frame + 1;
    gLastRenderDt = deadline;
    render::BackupValues_5208F0(session);
    return frameReady;
}

static void FinishBackgroundSessionFrame(session::ClientSession& session)
{
    const std::int32_t clearMode = session.WorldScene().frameBackgroundMode;
    session.WorldScene().forceRender = 0;
    if (clearMode == 3) {
        ApplyScreenShake_423640(session, false);
    }
    render::DrawAllQueued_520DD0(session);
    world::CopyWorldProjectionState_468FF0(session);
    render::BackupValues_5208F0(session);
}

// 原 [0x457020,0x4574DA)，当前呈现分支见 doc/cg2d_main_loop.md；宿主扩展见NSM01。
int MainLoop(session::ClientSession& initialSession, std::wstring_view automationPipeName)
{
    auto& host = cg::session::GetClientHost();
    if (InitializeClient_4576B0(initialSession) == 0) {
        if (host.SessionCount() != 0) {
            ShutdownClient_457A40();
        }
        return 0;
    }
    host.Sessions().front().initialized = true;
    host.TacticalControl().LoadMode();
    std::uint64_t startupGroup = 0;
    while (FindNextAutoLoginSessionIndex(startupGroup)) {
        const auto createdId = CreateClientSession();
        if (createdId == 0) break; // 既有新增入口已报告失败；未交付的参数不消费、不自动重试。
        ConsumeAutoLoginCommandLine(host.FindSession(createdId)->Connection(), startupGroup);
    }
    RefreshSessionWindow();

    cg::automation::ClientAutomation automation;
    if (const auto error = automation.Start(automationPipeName); error != ERROR_SUCCESS) {
        static_cast<void>(login::detail::AppendSystemLog_44B5C0(
            std::format(L"MCP 本机管道无法开启，已关闭本实例自动化，Windows 错误码 {}。", error)));
    }
    const auto shutdown = [&automation] {
        ShutdownGamepadInput();
        automation.Stop();
        ShutdownClient_457A40();
    };
    LiveResolution resolution;
    for (;;) {
        auto* current = host.CurrentSession();
        if (current == nullptr) {
            shutdown();
            return 0;
        }
        if (gRendererMode != gSupportedRenderMode) {
            ShowModeChange_458A40(*current);
            render::RebuildRenderer_466B80(*current);
            auto* palette = render::GetRendererPalette(render::gRenderer);
            if (palette != nullptr) {
                render::SetPaletteEntries(palette, 0, 0, 256, render::gPalette);
            }
        }
        if (PumpWindowMessages() == 0) {
            shutdown();
            return 0;
        }
        if (!ProcessSessionWindowCommands()) {
            shutdown();
            DestroyWindow(gLegacyWindow);
            return 0;
        }
        host.TacticalControl().Refresh(host, gWindowActiveState != 0, ReadTickCount64());
        bool capturePending = automation.Pump(host);
        RefreshSessionWindow();
        current = host.CurrentSession();
        if (current == nullptr) {
            shutdown();
            return 0;
        }
        if (gRendererLost != 0 && render::TestCooperativeLevel_44C6B0() != 0) {
            render::RebuildRenderer_466B80(*current);
            auto* palette = render::GetRendererPalette(render::gRenderer);
            if (palette != nullptr) {
                render::SetPaletteEntries(palette, 0, 0, 256, render::gPalette);
            }
        }
        if (!capturePending && !automation.HasInputFrame()) resolution.Advance(host);
        const bool paletteReady = render::PrepareSessionPalette(*current);
        const bool presentationReady = paletteReady && world::PrepareSessionBackground(*current);
        if (resolution.Switching() && !presentationReady) {
            resolution.Finish(host, false);
            continue;
        }
        bool presented = false;
        UpdateGamepadInput(automation.HasInputFrame());
        for (auto& entry : host.Sessions()) {
            if (!entry.initialized) continue;
            const bool isCurrent = &entry.session == current;
            const bool captureFrame = capturePending && isCurrent && presentationReady;
            if (isCurrent && automation.HasInputFrame()) {
                const AutomationInputScope inputScope(entry.session);
                automation.ApplyInputFrame(entry.session);
                AdvanceSessionFrame(entry.session, captureFrame);
                automation.FinishInputFrame(host);
            } else {
                AdvanceSessionFrame(entry.session, captureFrame);
            }
            if (isCurrent) {
                presented = FinishCurrentSessionFrame(entry.session, presentationReady, captureFrame, resolution.Switching());
                if (capturePending) {
                    automation.FinishFrame(host, presented);
                    capturePending = false;
                }
            } else {
                FinishBackgroundSessionFrame(entry.session);
            }
        }
        if (capturePending) automation.FinishFrame(host, false);
        resolution.Finish(host, presented && !gRendererLost, true);
    }
}

} // namespace cg::platform

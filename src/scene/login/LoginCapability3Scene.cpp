#include "cg/session/ClientSession.hpp"
#include "cg/core/LegacyNoOp.hpp"
#include "LoginSavedState.hpp"
#include <string>
#include "cg/text/Encoding.hpp"

#include "LoginSceneDependencies.hpp"

#include "cg/input/Input.hpp"
#include "cg/scene/login/LoginInput.hpp"
#include "cg/network/CgConnection.hpp"
#include "LoginSceneState.hpp"
#include "cg/scene/login/LoginMessage.hpp"
#include "cg/render/Palette.hpp"
#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/platform/LegacyWindow.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/SurfaceState.hpp"
#include "cg/world/SceneState.hpp"
#include "cg/audio/LegacyAudio.hpp"
#include "../../world/WorldUpdateDependencies.hpp"

#include <Windows.h>

#include <bit>
#include <cstdint>
#include <cstring>

namespace cg::world {

static constexpr std::int32_t kWhiteColor = 0x00FFFFFF;
static constexpr double kFrameGateIncrement = 1000.0 / 60.0;
static std::int32_t ComposeWhiteAlpha(const std::int32_t alpha) noexcept
{
    const std::uint32_t bits =
        (std::bit_cast<std::uint32_t>(alpha) << 24U) | 0x00FFFFFFU;
    return std::bit_cast<std::int32_t>(bits);
}

// 原函数：0x0045EF80。
static bool HasLoginIntroFrameDeadlineElapsed_45EF80()
{
    const double deadline = cg::platform::gLastRenderDt + kFrameGateIncrement;
    const std::uint64_t tick = cg::platform::ReadTickCount64();
    return tick > deadline;
}

static void DrawFiveCapability3Images()
{
    static_cast<void>(
        cg::render::QueueOriginalPaletteGraphic_45F090(638, 478, 3, 245152, 0, -1));
    static_cast<void>(
        cg::render::QueueOriginalPaletteGraphic_45F090(638, 478, 3, 245150, 0, -1));
    static_cast<void>(
        cg::render::QueueOriginalPaletteGraphic_45F090(638, 478, 3, 245156, 0, -1));
    static_cast<void>(
        cg::render::QueueOriginalPaletteGraphic_45F090(638, 478, 3, 245157, 0, -1));
    static_cast<void>(
        cg::render::QueueOriginalPaletteGraphic_45F090(638, 478, 3, 245151, 0, -1));
}

static std::int32_t DrawCapability3CommonTail(network::CgConnection& connection)
{
    auto& sceneUi = connection.LoginSceneUi();
    auto& intro = sceneUi.capability3Intro;
    const std::uint32_t firstAlpha = sceneUi.capability3OverlayAlpha;
    if (firstAlpha != 0U) {
        static_cast<void>(cg::render::QueueOriginalPaletteGraphic_45F090(
            139,
            350,
            206,
            245152,
            0,
            ComposeWhiteAlpha(std::bit_cast<std::int32_t>(firstAlpha))));
    }

    const std::int32_t secondAlpha = intro.alpha9A5E70;
    if (secondAlpha != 0) {
        static_cast<void>(cg::render::StretchGraphicToScreen(cg::render::QueueOriginalPaletteGraphic_45F090(
            0,
            0,
            206,
            245157,
            0,
            ComposeWhiteAlpha(secondAlpha))));
    }

    const std::int32_t thirdAlpha = intro.alpha9A4CA0;
    if (thirdAlpha != 0) {
        static_cast<void>(cg::render::StretchGraphicToScreen(cg::render::QueueOriginalPaletteGraphic_45F090(
            0,
            0,
            206,
            245156,
            0,
            ComposeWhiteAlpha(thirdAlpha))));
    }

    const std::int32_t fourthAlpha = intro.alpha9A4D08;
    if (fourthAlpha != 0) {
        return cg::render::StretchGraphicToScreen(cg::render::QueueOriginalPaletteGraphic_45F090(
            0,
            0,
            3,
            245151,
            0,
            ComposeWhiteAlpha(fourthAlpha)));
    }
    return fourthAlpha;
}

static std::int32_t ProcessCapability3InputAndDraw(network::CgConnection& connection)
{
    auto& sceneUi = connection.LoginSceneUi();
    const std::int32_t result = cg::login::ProcessCapability3Input_45FA70(connection, 0);
    if (result == 1) {
        if (!login::detail::CompleteInitialLoginForm(connection, login::detail::InitialLoginPage::Capability3, true)) {
            return DrawCapability3CommonTail(connection);
        }
    } else if (result == 2) {
        static_cast<void>(cg::login::detail::PlaySe(connection.Owner(), 54, 320, 240));
        static_cast<void>(::PostMessageW(
            reinterpret_cast<HWND>(cg::platform::gLegacyWindow),
            0x10,
            0,
            0));
    } else if (result < 0) {
        connection.Owner().WorldScene().sceneState = 8;
        sceneUi.capability3Intro.message9A50E8 = L"请设定ID、PASSWORD。" /* 原55CA8C「請設定ID、PASSWORD。」；20B正文，字面量隐式追加NUL。 */;
        sceneUi.context9A5960.clearText();
        static_cast<void>(cg::login::WriteInputValueFF494F_5203B0(connection.Owner(), cg::input::ContextText(sceneUi.context9A5960).c_str()));
    }
    return DrawCapability3CommonTail(connection);
}

static std::int32_t ProcessCapability3CommonDispatch(
    network::CgConnection& connection, const std::int32_t sampledState)
{
    if (std::bit_cast<std::uint32_t>(sampledState) < 4U) {
        const std::uint8_t clickState =
            static_cast<std::uint8_t>(platform::ReadSessionMouseEdgeButtons(connection.Owner()));
        if ((clickState & 1U) != 0U) {
            connection.Owner().WorldScene().sceneState = 5;
            cg::input::SetContext_44B330(connection.Owner(), nullptr);
            return DrawCapability3CommonTail(connection);
        }
    }

    if (sampledState == 6) {
        return ProcessCapability3InputAndDraw(connection);
    }

    cg::input::SetContext_44B330(connection.Owner(), nullptr);
    return DrawCapability3CommonTail(connection);
}

static std::int32_t DispatchCapability3FromCurrentState(network::CgConnection& connection)
{
    const std::int32_t sampledState = connection.Owner().WorldScene().sceneState;
    return ProcessCapability3CommonDispatch(connection, sampledState);
}

// 原函数：0x0045F190。
std::int32_t UpdateCapability3LoginScene_45F190(network::CgConnection& connection)
{
    auto& sceneUi = connection.LoginSceneUi();
    auto& intro = sceneUi.capability3Intro;
    const std::uint32_t state =
        std::bit_cast<std::uint32_t>(connection.Owner().WorldScene().sceneState);
    if (state > 10U) {
        return DispatchCapability3FromCurrentState(connection);
    }

    switch (state) {
    case 0:
        cg::yobi::YobiClearUp_404D30(connection.Owner());
        intro.phase9A5550 = 0;
        intro.alpha9A4D08 = 0;
        intro.alpha9A4CA0 = 0;
        intro.alpha9A5E70 = 0;
        sceneUi.capability3OverlayAlpha = 0;
        DrawFiveCapability3Images();
        connection.Owner().WorldScene().sceneState = 1;
        return ProcessCapability3CommonDispatch(connection, 1);

    case 1: {
        DrawFiveCapability3Images();
        if (HasLoginIntroFrameDeadlineElapsed_45EF80()) {
            return DispatchCapability3FromCurrentState(connection);
        }

        const std::int32_t fade = intro.phase9A5550 + 4;
        intro.phase9A5550 = fade;
        const std::uint32_t fadeBits = std::bit_cast<std::uint32_t>(fade);
        connection.Owner().WorldScene().backgroundColor =
            fadeBits | ((fadeBits | (fadeBits << 8U)) << 8U);
        if (fade < 255) {
            return DispatchCapability3FromCurrentState(connection);
        }

        intro.phase9A5550 = 0;
        connection.Owner().WorldScene().backgroundColor = 0x00FFFFFFU;
        connection.Owner().WorldScene().sceneState = 2;
        return ProcessCapability3CommonDispatch(connection, 2);
    }

    case 2: {
        const std::int32_t phase = intro.phase9A5550 + 1;
        intro.phase9A5550 = phase;
        const std::int32_t numerator =
            (phase << 8U) - phase;
        intro.alpha9A4D08 = numerator / 40;
        if (phase < 40) {
            return DispatchCapability3FromCurrentState(connection);
        }

        intro.phase9A5550 = 0;
        intro.alpha9A4D08 = 255;

        intro.leftAction9A50C0 = cg::yobi::NewYobiAction_404AE0(connection.Owner(), 2, 0);
        if (intro.leftAction9A50C0 != nullptr) {
            cg::yobi::SetYobiActionField2A8(
                intro.leftAction9A50C0,
                245150);
            cg::yobi::SetYobiActionField2B0(intro.leftAction9A50C0, 0);
            cg::yobi::SetYobiActionField15(intro.leftAction9A50C0, 10);
            cg::yobi::SetYobiActionField30(intro.leftAction9A50C0, 451);
            cg::yobi::SetYobiActionField34(intro.leftAction9A50C0, 193);
            cg::yobi::SetYobiActionField2B8(intro.leftAction9A50C0, cg::yobi::YobiDirection_UpLeft);
            cg::yobi::SetYobiActionField308(intro.leftAction9A50C0, static_cast<std::int32_t>(cg::yobi::YobiColorChannelFlag_Alpha));
            cg::yobi::SetYobiActionField30C(
                intro.leftAction9A50C0,
                kWhiteColor);
            static_cast<void>(cg::yobi::AdvanceYobiAnimationFrame_517880(
                intro.leftAction9A50C0,
                100,
                0,
                0));
        }

        intro.rightAction9A50C4 = cg::yobi::NewYobiAction_404AE0(connection.Owner(), 2, 0);
        if (intro.rightAction9A50C4 == nullptr) {
            connection.Owner().WorldScene().sceneState = 6;
            return ProcessCapability3InputAndDraw(connection);
        }

        cg::yobi::SetYobiActionField2A8(
            intro.rightAction9A50C4,
            245150);
        cg::yobi::SetYobiActionField2B0(intro.rightAction9A50C4, 0);
        cg::yobi::SetYobiActionField15(intro.rightAction9A50C4, 10);
        cg::yobi::SetYobiActionField30(intro.rightAction9A50C4, 189);
        cg::yobi::SetYobiActionField34(intro.rightAction9A50C4, 287);
        cg::yobi::SetYobiActionField2B8(intro.rightAction9A50C4, cg::yobi::YobiDirection_UpLeft);
        cg::yobi::SetYobiActionField308(intro.rightAction9A50C4, static_cast<std::int32_t>(cg::yobi::YobiColorChannelFlag_Alpha));
        cg::yobi::SetYobiActionField30C(
            intro.rightAction9A50C4,
            kWhiteColor);
        static_cast<void>(cg::yobi::AdvanceYobiAnimationFrame_517880(
            intro.rightAction9A50C4,
            100,
            0,
            0));
        connection.Owner().WorldScene().sceneState = 3;
        return ProcessCapability3CommonDispatch(connection, 3);
    }

    case 3: {
        cg::yobi::YobiAction* const leftForX = intro.leftAction9A50C0;
        cg::yobi::SetYobiActionField30(
            leftForX,
            cg::yobi::GetYobiActionField30(leftForX) - 3);

        cg::yobi::YobiAction* const leftForY = intro.leftAction9A50C0;
        cg::yobi::SetYobiActionField34(
            leftForY,
            cg::yobi::GetYobiActionField34(leftForY) + 1);

        cg::yobi::YobiAction* const rightForX = intro.rightAction9A50C4;
        cg::yobi::SetYobiActionField30(
            rightForX,
            cg::yobi::GetYobiActionField30(rightForX) + 3);

        cg::yobi::YobiAction* const rightForY = intro.rightAction9A50C4;
        cg::yobi::SetYobiActionField34(
            rightForY,
            cg::yobi::GetYobiActionField34(rightForY) - 1);

        cg::yobi::YobiAction* const rightForDelta = intro.rightAction9A50C4;
        const std::int32_t delta = 287 - cg::yobi::GetYobiActionField34(rightForDelta);
        intro.phase9A5550 = delta;
        if (delta >= 0) {
            const std::int32_t alpha = (delta << 7U) / 47;
            cg::yobi::SetYobiActionField30F(
                intro.leftAction9A50C0,
                static_cast<std::uint8_t>(alpha));
            cg::yobi::YobiAction* const leftForAlphaCopy = intro.leftAction9A50C0;
            cg::yobi::YobiAction* const rightForAlphaCopy = intro.rightAction9A50C4;
            const std::uint8_t copiedAlpha =
                cg::yobi::GetYobiActionField30F(leftForAlphaCopy);
            cg::yobi::SetYobiActionField30F(
                rightForAlphaCopy,
                copiedAlpha);
        }

        cg::yobi::YobiAction* const leftForCompare = intro.leftAction9A50C0;
        if (cg::yobi::GetYobiActionField30(leftForCompare) > 320) {
            return DispatchCapability3FromCurrentState(connection);
        }

        cg::yobi::SetYobiActionField30(leftForCompare, 320);
        cg::yobi::SetYobiActionField34(intro.leftAction9A50C0, 240);
        cg::yobi::SetYobiActionField30F(intro.leftAction9A50C0, 0);
        cg::yobi::MarkDeath(intro.rightAction9A50C4);
        intro.rightAction9A50C4 = nullptr;
        intro.alpha9A4D08 = 0;
        intro.alpha9A4CA0 = 0;
        intro.alpha9A5E70 = 0;
        connection.Owner().WorldScene().sceneState = 4;
        intro.phase9A5550 = 16;
        static_cast<void>(cg::audio::LoadAndPlayBGM(connection.Owner(), 33));
        return DispatchCapability3FromCurrentState(connection);
    }

    case 4:
        if (intro.phase9A5550 > 0) {
            intro.phase9A5550 = intro.phase9A5550 - 1;
            if (intro.phase9A5550 == 0) {
                cg::yobi::YobiAction* const action = intro.leftAction9A50C0;
                if (action != nullptr) {
                    cg::yobi::SetYobiActionField30F(action, 0xFF);
                    intro.alpha9A4D08 = 255;
                }
            }
            return DispatchCapability3FromCurrentState(connection);
        }

        if (intro.alpha9A4CA0 < 255) {
            intro.alpha9A4CA0 = intro.alpha9A4CA0 + 4;
            if (intro.alpha9A4CA0 >= 255) {
                cg::yobi::YobiAction* const action = intro.leftAction9A50C0;
                intro.alpha9A4CA0 = 255;
                intro.phase9A5550 = 60;
                cg::yobi::MarkDeath(action);
                intro.leftAction9A50C0 = nullptr;
                connection.Owner().WorldScene().backgroundColor = 0;
                intro.alpha9A4D08 = 0;
            }
            return DispatchCapability3FromCurrentState(connection);
        }

        intro.alpha9A5E70 = intro.alpha9A5E70 + 4;
        if (intro.alpha9A5E70 <= 255) {
            return DispatchCapability3FromCurrentState(connection);
        }
        intro.alpha9A4CA0 = 0;
        intro.alpha9A5E70 = 255;
        login::InitializeCapabilityInput_45F970(connection);
        connection.Owner().WorldScene().sceneState = 6;
        return ProcessCapability3InputAndDraw(connection);

    case 5: {
        cg::yobi::YobiAction* const leftAction = intro.leftAction9A50C0;
        intro.alpha9A4D08 = 0;
        intro.alpha9A4CA0 = 0;
        intro.alpha9A5E70 = 255;
        connection.Owner().WorldScene().backgroundColor = 0;
        cg::yobi::MarkDeath(leftAction);
        cg::yobi::YobiAction* const rightAction = intro.rightAction9A50C4;
        cg::yobi::MarkDeath(rightAction);
        intro.rightAction9A50C4 = nullptr;
        intro.leftAction9A50C0 = nullptr;
        login::InitializeCapabilityInput_45F970(connection);
        connection.Owner().WorldScene().sceneState = 6;
        static_cast<void>(cg::audio::LoadAndPlayBGM(connection.Owner(), 33));
        return DispatchCapability3FromCurrentState(connection);
    }

    case 6:
        return DispatchCapability3FromCurrentState(connection);

    case 7:
        if (render::ReadSessionPaletteChanging(connection.Owner()) != 0) {
            return DispatchCapability3FromCurrentState(connection);
        }
        static_cast<void>(render::SelectSessionPalette(connection.Owner(), 19, 60));
        connection.Owner().WorldScene().sceneState = 10;
        input::SetContext_44B330(connection.Owner(), nullptr);
        return DrawCapability3CommonTail(connection);

    case 8:
        login::ResetLoginMessage(connection);
        static_cast<void>(login::detail::PlaySe(connection.Owner(), 56, 320, 240));
        connection.Owner().WorldScene().sceneState = 9;
        input::SetContext_44B330(connection.Owner(), nullptr);
        return DrawCapability3CommonTail(connection);

    case 9:
        if (login::UpdateLoginMessage(connection, intro.message9A50E8) != 0) {
            connection.Owner().WorldScene().sceneState = 5;
            input::SetContext_44B330(connection.Owner(), nullptr);
            return DrawCapability3CommonTail(connection);
        }
        return DispatchCapability3FromCurrentState(connection);

    case 10:
        static_cast<void>(world::SetCurrentSceneType(connection.Owner(), 2));
        cg::yobi::YobiClearUp_404D30(connection.Owner());
        connection.Owner().WorldScene().backgroundColor = 0;
        return DispatchCapability3FromCurrentState(connection);
    }

    return DispatchCapability3FromCurrentState(connection);
}

} // namespace cg::world

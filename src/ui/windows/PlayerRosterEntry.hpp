#pragma once

#include "../ArcaneButtonSkin.hpp"
#include "../WindowComponentHost.hpp"
#include "../WindowRuntimeInternal.hpp"
#include "cg/tactical/TacticalProtocol.hpp"

namespace cg::ui::detail::playerRosterEntry {

inline bool Available(const WindowInstance& window)
{
    return window.ownerSession->TacticalProtocol().rosterAvailable;
}

inline bool Enabled(const WindowInstance& window)
{
    return Available(window) && !window.ownerSession->Tactical().Active();
}

// Reuse the native introduction tab and its ID so mouse and controller share one action.
// Older servers keep the original graphic, version gate and introduction page.
inline void Update(WindowInstance& window, ElementId id)
{
    if (auto* tab = window.FindElementById(id); tab && tab->data.graphic) {
        // Keep the graphic payload type for native ownership and destruction. Image 0 skips drawing.
        if (Available(window)) tab->data.graphic->imageNo = 0;
        else if (tab->data.graphic->imageNo == 0) tab->data.graphic->imageNo = 0x3C111;
    }
}

inline std::int32_t Handle(WindowInstance& window, std::int32_t events)
{
    auto& session = *window.ownerSession;
    const bool enabled = Enabled(window);
    if (events & MouseFlag_Hover)
        session.UiFrame().hoverText = enabled ? L"分配六个战棋席位，安排佣兵和宠物的首发顺序。"
            : L"战斗中暂不可调整编队。";
    if (!(events & MouseFlag_LDownEvent) || !enabled) return (events & MouseFlag_Hover) ? 1 : 0;
    if (auto* existing = WindowRuntime_States(session)[WindowId_TacticalRoster].window) {
        existing->state |= component_detail::WIN_STATE_FOCUS;
    } else if (WindowRuntime_Open(session, WindowId_TacticalRoster)) {
        (void)tactical::RequestRoster(session);
    }
    return 1;
}

inline void Draw(const WindowInstance& window, ElementId id)
{
    if (!Available(window) || (window.state & 0x8000u) || window.scriptHidden) return;
    const auto* tab = window.FindElementById(id);
    if (!tab || !tab->visible) return;
    // Original 0x3C110/111/112 are 40x25 bitmaps for this native 38x25 hit area.
    // Preserve their oval rim and alpha at 1:1; only the caption pixels differ.
    const bool pressed = tab->mouseState == WindowMouseState_Press;
    const bool hovered = tab->mouseState == WindowMouseState_Hover;
    const int frame = pressed || !Enabled(window) ? 0 : hovered ? 2 : 1;
    const render::PngRectangle source{frame * 40, 0, frame * 40 + 40, 25};
    if (render::DrawPngImage(L"effects/arcane-ui/player-roster-tab.png", &source,
        window.x + tab->x, window.y + tab->y, 40, 25, 0xFFFFFFFFu, 223) >= 0) return;
    arcaneButtonSkin::DrawTextButton(window.x + tab->x, window.y + tab->y, tab->width, tab->height,
        L"编队", hovered, false, pressed, Enabled(window));
}

} // namespace cg::ui::detail::playerRosterEntry

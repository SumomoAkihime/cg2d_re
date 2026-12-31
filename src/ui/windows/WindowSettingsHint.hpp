#pragma once

#include "cg/session/ClientSession.hpp"
#include "cg/ui/WindowRuntime.hpp"

#include <string_view>

namespace cg::ui::detail {

inline void WindowSettings_ShowHint(session::ClientSession& session, std::wstring_view hint)
{
    if (session.WorldScene().sceneType != 10 && !WindowRuntime_UsesTacticalHud(session)) {
        session.UiFrame().hoverText = hint;
    }
}

} // namespace cg::ui::detail

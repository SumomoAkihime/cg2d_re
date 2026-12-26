#include "cg/platform/LegacyWindow.hpp"
#include "cg/platform/AutomationInput.hpp"

#include <Windows.h>

#include <string>

namespace cg::platform {

HWND gLegacyWindow = nullptr; // 原全局：0x009A6F34。

bool IsClientWindowForeground() noexcept
{
    if (IsAutomationInputScopeActive()) return true;
    return gLegacyWindow != nullptr && GetForegroundWindow() == gLegacyWindow;
}

int ShowWideMessage(const std::wstring_view text, const std::wstring_view caption, const std::uint32_t flags)
{
    const std::wstring ownedText(text);
    const std::wstring ownedCaption(caption);
    return MessageBoxW(gLegacyWindow, ownedText.c_str(), ownedCaption.c_str(), flags);
}

} // namespace cg::platform

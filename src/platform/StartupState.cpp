#include "cg/platform/Startup.hpp"

namespace cg::platform {

std::wstring gCommandLine; // 原全局：0x009A6EC4。
std::wstring gCommandLineStorage; // 原全局：0x009A6F48。
std::wstring gDataPath = L"data"; // 原全局：0x0055CF84。
std::int32_t gMonitorKeyboard = 0; // 原全局：0x009A6EC8。
std::uint8_t gRequestedRenderMode = 0; // 原全局：0x00628FE0。

std::uintptr_t gInstance = 0; // 原全局：0x009A6F38。
std::uintptr_t gCursorHandles[11] {}; // 原全局：0x009A6EF8。
std::int32_t gShowCommand = 0; // 原全局：0x009A6F28。
wchar_t gWindowClassName[5] = L"魔力宝贝"; // 原全局：0x00559384。
std::int32_t gWindowWidth = 640; // 原全局：0x0055CE74。
std::int32_t gWindowHeight = 480; // 原全局：0x0055CE78。
std::uint32_t gGameDpi = 0;
bool gAnime4K = true;
std::int32_t gWindowActiveState = 2; // 原全局：0x0055CE70。
std::int32_t gStartX = 0; // 原全局：0x009A7F50。
std::int32_t gStartY = 0; // 原全局：0x009A7F54。
std::uint32_t gDesktopColor = 0; // 原全局：0x009A6F40。
std::uint32_t gNativeCursorEnabled_D67AE4 = 0; // 原全局：0x00D67AE4。
std::int32_t gChatTextSizeMode_73ECBC = 0; // 原全局：0x0073ECBC。
std::uint32_t gInvertItemSplitModifier_D67AE8 = 0; // 原全局：0x00D67AE8。
std::int16_t gActorOverheadTextMode_5F974C = 0; // 原全局：0x005F974C。
bool gShowMapPlayerNames = false;
bool gShowMapNpcNames = false;
bool gShowMapOtherNames = false;
std::uint32_t gContactSortMode_D67CD0 = 0; // 原全局：0x00D67CD0。
std::int32_t gValue553438 = 10; // 原全局：0x00553438。
std::int32_t gValue55463C = 8; // 原全局：0x0055463C。
std::int32_t gChatNotificationSoundEnabled_554644 = 1; // 原全局：0x00554644。
std::uint32_t gValueD68858 = 0; // 原全局：0x00D68858。
std::int32_t gVersionMajor = 0; // 原全局：0x009A7F58。
std::int32_t gVersionMinor = 0; // 原全局：0x009A7F5C。
std::int32_t gVersionPatch = 0; // 原全局：0x009A7F60。

} // namespace cg::platform

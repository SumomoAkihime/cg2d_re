#pragma once

#include <string>
#include <string_view>
#include <optional>

namespace cg::automation {

inline constexpr std::string_view CaptureFrameMethod = "ui.capture_frame";

enum class FrameCaptureStatus { unavailable, encodingFailed, tooLarge, invalidRegion, captured };

enum class FrameCaptureScope { game, window };
struct FrameCaptureRectangle { int x = 0; int y = 0; int width = 0; int height = 0; };
struct FrameCaptureOptions {
    FrameCaptureScope scope = FrameCaptureScope::game;
    std::optional<FrameCaptureRectangle> region;
};

struct FrameCaptureResult {
    FrameCaptureStatus status = FrameCaptureStatus::unavailable;
    int width = 0;
    int height = 0;
    int sourceWidth = 0;
    int sourceHeight = 0;
    FrameCaptureRectangle gameViewport;
    std::string imageBase64;
};

// 仅主线程在本轮当前会话成功成帧后调用。
[[nodiscard]] FrameCaptureResult CaptureGameFrame(const FrameCaptureOptions& options = {});

} // namespace cg::automation

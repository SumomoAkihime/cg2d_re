#pragma once

#include <string>
#include <string_view>

namespace cg::automation {

inline constexpr std::string_view CaptureFrameMethod = "ui.capture_frame";

enum class FrameCaptureStatus { unavailable, encodingFailed, tooLarge, captured };

struct FrameCaptureResult {
    FrameCaptureStatus status = FrameCaptureStatus::unavailable;
    int width = 0;
    int height = 0;
    std::string imageBase64;
};

// 仅主线程在本轮当前会话成功成帧后调用。
[[nodiscard]] FrameCaptureResult CaptureGameFrame();

} // namespace cg::automation

#pragma once

#include <cstdint>
#include <span>
#include <unordered_set>
#include <vector>

namespace cg::resource {

// 附加包只在初始化或设备恢复时读取。校验失败不会设置基础包的失败标志。
std::vector<std::uint8_t> ReadHdPayload();
bool RuntimeGraphicsReady() noexcept;
bool MatchHdImage(std::uint32_t imageNo, std::uint32_t pixel, std::uint32_t format,
    std::uint32_t width, std::uint32_t height, bool& flipX) noexcept;

namespace animation {
bool CheckHdAnimations(std::span<const std::uint32_t> rows,
    const std::unordered_set<std::uint32_t>& images);
}

} // namespace cg::resource

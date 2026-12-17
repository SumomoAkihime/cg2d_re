#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>

namespace cg::session { class ClientHost; class ClientSession; }

namespace cg::automation {

inline constexpr std::size_t MaxResponseBytes = 4 * 1024 * 1024;

[[nodiscard]] bool ValidPipeName(std::wstring_view name) noexcept;

class ClientAutomation final {
public:
    ClientAutomation() noexcept;
    ~ClientAutomation();
    ClientAutomation(const ClientAutomation&) = delete;
    ClientAutomation& operator=(const ClientAutomation&) = delete;

    // 所有入口均由客户端主线程调用。空名称时保持关闭，返回 Win32 成功码。
    [[nodiscard]] std::uint32_t Start(std::wstring_view name) noexcept;
    // 返回 true 时，帧头已领取当前会话的截图请求，必须在本轮调用 FinishFrame。
    [[nodiscard]] bool Pump(session::ClientHost& host) noexcept;
    void FinishFrame(session::ClientHost& host, bool currentFrameReady) noexcept;
    [[nodiscard]] bool HasInputFrame() const noexcept;
    void ApplyInputFrame(session::ClientSession& session) noexcept;
    void FinishInputFrame(session::ClientHost& host) noexcept;
    void Stop() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace cg::automation

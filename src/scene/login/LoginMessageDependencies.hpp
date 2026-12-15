#pragma once

#include "LoginStateDependencies.hpp"

#include "cg/render/Font.hpp"
#include "cg/platform/LegacyMouse.hpp"
#include "cg/render/GraphicPendingQueue.hpp"

#include <array>
#include <cstdint>

namespace cg::session { class ClientSession; }
namespace cg::network { class CgConnection; }

namespace cg::login::detail {

// 登录/消息共用音效边界：第三个原压栈值不被52C450读取，返回完整S32结果。
std::int32_t PlaySe(
    session::ClientSession& session,
    std::int32_t seNo,
    std::int32_t screenX,
    std::int32_t unused);

// 普通消息按钮和受限语义入口共用原确认收尾。
void CompleteLoginMessageConfirmation(network::CgConnection& connection);

} // namespace cg::login::detail

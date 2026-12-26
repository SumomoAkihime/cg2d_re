#pragma once

namespace cg::network { class CgConnection; }

#include <cstdint>

namespace cg::login::detail {

// 原508C40、508C90：登出请求启动及回复/超时轮询。
void BeginLogoutRequest_508C40(cg::network::CgConnection& connection);
std::int32_t PollLogoutReply_508C90(cg::network::CgConnection& connection);

// 原508CF0仅读result，网络分派不使用返回值。
void HandleLogoutReply_508CF0(cg::network::CgConnection& networkConnection, const char* result, const char* unusedText);

} // namespace cg::login::detail

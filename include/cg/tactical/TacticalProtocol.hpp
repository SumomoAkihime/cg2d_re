#pragma once

#include "cg/tactical/TacticalBattle.hpp"

#include <string_view>

namespace cg::network { class CgConnection; }

namespace cg::tactical {

// Cap 和结算回执随连接及角色绑定维护。
struct ProtocolState {
    int capability = 0;
    bool acknowledgeExit = false;
};

// 原分行之后、旧参数拆分之前消费战棋专用报文。识别到专用头即返回 true。
bool IsProtocolLine(std::string_view line) noexcept;
bool ReceiveProtocolLine(network::CgConnection& connection, std::string_view line);

// lO 已按原地图包完成回城时，退掉原租约和战棋输入。
void ObserveMapChange(session::ClientSession& session) noexcept;

// 场景提交后登记角色能力，或补发尚未入队的原 eL 回执。
void UpdateProtocol(session::ClientSession& session);

// 登出、重连、断线及世界退出清理网络状态，原生窗口由场景收尾。
void ResetProtocol(session::ClientSession& session) noexcept;

} // namespace cg::tactical

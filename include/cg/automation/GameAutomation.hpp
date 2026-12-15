#pragma once

#include <yaml-cpp/yaml.h>

#include <string_view>

namespace cg::session { class ClientSession; }

namespace cg::automation {

// 由客户端主线程对已选定的会话调用。
YAML::Node ExecuteGameAutomation(session::ClientSession& session, std::string_view method,
    const YAML::Node& arguments, bool currentFrameReady = false);

} // namespace cg::automation

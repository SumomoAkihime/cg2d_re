#pragma once

#include <array>
#include <string>
#include <cstddef>
#include <cstdint>

namespace YAML {
class Node;
}

namespace cg::session {
class ClientSession;
}
namespace cg::network {
class CgConnection;
}

namespace cg::login {

inline constexpr std::int32_t ServersPerPage = 10;
inline constexpr std::int32_t ServersPerGroup = 2 * ServersPerPage;
inline constexpr std::int32_t VisibleServerGroups = 25;

struct ServerGraphic {
    std::int32_t normal = 0;
    std::int32_t hover = 0;
};

struct LoginServerGroup {
    std::wstring name;
    std::wstring guildStatusName;
    ServerGraphic graphic;
    bool hasSecondPage = false;
};

// 原 0xD69798 的服务器记录；SGC01 由工作目录配置一次发布。
struct LoginServerRecord {
    std::wstring address;
    std::wstring portText;
    std::uint8_t available = 0;
    std::wstring name;
    ServerGraphic graphic;
};

extern const std::array<LoginServerRecord, 800>& gLoginServerRecords_D69798;
void LoadLoginServerGroups(const YAML::Node& config);
const LoginServerGroup* FindLoginServerGroup(std::int32_t id) noexcept;
bool IsLoginServerAvailable(std::int32_t index) noexcept;
extern std::wstring gExecutableDigest;       // 原DA3A1C，可执行文件摘要／NLD01第1文本，映像零填充。

// 自动登录按已发布的服务器索引补齐分类、分页、高亮及所属会话按钮图号。
void SynchronizeLoginServerSelection(network::CgConnection& connection);

// 原 LoginScene::Process@0x45FEA0。
std::int32_t ProcessScene_45FEA0(session::ClientSession& session);

// 原 sub_45C2D0@[0x45C2D0,0x45C566)：登录入口外层子状态机。
void ProcessOuterScene_45C2D0(network::CgConnection& connection);

// 原 sub_45C5A0@[0x45C5A0,0x45C7C0)：能力 0/1 的登录场景子状态机。
void ProcessModeScene_45C5A0(network::CgConnection& connection);

} // namespace cg::login

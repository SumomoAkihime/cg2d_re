#include "cg/platform/Startup.hpp"
#include <sstream>
#include <winsock2.h>
#include <ws2tcpip.h>

#include "cg/network/CgConnection.hpp"
#include "cg/scene/login/LoginConnection.hpp"
#include "cg/scene/login/LoginRequest.hpp"
#include "cg/scene/login/LoginScene.hpp"
#include "cg/text/Encoding.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <charconv>
#include <format>
#include <initializer_list>
#include <memory>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace cg::login {

struct LoginServerConfig {
    std::array<LoginServerRecord, 800> records;
    std::array<LoginServerGroup, 800 / ServersPerGroup> groups;
    std::array<std::int32_t, 60> counts {}; // 原 0xD9F2D4，末尾没有对应的服务器槽。
};

static LoginServerConfig gServerConfig;
const std::array<LoginServerRecord, 800>& gLoginServerRecords_D69798 = gServerConfig.records;

const LoginServerGroup* FindLoginServerGroup(const std::int32_t id) noexcept
{
    if (id < 0 || id >= std::ssize(gServerConfig.groups) || gServerConfig.counts[id] == 0) {
        return nullptr;
    }
    return &gServerConfig.groups[id];
}

bool IsLoginServerAvailable(const std::int32_t index) noexcept
{
    return index >= 0 && index < std::ssize(gLoginServerRecords_D69798)
        && gLoginServerRecords_D69798[index].available != 0;
}

// SGC01：错误指向 YAML 列表中的位置，不用可能重复或缺失的 Id/Index 定位。
struct ServerEntry {
    YAML::Node node;
    std::string path;

    [[noreturn]] void Error(std::string_view field, std::string_view reason) const
    {
        throw std::runtime_error(std::format("{}.{}: {}", path, field, reason));
    }

    void CheckFields(std::initializer_list<std::string_view> fields) const
    {
        if (!node.IsMap()) {
            throw std::runtime_error(path + ": expected mapping");
        }
        std::set<std::string_view> seen;
        for (const auto& item : node) {
            if (!item.first.IsScalar()) {
                throw std::runtime_error(path + ": expected field name");
            }
            const auto& key = item.first.Scalar();
            if (std::find(fields.begin(), fields.end(), key) == fields.end()) {
                Error(key, "unknown field");
            }
            if (!seen.insert(key).second) {
                Error(key, "duplicate field");
            }
        }
    }

    std::wstring Text(const char* field, bool optional = false) const
    {
        const auto value = node[field];
        if (optional && (!value || value.IsNull())) return {};
        if (!value || !value.IsScalar() || (!optional && value.Scalar().empty())
            || value.Scalar().find_first_of("\r\n\0", 0, 3) != std::string::npos) {
            Error(field, "expected single-line text");
        }
        return text::FromUtf8Wide(value.Scalar());
    }

    std::int64_t Integer(const char* field, bool optionalGraphic = false) const
    {
        const auto value = node[field];
        if (optionalGraphic && (!value || value.IsNull() || (value.IsScalar() && value.Scalar().empty()))) {
            return 0;
        }
        if (!value || !value.IsScalar()) Error(field, "expected integer");
        std::string_view digits = value.Scalar();
        if (digits.starts_with('+') && !digits.starts_with("+-")) digits.remove_prefix(1);
        std::int64_t result;
        const auto end = digits.data() + digits.size();
        const auto parsed = std::from_chars(digits.data(), end, result);
        if (parsed.ec != std::errc{} || parsed.ptr != end) Error(field, "expected integer");
        return result;
    }

    std::int32_t Number(const char* field, std::int32_t maximum) const
    {
        const auto value = Integer(field);
        if (value < 0 || value > maximum) Error(field, std::format("expected 0..{}", maximum));
        return static_cast<std::int32_t>(value);
    }

    ServerGraphic Graphic(bool visible, std::int64_t lineDefault = -1) const
    {
        if (!visible) {
            for (const auto key : {"Graphic", "HoverGraphic"}) {
                if (node[key]) Error(key, "no login button for this group");
            }
            return {};
        }
        auto normal = Integer("Graphic", lineDefault >= 0);
        if (normal <= 0 && lineDefault >= 0) normal = lineDefault;
        if (normal < 0 || normal > INT32_MAX) Error("Graphic", "out of range");
        auto hover = Integer("HoverGraphic", true);
        if (hover <= 0) hover = normal + 1;
        if (hover > INT32_MAX) Error("HoverGraphic", "out of range");
        return {static_cast<std::int32_t>(normal), static_cast<std::int32_t>(hover)};
    }

    std::wstring Host() const
    {
        auto host = Text("Host");
        if (host.find_first_of(L"[] \t/\\") != host.npos) Error("Host", "invalid host");
        const auto scope = host.find(L'%');
        const bool ipv6 = host.find(L':') != host.npos;
        if (scope != host.npos && (!ipv6 || scope + 1 == host.size()
            || host.find_first_not_of(L"0123456789", scope + 1) != host.npos)) {
            Error("Host", "expected numeric IPv6 scope");
        }
        if (ipv6) {
            IN6_ADDR address {};
            if (InetPtonW(AF_INET6, host.substr(0, scope).c_str(), &address) != 1) {
                Error("Host", "expected IPv6 without brackets or port");
            }
        }
        return host;
    }
};

void LoadLoginServerGroups(const YAML::Node& config)
{
    const auto groups = config["ServerGroups"];
    if (groups && !groups.IsSequence()) {
        throw std::runtime_error("ServerGroups: expected sequence");
    }

    // 800 条宽文本记录在堆上暂存，整批校验结束才替换登录、选角和名片共用的数据。
    auto next = std::make_unique<LoginServerConfig>();
    for (std::size_t i = 0; groups && i < groups.size(); ++i) {
        const ServerEntry entry {groups[i], std::format("ServerGroups[{}]", i)};
        entry.CheckFields({"Id", "Name", "GuildStatusName", "Graphic", "HoverGraphic", "Servers"});
        const auto id = entry.Number("Id", static_cast<std::int32_t>(next->groups.size()) - 1);
        auto& group = next->groups[id];
        if (!group.name.empty()) entry.Error("Id", "duplicate group");
        group.name = entry.Text("Name");
        group.guildStatusName = entry.Text("GuildStatusName", true);
        group.graphic = entry.Graphic(id < VisibleServerGroups);

        const auto servers = entry.node["Servers"];
        if (!servers) continue;
        if (!servers.IsSequence()) entry.Error("Servers", "expected sequence");
        for (std::size_t j = 0; j < servers.size(); ++j) {
            const ServerEntry line {servers[j], std::format("{}.Servers[{}]", entry.path, j)};
            line.CheckFields({"Index", "Name", "Host", "Port", "Graphic", "HoverGraphic"});
            const auto index = line.Number("Index", static_cast<std::int32_t>(next->records.size()) - 1);
            if (index / ServersPerGroup != id) line.Error("Index", "wrong group");
            auto& record = next->records[index];
            if (record.available) line.Error("Index", "duplicate server");
            record.name = line.Text("Name", true);
            record.address = line.Host();
            record.portText = std::to_wstring(line.Number("Port", UINT16_MAX));
            const auto number = index % ServersPerGroup + 1;
            record.graphic = line.Graphic(id < VisibleServerGroups,
                static_cast<std::int64_t>(group.graphic.normal) + 2 * number);
            record.available = 1;
            ++next->counts[id];
            if (number > ServersPerPage) group.hasSecondPage = true;
        }
    }
    // 兼容已有启动脚本，显式线路优先于配置；IPv6 地址保留方括号内的部分。
    std::wistringstream args(platform::gCommandLine);
    for (std::wstring arg; args >> arg;) {
        if (!arg.starts_with(L"IP:")) continue;
        const auto first = arg.find(L':', 3);
        const auto last = arg.rfind(L':');
        if (first == arg.npos || last <= first + 1) continue;
        const auto number = arg.substr(3, first - 3);
        const auto port = arg.substr(last + 1);
        if (number.empty() || number.size() > 3 || port.empty() || port.size() > 5
            || number.find_first_not_of(L"0123456789") != arg.npos
            || port.find_first_not_of(L"0123456789") != arg.npos || std::stoi(port) > 65535) continue;
        const auto index = static_cast<std::size_t>(std::stoi(number));
        if (index >= next->records.size()) continue;
        auto host = arg.substr(first + 1, last - first - 1);
        if (host.front() == L'[' && host.back() == L']') host = host.substr(1, host.size()-2);
        if (host.empty() || host.size() > 127) continue;
        auto& record = next->records[index];
        const auto id = index / ServersPerGroup;
        auto& group = next->groups[id];
        if (group.name.empty()) {
            group.name = L"线路" + std::to_wstring(id + 1);
            group.graphic.normal = 98822;
            group.graphic.hover = 98823;
        }
        if (!record.available) {
            ++next->counts[id];
            record.graphic.normal = group.graphic.normal + 2 * static_cast<int>(index % ServersPerGroup + 1);
            record.graphic.hover = record.graphic.normal + 1;
            if (index % ServersPerGroup >= ServersPerPage) group.hasSecondPage = true;
        }
        record.address = host;
        record.portText = port;
        record.available = 1;
    }
    gServerConfig = std::move(*next);
}

// 原函数：0x00508350。
std::int32_t ResetServerConnectionState_508350(network::CgConnection& connection)
{
    connection.LoginRequests().connectionStep = 0;
    connection.LoginRequests().connectionErrorPresent = 0;
    return 0;
}

} // namespace cg::login

#pragma once

#include <filesystem>
#include <functional>
#include <iosfwd>

namespace cg::session { class ClientSession; }

namespace cg::tactical {

// 沿用角色布局目录，跨分辨率共享。没有角色身份时不读写全局默认值。
std::filesystem::path PreferencePath(session::ClientSession& session, const wchar_t* fileName);
bool WritePreference(const std::filesystem::path& path, const std::function<void(std::ostream&)>& write);

} // namespace cg::tactical

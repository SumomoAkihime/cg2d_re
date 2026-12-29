#include "cg/tactical/TacticalPreferences.hpp"
#include "cg/session/ClientSession.hpp"

#include <windows.h>

#include <fstream>
#include <map>

namespace cg::tactical {

std::filesystem::path PreferencePath(session::ClientSession& source, const wchar_t* fileName)
{
    using Path = std::filesystem::path;
    const auto& path = source.UiFrame().native.savedSettingsPath;
    if (path.empty()) return {};
    static std::map<std::wstring, Path> resolved;
    if (const auto old = resolved.find(path); old != resolved.end()) return old->second / fileName;
    const auto directory = Path(path).parent_path().parent_path();
    if (directory.empty()) return {};
    std::error_code error;
    const auto absolute = std::filesystem::absolute(directory, error);
    if (error) return {};
    return resolved.emplace(path, absolute).first->second / fileName;
}

bool WritePreference(const std::filesystem::path& path, const std::function<void(std::ostream&)>& write)
{
    if (path.empty()) return false;
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return false;
    auto temporary = path;
    temporary += L"." + std::to_wstring(::GetCurrentProcessId()) + L".tmp";
    std::ofstream output(temporary, std::ios::trunc);
    if (!output) return false;
    write(output);
    output.close();
    if (output && ::MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    std::filesystem::remove(temporary, error);
    return false;
}

} // namespace cg::tactical

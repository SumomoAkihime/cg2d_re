#include "cg/tactical/GamepadSkillBindings.hpp"

#include "cg/session/ClientSession.hpp"

#include <Windows.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <system_error>

namespace cg::tactical {
namespace {

struct RoleBindings {
    GamepadSkillSlots hero{};
    GamepadSkillSlots pet{};
};

std::mutex g_mutex;
std::map<std::wstring, RoleBindings> g_cache;

std::filesystem::path SidecarPath(const std::wstring& settingsPath)
{
    // 原布局文件保存在角色目录的分辨率子目录，技能键位由不同分辨率共享。
    return std::filesystem::path(settingsPath).parent_path().parent_path() / L"GamepadSkills.txt";
}

bool ReadArray(std::istream& input, GamepadSkillSlots& slots)
{
    for (auto& slot : slots) {
        std::string mode;
        if (!(input >> mode)) return false;
        if (mode == "empty") continue;
        if (mode == "interrupt" || mode == "defend") {
            slot = ActionChoice{mode == "interrupt" ? Kind::Interrupt : Kind::Defend};
            continue;
        }
        ActionChoice choice{Kind::Skill};
        if (mode != "skill" || !(input >> choice.tech >> choice.key) || choice.tech < 0) return false;
        if (choice.tech == kDualFormTech ? (choice.key != 1 && choice.key != 2) : choice.key != 0)
            return false;
        slot = choice;
    }
    return true;
}

void WriteArray(std::ostream& output, const GamepadSkillSlots& slots)
{
    for (const auto& slot : slots) {
        if (!slot) output << "empty";
        else if (slot->kind == Kind::Interrupt) output << "interrupt";
        else if (slot->kind == Kind::Defend) output << "defend";
        else output << "skill " << slot->tech << ' ' << slot->key;
        output << '\n';
    }
}

RoleBindings Load(const std::wstring& settingsPath)
{
    RoleBindings value{};
    std::ifstream input(SidecarPath(settingsPath));
    std::string magic;
    if (!(input >> magic) || magic != "CG_GAMEPAD_SKILLS_1"
        || !ReadArray(input, value.hero) || !ReadArray(input, value.pet)) return {};
    std::string extra;
    if (input >> extra) return {};
    return value;
}

bool Save(const std::wstring& settingsPath, const RoleBindings& value)
{
    const auto path = SidecarPath(settingsPath);
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return false;
    auto temporary = path;
    temporary += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    {
        std::ofstream output(temporary, std::ios::trunc);
        if (!output) return false;
        output << "CG_GAMEPAD_SKILLS_1\n";
        WriteArray(output, value.hero);
        WriteArray(output, value.pet);
        output.close();
        if (!output) {
            std::filesystem::remove(temporary, error);
            return false;
        }
    }
    if (!::MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::filesystem::remove(temporary, error);
        return false;
    }
    return true;
}

RoleBindings& Cached(const std::wstring& path)
{
    const auto [it, inserted] = g_cache.try_emplace(SidecarPath(path).wstring());
    if (inserted) it->second = Load(path);
    return it->second;
}

} // namespace

GamepadSkillSlots ReadGamepadSkills(session::ClientSession& source, bool pet)
{
    const auto& path = source.UiFrame().native.savedSettingsPath;
    if (path.empty()) return {};
    std::lock_guard lock(g_mutex);
    const auto& bindings = Cached(path);
    return pet ? bindings.pet : bindings.hero;
}

bool SetGamepadSkill(session::ClientSession& source, bool pet, int slot, std::optional<ActionChoice> choice)
{
    if (slot < 0 || slot >= 4) return false;
    if (choice && !GamepadSkillKind(choice->kind)) return false;
    const auto& path = source.UiFrame().native.savedSettingsPath;
    if (path.empty()) return false;
    std::lock_guard lock(g_mutex);
    auto& current = Cached(path);
    auto next = current;
    (pet ? next.pet : next.hero)[static_cast<std::size_t>(slot)] = choice;
    if (!Save(path, next)) return false;
    current = next;
    return true;
}

} // namespace cg::tactical

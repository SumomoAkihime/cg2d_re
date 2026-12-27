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
    std::map<std::string, GamepadSkillSlots> pets;
    bool valid = true;
};

std::mutex g_mutex;
std::map<std::wstring, RoleBindings> g_cache;

std::string ActivePetTag(session::ClientSession& source, bool pet)
{
    const auto& latest = source.Tactical().latest;
    if (!pet || !latest || !latest->multiPet) return {};
    const auto* actor = FindUnit(*latest, latest->active);
    return actor && actor->owner == latest->owner ? actor->petTag : std::string{};
}

std::filesystem::path SidecarPath(const std::wstring& settingsPath, bool tagged)
{
    // 单独保存私有宠物按键，旧客户端可继续读取原来的角色配置。
    const auto directory = std::filesystem::path(settingsPath).parent_path().parent_path();
    return directory / (tagged ? L"GamepadPetSkills.txt" : L"GamepadSkills.txt");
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

RoleBindings Load(const std::wstring& settingsPath, bool tagged)
{
    RoleBindings value{};
    const auto path = SidecarPath(settingsPath, tagged);
    std::ifstream input(path);
    if (!input) {
        std::error_code error;
        value.valid = !std::filesystem::exists(path, error) && !error;
        return value;
    }
    std::string magic;
    if (tagged) {
        std::size_t count = 0;
        if (!(input >> magic >> count) || magic != "CG_GAMEPAD_PETS_1" || count > 4096) return {.valid = false};
        for (std::size_t i = 0; i < count; ++i) {
            std::string tag;
            GamepadSkillSlots slots{};
            if (!(input >> tag) || !ValidPetTag(tag) || !ReadArray(input, slots) ||
                !value.pets.emplace(tag, slots).second) return {.valid = false};
        }
    } else if (!(input >> magic) || magic != "CG_GAMEPAD_SKILLS_1"
        || !ReadArray(input, value.hero) || !ReadArray(input, value.pet)) return {.valid = false};
    std::string extra;
    if (input >> extra) return {.valid = false};
    return value;
}

bool Save(const std::wstring& settingsPath, const RoleBindings& value, bool tagged)
{
    if (!value.valid || value.pets.size() > 4096) return false;
    const auto path = SidecarPath(settingsPath, tagged);
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return false;
    auto temporary = path;
    temporary += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    {
        std::ofstream output(temporary, std::ios::trunc);
        if (!output) return false;
        if (tagged) {
            output << "CG_GAMEPAD_PETS_1 " << value.pets.size() << '\n';
            for (const auto& [tag, slots] : value.pets) {
                output << tag << '\n';
                WriteArray(output, slots);
            }
        } else {
            output << "CG_GAMEPAD_SKILLS_1\n";
            WriteArray(output, value.hero);
            WriteArray(output, value.pet);
        }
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

RoleBindings& Cached(const std::wstring& path, bool tagged)
{
    const auto [it, inserted] = g_cache.try_emplace(SidecarPath(path, tagged).wstring());
    if (inserted) it->second = Load(path, tagged);
    return it->second;
}

} // namespace

GamepadSkillSlots ReadGamepadSkills(session::ClientSession& source, bool pet)
{
    const auto& path = source.UiFrame().native.savedSettingsPath;
    if (path.empty()) return {};
    std::lock_guard lock(g_mutex);
    const auto tag = ActivePetTag(source, pet);
    if (pet && source.Tactical().latest && source.Tactical().latest->multiPet && tag.empty()) return {};
    if (!tag.empty()) {
        const auto& table = Cached(path, true).pets;
        if (const auto found = table.find(tag); found != table.end()) return found->second;
        // 旧版只给本人宠物提供共享按键，佣兵宠物没有可继承的旧配置。
        const auto& latest = *source.Tactical().latest;
        if (const auto* actor = FindUnit(latest, latest.active); actor && actor->master >= 0) return {};
    }
    const auto& bindings = Cached(path, false);
    return pet ? bindings.pet : bindings.hero;
}

bool SetGamepadSkill(session::ClientSession& source, bool pet, int slot, std::optional<ActionChoice> choice)
{
    if (slot < 0 || slot >= 4) return false;
    if (choice && !GamepadSkillKind(choice->kind)) return false;
    const auto& path = source.UiFrame().native.savedSettingsPath;
    if (path.empty()) return false;
    std::lock_guard lock(g_mutex);
    const auto tag = ActivePetTag(source, pet);
    // 新战斗缺少可靠身份时，不准把单只宠物的变更写入共享按键。
    if (pet && source.Tactical().latest && source.Tactical().latest->multiPet && tag.empty()) return false;
    auto& current = Cached(path, !tag.empty());
    auto next = current;
    const auto& latest = source.Tactical().latest;
    const auto* actor = latest ? FindUnit(*latest, latest->active) : nullptr;
    auto& slots = tag.empty() ? (pet ? next.pet : next.hero) :
        next.pets.try_emplace(tag, actor && actor->master >= 0 ? GamepadSkillSlots{} : Cached(path, false).pet).first->second;
    slots[static_cast<std::size_t>(slot)] = choice;
    if (!Save(path, next, !tag.empty())) return false;
    current = next;
    return true;
}

} // namespace cg::tactical

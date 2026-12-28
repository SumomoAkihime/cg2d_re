// UTF-8；状态身份与原版图集区域通过本地目录对应。
#include "cg/tactical/StatusPresentation.hpp"
#include "cg/core/m_log.hpp"

#include <yaml-cpp/yaml.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace cg::tactical {
namespace {

struct StatusIcon {
    render::PngRectangle rectangle{};
    bool available = false;
};

struct StatusCatalog {
    std::wstring path;
    std::array<StatusIcon, kMaxUnitStatuses> icons{};
};

int IconIdentity(int kind, int value)
{
    // 图集 24～29 已是旧属性减益；新状态沿用文字回退，不借用错误图标。
    if (kind >= 24) return -1;
    return kind >= 3 && kind <= 8 && value < 0 ? 24 + kind - 3 : kind;
}

void Require(bool value)
{
    if (!value) throw std::runtime_error("invalid status icon catalog");
}

int Integer(const YAML::Node& node, int minimum, int maximum)
{
    Require(node.IsScalar());
    const auto value = node.as<std::int64_t>();
    Require(value >= minimum && value <= maximum);
    return static_cast<int>(value);
}

StatusCatalog LoadCatalog()
{
    StatusCatalog result;
    try {
        const std::filesystem::path catalogPath(L"effects/arcane-status/catalog.json");
        Require(std::filesystem::is_regular_file(catalogPath)
            && std::filesystem::file_size(catalogPath) <= 32768);
        std::ifstream input(catalogPath, std::ios::binary);
        Require(input.good());
        const auto catalog = YAML::Load(input); // yaml-cpp 明确按 UTF-8 读取 JSON。
        Require(Integer(catalog["schema"], 1, 1) == 1);
        const auto file = catalog["file"].as<std::string>();
        Require(file.size() > 4 && file.size() <= 64 && file.ends_with(".png")
            && file.find("..") == std::string::npos
            && std::all_of(file.begin(), file.end(), [](char ch) {
                return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '.';
            }));
        result.path = L"effects/arcane-status/" + std::wstring(file.begin(), file.end());
        Require(std::filesystem::is_regular_file(result.path)
            && std::filesystem::file_size(result.path) <= 2 * 1024 * 1024);
        const int width = Integer(catalog["width"], 1, 2048);
        const int height = Integer(catalog["height"], 1, 2048);
        const auto& icons = catalog["icons"];
        Require(icons.IsSequence() && icons.size() <= kMaxUnitStatuses);
        for (const auto& entry : icons) {
            const int kind = Integer(entry["kind"], 0, 23);
            const int sign = Integer(entry["sign"], -1, 1);
            Require((kind >= 3 && kind <= 8) ? sign != 0 : sign == 0);
            auto& icon = result.icons[static_cast<std::size_t>(IconIdentity(kind, sign))];
            Require(!icon.available);
            const auto& rectangle = entry["rect"];
            Require(rectangle.IsSequence() && rectangle.size() == 4);
            icon.rectangle = {Integer(rectangle[0], 0, width), Integer(rectangle[1], 0, height),
                Integer(rectangle[2], 0, width), Integer(rectangle[3], 0, height)};
            Require(icon.rectangle[0] < icon.rectangle[2] && icon.rectangle[1] < icon.rectangle[3]);
            icon.available = true;
        }
    } catch (const std::exception&) {
        m_log_iw(L"[tactical-status] 状态图标目录缺失或无效，显示状态短名称。\n");
        return {};
    }
    return result;
}

int Priority(const StatusEffect& effect, const Unit& unit)
{
    switch (effect.kind) {
    case 0: case 2: case 13: case 14: case 28: return 0;
    case 12: return unit.hp > 0 && unit.poisonTick >= unit.hp ? 1 : 6;
    case 16: return 2;
    case 1: return 3;
    case 11: return 4;
    case 17: return 5;
    case 15: case 26: case 27: case 29: case 30: case 31: return 7;
    default: return effect.value < 0 ? 8 : 9;
    }
}

} // namespace

std::wstring_view StatusName(const StatusEffect& effect)
{
    constexpr std::array<std::wstring_view, 32> names{
        L"冻结", L"封技", L"气绝", L"攻击", L"防御", L"魔防", L"回避", L"速度", L"移动",
        L"全伤护盾", L"魔法屏障", L"封魔", L"中毒", L"昏睡", L"石化", L"酒醉", L"混乱", L"遗忘",
        L"防御提高", L"防御降低", L"攻击提高", L"攻击降低", L"敏捷提高", L"敏捷降低",
        L"命中", L"抗睡", L"黑暗", L"挑衅", L"跳过行动", L"定身", L"天性持续伤害", L"延迟引爆"};
    if (effect.kind < 0 || effect.kind >= static_cast<int>(names.size())) return L"未知状态";
    return names[static_cast<std::size_t>(effect.kind)];
}

std::wstring StatusDescription(const StatusEffect& effect)
{
    std::wstring result(StatusName(effect));
    if ((effect.kind >= 3 && effect.kind <= 8) || (effect.kind >= 18 && effect.kind <= 26)) {
        result += L" ";
        if (effect.value > 0) result += L"+";
        result += std::to_wstring(effect.value);
        if (effect.kind == 6 || effect.kind == 24 || effect.kind == 25 || effect.kind == 26) result += L" 点";
        else if (effect.kind == 8) result += L" 格";
        else result += L"%";
    }
    if (effect.kind == 9) result += L"　1 次";
    else if (effect.turns > 0) result += L"　" + std::to_wstring(effect.turns) + (effect.kind == 12 ? L" 跳" : L" 行动");
    else result += L"　持续";
    return result;
}

std::wstring StatusOrigin(const StatusEffect& effect, const Snapshot& snapshot)
{
    const auto* source = FindUnit(snapshot, effect.sourceUnit);
    if (!source && effect.sourceTech == 0) return {};
    std::wstring result = source ? source->name : L"来源技能";
    if (effect.sourceTech > 0) {
        if (!result.empty()) result += L"　";
        if (IsJobCraftTech(effect.sourceTech)) {
            result += JobCraftName(effect.sourceTech);
            return result;
        }
        if (source) {
            const auto skill = std::ranges::find(source->skills, effect.sourceTech, &Skill::tech);
            if (skill != source->skills.end()) {
                result += skill->name;
                return result;
            }
        }
        result += L"#" + std::to_wstring(effect.sourceTech);
    }
    return result;
}

std::vector<const StatusEffect*> OrderedStatuses(const Unit& unit)
{
    std::vector<const StatusEffect*> result;
    result.reserve(unit.effects.size() + unit.statusExtras.size());
    for (const auto& effect : unit.statusExtras) result.push_back(&effect);
    for (const auto& effect : unit.effects) result.push_back(&effect);
    std::stable_sort(result.begin(), result.end(), [&unit](const auto* left, const auto* right) {
        return Priority(*left, unit) < Priority(*right, unit);
    });
    return result;
}

bool DrawStatusIcon(const StatusEffect& effect, int x, int y, int size, std::uint8_t layer,
    const render::PngRectangle* clip)
{
    static const StatusCatalog catalog = LoadCatalog();
    const int identity = IconIdentity(effect.kind, effect.value);
    if (identity < 0 || identity >= static_cast<int>(catalog.icons.size())) return false;
    const auto& icon = catalog.icons[static_cast<std::size_t>(identity)];
    return icon.available && render::DrawPngImage(catalog.path.c_str(), &icon.rectangle,
        x, y, size, size, 0xffffffffu, layer, clip) >= 0;
}

} // namespace cg::tactical

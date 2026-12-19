#pragma once

#include "WindowRuntimeState.hpp"
#include "cg/render/Font.hpp"
#include "cg/render/GraphicCacheState.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/tactical/TacticalProtocol.hpp"
#include "cg/text/Encoding.hpp"

#include <yaml-cpp/yaml.h>
#include <algorithm>
#include <array>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace cg::ui::detail::professionGuide {

// 只保存小窗专用的分行说明。技能名、职阶、费用和 AT 不从文案推断。
struct Description {
    std::array<std::wstring, 4> effects;
    std::array<std::wstring, 3> notes;
};

inline const Description* Lookup(const tactical::ProfessionGuideEntry& entry)
{
    static const auto descriptions = [] {
        std::map<std::string, Description> result;
        std::ifstream input("effects/arcane-ui/profession-crafts.json", std::ios::binary | std::ios::ate);
        if (!input) return result;
        const std::streamoff size = input.tellg();
        if (size <= 0 || size > 65536) return result;
        input.seekg(0);
        const std::string utf8((std::istreambuf_iterator<char>(input)), {});
        try {
            const auto root = YAML::Load(utf8);
            if (!root.IsMap() || root.size() > 64) return result;
            const auto lines = [](const YAML::Node& source, auto& dest) {
                if (!source.IsSequence() || source.size() > dest.size()) return false;
                for (std::size_t i = 0; i < source.size(); ++i) {
                    if (!source[i].IsScalar()) return false;
                    dest[i] = cg::text::FromUtf8Wide(source[i].Scalar());
                    if (dest[i].empty() || dest[i].size() > 32 || dest[i].find_first_of(L"\r\n") != std::wstring::npos)
                        return false;
                }
                return true;
            };
            for (const auto& item : root) {
                Description value;
                if (item.first.IsScalar() && item.second.IsMap() && lines(item.second["effects"], value.effects)
                    && !value.effects.front().empty() && lines(item.second["notes"], value.notes))
                    result.emplace(item.first.Scalar(), std::move(value));
            }
        } catch (const YAML::Exception&) {
        } catch (const std::system_error&) {
        }
        return result;
    }();
    const auto key = entry.tech ? std::to_string(entry.tech) : entry.span ? "medicineArea" : "medicineRange";
    const auto found = descriptions.find(key);
    return found == descriptions.end() ? nullptr : &found->second;
}

inline void Text(const WindowInstance& window, int x, int y, std::wstring_view value, int color = 0, int right = 217)
{
    if (value.empty()) return;
    const std::array<std::int32_t, 4> clip{window.x + x, window.y + y, window.x + right, window.y + y + 14};
    render::DrawText2_456670(static_cast<std::int16_t>(window.x + x), static_cast<std::int16_t>(window.y + y),
        3, 12, static_cast<std::int8_t>(color), value, 0, &clip);
}

inline void Right(const WindowInstance& window, int right, int y, std::wstring_view value, int color = 0)
{
    Text(window, right - render::TextMeasure(value, 12), y, value, color, right + 1);
}

// 从原版银行页签和技能列表行取无字部分，保持两侧边角、原色盘和 1:1 的像素间距。
inline void Strip(int x, int y, int image, std::int16_t from, std::int16_t width, std::int16_t height,
    std::int16_t sourceY = 0)
{
    render::GraphicDescriptor16 descriptor{};
    descriptor.sourceX = from;
    descriptor.sourceY = sourceY;
    descriptor.sourceWidth = width;
    descriptor.sourceHeight = height;
    descriptor.color = 0xFFFFFFFFu;
    descriptor.clipMode = 1;
    descriptor.mixFlags = render::GraphicMixFlag_OriginalPalette;
    static_cast<void>(render::DrawGraphic(x, y, 223, image, 0, &descriptor));
}

inline void DrawTabs(const WindowInstance& window, bool profession, int hovered, std::wstring_view counter)
{
    static_cast<void>(render::ClearTextQueueTail_456D50(3));
    Right(window, 213, 12, counter, 127);
    for (int i = 0; i < 2; ++i) {
        const int x = 16 + 84 * i;
        const bool selected = (i == 1) == profession;
        const int image = 243027 + (selected ? 1 : hovered == i ? 2 : 0);
        const std::wstring_view label = i ? L"职业战技" : L"技能一览";
        Text(window, x + (80 - render::TextMeasure(label, 12)) / 2, 29, label);
        const int origin = window.x + x + 40, y = window.y + 28 + 8;
        Strip(origin,      y, image,  0, 16, 15);
        Strip(origin + 16, y, image, 27, 24, 15);
        Strip(origin + 40, y, image, 27, 24, 15);
        Strip(origin + 64, y, image, 64, 16, 15);
    }
}

inline std::wstring_view Weapon(int weapon)
{
    switch (weapon) {
    case -2: return L"空手";
    case  0: return L"持剑";
    case  1: return L"持斧";
    case  2: return L"持枪";
    case  4: return L"持弓";
    case  5: return L"持小刀";
    default: return L"不限武器";
    }
}

inline std::wstring Target(const tactical::ProfessionGuideEntry& entry)
{
    if (entry.tech == tactical::kInterruptGuideTech) return L"普通攻击距离";
    if (tactical::IsSelfCenteredCraft(entry.tech)) return L"以自身为中心";
    if (entry.tech == tactical::kHomeHymnTech) return std::format(L"倒地友军 {} 格", entry.range);
    if (entry.span < 0) return L"八方向选一";
    const auto* aim = entry.aim == tactical::Aim::Enemy ? L"敌方" : entry.aim == tactical::Aim::Ground ? L"地点" : L"友方";
    return std::format(L"{} {} 格", aim, entry.range);
}

inline std::wstring Scope(const tactical::ProfessionGuideEntry& entry)
{
    if (entry.tech == tactical::kEarlyWarningTech) return L"敌方预告区域";
    if (entry.tech == tactical::kReliefBladeTech) return L"周围八格";
    if (entry.tech == tactical::kLanceWallTech) return L"上下左右";
    if (!entry.tech && entry.span) return L"十字范围";
    if (entry.span < 0) return std::format(L"直线 {} 格", -entry.span);
    if (entry.span > 0) return std::format(L"圆形直径 {} 格", entry.span);
    return entry.tech == tactical::kDualFormTech ? L"仅自身" : L"单体";
}

inline void DrawPage(const WindowInstance& window, const tactical::ProfessionGuide& guide, int selected, int hover)
{
    if (guide.rows.empty()) {
        Text(window, 47, 115, L"当前职业暂无专属战技。");
        return;
    }
    const int count = static_cast<int>(guide.rows.size());
    const int current = std::clamp(hover >= 0 ? hover : selected, 0, count - 1);
    for (int i = 0; i < count; ++i) {
        const auto& row = guide.rows[i];
        const auto name = row.tech == tactical::kInterruptGuideTech ? std::wstring_view(L"破咏击") : row.tech ? tactical::JobCraftName(row.tech)
            : std::wstring_view(row.span ? L"群体施药" : L"远程施药");
        const int y = 46 + i * 16;
        const bool unlocked = guide.rank >= row.minimumRank;
        const int image = 0x3B5B7 + (i == current ? (i == hover ? 2 : 1) : 0);
        static_cast<void>(render::ClearTextQueueTail_456D50(3));
        Text(window, 21, y + 2, name, unlocked || i == current ? 0 : 7, 98);
        Right(window, 137, y + 2, row.tech ? std::format(L"{} CP", row.cp) : L"被动");
        Right(window, 215, y + 2, unlocked ? L"已解锁" : std::format(L"第{}阶解锁", row.minimumRank),
            unlocked || i == current ? 0 : 7);
        const int origin = window.x + 14 + 105, center = window.y + y + 8;
        Strip(origin,       center, image,   0, 172, 16);
        Strip(origin + 172, center, image, 184,  12, 16);
        Strip(origin + 184, center, image, 184,  23, 16);
    }

    const auto& entry = guide.rows[current];
    static_cast<void>(render::ClearTextQueueTail_456D50(3));
    Text(window, 21, 96, std::format(L"第{}阶　{}", entry.minimumRank, entry.tech ? Weapon(entry.weapon) : L"职业特性"), 4);
    Right(window, 215, 96, !entry.tech ? (guide.rank >= entry.minimumRank ? L"自动生效" : L"解锁后生效")
        : entry.move ? L"可先接近" : L"原地施放");
    Text(window, 21, 111, Target(entry));
    Right(window, 215, 111, Scope(entry));
    if (entry.tech) {
        Text(window, 21, 126, entry.cast ? std::format(L"基础蓄力 {} AT", entry.cast) : L"瞬发");
        Right(window, 215, 126, std::format(L"基础再动 {} AT", entry.recovery));
    } else {
        Text(window, 21, 126, L"使用药品或料理时触发");
    }
    if (entry.tech == tactical::kInterruptGuideTech) {
        Text(window, 21, 145, L"攻击正在吟唱魔法的敌人。");
        Text(window, 21, 161, L"命中时打断受击者的吟唱。");
        Text(window, 21, 208, L"未命中也消耗 CP，不击退。");
    } else if (const auto* desc = Lookup(entry)) {
        int y = 142;
        for (const auto& line : desc->effects) {
            Text(window, 21, y, line);
            y += 15;
        }
        y = 208;
        for (const auto& line : desc->notes) {
            Text(window, 23, y, line);
            y += 12;
        }
    } else {
        Text(window, 21, 142, L"暂无详细效果说明。");
    }
}

} // namespace cg::ui::detail::professionGuide

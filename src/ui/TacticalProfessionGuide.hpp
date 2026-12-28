#pragma once

#include "ArcaneButtonSkin.hpp"
#include "WindowRuntimeState.hpp"
#include "cg/platform/LegacyMouse.hpp"
#include "cg/render/Font.hpp"
#include "cg/render/GraphicCacheState.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/RendererResources.hpp"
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
            if (!root.IsMap() || root.size() > 96) return result;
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

inline void Text(const WindowInstance& window, int x, int y, std::wstring_view value, int color = 0,
    int right = 217, int font = 12)
{
    if (value.empty()) return;
    const std::array<std::int32_t, 4> clip{
        std::max(0, window.x + x), std::max(0, window.y + y),
        std::min(render::GetRendererLogicalWidth(), window.x + right),
        std::min(render::GetRendererLogicalHeight(), window.y + y + (font == 12 ? 14 : 20))};
    if (clip[0] >= clip[2] || clip[1] >= clip[3]) return;
    render::DrawText2_456670(static_cast<std::int16_t>(window.x + x), static_cast<std::int16_t>(window.y + y),
        3, static_cast<std::int8_t>(font), static_cast<std::int8_t>(color), value, 0, &clip);
}

inline void Right(const WindowInstance& window, int right, int y, std::wstring_view value, int color = 0, int font = 12)
{
    Text(window, right - render::TextMeasure(value, font), y, value, color, right + 1, font);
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

inline constexpr int TabLeft = 16, TabTop = 25, TabWidth = 80, TabHeight = 20, TabPitch = 84;
inline constexpr int RowTop = 46, RowHeight = 21, NativeRowHeight = 16;

inline void Fill(const WindowInstance& window, int left, int top, int width, int height, std::uint32_t color)
{
    render::DrawRectangle(static_cast<std::int16_t>(window.x + left), static_cast<std::int16_t>(window.y + top),
        static_cast<std::int16_t>(width), static_cast<std::int16_t>(height), 223, color);
}

inline void SkillTabs(const WindowInstance& window, bool profession, int hovered,
    int left, int top, int width, int height, int pitch)
{
    const bool held = (platform::ReadSessionMouseHeldButtons(*window.ownerSession) & platform::LegacyMouseButton_Left) != 0;
    for (int i = 0; i < 2; ++i) {
        const bool selected = (i == 1) == profession;
        const bool hover = hovered == i;
        const auto label = i ? arcaneButtonSkin::Label::Profession : arcaneButtonSkin::Label::Skills;
        arcaneButtonSkin::Draw(window.x + left + pitch * i, window.y + top, width, height,
            label, hover, selected, hover && held);
    }
}

inline void DrawTabs(const WindowInstance& window, bool profession, int hovered, std::wstring_view counter)
{
    static_cast<void>(render::ClearTextQueueTail_456D50(3));
    Right(window, 213, 12, counter, 127);
    SkillTabs(window, profession, hovered, TabLeft, TabTop, TabWidth, TabHeight, TabPitch);
    Fill(window, 14, RowTop - 1, 207, 1, 0xFF947647u);
}

inline std::wstring_view Weapon(int weapon)
{
    switch (weapon) {
    case -3: return L"剑或枪";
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
    if (entry.tech == tactical::kInterruptGuideTech) return L"普攻距离";
    if (tactical::IsSelfCenteredCraft(entry.tech)) return L"自身";
    if (tactical::IsNewCraft(entry.tech) && tactical::NewCraft(entry.tech).aim == tactical::CraftAim::Pet)
        return std::format(L"己宠{}格", entry.range);
    if (entry.tech == tactical::kSacredSwapTech) return std::format(L"移动力{}格", entry.range);
    if (entry.tech == tactical::kHomeHymnTech) return std::format(L"倒地友军{}格", entry.range);
    if (entry.span < 0) return L"八方向";
    const auto* aim = entry.aim == tactical::Aim::Enemy ? L"敌方" : entry.aim == tactical::Aim::Ground ? L"地点" : L"友方";
    return std::format(L"{}{}格", aim, entry.range);
}

inline std::wstring Scope(const tactical::ProfessionGuideEntry& entry)
{
    if (entry.tech == tactical::kPurifyTech && !entry.span) return L"单体";
    if (tactical::IsNewCraft(entry.tech)) {
        const auto& profile = tactical::NewCraft(entry.tech);
        switch (profile.pattern) {
        case tactical::CraftPattern::Row: return std::format(L"横排{}格", profile.span);
        case tactical::CraftPattern::Wings: return L"两翼";
        case tactical::CraftPattern::Charge: return L"沿途";
        case tactical::CraftPattern::Pierce: return L"直线";
        case tactical::CraftPattern::Square: return std::format(L"方形{}格", profile.span);
        case tactical::CraftPattern::Circle: return std::format(L"直径{}格", profile.span);
        }
    }
    if (entry.tech == tactical::kEarlyWarningTech) return L"预告区";
    if (entry.tech == tactical::kReliefBladeTech) return L"周围八格";
    if (entry.tech == tactical::kLanceWallTech) return L"上下左右";
    if (!entry.tech && entry.span) return L"十字";
    if (entry.span < 0) return std::format(L"直线{}格", -entry.span);
    if (entry.span > 0) return std::format(L"直径{}格", entry.span);
    return entry.tech == tactical::kDualFormTech ? L"仅自身" : L"单体";
}

inline const Description& Describe(const tactical::ProfessionGuideEntry& entry)
{
    static const Description interrupt{{L"攻击正在吟唱魔法的敌人。", L"命中时打断受击者的吟唱。"},
        {L"未命中也消耗 CP，不击退。"}};
    static const Description missing{{L"暂无详细效果说明。"}, {}};
    const auto* description = entry.tech == tactical::kInterruptGuideTech ? &interrupt : Lookup(entry);
    return description ? *description : missing;
}

inline std::wstring_view EntryName(const tactical::ProfessionGuideEntry& row)
{
    return row.tech == tactical::kInterruptGuideTech ? std::wstring_view(L"破咏击") : row.tech ? tactical::JobCraftName(row.tech)
        : std::wstring_view(row.span ? L"群体施药" : L"远程施药");
}

// 两种窗口共用相同的条件、时序、效果和补充说明，只调整字级与间距。
inline void DrawDetails(const WindowInstance& window, const tactical::ProfessionGuideEntry& entry, bool unlocked,
    int top, int right = 221, int bottom = 246, int font = 12)
{
    constexpr int left = 14, ink = 0xFB, brown = 0x8C, teal = 0x93;
    const bool large = font != 12;
    const int textLeft = left + (large ? 13 : 7), textRight = right - (large ? 12 : 6);
    const int headerPitch = large ? 32 : top >= RowTop + 4 * RowHeight ? 14 : 17, fontHeight = large ? 16 : 12;
    const int first = top + 1 + (headerPitch - 1 - fontHeight) / 2, second = first + headerPitch;
    const int body = top + 1 + 2 * headerPitch;
    const auto& description = Describe(entry);

    static_cast<void>(render::ClearTextQueueTail_456D50(3));
    const auto requirement = std::format(L"第{}阶 {}", entry.minimumRank, entry.tech ? Weapon(entry.weapon) : L"职业特性");
    auto target = entry.tech == tactical::kDualFormTech ? Scope(entry) : Target(entry) + L" · " + Scope(entry);
    if (render::TextMeasure(requirement, font) + render::TextMeasure(target, font) + 6 > textRight - textLeft)
        std::erase(target, L' ');
    Text(window, textLeft, first, requirement, 0, textRight, font);
    Right(window, textRight, first, target, 0, font);
    const auto mode = !entry.tech ? (unlocked ? L"自动生效" : L"解锁后生效") :
        tactical::HasCraftStep(entry.tech) ? L"击后可移" : entry.tech == 97102 ? L"沿途攻击" :
        entry.tech == 97101 || entry.tech == 97104 ? L"跃入攻击" :
        tactical::IsNewCraft(entry.tech) && tactical::NewCraft(entry.tech).landing ? L"先移后攻" :
        entry.move ? (entry.cast ? L"蓄力后接近" : L"可先接近") : L"原地施放";
    Text(window, textLeft, second, mode, brown, textRight, font);
    if (entry.tech) {
        const auto cast = entry.cast ? std::format(L"{} {}", entry.tech == 97106 ? L"咏唱" : L"蓄力", entry.cast)
            : std::wstring(L"瞬发");
        Right(window, textRight, second, std::format(L"{} / 再动 {} AT", cast, entry.recovery), teal, font);
    } else {
        Right(window, textRight, second, L"使用药品或料理时触发", teal, font);
    }

    const auto nonempty = [](const auto& line) { return !line.empty(); };
    const int count = static_cast<int>(std::ranges::count_if(description.effects, nonempty)
        + std::ranges::count_if(description.notes, nonempty));
    const int height = bottom - 1 - body;
    const int pitch = std::min(large ? 27 : 16, height / std::max(1, count));
    int y = body + (height - fontHeight - pitch * (count - 1)) / 2;
    const auto paragraph = [&](const auto& lines, int color) {
        for (const auto& line : lines) {
            if (line.empty()) continue;
            Text(window, textLeft, y, line, color, textRight + 1, font);
            y += pitch;
        }
    };
    paragraph(description.effects, ink);
    paragraph(description.notes, brown);

    const int inner = right - left - 2;
    constexpr std::uint32_t edge = 0xFF947647u;
    Fill(window, left + 1, top + 1, inner, headerPitch - 1, 0xFF407476u);
    Fill(window, left + 1, top + 1 + headerPitch, inner, headerPitch - 1, 0xFFEBD8B6u);
    Fill(window, left + 1, body, inner, height, 0xFFF8E8C9u);
    Fill(window, left, top, right - left, bottom - top, edge);
    static_cast<void>(render::ClearTextQueueTail_456D50(3));
}

// 以原生技能行的无字区域补高，边框始终按原图的像素宽度绘制。
inline void RowFace(const WindowInstance& window, int y, int image)
{
    const int x = window.x + 14 + 103;
    const auto band = [&](int offset, std::int16_t sourceY, std::int16_t height) {
        const int center = window.y + y + 8 + offset;
        Strip(x,       center, image,   0, 172, height, sourceY);
        Strip(x + 172, center, image, 184,  12, height, sourceY);
        Strip(x + 184, center, image, 184,  23, height, sourceY);
    };
    constexpr int extra = RowHeight - NativeRowHeight;
    band(0, 0, 8);
    band(8, 3, extra);
    band(8 + extra, 8, 8);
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
        const auto name = EntryName(row);
        const int y = RowTop + i * RowHeight;
        const int textY = y + (RowHeight - 12) / 2;
        const bool unlocked = guide.rank >= row.minimumRank;
        const int image = 0x3B5B7 + (i == current ? (i == hover ? 2 : 1) : 0);
        static_cast<void>(render::ClearTextQueueTail_456D50(3));
        const int color = i == current ? 0xFB : unlocked ? 0 : 7;
        Text(window, 21, textY, name, color, 98);
        Right(window, 137, textY, row.tech ? std::format(L"{} CP", row.cp) : L"被动", color);
        Right(window, 215, textY, unlocked ? L"已解锁" : std::format(L"第{}阶解锁", row.minimumRank), color);
        RowFace(window, y, image);
    }

    const auto& entry = guide.rows[current];
    DrawDetails(window, entry, guide.rank >= entry.minimumRank, RowTop + count * RowHeight + 2);
}

} // namespace cg::ui::detail::professionGuide

#pragma once

#include "WindowRuntimeState.hpp"
#include "cg/platform/LegacyMouse.hpp"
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

inline constexpr int TabLeft = 16, TabTop = 25, TabWidth = 80, TabHeight = 20, TabPitch = 84;
inline constexpr int RowTop = 46, RowHeight = 21, NativeRowHeight = 16;

inline void Fill(const WindowInstance& window, int left, int top, int width, int height, std::uint32_t color)
{
    render::DrawRectangle(static_cast<std::int16_t>(window.x + left), static_cast<std::int16_t>(window.y + top),
        static_cast<std::int16_t>(width), static_cast<std::int16_t>(height), 223, color);
}

// 取原版 64×20 的金色和绿色按钮。只重复无字中段，保留原始四角与边沿。
inline void TabFace(const WindowInstance& window, int x, int image, bool hovered, bool down)
{
    constexpr int cap = 9, repeat = 18;
    const int origin = window.x + x + 32, center = window.y + TabTop + 10;
    // 同一层逆序绘制。浅色高光、按住时的内阴影都限制在原生按钮内沿。
    if (hovered || down) {
        Fill(window, x + 2, TabTop + 2, TabWidth - 4, TabHeight - 4, down ? 0x1F4D3317u : 0x51FFF8DCu);
        if (down) Fill(window, x + 2, TabTop + 2, TabWidth - 4, 1, 0x806B461Bu);
    }
    Strip(origin, center, image, 0, cap, TabHeight);
    for (int offset = cap; offset < TabWidth - cap; offset += repeat) {
        const auto size = static_cast<std::int16_t>(std::min(repeat, TabWidth - cap - offset));
        Strip(origin + offset, center, image, 23, size, TabHeight);
    }
    Strip(origin + TabWidth - cap, center, image, 64 - cap, cap, TabHeight);
}

inline void DrawTabs(const WindowInstance& window, bool profession, int hovered, std::wstring_view counter)
{
    static_cast<void>(render::ClearTextQueueTail_456D50(3));
    Right(window, 213, 12, counter, 127);
    const bool held = (platform::ReadSessionMouseHeldButtons(*window.ownerSession) & platform::LegacyMouseButton_Left) != 0;
    for (int i = 0; i < 2; ++i) {
        const int x = TabLeft + TabPitch * i;
        const bool selected = (i == 1) == profession;
        const bool pressed = hovered == i && held;
        const std::wstring_view label = i ? L"职业战技" : L"技能一览";
        Text(window, x + (TabWidth - render::TextMeasure(label, 12)) / 2 + int(pressed),
            TabTop + (TabHeight - 12) / 2 + int(pressed), label, 0xFB);
        if (selected) {
            for (const int dx : {9, TabWidth - 10}) {
                const auto ink = i ? 0xFF365624u : 0xFF754412u;
                Fill(window, x + dx - 2, TabTop + 10, 5, 1, ink);
                Fill(window, x + dx - 1, TabTop + 9, 3, 3, ink);
                Fill(window, x + dx, TabTop + 8, 1, 5, ink);
            }
        }
        TabFace(window, x, i ? 244165 : 244164, hovered == i, pressed || (selected && hovered != i));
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
    if (entry.tech == tactical::kInterruptGuideTech) return L"普攻距离";
    if (tactical::IsSelfCenteredCraft(entry.tech)) return L"自身";
    if (entry.tech == tactical::kHomeHymnTech) return std::format(L"倒地友军{}格", entry.range);
    if (entry.span < 0) return L"八方向";
    const auto* aim = entry.aim == tactical::Aim::Enemy ? L"敌方" : entry.aim == tactical::Aim::Ground ? L"地点" : L"友方";
    return std::format(L"{}{}格", aim, entry.range);
}

inline std::wstring Scope(const tactical::ProfessionGuideEntry& entry)
{
    if (entry.tech == tactical::kEarlyWarningTech) return L"预告区";
    if (entry.tech == tactical::kReliefBladeTech) return L"周围八格";
    if (entry.tech == tactical::kLanceWallTech) return L"上下左右";
    if (!entry.tech && entry.span) return L"十字";
    if (entry.span < 0) return std::format(L"直线{}格", -entry.span);
    if (entry.span > 0) return std::format(L"直径{}格", entry.span);
    return entry.tech == tactical::kDualFormTech ? L"仅自身" : L"单体";
}

// 三项战技占 63px。下方两行展示条件和时序，效果与补充说明共用一个连续的正文区。
inline void DrawDetails(const WindowInstance& window, const tactical::ProfessionGuideEntry& entry, bool unlocked, int top)
{
    constexpr int left = 14, right = 221, bottom = 246;
    constexpr int textLeft = left + 7, textRight = right - 6;
    constexpr int ink = 0xFB, brown = 0x8C, teal = 0x93;
    const int body = top + 35;
    static const Description interrupt{{L"攻击正在吟唱魔法的敌人。", L"命中时打断受击者的吟唱。"},
        {L"未命中也消耗 CP，不击退。"}};
    static const Description missing{{L"暂无详细效果说明。"}, {}};
    const auto* description = entry.tech == tactical::kInterruptGuideTech ? &interrupt : Lookup(entry);
    if (!description) description = &missing;

    static_cast<void>(render::ClearTextQueueTail_456D50(3));
    const auto requirement = std::format(L"第{}阶 {}", entry.minimumRank, entry.tech ? Weapon(entry.weapon) : L"职业特性");
    auto target = entry.tech == tactical::kDualFormTech ? Scope(entry) : Target(entry) + L" · " + Scope(entry);
    if (render::TextMeasure(requirement, 12) + render::TextMeasure(target, 12) + 6 > textRight - textLeft)
        std::erase(target, L' ');
    Text(window, textLeft, top + 3, requirement);
    Right(window, textRight, top + 3, target);
    const auto mode = !entry.tech ? (unlocked ? L"自动生效" : L"解锁后生效") : entry.move ? L"可先接近" : L"原地施放";
    Text(window, textLeft, top + 20, mode, brown);
    if (entry.tech) {
        const auto cast = entry.cast ? std::format(L"蓄力 {}", entry.cast) : std::wstring(L"瞬发");
        Right(window, textRight, top + 20, std::format(L"{} / 再动 {} AT", cast, entry.recovery), teal);
    } else {
        Right(window, textRight, top + 20, L"使用药品或料理时触发", teal);
    }

    const auto nonempty = [](const auto& line) { return !line.empty(); };
    const int count = static_cast<int>(std::ranges::count_if(description->effects, nonempty)
        + std::ranges::count_if(description->notes, nonempty));
    const int height = bottom - 1 - body;
    const int pitch = std::min(16, height / std::max(1, count));
    int y = body + (height - 12 - pitch * (count - 1)) / 2;
    const auto paragraph = [&](const auto& lines, int color) {
        for (const auto& line : lines) {
            if (line.empty()) continue;
            Text(window, textLeft, y, line, color, textRight + 1);
            y += pitch;
        }
    };
    paragraph(description->effects, ink);
    paragraph(description->notes, brown);

    constexpr int inner = right - left - 2;
    constexpr std::uint32_t edge = 0xFF947647u;
    Fill(window, left + 1, top + 1, inner, 16, 0xFF407476u);
    Fill(window, left + 1, top + 18, inner, 16, 0xFFEBD8B6u);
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
        const auto name = row.tech == tactical::kInterruptGuideTech ? std::wstring_view(L"破咏击") : row.tech ? tactical::JobCraftName(row.tech)
            : std::wstring_view(row.span ? L"群体施药" : L"远程施药");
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

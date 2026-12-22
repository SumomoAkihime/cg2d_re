#pragma once

#include "WindowRuntimeState.hpp"
#include "cg/ui/WindowRuntime.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/tactical/TacticalProtocol.hpp"
#include "cg/render/PngImage.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/render/Font.hpp"

#include <array>
#include <cmath>
#include <format>
#include <optional>
#include <span>
#include <string>

namespace cg::ui::detail {

struct CombatAttributeValue {
    std::wstring_view name;
    std::optional<int> value;
};

inline std::wstring AttributeNumber(const std::optional<int>& value,int width) {
    if(!value)return L"—";
    auto result=std::to_wstring(*value);
    if(render::Font::measure(result,12,static_cast<int>(result.size()))<=width)return result;
    const auto absolute=std::abs(static_cast<double>(*value));
    const double scale=absolute>=1000000000.0?1000000000.0:absolute>=1000000.0?1000000.0:1000.0;
    const auto suffix=scale==1000000000.0?L"G":scale==1000000.0?L"M":L"k";
    result=std::format(L"{:.1f}{}",*value/scale,suffix);
    if(render::Font::measure(result,12,static_cast<int>(result.size()))>width)
        result=std::format(L"{:.0f}{}",*value/scale,suffix);
    return result;
}

inline std::wstring CombatAttributesText(std::span<const CombatAttributeValue> values) {
    std::wstring result;
    for(const auto& entry:values) {
        if(!result.empty())result+=L"\n";
        result+=entry.name;
        result+=entry.value?L" "+std::to_wstring(*entry.value):L" —（等待服务器同步）";
    }
    return result;
}

// 原状态窗使用 3 号文字队列、12 号字体、0 号颜色；数字以原列末端对齐。
inline void DrawAttributeNumber(int right, int y, int width, std::optional<int> value) {
    const auto text = AttributeNumber(value, width);
    const int pixels = render::Font::measure(text, 12, static_cast<int>(text.size()));
    const std::array<std::int32_t, 4> clip{right - width, y, right + 1, y + 14};
    render::DrawText2_456670(static_cast<std::int16_t>(right - pixels), static_cast<std::int16_t>(y),
        3, 12, 0, text, 0, &clip);
}

inline void DrawCombatNumbers(std::span<const CombatAttributeValue> values,
    int right, int y, int columnStep, int rowStep) {
    for (std::size_t index = 0; index < values.size(); ++index) {
        DrawAttributeNumber(right + static_cast<int>(index % 2) * columnStep,
            y + static_cast<int>(index / 2) * rowStep, 34, values[index].value);
    }
}

// 人物与宠物共用原生 12 号字。深色面板上的浅米色标签、白色数字和原有两列对齐。
inline void DrawCombatDistances(session::ClientSession& session, int subject,
    int x, int y, int step, int valueOffset) {
    const auto& distances = session.TacticalProtocol().statusResistances.distances;
    if (subject < 0 || static_cast<std::size_t>(subject) >= distances.size()) return;
    const auto& current = distances[static_cast<std::size_t>(subject)];
    if (!current) return; // 旧服务器无距离字段，不能用客户端武器类型猜算。
    const auto draw = [&](int left, std::wstring_view label, int number) {
        render::DrawText2_456670(static_cast<std::int16_t>(left), static_cast<std::int16_t>(y),
            3, 12, 100, label, 0, nullptr);
        DrawAttributeNumber(left + valueOffset, y, 16, number);
    };
    draw(x, L"移动", current->movement);
    draw(x + step, L"射程", current->range);
}
// 战斗明细已经列出这些数值，不再把整段说明交给战场的黑底提示层。
inline bool ShowAttributeHint(const WindowInstance& window, std::int32_t state) {
    return (state & MouseFlag_Hover) != 0 && !WindowRuntime_UsesTacticalHud(*window.ownerSession);
}

inline std::int32_t CombatDistanceHover(WindowInstance& window, ElementId, std::int32_t state) {
    if (ShowAttributeHint(window, state) && window.ownerSession->TacticalProtocol().statusResistances.distances[0])
        window.ownerSession->UiFrame().hoverText = L"移动：一次行动最多可走的格数。\n射程：普通攻击能直接触及的格数，不含移动。";
    return 0;
}

inline bool StatusResistanceKnown(const tactical::ProtocolState::StatusResistanceState& state,
    std::size_t subject,std::size_t index) {
    if(subject>=state.subjects.size() || !state.subjects[subject])return false;
    if(index==tactical::kInstantDeathResistance)return state.instantDeathKnown[subject];
    if(index==tactical::kAttributeDownResistance)return state.attributeDownKnown[subject];
    return index<tactical::kAilmentResistanceCount;
}

inline std::wstring StatusResistancesText(session::ClientSession& session,int subject) {
    std::wstring result=L"抗性数值按百分比计，100 表示免疫。";
    if(subject<0 || subject>=6)return result;
    const auto& state=session.TacticalProtocol().statusResistances;
    const auto slot=static_cast<std::size_t>(subject);
    for(std::size_t index=0;index<tactical::kStatusResistanceCount;++index) {
        const auto name=index==tactical::kInstantDeathResistance?L"即死抗性":
            index==tactical::kAttributeDownResistance?L"属性降低抗性":tactical::kAilmentNames[index];
        result+=L"\n";
        result+=name;
        result+=StatusResistanceKnown(state,slot,index)?L" "+std::to_wstring((*state.subjects[slot])[index])+L"%":
            L" —（等待服务器同步）";
    }
    return result;
}

inline void DrawResistanceNumbers(session::ClientSession& session, int subject,
    int right, int y, int columnStep, int rowStep, int width) {
    (void)tactical::RequestStatusResistances(session);
    const auto& state = session.TacticalProtocol().statusResistances;
    const auto slot = static_cast<std::size_t>(subject);
    static_assert(tactical::kStatusResistanceCount == 10);
    for (std::size_t index = 0; index < tactical::kStatusResistanceCount; ++index) {
        std::optional<int> number;
        if (StatusResistanceKnown(state, slot, index)) number = (*state.subjects[slot])[index];
        DrawAttributeNumber(right + static_cast<int>(index % 2) * columnStep,
            y + static_cast<int>(index / 2) * rowStep, width, number);
    }
}

} // namespace cg::ui::detail

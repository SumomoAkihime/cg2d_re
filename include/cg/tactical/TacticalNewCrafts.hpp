#pragma once

#include <array>
#include <string_view>

namespace cg::tactical {

// 仅描述选取和演出。射程、等级、CP、时序及命中结果由本场服务端下发。
enum class CraftAim { Enemy, Ally, Self, Pet, Ground };
enum class CraftPattern { Circle, Square, Row, Wings, Charge, Pierce };
enum class CraftStep { None, Side, Back, Free, Follow };
struct NewCraftProfile {
    std::wstring_view name;
    CraftAim aim;
    CraftPattern pattern;
    int span, targets;
    CraftStep step = CraftStep::None;
    bool landing = false;
};
inline constexpr int kFirstNewCraft = 97100;
inline constexpr int kPurifyTech = 97143;
inline constexpr std::array<NewCraftProfile, 44> kNewCrafts{{
    {L"回风斩", CraftAim::Enemy, CraftPattern::Row, 3, 3, CraftStep::Side}, // 97100
    {L"震地跃斩", CraftAim::Ground, CraftPattern::Circle, 7, 4, CraftStep::None, true}, // 97101
    {L"破阵冲锋", CraftAim::Ground, CraftPattern::Charge, 5, 3, CraftStep::None, true}, // 97102
    {L"扇羽射击", CraftAim::Enemy, CraftPattern::Wings, 5, 3}, // 97103
    {L"跃阵号令", CraftAim::Ground, CraftPattern::Square, 3, 2, CraftStep::None, true}, // 97104
    {L"晨光涟漪", CraftAim::Ally, CraftPattern::Circle, 5, 2}, // 97105
    {L"星火迸裂", CraftAim::Ground, CraftPattern::Circle, 5, 3}, // 97106
    {L"蚀心雾", CraftAim::Enemy, CraftPattern::Circle, 5, 3}, // 97107
    {L"协猎哨", CraftAim::Pet, CraftPattern::Square, 3, 3}, // 97108
    {L"绊索飞刃", CraftAim::Enemy, CraftPattern::Row, 3, 2, CraftStep::Back}, // 97109
    {L"旋身腿", CraftAim::Self, CraftPattern::Square, 3, 3, CraftStep::Free}, // 97110
    {L"掠影双刺", CraftAim::Ground, CraftPattern::Square, 3, 2, CraftStep::None, true}, // 97111
    {L"圣盾推进", CraftAim::Ground, CraftPattern::Square, 3, 2, CraftStep::None, true}, // 97112
    {L"暮影回斩", CraftAim::Enemy, CraftPattern::Circle, 5, 3, CraftStep::Back}, // 97113
    {L"照明弹", CraftAim::Ground, CraftPattern::Circle, 5, 3}, // 97114
    {L"拂袖移形", CraftAim::Self, CraftPattern::Square, 3, 2, CraftStep::Free}, // 97115
    {L"安神药雾", CraftAim::Ground, CraftPattern::Circle, 5, 2}, // 97116
    {L"震爆弹", CraftAim::Ground, CraftPattern::Circle, 5, 4}, // 97117
    {L"试锋横切", CraftAim::Enemy, CraftPattern::Row, 3, 2, CraftStep::Side}, // 97118
    {L"开坯重敲", CraftAim::Enemy, CraftPattern::Circle, 5, 2}, // 97119
    {L"贯炉刺", CraftAim::Ground, CraftPattern::Pierce, 4, 2}, // 97120
    {L"试弦散矢", CraftAim::Enemy, CraftPattern::Row, 3, 2}, // 97121
    {L"鸣杖回响", CraftAim::Ground, CraftPattern::Circle, 5, 2}, // 97122
    {L"弧刃试投", CraftAim::Enemy, CraftPattern::Row, 5, 3}, // 97123
    {L"双刃穿线", CraftAim::Enemy, CraftPattern::Circle, 5, 2, CraftStep::Back}, // 97124
    {L"震盔", CraftAim::Self, CraftPattern::Square, 3, 2}, // 97125
    {L"毡帽扬尘", CraftAim::Ground, CraftPattern::Circle, 5, 2}, // 97126
    {L"铁肩开路", CraftAim::Enemy, CraftPattern::Row, 3, 2, CraftStep::Follow}, // 97127
    {L"缠线", CraftAim::Enemy, CraftPattern::Circle, 5, 2}, // 97128
    {L"护纹震荡", CraftAim::Ally, CraftPattern::Circle, 5, 2}, // 97129
    {L"钉靴践踏", CraftAim::Ground, CraftPattern::Square, 3, 2, CraftStep::None, true}, // 97130
    {L"轻步回踢", CraftAim::Self, CraftPattern::Square, 3, 2, CraftStep::Free}, // 97131
    {L"盾沿扫击", CraftAim::Enemy, CraftPattern::Row, 3, 2}, // 97132
    {L"胡椒飞撒", CraftAim::Ground, CraftPattern::Circle, 5, 2}, // 97133
    {L"苦草烟", CraftAim::Ground, CraftPattern::Circle, 5, 2}, // 97134
    {L"拆刃击", CraftAim::Enemy, CraftPattern::Circle, 5, 2}, // 97135
    {L"铆钉迸射", CraftAim::Enemy, CraftPattern::Circle, 5, 2}, // 97136
    {L"弱点指示", CraftAim::Enemy, CraftPattern::Circle, 5, 2}, // 97137
    {L"碎印", CraftAim::Ground, CraftPattern::Circle, 5, 2}, // 97138
    {L"伐木横抡", CraftAim::Enemy, CraftPattern::Row, 3, 3}, // 97139
    {L"猎索", CraftAim::Enemy, CraftPattern::Circle, 5, 2, CraftStep::Back}, // 97140
    {L"碎岩扬尘", CraftAim::Ground, CraftPattern::Circle, 5, 3}, // 97141
    {L"织网", CraftAim::Ground, CraftPattern::Circle, 5, 3}, // 97142
    {L"净化", CraftAim::Ally, CraftPattern::Circle, 5, 10}, // 97143（王宫前为单体）
}};

inline constexpr bool IsNewCraft(int tech) {
    return tech >= kFirstNewCraft && tech < kFirstNewCraft + static_cast<int>(kNewCrafts.size());
}
inline constexpr const NewCraftProfile& NewCraft(int tech) {
    return kNewCrafts[static_cast<std::size_t>(tech-kFirstNewCraft)];
}
inline constexpr bool HasCraftStep(int tech) {
    return IsNewCraft(tech) && NewCraft(tech).step != CraftStep::None;
}
inline constexpr bool NewCraftMagic(int tech) {
    switch (tech) {
    case 97105: case 97106: case 97107: case 97116: case 97122: case 97129: case 97134: case 97138: return true;
    default: return false;
    }
}
inline constexpr bool NewCraftCharged(int tech) { return tech == 97106 || tech == 97117; }
inline constexpr int CraftTargetLimit(int tech, int level) {
    return NewCraft(tech).targets + ((tech == 97102 || tech == 97105 || tech == 97106 || tech == 97133) && level >= 3 ? 1 : 0);
}
inline constexpr int CraftStepRange(int tech, int level) {
    return level >= 3 && (tech == 97100 || tech == 97109 || tech == 97115 ||
        tech == 97124 || tech == 97131) ? 2 : 1;
}
} // namespace cg::tactical

#pragma once

#include "battle_base.hpp"

#include <string_view>

namespace cg::yobi::detail {

// E02–E08：cgmsv.yml 的 EffectHook 图号配置；匹配只使用原始 techId。
enum class SkillEffectKind {
    SpiracleShot, BlastWave, Magic, Heal, Recovery, StatusRecover, Revive,
    Bow, Knife, Boomerang, Casting, Count,
};

// 按会话及完整动画图号查询服务端挂点。
bool ReadServerAnimeAnchor(const YobiAction& action, std::int16_t& x, std::int16_t& y) noexcept;

// E01：仅 BattleActor 载荷拥有元数据，控制器／场景不可按旧偏移访问。
BattleSkillMeta* GetBattleSkillMeta(YobiAction* action);
void CaptureBattleSkillMeta(session::ClientSession& session, std::int32_t techId, std::int32_t skillId);
void BindBattleSkillMeta(session::ClientSession& session, YobiAction* action);
std::int32_t ResolveSkillEffectImage(
    YobiAction* source, SkillEffectKind kind, std::int32_t originalImage);
std::int32_t ResolveSkillCastingImage(YobiAction* source, std::int32_t originalImage);
// 配置或资源不可用时保留原生变身过渡图号。
std::int32_t ResolveRebirthTransitionImage(
    const YobiAction& actor, std::int32_t formAnimeNo, bool entering, std::int32_t originalImage) noexcept;

} // namespace cg::yobi::detail

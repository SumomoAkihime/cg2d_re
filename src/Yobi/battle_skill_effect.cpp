#include "battle_skill_effect.hpp"
#include "battle_message.hpp"
#include "cg/core/m_log.hpp"
#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/session/ClientSession.hpp"
#include "../world/BattleState.hpp"

#include <array>
#include <optional>
#include <vector>
#include <yaml-cpp/yaml.h>

namespace cg::yobi::detail {

struct SkillEffectImage {
    std::int32_t skillId; // 原配置保留字段；原生特效实际按 techId 首匹配。
    std::int32_t techId;
    std::int32_t imageNo;
    std::optional<std::int32_t> castingAnime;
};

struct BattleSkillEffectsData {
    BattleSkillMeta context {}; // E01：新的SKL替换，主角色进入动作队列时绑定。
    bool contextActive = false;
    std::array<std::vector<SkillEffectImage>, static_cast<std::size_t>(SkillEffectKind::Count)> images;
};

BattleSkillMeta* GetBattleSkillMeta(YobiAction* const action)
{
    return action && action->payloadKind == YobiPayloadKind::BattleActor
        && action->payload.battleActor ? &action->payload.battleActor->skillMeta : nullptr;
}

void CaptureBattleSkillMeta(
    session::ClientSession& session, const std::int32_t techId, const std::int32_t skillId)
{
    auto& effects = *session.Yobi().battleEffects.data;
    effects.context = {techId, skillId};
    effects.contextActive = true;
}

void BindBattleSkillMeta(session::ClientSession& session, YobiAction* const action)
{
    auto& effects = *session.Yobi().battleEffects.data;
    if (!effects.contextActive) return;
    auto* const meta = GetBattleSkillMeta(action);
    if (!meta) return;
    for (std::size_t slot = 0; slot < 20; ++slot) {
        if (action->ownerSession->WorldScene().battle.allEntries[slot] != action) continue;
        if (action->payload.battleActor->castSkill103C == action->ownerSession->WorldScene().battle.mSkill) {
            *meta = effects.context;
        }
        return;
    }
}

} // namespace cg::yobi::detail

namespace cg::yobi {

BattleEffectsRuntimeState::BattleEffectsRuntimeState()
    : data(std::make_unique<detail::BattleSkillEffectsData>())
{
}

BattleEffectsRuntimeState::~BattleEffectsRuntimeState() = default;

static YAML::Node gEffectHook;

void SetBattleEffectConfiguration(const YAML::Node& config)
{
    gEffectHook.reset();
    if (!config.IsDefined() || config.IsNull()) return;
    if (!config.IsMap()) {
        m_log_iw(L"cgmsv.yml 的 EffectHook 必须是映射，使用原版特效。\n");
        return;
    }
    gEffectHook.reset(YAML::Clone(config));
}

void InitializeBattleEffects(session::ClientSession& session)
{
    auto& effects = *session.Yobi().battleEffects.data;
    effects.context = {};
    effects.contextActive = false;
    for (auto& entries : effects.images) entries.clear();
    const auto& root = gEffectHook;
    if (!root.IsMap()) return;
    try {
        constexpr std::array<const char*, 10> names{
            "SpiracleShot", "BlastWave", "MagicEffect", "HealEffect", "RecoveryEffect",
            "StatusRecoverEffect", "ReviveEffect", "Bow", "Knife", "Boomerang",
        };
        for (std::size_t index = 0; index < names.size(); ++index) {
            const YAML::Node parent = index < 7 ? root : root["RangeHit"];
            if (!parent) continue;
            const YAML::Node section = parent[names[index]];
            if (!section) continue;
            const YAML::Node effectNodes = section["Effects"];
            if (!effectNodes || !effectNodes.IsSequence()) continue;
            for (const auto& effect : effectNodes) {
                const bool graphic = index == 7 || index == 8;
                const auto skillId = effect["SkillId"].as<std::int32_t>();
                const auto techId = effect["TechId"].as<std::int32_t>();
                const auto imageNo = effect[graphic ? "GraphicNo" : "AnimeNo"].as<std::int32_t>();
                std::optional<std::int32_t> casting;
                if (index >= 3 && index <= 6 && effect["CastingAnime"]) {
                    casting = effect["CastingAnime"].as<std::int32_t>();
                }
                effects.images[index].push_back({skillId, techId, imageNo, casting});
            }
        }
    } catch (const YAML::Exception& error) {
        static_cast<void>(error); // m_log 关闭时仍保留同一异常处理路径。
        m_log_iw(L"cgmsv.yml 的 EffectHook 读取失败：%hs\n", error.what());
    }
}

void ShutdownBattleEffects(session::ClientSession& session)
{
    auto& effects = *session.Yobi().battleEffects.data;
    effects.context = {};
    effects.contextActive = false;
    for (auto& entries : effects.images) entries.clear();
}

} // namespace cg::yobi

namespace cg::yobi::detail {

std::int32_t ResolveSkillEffectImage(
    YobiAction* const source, const SkillEffectKind kind, const std::int32_t originalImage)
{
    const auto* const meta = GetBattleSkillMeta(source);
    if (!meta) return originalImage;
    const std::int32_t tech = meta->techId;
    switch (kind) {
    case SkillEffectKind::Magic: if (tech < 1900 || tech > 3199) return originalImage; break;
    case SkillEffectKind::Heal: if (tech < 6100 || tech > 6399) return originalImage; break;
    case SkillEffectKind::Recovery: if (tech < 6400 || tech > 6699) return originalImage; break;
    case SkillEffectKind::StatusRecover: if (tech < 6700 || tech > 6799) return originalImage; break;
    case SkillEffectKind::Revive: if (tech < 6800 || tech > 6899) return originalImage; break;
    default: break;
    }
    m_log_iw(L"[SkillEffect] kind=%d image=%d skillId=%d techId=%d\n",
        static_cast<int>(kind), originalImage, meta->skillId, tech);
    for (const auto& effect : source->ownerSession->Yobi().battleEffects.data->images[static_cast<std::size_t>(kind)]) {
        if (effect.techId == tech) return effect.imageNo;
    }
    return originalImage;
}

std::int32_t ResolveSkillCastingImage(YobiAction* const source, const std::int32_t originalImage)
{
    const auto* const meta = GetBattleSkillMeta(source);
    if (!meta || meta->techId < 6100 || meta->techId > 6899) return originalImage;
    const auto kind = meta->techId <= 6399 ? SkillEffectKind::Heal
        : meta->techId <= 6699 ? SkillEffectKind::Recovery
        : meta->techId <= 6799 ? SkillEffectKind::StatusRecover : SkillEffectKind::Revive;
    m_log_iw(L"[SkillEffect] casting image=%d skillId=%d techId=%d\n",
        originalImage, meta->skillId, meta->techId);
    for (const auto& effect : source->ownerSession->Yobi().battleEffects.data->images[static_cast<std::size_t>(kind)]) {
        if (effect.techId == meta->techId) return effect.castingAnime.value_or(originalImage);
    }
    return originalImage;
}

} // namespace cg::yobi::detail

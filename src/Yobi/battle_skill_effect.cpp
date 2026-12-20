#include "battle_skill_effect.hpp"
#include "battle_message.hpp"
#include "cg/core/m_log.hpp"
#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/resource/AnimationRuntime.hpp"
#include "../resource/AnimationRuntimeState.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <new>
#include <optional>
#include <unordered_map>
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
    std::array<std::unordered_map<std::int32_t, std::int32_t>, static_cast<std::size_t>(SkillEffectKind::Count)> serverImages;
    std::unordered_map<std::int32_t, std::array<std::int16_t, 2>> anchors;
    std::unordered_map<std::int32_t, std::array<std::int32_t, 2>> rebirthTransitions;
};

static constexpr std::array<std::string_view, static_cast<std::size_t>(SkillEffectKind::Count)> kImagePacketHeads{
    "spiracleShot", "blastWave", "magicEffect", "healEffect", "recoveryEffect", "statusRecoverEffect",
    "reviveEffect", "rangeHit.bow", "rangeHit.knife", "rangeHit.boomerang", "castingAnime"
};

static void ResetServerConfig(BattleSkillEffectsData& effects)
{
    for (auto& entries : effects.serverImages) entries.clear();
    effects.anchors.clear();
    effects.rebirthTransitions.clear();
}

template<class T>
static bool ReadDecimal(const std::string_view text, T& number) noexcept
{
    if (text.empty()) return false;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), number);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}

template<class Map, class Update>
static void ApplyServerRows(Map& current, std::string_view body, const Update update)
{
    if (body == "-") {
        current.clear();
        return;
    }
    auto next = current;
    for (;;) {
        const auto separator = body.find(';');
        auto row = body.substr(0, separator);
        std::array<std::int32_t, 3> fields {};
        for (std::size_t i = 0; i < fields.size(); ++i) {
            const auto comma = row.find(',');
            const bool last = i + 1 == fields.size();
            if ((comma == row.npos) != last || !ReadDecimal(row.substr(0, comma), fields[i])) return;
            if (!last) row.remove_prefix(comma + 1);
        }
        if (!update(next, fields)) return;
        if (separator == body.npos) break;
        body.remove_prefix(separator + 1);
    }
    current.swap(next);
}

bool ReadServerAnimeAnchor(const YobiAction& action, std::int16_t& x, std::int16_t& y) noexcept
{
    if (!action.ownerSession || action.imageNo < 100000) return false;
    const auto& anchors = action.ownerSession->Yobi().battleEffects.data->anchors;
    const auto anchor = anchors.find(action.imageNo);
    if (anchor == anchors.end()) return false;
    x = anchor->second[0];
    y = anchor->second[1];
    return true;
}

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

void InitializeBattleEffects(session::ClientSession& session, const bool newConnection)
{
    auto& effects = *session.Yobi().battleEffects.data;
    effects.context = {};
    effects.contextActive = false;
    detail::ResetServerConfig(effects);
    if (newConnection) return;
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
    detail::ResetServerConfig(effects);
    for (auto& entries : effects.images) entries.clear();
}

bool HandleVisualConfigPacket(session::ClientSession& session, const std::string_view head, const char* const payload)
{
    auto& effects = *session.Yobi().battleEffects.data;
    const std::string_view body = payload ? payload : "";
    try {
        if (head == "rebirthEffect") {
            detail::ApplyServerRows(effects.rebirthTransitions, body, [](auto& table, const auto& fields) {
                if (fields[0] < 100000 || fields[1] < 100000 || fields[2] < 100000) return false;
                table[fields[0]] = {fields[1], fields[2]};
                return true;
            });
        } else if (head == "animeAnchor") {
            detail::ApplyServerRows(effects.anchors, body, [](auto& table, const auto& fields) {
                using Limit = std::numeric_limits<std::int16_t>;
                if (fields[0] < 100000 || fields[1] < Limit::min() || fields[1] > Limit::max()
                    || fields[2] < Limit::min() || fields[2] > Limit::max()) return false;
                table[fields[0]] = {static_cast<std::int16_t>(fields[1]), static_cast<std::int16_t>(fields[2])};
                return true;
            });
        } else {
            const auto found = std::find(detail::kImagePacketHeads.begin(), detail::kImagePacketHeads.end(), head);
            if (found == detail::kImagePacketHeads.end()) return false;
            const auto index = static_cast<std::size_t>(found - detail::kImagePacketHeads.begin());
            detail::ApplyServerRows(effects.serverImages[index], body, [](auto& table, const auto& fields) {
                if (fields[0] < 0 || fields[1] < 0 || fields[2] < 0) return false;
                table[fields[1]] = fields[2];
                return true;
            });
        }
    } catch (const std::bad_alloc&) {
        m_log_iw(L"[BattleEffect] Could not allocate server configuration");
    }
    return true;
}

} // namespace cg::yobi

namespace cg::yobi::detail {

std::int32_t ResolveSkillEffectImage(
    YobiAction* const source, const SkillEffectKind kind, const std::int32_t originalImage)
{
    const auto* const meta = GetBattleSkillMeta(source);
    if (!meta || !source->ownerSession || kind >= SkillEffectKind::Count) return originalImage;
    const std::int32_t tech = meta->techId;
    switch (kind) {
    case SkillEffectKind::Magic: if (tech < 1900 || tech > 3199) return originalImage; break;
    case SkillEffectKind::Heal: if (tech < 6100 || tech > 6399) return originalImage; break;
    case SkillEffectKind::Recovery: if (tech < 6400 || tech > 6699) return originalImage; break;
    case SkillEffectKind::StatusRecover: if (tech < 6700 || tech > 6799) return originalImage; break;
    case SkillEffectKind::Revive: if (tech < 6800 || tech > 6899) return originalImage; break;
    case SkillEffectKind::Casting: if (tech < 6100 || tech > 6899) return originalImage; break;
    default: break;
    }
    const auto& effects = *source->ownerSession->Yobi().battleEffects.data;
    const auto& overrides = effects.serverImages[static_cast<std::size_t>(kind)];
    const auto server = overrides.find(tech);
    if (server != overrides.end()) return server->second;
    const auto localKind = kind == SkillEffectKind::Casting
        ? (tech <= 6399 ? SkillEffectKind::Heal : tech <= 6699 ? SkillEffectKind::Recovery
            : tech <= 6799 ? SkillEffectKind::StatusRecover : SkillEffectKind::Revive)
        : kind;
    m_log_iw(L"[SkillEffect] kind=%d image=%d skillId=%d techId=%d\n",
        static_cast<int>(kind), originalImage, meta->skillId, tech);
    for (const auto& effect : effects.images[static_cast<std::size_t>(localKind)]) {
        if (effect.techId == tech) return kind == SkillEffectKind::Casting
            ? effect.castingAnime.value_or(originalImage) : effect.imageNo;
    }
    return originalImage;
}

std::int32_t ResolveSkillCastingImage(YobiAction* const source, const std::int32_t originalImage)
{
    return ResolveSkillEffectImage(source, SkillEffectKind::Casting, originalImage);
}

std::int32_t ResolveRebirthTransitionImage(const YobiAction& actor, const std::int32_t formAnimeNo,
    const bool entering, const std::int32_t originalImage) noexcept
{
    if (!actor.ownerSession) return originalImage;
    const auto& transitions = actor.ownerSession->Yobi().battleEffects.data->rebirthTransitions;
    const auto transition = transitions.find(formAnimeNo);
    if (transition == transitions.end()) return originalImage;
    const auto image = transition->second[entering ? 0 : 1];
    if (image == originalImage || image < 100000) return originalImage;
    using namespace resource::animation;
    if (!gAnimateRecords9A4A58 || gAnimateCount9A4A60 <= 0) return originalImage;
    const auto index = GetIndex_45B400(static_cast<std::uint32_t>(image - 100000));
    if (index < 0 || index >= gAnimateCount9A4A60) return originalImage;
    const auto& record = gAnimateRecords9A4A58[index];
    if (record.count == 0) return originalImage;
    if (!record.actionList && (record.fileIndex < 0
        || static_cast<std::size_t>(record.fileIndex) >= resource::animation::detail::gAnimateFiles9A3A20.size()
        || !resource::animation::detail::gAnimateFiles9A3A20[record.fileIndex])) return originalImage;
    if (!AnimeLoadAction_45B760(index)) return originalImage;
    for (std::uint16_t i = 0; i < record.count; ++i) {
        const auto& action = record.actionList[i];
        if (action.direction == YobiDirection_UpLeft && action.action == CharacterAnimation_Stand)
            return action.frameCount && action.frames ? image : originalImage;
    }
    return originalImage;
}

} // namespace cg::yobi::detail

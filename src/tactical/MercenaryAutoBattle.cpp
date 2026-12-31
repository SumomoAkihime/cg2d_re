#include "cg/tactical/MercenaryAutoBattle.hpp"
#include "cg/tactical/TacticalLink.hpp"

#include <algorithm>
#include <tuple>

namespace cg::tactical {
namespace {

constexpr double kUnusable = -1000000.0;

bool SameChoice(const ActionChoice& left, const ActionChoice& right)
{
    return left.kind == right.kind && left.tech == right.tech
        && left.key == right.key && left.bagPage == right.bagPage;
}

bool SafeChoice(ActionChoice choice, const Unit& actor)
{
    switch (choice.kind) {
    case Kind::Attack: case Kind::Move: case Kind::Defend: case Kind::Interrupt:
        return true;
    case Kind::Skill:
        for (const auto& skill : actor.skills) {
            if (skill.tech != choice.tech || !skill.eligible) continue;
            // These skills consume money or deliberately sacrifice the actor.
            return skill.command != kGoldAttackCommand && skill.command != kSelfDestructCommand
                && skill.command != kSacrificeCommand;
        }
        return false;
    default:
        return false;
    }
}

bool OrdinaryJobCraft(int tech)
{
    switch (tech) {
    case kGaleSlashTech: case kBladeStormTech: case kArrowRainTech:
    case kRallyOrderTech: case kPinArrowTech: case kMarchOrderTech:
    case kOathGuardTech: case kArmorBreakTech: case kMountainCleaverTech:
    case kMountainPalmTech: case kSmokeVeilTech: case kQuickPrayerTech:
    case kShadowBindTech: case kLanceWallTech: case kPiercingFistTech:
    case kPincerStrikeTech: case kReliefBladeTech: case kHomeHymnTech:
    case kLeafWardTech: case kNeutralOrbTech: case kResonanceTech:
    case kInsightTech: case kEarlyWarningTech: case kRadiantVerdictTech:
        return true;
    default: return false;
    }
}

bool Healing(const Skill& skill)
{
    return skill.command == 45 || skill.command == 60 || skill.tech == kQuickPrayerTech;
}

bool SmartSkillAllowed(const Skill& skill, bool allowSpecial)
{
    if (allowSpecial) return true;
    // These actions can consume unusual resources, alter identity or position,
    // or have effects beyond ordinary damage, healing and support.
    return !skill.usesCp && !skill.cpKnown && skill.cp <= 0 && skill.cpOwner < 0
        && (!IsJobCraftTech(skill.tech) || OrdinaryJobCraft(skill.tech)) && !IsResourceAttack(skill.command)
        && !IsResourceAttackTech(skill.tech) && !IsCopyTech(skill.tech)
        && !IsDanceTech(skill.tech) && !IsAttributeDance(skill.command)
        && skill.command != kStealCommand && skill.command != kSummonCommand
        && skill.command != kUltimateAttackCommand && skill.tech != kBloodOathTech
        && skill.tech != kReturnOriginTech && skill.tech != kSacredSwapTech
        && (skill.aim != Aim::Automatic || skill.recipients == Recipients::Self ||
            (skill.recipients == Recipients::Ally && (Healing(skill) || TargetsFallenAlly(skill))));
}

const Skill* SkillFor(const Unit& actor, ActionChoice choice)
{
    if (choice.kind != Kind::Skill) return nullptr;
    for (const auto& skill : actor.skills) if (skill.tech == choice.tech) return &skill;
    return nullptr;
}

bool SpecialGuard(const Skill& skill)
{
    // 圣盾系是防御姿态，单独学会它不代表这只宠物是辅助型。
    return skill.tech >= 800 && skill.tech <= 850 && skill.aim == Aim::Automatic
        && skill.recipients == Recipients::Self;
}

bool Cleansing(const Skill& skill)
{
    // Native command 49 is Cleanse; do not infer effects from localized names.
    return skill.command == 49 || skill.tech == kPurifyTech || IsPurifySpell(skill.tech);
}

bool HasStatus(const Unit& unit, int kind)
{
    return std::ranges::any_of(unit.effects, [kind](const StatusEffect& effect) {
        return effect.kind == kind && effect.turns != 0;
    });
}

double ElementMultiplier(const Unit& target, int school)
{
    // A received-but-unrevealed table must not influence automatic decisions.
    if (!target.showRates || !target.elementRates || school < 1 || school > 7) return 1;
    return (*target.elementRates)[static_cast<std::size_t>(school - 1)] / 100.0;
}

double StatusBenefit(const Snapshot& state, const Skill& skill, const Unit& target,
    int identity, int base, int turns)
{
    if (!state.statusV2 || identity < 0 || identity >= static_cast<int>(kStatusResistanceCount)) return 0;
    const bool hard = identity == 1 || identity == 2 || identity == 4 || identity == 5;
    const int ward = hard ? 0 : identity == 3 ? 1 : identity == 6 ? 3 : identity == 7 ? 4 : -1;
    if ((ward >= 0 && (target.mechanicWard || target.statusWards[ward]))
        || ((hard || identity == 3) && (HasStatus(target, 0) || HasStatus(target, 2)
            || HasStatus(target, 13) || HasStatus(target, 14) || target.skipTurns > 0))
        || ((skill.magic || NewCraftMagic(skill.tech)) && HasStatus(target, 10))) return 0;
    int resistance = 0;
    if (target.statusResistances && (identity < 8 || (identity == 8 && target.instantDeathResistanceKnown)
        || (identity == 9 && target.attributeDownResistanceKnown)))
        resistance = std::clamp((*target.statusResistances)[identity], 0, 100);
    if (target.statusBoss) turns = std::min(turns, identity == 0 ? 3 : identity == 9 ? 2 : 1);
    if (turns <= 0) return 0;
    constexpr std::array<int, 8> kinds{12, 13, 14, 16, 0, 2, 1, 11};
    // Poison can replace a weaker tick; other lasting ailments add little
    // benefit when an equal or longer instance is already running.
    double remaining = 1;
    if (identity < 8) for (const auto& effect : target.effects) {
        if (effect.kind == kinds[identity] && effect.turns >= turns)
            remaining = identity == 0 ? 0.25 : 0;
    }
    const double impact = identity == 8 ? 150 : hard ? 85 : identity == 3 ? 65
        : identity == 6 || identity == 7 ? 55 : identity == 0 ? 35 : 28;
    return impact * std::clamp(base, 0, 100) * (100 - resistance) / 10000.0
        * (1 + 0.25 * (std::min(turns, 4) - 1)) * remaining;
}

double HpFraction(const Unit& unit)
{
    return unit.maxHp > 0 ? std::clamp(static_cast<double>(unit.hp) / unit.maxHp, 0.0, 1.0) : 1.0;
}

bool Below(const Unit& unit, int percent)
{
    return unit.maxHp > 0 && static_cast<std::int64_t>(unit.hp) * 100
        < static_cast<std::int64_t>(unit.maxHp) * std::clamp(percent, 0, 100);
}

bool Casting(const Snapshot& state, int id)
{
    return std::any_of(state.casts.begin(), state.casts.end(),
        [id](const Cast& cast) { return cast.unit == id; });
}

bool ConditionTriggered(const Snapshot& state, const Unit& actor, MercenaryAutoCondition condition, int hpPercent)
{
    if (condition == MercenaryAutoCondition::Always) return true;
    if (condition == MercenaryAutoCondition::SelfHpBelow) return Below(actor, hpPercent);
    for (const auto& unit : state.units) {
        const bool ally = unit.enemy == actor.enemy;
        if (condition == MercenaryAutoCondition::AllyHpBelow && ally
            && EligibleRecipient(unit, false) && Below(unit, hpPercent)) return true;
        if (condition == MercenaryAutoCondition::AllyFallen && ally
            && EligibleRecipient(unit, true)) return true;
        if (condition == MercenaryAutoCondition::EnemyCasting && !ally
            && EligibleRecipient(unit, false) && Casting(state, unit.id)) return true;
    }
    return false;
}

bool Triggered(const Snapshot& state, const Unit& actor, const MercenaryAutoRule& rule)
{
    return ConditionTriggered(state, actor, rule.condition, rule.hpPercent)
        && ConditionTriggered(state, actor, rule.additionalCondition, rule.additionalHpPercent);
}

MercenaryAutoRole InferRole(const Unit& actor, MercenaryAutoRole hint)
{
    if (hint != MercenaryAutoRole::Auto) return hint;
    if (IsBattleCharacter(actor)) {
        // arcaneFamily IDs and aliases from professionCraftGrants /
        // professionCraftFamily in tactical_profession_crafts.inc. Pets infer
        // their role from their own skills.
        switch (actor.mercenaryJob) {
        case 60: return MercenaryAutoRole::Healer;
        case 70: return MercenaryAutoRole::Caster;
        case 40: case 120: return MercenaryAutoRole::Ranged;
        case 50: case 80: case 130: case 410: case 420: return MercenaryAutoRole::Support;
        case 10: case 20: case 30: case 140: case 150: case 160: case 170: case 180:
            return MercenaryAutoRole::Frontline;
        default: break;
        }
    }
    int healing = 0, support = 0, magic = 0, physical = 0;
    for (const auto& skill : actor.skills) {
        if (!skill.eligible || SpecialGuard(skill)) continue;
        if (Healing(skill) || TargetsFallenAlly(skill)) ++healing;
        else if (skill.recipients == Recipients::Ally || skill.recipients == Recipients::Self) ++support;
        else if (skill.magic || skill.prepare == Preparation::Magic) ++magic;
        else ++physical;
    }
    if (healing && healing >= magic && healing >= physical) return MercenaryAutoRole::Healer;
    if (magic > physical || (magic && actor.combatAttributes && actor.intel
        && actor.combatAttributes->magicAttack > actor.intel->attack)) return MercenaryAutoRole::Caster;
    if (support > physical && support > magic) return MercenaryAutoRole::Support;
    const bool ranged = actor.speciesMove >= 0 ? actor.speciesProjectile : actor.range > 1;
    return ranged ? MercenaryAutoRole::Ranged : MercenaryAutoRole::Frontline;
}

double Threat(const Snapshot& state, const Unit& actor, int cell)
{
    double result = 0;
    for (const auto& enemy : state.units) {
        if (enemy.enemy == actor.enemy || enemy.speciesPassive || !EligibleRecipient(enemy, false)) continue;
        const int distance = FootprintDistance(cell, actor.size, enemy.cell, enemy.size);
        const int movement = enemy.speciesMove >= 0 ? enemy.speciesMove
            : enemy.intel ? std::max(0, enemy.intel->movement) : 2;
        const double power = enemy.intel && actor.maxHp > 0
            ? std::clamp(4.0 * enemy.intel->attack / actor.maxHp, 0.5, 2.0) : 1.0;
        if (distance <= std::max(1, enemy.range)) result += power;
        else if (distance <= std::max(1, enemy.range) + movement) result += 0.3 * power;
    }
    return result;
}

bool HasEffect(const Unit& unit, int tech)
{
    const auto same = [tech](const StatusEffect& effect) {
        return effect.turns != 0 && effect.sourceTech > 0
            && (effect.sourceTech == tech || (!IsJobCraftTech(tech) && effect.sourceTech / 100 == tech / 100));
    };
    return std::any_of(unit.effects.begin(), unit.effects.end(), same)
        || std::any_of(unit.arcaneEffects.begin(), unit.arcaneEffects.end(), same);
}

double ResourcePenalty(const Snapshot& state, const Unit& actor, const Skill* skill,
    const MercenaryAutoConfig& config, bool urgent)
{
    if (!skill) return 0;
    const Prediction* prediction = nullptr;
    if (state.preview) for (const auto& value : state.preview->skills)
        if (value.tech == skill->tech) { prediction = &value; break; }
    const bool free = prediction ? prediction->free : skill->free;
    if (free) return 0;
    const bool cp = prediction ? prediction->cpKnown || prediction->cp > 0 || prediction->cpOwner >= 0
        : skill->cpKnown || skill->cp > 0 || skill->cpOwner >= 0;
    const int amount = std::max(0, prediction ? (cp ? prediction->cp : prediction->mp) : (cp ? skill->cp : skill->mp));
    const int payerId = prediction ? prediction->cpOwner : skill->cpOwner;
    const Unit* payer = cp && payerId >= 0 ? FindUnit(state, payerId) : &actor;
    const int available = payer ? (cp ? payer->cp : payer->mp) : 0;
    const int remaining = available - amount;
    const bool belowReserve = cp ? remaining < std::max(0, config.reserveCp)
        : 100LL * remaining < static_cast<std::int64_t>(actor.maxMp) * std::clamp(config.reserveMpPercent, 0, 100);
    double penalty = static_cast<double>(amount) * 16 / std::max(1, available);
    if (belowReserve) penalty += urgent ? 8 : 38;
    if (skill->cast > 0) penalty += 4 + (Below(actor, 30) ? 15 : 0);
    return penalty;
}

bool EarlierHeal(const Snapshot& state, const Skill* skill, const Unit& recipient)
{
    if (!skill || !Healing(*skill) || Below(recipient, 35)) return false;
    // Compare only when the new action's release is known. A delayed heal
    // should never suppress an immediate heal.
    std::optional<std::uint64_t> release;
    if (skill->cast == 0) release = state.now;
    else if (state.preview) {
        const auto& skills = state.preview->skills;
        const auto found = std::ranges::find(skills, skill->tech, &Prediction::tech);
        if (found != skills.end()) release = found->timing.releaseAt;
    }
    if (!release) return false;
    for (const auto& cast : state.casts) {
        const auto* caster = FindUnit(state, cast.unit);
        if (!caster || caster->enemy || (cast.command != 45 && cast.command != 60 && cast.tech != kQuickPrayerTech)
            || cast.releaseAt < state.now || cast.releaseAt > *release) continue;
        if (cast.target == recipient.id || cast.area.shape == Shape::All) return true;
        if (cast.aim == Aim::Ground && cast.cell >= 0
            && (TacticalAreaCells(cast.area, caster->cell, cast.cell, kBoardWidth,
                cast.direction, cast.radius) & Footprint(recipient)).any()) return true;
    }
    return false;
}

class Decision {
public:
    Decision(const Snapshot& state, const Unit& actor, const MercenaryAutoConfig& config,
        const MercenaryAutoHooks& hooks)
        : state_(state), actor_(actor), config_(config), hooks_(hooks), role_(InferRole(actor, config.role))
    {
        for (const auto& cast : state.casts) {
            if (const auto* caster = FindUnit(state, cast.unit); caster && caster->enemy)
                warning_ |= cast.warningCells;
        }
    }

    std::vector<MercenaryAutoCandidate> Candidates(ActionChoice choice) const
    {
        if (!SafeChoice(choice, actor_)) return {};
        auto values = hooks_.candidates(choice);
        std::erase_if(values, [&](const auto& value) { return !SameChoice(choice, value.action.choice); });
        return values;
    }

    std::optional<MercenaryAutoAction> Choose(ActionChoice choice, MercenaryAutoTarget policy,
        const MercenaryAutoRule* rule = nullptr)
    {
        std::optional<MercenaryAutoAction> best;
        double score = kUnusable;
        for (const auto& candidate : Candidates(choice)) {
            if (!RuleTarget(candidate, rule)) continue;
            Consider(candidate, Score(candidate, policy, rule != nullptr), best, score);
        }
        return best;
    }

    std::optional<MercenaryAutoAction> Smart(bool attackOnly = false)
    {
        std::optional<MercenaryAutoAction> best;
        double score = 0;
        const auto add = [&](ActionChoice choice) {
            for (const auto& candidate : Candidates(choice))
                Consider(candidate, Score(candidate, config_.target), best, score);
        };
        add({Kind::Attack});
        if (!attackOnly) {
            add({Kind::Interrupt});
            for (const auto& skill : actor_.skills) {
                if (!SmartSkillAllowed(skill, config_.allowSpecialSkills)) continue;
                if (skill.tech == kDualFormTech) { add({Kind::Skill, skill.tech, 1}); add({Kind::Skill, skill.tech, 2}); }
                else add({Kind::Skill, skill.tech});
            }
        }
        add({Kind::Move});
        if (best) return best;
        return Choose({Kind::Defend}, MercenaryAutoTarget::Smart);
    }

private:
    const Snapshot& state_;
    const Unit& actor_;
    const MercenaryAutoConfig& config_;
    const MercenaryAutoHooks& hooks_;
    MercenaryAutoRole role_;
    std::bitset<kBoardCells> warning_;
    mutable std::array<double, kBoardCells> threatByCell_{};
    mutable std::bitset<kBoardCells> threatKnown_;

    double ActorThreat(int cell) const
    {
        if (cell < 0 || cell >= kBoardCells) return 0;
        if (!threatKnown_.test(cell)) {
            threatByCell_[cell] = Threat(state_, actor_, cell);
            threatKnown_.set(cell);
        }
        return threatByCell_[cell];
    }

    bool Warned(int cell) const
    {
        return cell >= 0 && cell < kBoardCells && (warning_ & Footprint(cell, actor_.size)).any();
    }

    static void Consider(const MercenaryAutoCandidate& candidate, double value,
        std::optional<MercenaryAutoAction>& best, double& score)
    {
        const auto key = [](const MercenaryAutoAction& action) {
            return std::tuple{action.choice.kind, action.choice.tech, action.choice.key, action.target};
        };
        if (value <= kUnusable || (value < score) || (value == score && (!best || key(*best) <= key(candidate.action)))) return;
        score = value;
        best = candidate.action;
    }

    bool Affects(const MercenaryAutoCandidate& candidate, const Unit& unit) const
    {
        return unit.id >= 0 && unit.id < kBattleSlots
            && (candidate.affected.test(unit.id) || (candidate.affected.none() && candidate.action.target == unit.id
                && candidate.action.choice.kind != Kind::Move
                && (!SkillFor(actor_, candidate.action.choice) || SkillFor(actor_, candidate.action.choice)->aim != Aim::Ground)));
    }

    bool RuleTarget(const MercenaryAutoCandidate& candidate, const MercenaryAutoRule* rule) const
    {
        if (!rule) return true;
        const auto* skill = SkillFor(actor_, candidate.action.choice);
        // Revival already selects fallen recipients. A living ally's HP can
        // gate that rule without making the living ally the revival target.
        if (!skill || TargetsFallenAlly(*skill) || !Healing(*skill)) return true;
        auto condition = rule->condition;
        int hpPercent = rule->hpPercent;
        // A primary recipient condition keeps priority. When both conditions
        // set an ally HP threshold, the heal must cover someone below both.
        if (condition == MercenaryAutoCondition::AllyHpBelow && rule->additionalCondition == condition) {
            hpPercent = std::min(hpPercent, rule->additionalHpPercent);
        } else if (condition == MercenaryAutoCondition::Always || condition == MercenaryAutoCondition::EnemyCasting ||
            (condition == MercenaryAutoCondition::AllyFallen && (rule->additionalCondition == MercenaryAutoCondition::SelfHpBelow ||
                rule->additionalCondition == MercenaryAutoCondition::AllyHpBelow))) {
            condition = rule->additionalCondition;
            hpPercent = rule->additionalHpPercent;
        }
        if (condition == MercenaryAutoCondition::SelfHpBelow) return Affects(candidate, actor_);
        if (condition == MercenaryAutoCondition::AllyFallen) return false;
        if (condition != MercenaryAutoCondition::AllyHpBelow) return true;
        for (const auto& ally : state_.units) {
            if (ally.enemy != actor_.enemy || !Affects(candidate, ally)) continue;
            if (EligibleRecipient(ally, false) && Below(ally, hpPercent)) return true;
        }
        return false;
    }

    double TargetPreference(const Unit& target, MercenaryAutoTarget policy) const
    {
        const int distance = FootprintDistance(actor_.cell, actor_.size, target.cell, target.size);
        switch (policy) {
        case MercenaryAutoTarget::LowestHp: return (1 - HpFraction(target)) * 75;
        case MercenaryAutoTarget::Nearest: return 35.0 / std::max(1, distance);
        case MercenaryAutoTarget::LowestDefense: return target.intel ? 50.0 / (1 + std::max(0, target.intel->defense) / 50.0) : 0;
        case MercenaryAutoTarget::Caster: return Casting(state_, target.id) ? 55 : 0;
        default: return (1 - HpFraction(target)) * 16 + (Casting(state_, target.id) ? 8 : 0);
        }
    }

    double Movement(const MercenaryAutoCandidate& candidate, bool considerWarning) const
    {
        const int cell = candidate.action.target;
        if (cell < 0 || cell >= kBoardCells || cell == actor_.cell) return kUnusable;
        int before = kBoardCells, after = kBoardCells;
        for (const auto& enemy : state_.units) {
            if (enemy.enemy == actor_.enemy || !EligibleRecipient(enemy, false)) continue;
            before = std::min(before, FootprintDistance(actor_.cell, actor_.size, enemy.cell, enemy.size));
            after = std::min(after, FootprintDistance(cell, actor_.size, enemy.cell, enemy.size));
        }
        if (before == kBoardCells) return kUnusable;
        const double threatBefore = ActorThreat(actor_.cell);
        const double threatAfter = ActorThreat(cell);
        if (considerWarning && Warned(cell)) return kUnusable;
        if (considerWarning && Warned(actor_.cell))
            return 70 + std::min(15.0, (threatBefore - threatAfter) * 5);
        const bool fragile = role_ == MercenaryAutoRole::Caster || role_ == MercenaryAutoRole::Healer
            || role_ == MercenaryAutoRole::Ranged || Below(actor_, 30);
        if (fragile && threatBefore > threatAfter && before <= std::max(2, actor_.range))
            return 12 + std::min(18.0, (threatBefore - threatAfter) * 8);
        if (after >= before) return kUnusable;
        return 12 + std::min(18, (before - after) * 4) - (fragile ? threatAfter * 5 : threatAfter);
    }

    double Score(const MercenaryAutoCandidate& candidate, MercenaryAutoTarget policy, bool explicitRule = false) const
    {
        const auto choice = candidate.action.choice;
        if (choice.kind == Kind::Defend) return 1;
        if (choice.kind == Kind::Move) return policy == MercenaryAutoTarget::Self ? kUnusable : Movement(candidate, !explicitRule);
        const auto* skill = SkillFor(actor_, choice);
        const Unit* target = skill && (skill->aim == Aim::Ground || skill->aim == Aim::Automatic)
            ? nullptr : FindUnit(state_, candidate.action.target);
        if (policy == MercenaryAutoTarget::Self && !Affects(candidate, actor_)) return kUnusable;
        if (choice.kind == Kind::Interrupt)
            return target && Casting(state_, target->id) && (!state_.statusV2 || !target->mechanicWard) ? 135 : kUnusable;
        if (!explicitRule && skill && SpecialGuard(*skill)) {
            const auto danger = ActorThreat(actor_.cell);
            if (danger == 0 || !Below(actor_, 45)) return kUnusable;
            return (Below(actor_, 25) ? 80.0 : 32.0) - ResourcePenalty(state_, actor_, skill, config_, true);
        }
        const bool healing = skill && Healing(*skill);
        const bool revive = skill && TargetsFallenAlly(*skill);
        const bool cleanse = skill && Cleansing(*skill);
        const bool mixedCraft = skill && IsNewCraft(skill->tech) && !cleanse;
        const bool statusOnly = state_.statusV2 && skill && skill->statusIdentity >= 0
            && (skill->command == 48 || skill->command == 4090);
        const bool support = skill && !healing && !revive && !cleanse
            && (skill->recipients == Recipients::Ally || skill->recipients == Recipients::Self
                || skill->tech == kEarlyWarningTech);
        double value = 0;
        bool urgent = false;
        int useful = 0;
        for (const auto& unit : state_.units) {
            if (!Affects(candidate, unit)) continue;
            const bool ally = unit.enemy == actor_.enemy;
            if (revive && ally && EligibleRecipient(unit, true)) {
                value += 165 + (IsBattleCharacter(unit) ? 20 : 0); ++useful; urgent = true;
            } else if (healing && ally && EligibleRecipient(unit, false) && HpFraction(unit) < (explicitRule ? 1.0 : 0.85)) {
                if (!explicitRule && EarlierHeal(state_, skill, unit)) continue;
                value += (1 - HpFraction(unit)) * 115;
                if (Below(unit, 35)) { value += 85; urgent = true; }
                if (role_ == MercenaryAutoRole::Healer) value += 35;
                ++useful;
            } else if (cleanse && ally && (state_.statusV2 ? CanCleanse(unit)
                : EligibleRecipient(unit, false) && unit.ailments)) {
                value += 75 + (state_.statusV2 ? std::min(unit.cleanseCount, 5) * 8 : 0);
                if ((unit.ailments & 0x36U) || HasStatus(unit, 0) || HasStatus(unit, 2)
                    || unit.skipTurns > 0 || unit.tauntSource >= 0) { value += 30; urgent = true; }
                if (state_.statusV2 && unit.poisonTick > 0 && unit.hp <= 2LL * unit.poisonTick) {
                    value += 70; urgent = true;
                }
                ++useful;
            } else if ((support || mixedCraft) && ally && EligibleRecipient(unit, false) && !HasEffect(unit, skill->tech)) {
                if (skill->tech == kOathGuardTech && unit.oathGuard >= 0) continue;
                if (skill->tech == kLanceWallTech && unit.lanceCharges > 0) continue;
                if (skill->command == kGuardCommand && (actor_.hp <= unit.hp
                    || !Below(unit, 50) || (actor_.stance && actor_.stance->command == kGuardCommand
                        && actor_.stance->target == unit.id))) continue;
                if (unit.stance && unit.stance->command == skill->command) continue;
                const double danger = Threat(state_, unit, unit.cell);
                value += 8 + std::min(22.0, danger * 10) + (Below(unit, 45) ? 20 : 0);
                if (role_ == MercenaryAutoRole::Support) value += 24;
                if (skill->tech == kMarchOrderTech && unit.marchReady) value += 25;
                if (skill->tech == kEarlyWarningTech) value += 50;
                ++useful;
            } else if (!healing && !revive && (!support || mixedCraft) && !cleanse && !ally && EligibleRecipient(unit, false)) {
                double status = skill ? StatusBenefit(state_, *skill, unit,
                    skill->statusIdentity, skill->statusChance, skill->statusTurns) : 0;
                if (skill && skill->tech == 96069) status += StatusBenefit(state_, *skill, unit, 9, 100, 2);
                // New craft status previews describe the first struck enemy,
                // not every enemy in the native damage footprint.
                if (mixedCraft && unit.id != candidate.primary) status = 0;
                if (statusOnly) {
                    if (!explicitRule && HasEffect(unit, skill->tech)) status *= 0.2;
                    if (status <= 0 && !explicitRule) continue;
                    value += status + TargetPreference(unit, policy);
                    ++useful;
                    continue;
                }
                const int school = candidate.hitSchool >= 0 ? candidate.hitSchool
                    : skill ? skill->hitSchool : actor_.attackSchool;
                const bool magicDamage = skill && (skill->magic || NewCraftMagic(skill->tech)
                    || skill->tech == kNeutralOrbTech || skill->tech == kResonanceTech);
                if (magicDamage && HasStatus(unit, 10)) {
                    if (explicitRule) ++useful;
                    continue;
                }
                const double multiplier = ElementMultiplier(unit, school);
                // Immune hits have no damage benefit, and absorption is harmful.
                // Explicit rules and Repeat still retain their legal intent.
                if (multiplier <= 0) {
                    if (mixedCraft) status = 0; // Career procs require actual HP loss.
                    value += multiplier < 0 ? -100 * (1 - multiplier) : 0;
                    value += status;
                    if (status > 0 || explicitRule || multiplier < 0) ++useful;
                    continue;
                }
                double damage = 43 + TargetPreference(unit, policy);
                // Low HP is a finishing opportunity, without estimating damage.
                if (HpFraction(unit) <= 0.25) damage += 24 * (1 - HpFraction(unit));
                if (!explicitRule && skill && HpFraction(unit) <= 0.25 && !skill->free) {
                    // Prefer a cheaper action when both can reach a weakened target.
                    const double cost = skill->cpKnown || skill->usesCp ? skill->cp * 2.0 : skill->mp;
                    damage -= std::clamp(cost, 0.0, 20.0);
                }
                if (role_ == MercenaryAutoRole::Ranged && candidate.originCell == actor_.cell) damage += 8;
                if (skill && role_ == MercenaryAutoRole::Frontline && !skill->magic) damage += 9;
                if (skill && skill->tech == kInsightTech && unit.insightTurns > 0) damage -= 40;
                if (skill && HasEffect(unit, skill->tech)) damage -= 25;
                if (skill && skill->tech == kSoulReturnTech) damage += (1 - HpFraction(actor_)) * 55;
                if (!(unit.showRates && unit.elementRates) && school >= 1 && school <= 4
                    && unit.insightTurns > 0 && (unit.affinityMask & (1 << (school - 1)))) damage += 25;
                if (skill && (skill->magic || skill->prepare == Preparation::Magic)) {
                    if (role_ == MercenaryAutoRole::Caster) damage += 15;
                    if (unit.combatAttributes) damage += 15.0 / (1 + std::max(0, unit.combatAttributes->magicDefense) / 100.0);
                } else if (unit.intel) damage += 15.0 / (1 + std::max(0, unit.intel->defense) / 100.0);
                if (skill && unit.statusResistances && unit.attributeDownResistanceKnown
                    && (skill->tech == kShadowBindTech || skill->tech == kInsightTech || skill->tech == kArmorBreakTech))
                    damage -= std::clamp((*unit.statusResistances)[kAttributeDownResistance], 0, 100) * 0.25;
                value += damage * multiplier + status;
                ++useful;
            }
        }
        if (!useful) return kUnusable;
        if (target) value += TargetPreference(*target, policy) * 0.25;
        if (skill) value += std::clamp(skill->level, 0, 10) * 1.5;
        else value += 5;
        value -= ResourcePenalty(state_, actor_, skill, config_, urgent);
        if (skill && skill->tech == kBloodOathTech) value -= Below(actor_, 50) ? 65 : 12;
        if (skill && skill->tech == kDualFormTech) {
            const bool defensive = Below(actor_, 40) || ActorThreat(actor_.cell) > 1.5;
            if ((choice.key == 2) != defensive) value -= 45;
        }
        const int origin = candidate.originCell >= 0 ? candidate.originCell : actor_.cell;
        if (!explicitRule && origin != actor_.cell) {
            if (Warned(origin)) return kUnusable;
            if (Warned(actor_.cell)) value += 70;
        }
        if (origin != actor_.cell && role_ != MercenaryAutoRole::Frontline)
            value -= std::max(0.0, ActorThreat(origin) - ActorThreat(actor_.cell)) * 8;
        return value;
    }
};

bool CanChooseAction(const Snapshot& state, const Unit& actor, const MercenaryAutoConfig& config,
    const MercenaryAutoHooks& hooks)
{
    if (config.mode == MercenaryAutoMode::Manual || !hooks.candidates ||
        state.inputPending || state.opening || state.leftBattle || actor.id != state.active ||
        actor.enemy || actor.owner != state.owner || !EligibleRecipient(actor, false) ||
        actor.cell < 0 || actor.cell >= kBoardCells) return false;
    if (IsBattleCharacter(actor)) return true;
    const auto* master = FindUnit(state, PetMaster(actor));
    return master && IsBattleCharacter(*master) && master->owner == actor.owner;
}

std::optional<MercenaryAutoAction> ChooseFallback(Decision& decision, MercenaryAutoFallback fallback)
{
    switch (fallback) {
    case MercenaryAutoFallback::Smart: return decision.Smart();
    case MercenaryAutoFallback::Attack: return decision.Smart(true);
    case MercenaryAutoFallback::Defend: return decision.Choose({Kind::Defend}, MercenaryAutoTarget::Smart);
    case MercenaryAutoFallback::Manual: return std::nullopt;
    }
    return std::nullopt;
}
} // namespace

std::optional<MercenaryAutoAction> ChooseMercenaryAction(const Snapshot& state,
    const Unit& actor, const MercenaryAutoConfig& config,
    const std::optional<MercenaryAutoPrevious>& previous, const MercenaryAutoHooks& hooks)
{
    if (!CanChooseAction(state, actor, config, hooks)) return std::nullopt;
    Decision decision(state, actor, config, hooks);
    if (config.mode == MercenaryAutoMode::Smart) return decision.Smart();
    if (config.mode == MercenaryAutoMode::Custom) {
        for (const auto& rule : config.rules)
            if (Triggered(state, actor, rule))
                if (auto action = decision.Choose(rule.choice, rule.target, &rule)) return action;
    } else if (config.mode == MercenaryAutoMode::Repeat && previous && previous->actor == actor.id) {
        // Re-enumeration revalidates resources and the same native unit ID/cell.
        for (const auto& candidate : decision.Candidates(previous->action.choice))
            if (candidate.action.target == previous->action.target) return candidate.action;
    }
    return ChooseFallback(decision, config.fallback);
}

std::optional<MercenaryAutoAction> ChooseMercenaryMpFallback(const Snapshot& state,
    const Unit& actor, const MercenaryAutoConfig& config, const MercenaryAutoHooks& hooks)
{
    if (!CanChooseAction(state, actor, config, hooks)) return std::nullopt;
    Decision decision(state, actor, config, hooks);
    const auto fallback = config.mode == MercenaryAutoMode::Smart ? MercenaryAutoFallback::Attack : config.fallback;
    if (fallback == MercenaryAutoFallback::Attack) {
        if (auto attack = decision.Choose({Kind::Attack}, config.target)) return attack;
    }
    return ChooseFallback(decision, fallback);
}

std::optional<MercenaryAutoLink> ChooseMercenaryLink(const Snapshot& state, const Unit& actor, int target)
{
    const auto* enemy = FindUnit(state, target);
    if (state.inputPending || state.opening || state.leftBattle || actor.id != state.active || actor.enemy ||
        actor.owner != state.owner || !EligibleRecipient(actor, false) || !enemy || !enemy->enemy ||
        !EligibleRecipient(*enemy, false) || ElementMultiplier(*enemy, actor.attackSchool) <= 0) return std::nullopt;
    std::vector<int> companions;
    for (const auto& unit : state.units) {
        if (unit.id != actor.id && !unit.enemy && EligibleRecipient(unit, false) &&
            IsBattleCharacter(unit) == IsBattleCharacter(actor) &&
            ElementMultiplier(*enemy, unit.attackSchool) > 0) companions.push_back(unit.id);
    }
    std::ranges::sort(companions);
    std::optional<MercenaryAutoLink> best;
    std::vector<int> members{actor.id};
    const auto visit = [&](auto&& self) -> void {
        // Check includes independent cross-owner authorization, CP by execution
        // order, learned group size, rank, readiness and actual common cells.
        const auto evaluation = link::Check(state, members);
        if (!evaluation.Valid() || !evaluation.targets.test(target)) return;
        if (members.size() >= 2 && (!best || members.size() > best->members.size())) {
            const int cell = link::AimCell(actor, *enemy, evaluation.common, -1);
            if (cell >= 0) best = MercenaryAutoLink{members, target, cell};
        }
        if (members.size() == 4 || (best && best->members.size() == 4)) return;
        for (const int id : companions) {
            if (std::ranges::find(members, id) != members.end()) continue;
            members.push_back(id);
            self(self);
            members.pop_back();
            if (best && best->members.size() == 4) return;
        }
    };
    visit(visit);
    return best;
}

} // namespace cg::tactical

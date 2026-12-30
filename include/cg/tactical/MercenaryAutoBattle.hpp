#pragma once

#include "cg/tactical/TacticalBattleControls.hpp"

#include <bitset>
#include <functional>
#include <optional>
#include <vector>

namespace cg::tactical {

enum class MercenaryAutoMode { Manual, Custom, Smart, Repeat };
enum class MercenaryAutoRole { Auto, Frontline, Ranged, Caster, Healer, Support };
enum class MercenaryAutoTarget { Smart, LowestHp, Nearest, LowestDefense, Caster, Self };
enum class MercenaryAutoFallback { Smart, Attack, Defend, Manual };
enum class MercenaryAutoCondition { Always, SelfHpBelow, AllyHpBelow, AllyFallen, EnemyCasting };

struct MercenaryAutoAction {
    ActionChoice choice;
    // Native command target: unit ID, ground cell, or -1 for automatic actions.
    int target = -1;
};

struct MercenaryAutoPrevious {
    // Always the actual acting unit, including a mercenary's pet separately.
    int actor = -1;
    MercenaryAutoAction action;
};

struct MercenaryAutoLink {
    // Actual battle unit IDs in native execution order; the actor is first.
    std::vector<int> members;
    int target = -1, cell = -1;
};

struct MercenaryAutoRule {
    ActionChoice choice;
    MercenaryAutoCondition condition = MercenaryAutoCondition::Always;
    int hpPercent = 50;
    MercenaryAutoTarget target = MercenaryAutoTarget::Smart;
    MercenaryAutoCondition additionalCondition = MercenaryAutoCondition::Always;
    int additionalHpPercent = 50;
    bool operator==(const MercenaryAutoRule&) const = default;
};

struct MercenaryAutoConfig {
    MercenaryAutoMode mode = MercenaryAutoMode::Manual;
    MercenaryAutoRole role = MercenaryAutoRole::Auto;
    // Ordered rules; the first condition with a legal candidate wins.
    std::vector<MercenaryAutoRule> rules;
    MercenaryAutoTarget target = MercenaryAutoTarget::Smart;
    MercenaryAutoFallback fallback = MercenaryAutoFallback::Attack;
    // Smart mode resource preference, not an additional native legality rule.
    int reserveMpPercent = 15;
    int reserveCp = 0;
    // Smart mode may consider unusual or resource-intensive skills when enabled.
    bool allowSpecialSkills = false;
    bool operator==(const MercenaryAutoConfig&) const = default;
};

struct MercenaryAutoCandidate {
    MercenaryAutoAction action;
    // Actual recipients from native highlight, including craft support recipients.
    std::bitset<kBattleSlots> affected;
    // Native predicted origin after any movement; -1 means unchanged.
    int originCell = -1;
    // Target-specific native prediction (currently Resonance); -1 uses the
    // skill's hitSchool or the actor's ordinary attackSchool, never menu school.
    int hitSchool = -1;
    // Native first damage recipient for skills whose ailment is first-hit only.
    int primary = -1;
};

struct MercenaryAutoHooks {
    // Required, side-effect-free oracle for this exact snapshot and actual actor.
    // Return only actions passing native availability, resources, target, range,
    // movement and forecast checks. Include all legal target choices. Returning
    // no candidates means unavailable. Never submit or mutate UI in this hook.
    std::function<std::vector<MercenaryAutoCandidate>(ActionChoice)> candidates;
};

// Pure selection only: no command submission, UI mutation or persistent history.
// Returns nullopt for manual mode, invalid actor, missing hooks, or no safe action.
// Caller remains responsible for ownership, current control identity and turn keys.
std::optional<MercenaryAutoAction> ChooseMercenaryAction(const Snapshot& state,
    const Unit& actor, const MercenaryAutoConfig& config,
    const std::optional<MercenaryAutoPrevious>& previous, const MercenaryAutoHooks& hooks);

// Called after a confirmed MP rejection. The caller supplies only candidates that need no MP.
std::optional<MercenaryAutoAction> ChooseMercenaryMpFallback(const Snapshot& state,
    const Unit& actor, const MercenaryAutoConfig& config, const MercenaryAutoHooks& hooks);

// Optional upgrade of an already selected ordinary attack, preserving its target.
// Uses only the live snapshot and native link eligibility/authorization checks.
std::optional<MercenaryAutoLink> ChooseMercenaryLink(const Snapshot& state,
    const Unit& actor, int target);

} // namespace cg::tactical

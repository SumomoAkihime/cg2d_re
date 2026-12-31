// Included inside cg::tactical. One roster and scheduler for the locally controlled side.
struct TacticalCustomLimits {
    int reserveMpPercent = 0, chase = 9, minAreaHits = 1, selfHealPercent = 0;
    bool approach = true, avoidWarning = false, allowCp = true, focus = false;
    bool boss = false, fallen = false, level = false;
    bool operator==(const TacticalCustomLimits&) const = default;
};

struct TacticalTeamSettings {
    bool boss = false, fallen = false, level = false, background = false;
    bool autoLink = false;
    bool operator==(const TacticalTeamSettings&) const = default;
};

struct MercenaryAutoState {
    struct Entry {
        std::wstring name;
        ControlIdentity owner;
        std::filesystem::path file, fallbackFile;
        int actor = -1;
        std::uint64_t identity = 0, legacyIdentity = 0;
        MercenaryAutoConfig saved, draft;
        TacticalCustomLimits savedLimits, draftLimits;
        bool awaitingBinding = false, storageDirty = false;
        int rule = 0, section = 0;
    };
    struct Submission {
        ControlIdentity owner;
        std::uint64_t wave;
        BattleSession::SubmittedAction action;
    };
    struct MpRetry {
        Submission failed;
        bool used = false;
    };
    std::array<Entry, kBattleSlots> members{};
    ui::WindowInstance window{};
    ControlIdentity controller;
    std::filesystem::path teamFile;
    TacticalTeamSettings savedTeam, draftTeam;
    std::optional<Submission> sent;
    std::optional<MpRetry> mpRetry;
    std::optional<MercenaryAutoPrevious> sentLinkAttack;
    std::optional<std::pair<MercenaryAutoConfig, TacticalCustomLimits>> clipboard;
    std::optional<Snapshot> field;
    std::wstring status;
    std::uint64_t wave = 0, modeEpoch = 0, lastUpdate = 0, sequence = 0, start = 0;
    std::uint64_t fieldRosterRevision = 0;
    std::vector<ControlIdentity> owners;
    int selected = 0, row = 1, dragX = 0, dragY = 0, picker = -1;
    bool open = false, dragging = false, seen = false, attempted = false, issuedAutomaticAction = false;
    bool manualTurn = false;
    bool teamPage = false, teamLoaded = false;
};

namespace {
using Automation = session::BattleAutomation;
using AutoMode = MercenaryAutoMode;
using AutoEntry = MercenaryAutoState::Entry;
namespace skin = ui::detail::mercenaryTacticsSkin;
constexpr int kTacticsWidth = 650, kTacticsHeight = 560;
constexpr std::array kModes{L"手动操作", L"自定义战斗", L"智能战斗", L"重复上回合"};
constexpr std::array kCustomSections{L"条件规则", L"技能限制", L"走位限制", L"自保设置"};
constexpr int kAutomaticChase = 9;
constexpr std::array kRoles{L"按职业与技能", L"近战先锋", L"远程输出", L"法术输出", L"治疗优先", L"辅助控制"};
constexpr std::array kTargets{L"智能选择", L"生命最低", L"距离最近", L"防御最低", L"施法目标", L"自己"};
constexpr std::array kFallbacks{L"智能判断", L"普攻或接近", L"防御", L"等待手动"};
constexpr std::array kConditions{L"始终", L"自身生命低于", L"队友生命低于", L"队友倒下", L"敌人正在施法"};

std::filesystem::path TacticsFolder(session::ClientSession& session)
{
    return PreferencePath(session, L"");
}

std::map<std::filesystem::path, Snapshot> fieldTacticsRosters;

bool LoadTeamTactics(MercenaryAutoState& data, session::ClientSession& session)
{
    const auto folder = TacticsFolder(session);
    if (folder.empty()) return false;
    data.teamFile = folder / L"BattleTacticsTeam.txt";
    std::ifstream in(data.teamFile);
    int version;
    TacticalTeamSettings settings;
    if (!(in >> version >> settings.boss >> settings.fallen >> settings.level >> settings.background) ||
        version < 1 || version > 2 || (version == 2 && !(in >> settings.autoLink)))
        return false;
    data.savedTeam = data.draftTeam = settings;
    return true;
}

bool StoreTeamTactics(const MercenaryAutoState& data)
{
    if (data.teamFile.empty()) return false;
    std::error_code error;
    std::filesystem::create_directories(data.teamFile.parent_path(), error);
    if (error) return false;
    auto tmp = data.teamFile;
    tmp += L".tmp";
    const auto& team = data.savedTeam;
    std::ofstream out(tmp, std::ios::trunc);
    out << 2 << ' ' << team.boss << ' ' << team.fallen << ' ' << team.level << ' ' << team.background
        << ' ' << team.autoLink << '\n';
    out.close();
    return out && MoveFileExW(tmp.c_str(), data.teamFile.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
}

void ReadTeamOrDefaults(MercenaryAutoState& data, session::ClientSession& session)
{
    if (data.teamLoaded) return;
    if (!LoadTeamTactics(data, session)) {
        for (const auto& entry : data.members) {
            if (entry.actor < 0) continue;
            data.savedTeam.boss |= entry.savedLimits.boss;
            data.savedTeam.fallen |= entry.savedLimits.fallen;
            data.savedTeam.level |= entry.savedLimits.level;
        }
        data.draftTeam = data.savedTeam;
    }
    data.teamLoaded = !data.teamFile.empty();
}

const Unit* TacticsMaster(const Snapshot& state, const Unit& actor)
{
    if (actor.enemy || actor.escaped || actor.owner != state.owner) return nullptr;
    const auto* master = IsBattleCharacter(actor) ? &actor : FindUnit(state, PetMaster(actor));
    if (!master || !IsBattleCharacter(*master) || master->owner != state.owner) return nullptr;
    if (master->mercenary && (master->mercenarySlot < 1 || master->mercenarySlot > 4)) return nullptr;
    if (master != &actor && (!ValidPetTag(actor.petTag) || actor.petSlot < 0 || actor.petSlot >= 5)
        && state.multiPet) return nullptr;
    return master;
}

std::uint64_t LegacyTacticsIdentity(const Unit& master, const Unit& actor)
{
    std::uint64_t key = master.mercenary ? master.mercenaryJob + 2 : 1;
    for (const auto ch : master.name) key = key * 131 + ch;
    for (const auto ch : actor.name) key = key * 131 + ch;
    return key * 1000003 + actor.graphic;
}

std::uint64_t TacticsIdentity(const Snapshot& state, const Unit& master, const Unit& actor)
{
    if (actor.id == state.owner) return 1;
    if (actor.mercenary && actor.mercenaryTacticsId) return actor.mercenaryTacticsId;
    if (state.multiPet && &master != &actor) {
        std::uint64_t key = 14695981039346656037ULL;
        for (const unsigned char ch : actor.petTag) { key ^= ch; key *= 1099511628211ULL; }
        return key;
    }
    return LegacyTacticsIdentity(master, actor);
}

struct StoredTactics {
    MercenaryAutoConfig config;
    TacticalCustomLimits limits;
    bool usedFallback = false;
};

StoredTactics ReadTactics(const AutoEntry& entry)
{
    if (entry.file.empty()) return {};
    std::ifstream stream(entry.file);
    bool legacy = false;
    if (!stream && !entry.fallbackFile.empty()) {
        // The former single-pet slot is migrated only when its existing identity check succeeds.
        stream.open(entry.fallbackFile);
        legacy = true;
    }
    std::uint64_t identity;
    int version, mode, role, target, fallback, count;
    StoredTactics preset;
    auto& cfg = preset.config;
    if (!(stream >> version >> identity >> mode >> role >> target >> fallback
        >> cfg.reserveMpPercent >> cfg.reserveCp >> count)
        || version < 1 || version > 3 || identity != (legacy ? entry.legacyIdentity : entry.identity)
        || mode < 0 || mode > int(AutoMode::Repeat)
        || role < 0 || role > 5 || target < 0 || target > 5 || fallback < 0 || fallback > 3
        || cfg.reserveMpPercent < 0 || cfg.reserveMpPercent > 100 || cfg.reserveCp < 0
        || cfg.reserveCp > 200 || count < 0 || count > 3 || (mode == 1 && count != 3)) return {};
    auto& limits = preset.limits;
    if (version >= 2 && (!(stream >> limits.reserveMpPercent >> limits.chase >> limits.minAreaHits
        >> limits.selfHealPercent >> limits.approach >> limits.avoidWarning >> limits.allowCp
        >> limits.focus >> limits.boss >> limits.fallen >> limits.level)
        || limits.reserveMpPercent < 0 || limits.reserveMpPercent > 100 || limits.chase < 0 || limits.chase > kAutomaticChase
        || limits.minAreaHits < 1 || limits.minAreaHits > 10 || limits.selfHealPercent < 0 || limits.selfHealPercent > 100)) return {};
    if (version == 3 && !(stream >> cfg.allowSpecialSkills)) return {};
    cfg.mode = static_cast<AutoMode>(mode);
    cfg.role = static_cast<MercenaryAutoRole>(role);
    cfg.target = static_cast<MercenaryAutoTarget>(target);
    cfg.fallback = static_cast<MercenaryAutoFallback>(fallback);
    for (int i = 0; i < count; ++i) {
        MercenaryAutoRule rule;
        int kind, condition, aim;
        if (!(stream >> kind >> rule.choice.tech >> rule.choice.key >> condition >> rule.hpPercent >> aim)
            || kind < 0 || kind > 5 || kind == int(Kind::Move) || condition < 0 || condition > 4 || aim < 0 || aim > 5
            || rule.hpPercent < 10 || rule.hpPercent > 100 || rule.choice.tech < 0 || rule.choice.key > 2) return {};
        if (kind != int(Kind::Skill) && (rule.choice.tech != 0 || rule.choice.key != 0)) return {};
        rule.choice.kind = static_cast<Kind>(kind);
        rule.condition = static_cast<MercenaryAutoCondition>(condition);
        rule.target = static_cast<MercenaryAutoTarget>(aim);
        if (version == 3) {
            int additional;
            if (!(stream >> additional >> rule.additionalHpPercent) || additional < 0 || additional >= int(kConditions.size()) ||
                rule.additionalHpPercent < 10 || rule.additionalHpPercent > 100) return {};
            rule.additionalCondition = static_cast<MercenaryAutoCondition>(additional);
        }
        cfg.rules.push_back(rule);
    }
    preset.usedFallback = legacy;
    return preset;
}

bool StoreTactics(const AutoEntry& member)
{
    if (member.file.empty()) return false;
    const auto& cfg = member.saved;
    const auto& limits = member.savedLimits;
    const auto& path = member.file;
    auto tmp = path;
    tmp += L".tmp";
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return false;
    std::ofstream stream(tmp, std::ios::trunc);
    stream << 3 << ' ' << member.identity << ' ' << int(cfg.mode) << ' ' << int(cfg.role) << ' '
        << int(cfg.target) << ' ' << int(cfg.fallback) << ' ' << cfg.reserveMpPercent << ' '
        << cfg.reserveCp << ' ' << cfg.rules.size() << ' '
        << limits.reserveMpPercent << ' ' << limits.chase << ' ' << limits.minAreaHits << ' ' << limits.selfHealPercent << ' '
        << limits.approach << ' ' << limits.avoidWarning << ' ' << limits.allowCp << ' '
        << limits.focus << ' ' << limits.boss << ' ' << limits.fallen << ' ' << limits.level << ' '
        << cfg.allowSpecialSkills << '\n';
    for (const auto& rule : cfg.rules)
        stream << int(rule.choice.kind) << ' ' << rule.choice.tech << ' ' << rule.choice.key
            << ' ' << int(rule.condition) << ' ' << rule.hpPercent << ' ' << int(rule.target)
            << ' ' << int(rule.additionalCondition) << ' ' << rule.additionalHpPercent << '\n';
    stream.close();
    if (!stream) return false;
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
}

const Unit* TacticsUnit(const MercenaryAutoState& data, const AutoEntry& entry)
{
    if (data.field) return FindUnit(*data.field, entry.actor);
    auto* owner = session::GetClientHost().FindSession(entry.owner.sessionId);
    if (!owner || GetControlIdentity(*owner) != entry.owner) return nullptr;
    const auto& state = *owner->Tactical().latest;
    const auto* actor = FindUnit(state, entry.actor);
    const auto* master = actor ? TacticsMaster(state, *actor) : nullptr;
    return master && TacticsIdentity(state, *master, *actor) == entry.identity ? actor : nullptr;
}

AutoEntry ReadTacticsEntry(session::ClientSession& owner, const ControlIdentity& identity, const Snapshot& state,
    const Unit& actor, const Unit& master, const MercenaryAutoState& data)
{
    AutoEntry entry;
    entry.owner = identity;
    entry.actor = actor.id;
    entry.name = actor.name;
    entry.identity = TacticsIdentity(state, master, actor);
    entry.legacyIdentity = LegacyTacticsIdentity(master, actor);
    const auto folder = TacticsFolder(owner);
    if (!folder.empty()) {
        const int oldSlot = master.mercenary ? (master.mercenarySlot - 1) * 2 + (&master == &actor ? 1 : 2) : 0;
        const auto path = [&](const std::wstring& key) { return folder / (L"MercenaryTactics-" + key + L".txt"); };
        if (state.multiPet && &master != &actor) {
            entry.file = path(L"pet-" + std::wstring(actor.petTag.begin(), actor.petTag.end()));
            if (oldSlot && actor.petSlot == 0) entry.fallbackFile = path(std::to_wstring(oldSlot));
        } else if (actor.mercenary && actor.mercenaryTacticsId) {
            entry.file = path(L"mercenary-" + std::to_wstring(actor.mercenaryTacticsId));
            if (oldSlot) entry.fallbackFile = path(std::to_wstring(oldSlot));
        } else if (oldSlot) entry.file = path(std::to_wstring(oldSlot));
        else entry.file = path(&master == &actor ? L"player" : L"player-pet");
    }
    const auto prior = std::ranges::find_if(data.members, [&](const AutoEntry& row) {
        return row.actor >= 0 && row.owner == identity && row.file == entry.file && row.identity == entry.identity;
    });
    if (prior != data.members.end()) {
        entry.saved = prior->saved;
        entry.draft = prior->draft;
        entry.savedLimits = prior->savedLimits;
        entry.draftLimits = prior->draftLimits;
        entry.rule = prior->rule;
        entry.section = prior->section;
        entry.awaitingBinding = prior->awaitingBinding;
        entry.storageDirty = prior->storageDirty;
    } else {
        auto preset = ReadTactics(entry);
        entry.saved = entry.draft = std::move(preset.config);
        entry.savedLimits = entry.draftLimits = preset.limits;
        entry.awaitingBinding = actor.mercenary && entry.saved.mode != AutoMode::Manual &&
            (!actor.mercenaryTacticsId || preset.usedFallback);
    }
    return entry;
}

void RememberFieldTacticsRoster(session::ClientSession& owner, const Snapshot& actual, bool newWave)
{
    const auto folder = TacticsFolder(owner);
    if (folder.empty()) return;
    auto& cached = fieldTacticsRosters[folder];
    if (newWave || cached.lease != actual.lease || cached.owner != actual.owner) {
        cached = {};
        cached.lease = actual.lease;
        cached.owner = actual.owner;
        cached.multiPet = actual.multiPet;
    }
    for (const auto& actor : actual.units) {
        if (!TacticsMaster(actual, actor)) continue;
        const auto old = std::ranges::find(cached.units, actor.id, &Unit::id);
        if (old == cached.units.end()) cached.units.push_back(actor);
        else *old = actor;
    }
}

void RefreshTactics(session::ClientSession& session, ControlsState& controls, const Snapshot& state)
{
    const auto self = GetControlIdentity(session);
    const auto context = ResolveControl(session);
    if (!self || !context.isController || state.owner < 0) {
        controls.mercenaryAuto.reset();
        return;
    }
    auto& ptr = controls.mercenaryAuto;
    if (!ptr || ptr->controller != *self) {
        ptr = std::make_shared<MercenaryAutoState>();
        ptr->controller = *self;
    }
    auto& data = *ptr;
    const bool newWave = !data.seen || data.wave != state.wave;
    const bool newTurn = newWave || data.sequence != state.sequence;
    if (!context.centralized && !newTurn && data.lastUpdate == state.revision && data.modeEpoch == context.modeEpoch &&
        data.owners.size() == 1 && data.owners.front() == *self) return;
    std::array<session::ClientSession*, kBattleSlots> pages{};
    std::array<std::optional<ControlIdentity>, kBattleSlots> identities{};
    std::bitset<kBattleSlots> conflicting;
    for (auto& tab : session::GetClientHost().Sessions()) {
        if (!tab.initialized || (!context.centralized && &tab.session != &session)) continue;
        const auto id = GetControlIdentity(tab.session);
        if (!id || id->lease != self->lease || id->serverInstance != self->serverInstance ||
            id->owner < 0 || id->owner >= kBattleSlots || id->owner / (kBattleSlots / 2) != self->owner / (kBattleSlots / 2)) continue;
        if (pages[id->owner]) conflicting.set(id->owner);
        pages[id->owner] = &tab.session;
        identities[id->owner] = *id;
    }
    std::vector<ControlIdentity> owners;
    for (int i = 0; i < kBattleSlots; ++i)
        if (pages[i] && !conflicting[i]) owners.push_back(*identities[i]);

    if (!newTurn && data.lastUpdate == state.revision && data.owners == owners && data.modeEpoch == context.modeEpoch) return;
    const bool lostOwner = std::ranges::any_of(data.owners, [&](const auto& owner) {
        return std::ranges::find(owners, owner) == owners.end();
    });
    // 集中主控的其他分页可能比本分页晚收到开场快照。
    if (data.seen && session.GetBattleAutomation() == Automation::Running &&
        (data.modeEpoch != context.modeEpoch || lostOwner || (data.issuedAutomaticAction && data.owners != owners))) {
        session.SetBattleAutomation(Automation::Paused);
        data.status = L"队伍或主控变化，请确认后恢复自动";
    }
    if (newTurn) {
        data.attempted = false;
        data.manualTurn = false;
        data.sent.reset();
        data.mpRetry.reset();
        data.sentLinkAttack.reset();
        data.start = 0;
        if (session.GetBattleAutomation() != Automation::Paused) data.status.clear();
    }
    data.wave = state.wave;
    data.sequence = state.sequence;
    data.lastUpdate = state.revision;
    data.modeEpoch = context.modeEpoch;
    data.owners = std::move(owners);
    data.seen = true;
    std::array<AutoEntry, kBattleSlots> members{};
    for (const auto& id : data.owners) {
        auto& owner = *pages[id.owner];
        const auto& actual = *owner.Tactical().latest;
        if (actual.wave != state.wave) continue;
        RememberFieldTacticsRoster(owner, actual, newWave);
        for (const auto& actor : actual.units) {
            if (actor.id < 0 || actor.id >= kBattleSlots) continue;
            const auto* shown = FindUnit(state, actor.id);
            const auto* master = TacticsMaster(actual, actor);
            if (!master || !shown || shown->escaped || shown->owner != actor.owner) continue;
            members[actor.id] = ReadTacticsEntry(owner, id, actual, actor, *master, data);
        }
    }
    data.members = std::move(members);
    ReadTeamOrDefaults(data, session);
    const auto first = std::ranges::find_if(data.members, [](const AutoEntry& entry) { return entry.actor >= 0; });
    if (first == data.members.end()) { ptr.reset(); return; }
    if (data.members[data.selected].actor < 0) {
        data.selected = static_cast<int>(first - data.members.begin());
        data.row = 1;
    }
}

bool CustomSkillAllowed(const Snapshot& state, const Unit& actor, const Skill& skill,
    const TacticalCustomLimits& limits)
{
    const Prediction* forecast = nullptr;
    if (state.preview) {
        const auto found = std::ranges::find(state.preview->skills, skill.tech, &Prediction::tech);
        if (found != state.preview->skills.end()) forecast = &*found;
    }
    const bool costsCp = skill.usesCp || (forecast ? forecast->cpKnown || forecast->cp > 0 || forecast->cpOwner >= 0
        : skill.cpKnown || skill.cp > 0 || skill.cpOwner >= 0);
    if (costsCp && !limits.allowCp) return false;
    if (!limits.reserveMpPercent || (forecast ? forecast->free : skill.free)) return true;
    const bool known = forecast ? forecast->mpKnown : skill.mpKnown;
    const int cost = forecast ? forecast->mp : skill.mp;
    if (costsCp && !known) return true;
    return known && cost >= 0 && actor.mp >= cost &&
        100LL * (actor.mp - cost) >= static_cast<std::int64_t>(actor.maxMp) * limits.reserveMpPercent;
}

bool NoMpCost(const Snapshot& state, const Skill& skill)
{
    if (state.preview) {
        const auto predicted = std::ranges::find(state.preview->skills, skill.tech, &Prediction::tech);
        if (predicted != state.preview->skills.end())
            return predicted->free || (predicted->mpKnown && predicted->mp == 0);
    }
    return skill.free || (skill.mpKnown && skill.mp == 0);
}

bool MatchesTurn(const MercenaryAutoState::Submission& sent, const ControlIdentity& owner, const Snapshot& state)
{
    return sent.owner == owner && sent.wave == state.wave && sent.action.lease == state.lease &&
        sent.action.sequence == state.sequence && sent.action.actor == state.active;
}

bool CustomLandingAllowed(const Snapshot& state, const Unit& actor, ActionChoice choice, int target,
    const Highlight& highlight, const TacticalCustomLimits& limits, const std::bitset<kBoardCells>& warning)
{
    const int cell = choice.kind == Kind::Move ? target : highlight.originCell;
    if (limits.chase == kAutomaticChase && warning.none()) return true;
    if (cell == actor.cell) return true;
    if (!ValidCell(cell)) return false;
    if ((warning & Footprint(cell, actor.size)).any()) return false;
    if (limits.chase == kAutomaticChase) return true;
    if (state.traitPaths) {
        const auto within = [&](const std::vector<int>& targets, const std::vector<int>& steps) {
            const auto found = std::ranges::find(targets, target);
            return found != targets.end() && steps.size() == targets.size() &&
                steps[found - targets.begin()] <= limits.chase;
        };
        if (choice.kind == Kind::Move) return within(state.traitMoves, state.traitMoveSteps);
        if (choice.kind == Kind::Attack) return within(state.traitAttacks, state.traitAttackSteps);
    }
    return !highlight.path.empty() && highlight.path.front() == actor.cell && highlight.path.back() == cell &&
        highlight.path.size() <= static_cast<std::size_t>(limits.chase + 1);
}

const wchar_t* TeamProtection(const TacticalTeamSettings& team, const Snapshot& state)
{
    if (team.boss && (!state.atBonus || state.atBonus->boss))
        return state.atBonus ? L"首领战保护已暂停自动战斗" : L"无法核对首领标记，已暂停自动战斗";
    if (team.fallen && std::ranges::any_of(state.units, [](const Unit& unit) {
        return !unit.enemy && !unit.escaped && unit.hp <= 0;
    })) return L"队友倒地保护已暂停自动战斗";
    if (team.level && std::ranges::any_of(state.units, [](const Unit& unit) {
        return unit.enemy && EligibleRecipient(unit, false) && (!unit.intel || unit.intel->level <= 1);
    })) return L"一级怪保护已暂停自动战斗，请检查敌人等级";
    return nullptr;
}

void TacticsNotice(ControlsState& controls, MercenaryAutoState& data, std::wstring_view reason)
{
    if (data.status == reason) return;
    data.status = reason;
    controls.gamepadNotice = data.status;
    controls.gamepadNoticeUntil = platform::ReadTickCount64() + 3200;
}

std::uint64_t TacticsTargetIdentity(const Unit* target)
{
    if (!target) return 0;
    if (target->tacticalIncarnation) return target->tacticalIncarnation;
    // Old servers can still distinguish a tagged pet or a mercenary already assigned a stable ID.
    if (target->mercenaryTacticsId) return target->mercenaryTacticsId;
    if (!target->petTag.empty()) {
        std::uint64_t hash = 14695981039346656037ULL;
        for (const unsigned char ch : target->petTag) { hash ^= ch; hash *= 1099511628211ULL; }
        return hash;
    }
    return 0;
}

int TacticsFocus(const MercenaryAutoState& data, const Snapshot& state)
{
    int focus = -1;
    std::uint64_t mostRecent = 0;
    for (const auto& entry : data.members) {
        if (entry.actor < 0) continue;
        auto* owner = session::GetClientHost().FindSession(entry.owner.sessionId);
        if (!owner || GetControlIdentity(*owner) != entry.owner) continue;
        const auto& action = owner->Tactical().confirmedActions[entry.actor];
        if (!action || !action->targetIdentity || action->identity != entry.identity ||
            action->command.sequence < mostRecent) continue;
        const auto* target = FindUnit(state, action->command.target);
        if (!target || !target->enemy || !EligibleRecipient(*target, false) ||
            TacticsTargetIdentity(target) != action->targetIdentity) continue;
        mostRecent = action->command.sequence;
        focus = target->id;
    }
    return focus;
}

// Reuse the native selection projection. Paths for ordinary movement are computed only once.
std::vector<MercenaryAutoCandidate> TacticsCandidates(session::ClientSession& session,
    const Snapshot& state, const Unit& actor, ActionChoice choice, const TacticalCustomLimits* limits,
    const std::bitset<kBoardCells>& warning, int focus)
{
    std::vector<MercenaryAutoCandidate> values;
    const auto* skill = choice.kind == Kind::Skill ? FindSkill(actor, choice.tech) : nullptr;
    if (limits && ((choice.kind == Kind::Move && !limits->approach && state.traitChoices.empty()) ||
        (skill && !CustomSkillAllowed(state, actor, *skill, *limits)))) return values;
    if (!ActionAvailable(session, choice)) return values;
    const auto selection = ReadSelection(state, actor, choice);
    const bool offensive = selection.recipients == Recipients::Enemy;
    const bool area = skill && offensive && (selection.aim == Aim::Ground || skill->radius > 0 || skill->area.shape != Shape::Single);
    const auto add = [&](const MercenaryAutoCandidate& candidate) {
        if (limits && area && limits->minAreaHits > 1) {
            int enemies = 0;
            for (const auto& unit : state.units) {
                if (unit.enemy && EligibleRecipient(unit, false) && candidate.affected.test(unit.id)) ++enemies;
            }
            if (enemies < limits->minAreaHits) return;
        }
        values.push_back(candidate);
    };
    if (choice.kind == Kind::Defend || selection.aim == Aim::Automatic) {
        MercenaryAutoCandidate candidate{{choice, -1}, {}, actor.cell};
        if (selection.recipients == Recipients::Self || choice.kind == Kind::Defend) candidate.affected.set(actor.id);
        else for (const auto& unit : state.units) {
            if (EligibleRecipient(unit, selection.revive) && (selection.recipients == Recipients::Ally
                ? unit.enemy == actor.enemy : selection.recipients != Recipients::Enemy || unit.enemy != actor.enemy))
                candidate.affected.set(unit.id);
        }
        add(candidate);
    } else {
        // Share the native path cache, including opening steps, ally passage and pet trait choices.
        std::optional<Paths> paths;
        const auto project = [&](int cell, int unitId) {
            Highlight highlight;
            const int target = UpdateHighlight(highlight, state, actor, choice, cell, unitId, true, &paths);
            if (target < 0) return;
            if (limits && !CustomLandingAllowed(state, actor, choice, target, highlight, *limits, warning)) return;
            MercenaryAutoCandidate candidate{{choice, target}, highlight.craftSupport, highlight.originCell};
            if (choice.kind == Kind::Skill && choice.tech == kResonanceTech && highlight.resonanceElement > 0)
                candidate.hitSchool = highlight.resonanceElement;
            if (ValidCell(highlight.firstStrikeCell)) {
                for (const auto& unit : state.units)
                    if (unit.enemy != actor.enemy && EligibleRecipient(unit, false)
                        && Footprint(unit).test(highlight.firstStrikeCell)) {
                        candidate.primary = unit.id;
                        break;
                    }
            }
            const auto& coverage = highlight.shotsMax > 0 ? highlight.guaranteed : highlight.affected;
            for (const auto& unit : state.units) {
                if (EligibleRecipient(unit, selection.revive) && (coverage & Footprint(unit)).any())
                    candidate.affected.set(unit.id);
            }
            add(candidate);
        };
        if (choice.kind == Kind::Move || selection.aim == Aim::Ground) {
            for (int cell = 0; cell < kBoardCells; ++cell) project(cell, -1);
        } else for (const auto& unit : state.units)
            if (ValidCell(unit.cell) && EligibleRecipient(unit, selection.revive)
                && (unit.enemy != actor.enemy) == (selection.aim == Aim::Enemy)) project(unit.cell, unit.id);
    }
    if (offensive && focus >= 0 && focus < kBattleSlots && choice.kind != Kind::Move) {
        const auto hitsFocus = [&](const MercenaryAutoCandidate& candidate) {
            return candidate.affected.test(focus) || (selection.aim == Aim::Enemy && candidate.action.target == focus);
        };
        if (std::ranges::any_of(values, hitsFocus))
            std::erase_if(values, [&](const MercenaryAutoCandidate& candidate) { return !hitsFocus(candidate); });
    }
    return values;
}

bool RunMercenaryTactics(session::ClientSession& session, ControlsState& controls,
    const Snapshot& state, const Unit& actor, bool interacting)
{
    const auto ptr = controls.mercenaryAuto;
    if (!ptr || session.GetBattleAutomation() != Automation::Running || ptr->open || ptr->attempted || state.inputPending || state.opening ||
        actor.id < 0 || actor.id >= kBattleSlots || !platform::IsSessionInputTarget(session)) return false;
    if (!ptr->savedTeam.background && !platform::IsClientWindowForeground()) {
        session.SetBattleAutomation(Automation::Paused);
        TacticsNotice(controls, *ptr, L"离开游戏窗口，已暂停自动战斗");
        return false;
    }
    auto* source = CommandSession(session);
    const auto* master = TacticsMaster(state, actor);
    const auto& member = ptr->members[actor.id];
    if (!source || !InputClockRunning(source->Tactical()) || !master || member.actor != actor.id || member.owner != GetControlIdentity(*source) ||
        member.identity != TacticsIdentity(state, *master, actor)) return false;
    if (member.saved.mode == AutoMode::Manual) return false;
    if (member.awaitingBinding) {
        TacticsNotice(controls, *ptr, L"请先在面板确认该佣兵的战术归属");
        return false;
    }
    const auto* limits = member.saved.mode == AutoMode::Custom ? &member.savedLimits : nullptr;
    const auto* retry = ptr->mpRetry ? &*ptr->mpRetry : nullptr;
    if (retry && (retry->used || !MatchesTurn(retry->failed, member.owner, state))) return false;
    const bool traitTurn = !state.traitChoices.empty() &&
        controls.selection && controls.selection->kind == PetTraitCommand(actor.petTrait);
    if ((controls.selection && !traitTurn) || controls.skills || controls.optionMenu || interacting) {
        ptr->attempted = true; // A manual choice takes precedence for the entire turn.
        ptr->manualTurn = true;
        if (ptr->mpRetry) ptr->mpRetry->used = true;
        TacticsNotice(controls, *ptr, L"本回合交给手动操作");
        return false;
    }
    if (OtherPanelInFront(session, false) || controls.menuKeyboardFocus || controls.gamepadQuickAim ||
        controls.gamepadTimelineRow >= 0 || controls.gamepadEnemy >= 0 || session.UiFrame().tacticalHud.chatExpanded) {
        ptr->start = 0;
        return false;
    }
    const auto now = platform::ReadTickCount64();
    if (!ptr->start) ptr->start = now;
    const int remaining = CommandRemainingMs(source->Tactical());
    if (remaining < 300) {
        TacticsNotice(controls, *ptr, L"本回合剩余时间不足，请手动操作");
        ptr->attempted = true;
        return false;
    }
    if (now - ptr->start < 550 && remaining > 600) return false;
    ptr->attempted = true;
    if (const auto* reason = TeamProtection(ptr->savedTeam, state)) {
        session.SetBattleAutomation(Automation::Paused);
        TacticsNotice(controls, *ptr, reason);
        return false;
    }
    const auto& history = source->Tactical().confirmedActions;
    std::optional<MercenaryAutoPrevious> previous;
    if (const auto& last = history[actor.id]; last && last->identity == member.identity) {
        const auto& c = last->command;
        const ActionChoice choice{c.kind, c.tech, c.key};
        if (ControlTarget(state, actor, choice) != ActionPreview::Target::Unit || (last->targetIdentity &&
            TacticsTargetIdentity(FindUnit(state, c.target)) == last->targetIdentity))
            previous = MercenaryAutoPrevious{actor.id, {choice, c.target}};
    }
    const int focus = limits && limits->focus ? TacticsFocus(*ptr, state) : -1;
    std::bitset<kBoardCells> warning;
    if (limits && limits->avoidWarning) {
        for (const auto& cast : state.casts)
            if (const auto* caster = FindUnit(state, cast.unit); caster && caster->enemy) warning |= cast.warningCells;
    }
    MercenaryAutoHooks hooks;
    hooks.candidates = [&](ActionChoice choice) {
        if (retry && choice.kind == Kind::Skill) {
            const auto* skill = FindSkill(actor, choice.tech);
            if (!skill || choice.tech == retry->failed.action.tech || !NoMpCost(state, *skill))
                return std::vector<MercenaryAutoCandidate>{};
        }
        return TacticsCandidates(session, state, actor, choice, limits, warning, focus);
    };
    const bool rescue = !retry && limits && actor.maxHp > 0 &&
        100LL * actor.hp < static_cast<std::int64_t>(actor.maxHp) * limits->selfHealPercent;
    const auto* config = &member.saved;
    MercenaryAutoConfig special;
    if (!retry && (rescue || traitTurn)) {
        special = member.saved;
        special.mode = AutoMode::Custom;
        if (rescue) {
            std::erase_if(special.rules, [&](const MercenaryAutoRule& rule) {
                const auto* skill = rule.choice.kind == Kind::Skill ? FindSkill(actor, rule.choice.tech) : nullptr;
                return !skill || (skill->command != 45 && skill->command != 60 && skill->tech != kQuickPrayerTech);
            });
            for (auto& rule : special.rules) {
                rule.condition = MercenaryAutoCondition::Always;
                rule.additionalCondition = MercenaryAutoCondition::Always;
                rule.target = MercenaryAutoTarget::Self;
            }
            special.fallback = MercenaryAutoFallback::Manual;
        } else {
            special.rules = {{*controls.selection, MercenaryAutoCondition::Always, 50, special.target}};
            special.fallback = MercenaryAutoFallback::Defend;
        }
        config = &special;
    }
    if (ptr->mpRetry) ptr->mpRetry->used = true;
    const auto action = retry ? ChooseMercenaryMpFallback(state, actor, *config, hooks) :
        ChooseMercenaryAction(state, actor, *config, previous, hooks);
    if (rescue && !action) {
        session.SetBattleAutomation(Automation::Paused);
        TacticsNotice(controls, *ptr, L"达到自保线，当前无法自救，已暂停自动战斗");
        return false;
    }
    const auto identity = member.owner;
    const auto wave = state.wave;
    if (!action) {
        TacticsNotice(controls, *ptr, retry ? L"本单位无可用的备用指令，请手动操作" :
            L"本回合没有可执行的自动指令，请手动操作");
        return false;
    }
    bool submitted = false;
    ptr->sentLinkAttack.reset();
    if (!retry && ptr->savedTeam.autoLink && !rescue && !traitTurn && action->choice.kind == Kind::Attack &&
        (!limits || limits->allowCp) && CommandRemainingMs(source->Tactical()) >= 300) {
        if (const auto link = ChooseMercenaryLink(state, actor, action->target)) {
            submitted = CommandRemainingMs(source->Tactical()) >= 300 &&
                SubmitAction(session, Kind::Link, link->target, link->cell + 1, 0, link->members);
            if (submitted) ptr->sentLinkAttack = MercenaryAutoPrevious{actor.id, *action};
        }
    }
    if (!submitted && (CommandRemainingMs(source->Tactical()) < 300 ||
        !SubmitReadyControlAction(session, action->choice, action->target))) {
        TacticsNotice(controls, *ptr, L"本回合自动指令未能提交，请手动操作");
        return false;
    }
    ptr->status.clear();
    if (const auto& pending = source->Tactical().pendingSubmission)
        ptr->sent = MercenaryAutoState::Submission{identity, wave, *pending};
    else ptr->sent.reset();
    ptr->issuedAutomaticAction = true;
    return true;
}
} // namespace

void RecordTacticalAction(BattleSession& battle, const Snapshot& next)
{
    if (!battle.latest || battle.latest->lease != next.lease || battle.latest->wave != next.wave) {
        battle.confirmedActions = {};
        return;
    }
    for (int i = 0; i < kBattleSlots; ++i) {
        if (!battle.confirmedActions[i]) continue;
        const auto* actor = FindUnit(next, i);
        const auto* master = actor ? TacticsMaster(next, *actor) : nullptr;
        if (!master || TacticsIdentity(next, *master, *actor) != battle.confirmedActions[i]->identity)
            battle.confirmedActions[i].reset();
    }
    const auto& pending = battle.pendingSubmission;
    const auto& old = *battle.latest;
    if (!pending || !next.action || next.revision <= old.revision || old.sequence != pending->sequence ||
        next.action->unit != pending->actor || next.action->phase == Phase::Release ||
        pending->actor < 0 || pending->actor >= kBattleSlots) return;
    const auto* actor = FindUnit(old, pending->actor);
    const auto* successor = FindUnit(next, pending->actor);
    const auto* master = actor ? TacticsMaster(old, *actor) : nullptr;
    const auto* nextMaster = successor ? TacticsMaster(next, *successor) : nullptr;
    if (!master || !nextMaster) return;
    const auto identity = TacticsIdentity(old, *master, *actor);
    if (identity != TacticsIdentity(next, *nextMaster, *successor)) return;
    auto& confirmed = battle.confirmedActions[pending->actor];
    if (next.action->kind == pending->kind && (pending->kind != Kind::Skill || next.action->tech == pending->tech)) {
        const ActionChoice choice{pending->kind, pending->tech, pending->key};
        const auto target = ControlTarget(old, *actor, choice) == ActionPreview::Target::Unit
            ? TacticsTargetIdentity(FindUnit(old, pending->target)) : 0;
        confirmed = BattleSession::ConfirmedAction{*pending, identity, target};
        if (pending->kind == Kind::Link) {
            for (auto& tab : session::GetClientHost().Sessions()) {
                const auto* controls = tab.initialized ? tab.session.Tactical().controls.get() : nullptr;
                const auto data = controls ? controls->mercenaryAuto : nullptr;
                if (!data || !data->sent || !data->sentLinkAttack || data->sent->action != *pending ||
                    data->sentLinkAttack->actor != pending->actor ||
                    data->sentLinkAttack->action.target != pending->target) continue;
                auto* source = session::GetClientHost().FindSession(data->sent->owner.sessionId);
                if (!source || &source->Tactical() != &battle || GetControlIdentity(*source) != data->sent->owner ||
                    data->members[pending->actor].identity != identity) continue;
                // Repeat replays the original attack intent; only this confirmed
                // automatic upgrade is normalized. Manual links stay untouched.
                confirmed->command.kind = Kind::Attack;
                confirmed->command.tech = 0;
                confirmed->command.key = 0;
                confirmed->targetIdentity = TacticsTargetIdentity(FindUnit(old, pending->target));
                data->sentLinkAttack.reset();
                break;
            }
        }
    }
    else confirmed.reset();
}

void MarkTacticalManualInput(session::ClientSession& session)
{
    const auto& battle = session.Tactical();
    if (!battle.latest || !battle.controls || !battle.controls->mercenaryAuto) return;
    auto& tactics = *battle.controls->mercenaryAuto;
    if (tactics.wave == battle.latest->wave && tactics.sequence == battle.latest->sequence) {
        tactics.attempted = true;
        tactics.manualTurn = true;
        if (tactics.mpRetry) tactics.mpRetry->used = true;
        if (session.GetBattleAutomation() == Automation::Running && !tactics.open)
            TacticsNotice(*battle.controls, tactics, L"本回合交给手动操作");
    }
}

void PauseTacticalAutomationOnSwitch()
{
    for (auto& tab : session::GetClientHost().Sessions()) {
        if (!tab.initialized) continue;
        auto* controls = tab.session.Tactical().controls.get();
        if (!controls || !controls->mercenaryAuto || tab.session.GetBattleAutomation() != Automation::Running) continue;
        auto& data = *controls->mercenaryAuto;
        if (GetControlIdentity(tab.session) != data.controller) continue;
        tab.session.SetBattleAutomation(Automation::Paused);
        data.status = L"已切换分页或主控，请确认后恢复自动";
    }
}

bool HandleRejectedTacticalAutomation(session::ClientSession& source, std::string_view reason, bool correlated)
{
    const auto identity = GetControlIdentity(source);
    const auto& battle = source.Tactical();
    const auto& pending = battle.pendingSubmission;
    if (!identity || !pending || !battle.latest) return false;
    for (auto& tab : session::GetClientHost().Sessions()) {
        if (!tab.initialized) continue;
        auto* controls = tab.session.Tactical().controls.get();
        if (!controls || !controls->mercenaryAuto) continue;
        auto& data = *controls->mercenaryAuto;
        if (!data.sent || data.sent->action != *pending || !MatchesTurn(*data.sent, *identity, *battle.latest) ||
            tab.session.GetBattleAutomation() != Automation::Running || GetControlIdentity(tab.session) != data.controller) continue;
        if (reason == "INSUFFICIENT_MP" && pending->kind == Kind::Skill) {
            if (!correlated || data.manualTurn || data.mpRetry) {
                data.sent.reset();
                return false;
            }
            data.mpRetry = MercenaryAutoState::MpRetry{*data.sent};
            data.sent.reset();
            data.attempted = false;
            data.start = 0;
            TacticsNotice(*controls, data, L"魔力不足，本单位改用备用策略");
            return true;
        }
        tab.session.SetBattleAutomation(Automation::Paused);
        TacticsNotice(*controls, data, L"引擎拒绝自动指令，请确认后恢复自动");
        return false;
    }
    return false;
}

ControlBounds MercenaryTacticsBounds() noexcept
{
    const auto rect = CommandToggleBounds();
    const int offset = rect.bottom - rect.top + 5;
    return {rect.left, rect.top - offset, rect.right, rect.bottom - offset};
}

ControlBounds TacticalAutomationToggleBounds() noexcept
{
    const auto editor = MercenaryTacticsBounds();
    const int right = editor.left - 6;
    return {right - (editor.right - editor.left), editor.top, right, editor.bottom};
}

bool MercenaryTacticsOpen(const ControlsState& controls)
{
    return controls.mercenaryAuto && controls.mercenaryAuto->open;
}

std::wstring_view TacticalAutomationToggleLabel(const session::ClientSession& session) noexcept
{
    switch (session.GetBattleAutomation()) {
    case Automation::Running: return L"暂停自动";
    case Automation::Paused: return L"恢复自动";
    default: return {};
    }
}

namespace {
enum class TacticField {
    Role, Target, Mp, Cp, SpecialSkills, Rule, Condition, RuleHp, Additional, AdditionalHp, Action, Aim,
    Fallback, Section, SavedMp, AreaHits, AllowCp, Focus, Chase, Approach, Warning, Boss, Fallen, Level, Background, AutoLink, SelfHeal
};
struct TacticLine { TacticField field; std::wstring title, value; };

std::wstring TacticActionName(const Unit& actor, ActionChoice choice)
{
    switch (choice.kind) {
    case Kind::Wait: return L"不启用";
    case Kind::Defend: return L"防御";
    case Kind::Attack: return L"普通攻击";
    case Kind::Move: return L"移动";
    case Kind::Interrupt: return L"打断施法";
    case Kind::Skill: {
        const auto* skill = FindSkill(actor, choice.tech);
        const auto catalog = std::ranges::find(actor.tacticsSkills, choice.tech, &TacticsSkill::tech);
        if (!skill && catalog == actor.tacticsSkills.end()) return L"技能资料未确认";
        const auto& name = skill ? skill->name : catalog->name;
        const int level = skill ? skill->level : catalog->level;
        if (choice.tech == kDualFormTech) return name + (choice.key == 1 ? L" · 攻" : L" · 守");
        const bool hasLevel = name.find(L"LV") != std::wstring::npos || name.find(L"Lv") != std::wstring::npos;
        return name + (level > 0 && !hasLevel ? L"  Lv." + std::to_wstring(level) : L"");
    }
    default: return L"不可重复的操作";
    }
}

std::vector<TacticLine> TacticLines(const MercenaryAutoState& data, const AutoEntry& entry, const Unit* actor)
{
    const auto& cfg = entry.draft;
    using Field = TacticField;
    std::vector<TacticLine> fields;
    const auto on = [](bool enabled) { return enabled ? L"启用" : L"关闭"; };
    if (data.teamPage) {
        return {{Field::Boss, L"首领战保护", on(data.draftTeam.boss)},
            {Field::Fallen, L"队友倒地保护", on(data.draftTeam.fallen)},
            {Field::Level, L"一级怪保护", on(data.draftTeam.level)},
            {Field::Background, L"后台继续自动", on(data.draftTeam.background)},
            {Field::AutoLink, L"自动连携", on(data.draftTeam.autoLink)}};
    }
    if (!actor) return fields;
    if (cfg.mode == AutoMode::Smart) {
        fields.push_back({Field::Role, L"战斗定位", kRoles[int(cfg.role)]});
        fields.push_back({Field::Target, L"目标偏好", kTargets[int(cfg.target)]});
        fields.push_back({Field::Mp, L"预留魔力", std::to_wstring(cfg.reserveMpPercent) + L" %"});
        fields.push_back({Field::Cp, L"预留 CP", std::to_wstring(cfg.reserveCp)});
        fields.push_back({Field::SpecialSkills, L"允许特殊技能", on(cfg.allowSpecialSkills)});
    } else if (cfg.mode == AutoMode::Custom) {
        fields.push_back({Field::Section, L"设置页", kCustomSections[entry.section]});
        const auto& limits = entry.draftLimits;
        const auto percent = [](int value) { return value > 0 ? std::to_wstring(value) + L" %" : std::wstring(L"关闭"); };
        switch (entry.section) {
        case 0: {
            const auto& r = cfg.rules.at(entry.rule);
            fields.push_back({Field::Rule, L"规则优先级", std::format(L"第 {} 条   /   3", entry.rule + 1)});
            fields.push_back({Field::Condition, L"触发条件", kConditions[int(r.condition)]});
            if (r.condition == MercenaryAutoCondition::SelfHpBelow || r.condition == MercenaryAutoCondition::AllyHpBelow)
                fields.push_back({Field::RuleHp, L"触发血线", std::to_wstring(r.hpPercent) + L" %"});
            fields.push_back({Field::Additional, L"同时满足", r.additionalCondition == MercenaryAutoCondition::Always ?
                L"无附加条件" : kConditions[int(r.additionalCondition)]});
            if (r.additionalCondition == MercenaryAutoCondition::SelfHpBelow || r.additionalCondition == MercenaryAutoCondition::AllyHpBelow)
                fields.push_back({Field::AdditionalHp, L"附加血线", std::to_wstring(r.additionalHpPercent) + L" %"});
            fields.push_back({Field::Action, L"执行指令", TacticActionName(*actor, r.choice)});
            fields.push_back({Field::Aim, L"作用目标", kTargets[int(r.target)]});
            fields.push_back({Field::Fallback, L"无法执行时", kFallbacks[int(cfg.fallback)]});
            break;
        }
        case 1:
            fields.push_back({Field::SavedMp, L"最低保留魔力", percent(limits.reserveMpPercent)});
            fields.push_back({Field::AreaHits, L"群攻至少覆盖", std::to_wstring(limits.minAreaHits) + L" 名敌人"});
            fields.push_back({Field::AllowCp, L"允许消耗 CP", on(limits.allowCp)});
            fields.push_back({Field::Focus, L"优先集火", on(limits.focus)});
            break;
        case 2:
            fields.push_back({Field::Chase, L"追击步数", limits.chase == kAutomaticChase ? L"自动" : std::to_wstring(limits.chase) + L" 步"});
            fields.push_back({Field::Approach, L"允许单独接敌", on(limits.approach)});
            fields.push_back({Field::Warning, L"避开预警落点", on(limits.avoidWarning)});
            fields.push_back({Field::Target, L"备选动作目标", kTargets[int(cfg.target)]});
            break;
        case 3:
            fields.push_back({Field::SelfHeal, L"自保血线", percent(limits.selfHealPercent)});
            break;
        }
    }
    if (cfg.mode == AutoMode::Repeat)
        fields.push_back({Field::Fallback, L"无法执行时", kFallbacks[int(cfg.fallback)]});
    return fields;
}

void PrepareRules(AutoEntry& entry)
{
    if (entry.draft.mode != AutoMode::Custom) return;
    if (entry.draft.rules.empty()) entry.draft.rules.push_back({});
    while (entry.draft.rules.size() < 3) entry.draft.rules.push_back({{Kind::Wait}});
}

void ChangeTactic(MercenaryAutoState& data, int step)
{
    auto& entry = data.members[data.selected];
    const auto cycle = [step](int current, int count) { return (current + step + count) % count; };
    auto& cfg = entry.draft;
    if (data.row == 0) {
        for (int i = 0; i < kBattleSlots; ++i) {
            data.selected = cycle(data.selected, kBattleSlots);
            if (data.members[data.selected].actor >= 0) break;
        }
        return;
    }
    const auto* actor = TacticsUnit(data, entry);
    if (!actor && !data.teamPage) return;
    if (data.row == 1) {
        if (!data.teamPage) {
            cfg.mode = static_cast<AutoMode>(cycle(int(cfg.mode), int(kModes.size())));
            PrepareRules(entry);
        }
        return;
    }
    const auto fields = TacticLines(data, entry, actor);
    if (data.row - 2 >= int(fields.size())) { data.row = 1; return; }
    auto& limits = entry.draftLimits;
    switch (fields[data.row - 2].field) {
    case TacticField::Role: cfg.role = static_cast<MercenaryAutoRole>(cycle(int(cfg.role), 6)); break;
    case TacticField::Target: cfg.target = static_cast<MercenaryAutoTarget>(cycle(int(cfg.target), int(kTargets.size()))); break;
    case TacticField::Mp: cfg.reserveMpPercent = 5 * cycle(cfg.reserveMpPercent / 5, 21); break;
    case TacticField::Cp: cfg.reserveCp = 10 * cycle(cfg.reserveCp / 10, 21); break;
    case TacticField::SpecialSkills: cfg.allowSpecialSkills = !cfg.allowSpecialSkills; break;
    case TacticField::Fallback: cfg.fallback = static_cast<MercenaryAutoFallback>(cycle(int(cfg.fallback), 4)); break;
    case TacticField::Rule: entry.rule = cycle(entry.rule, 3); break;
    case TacticField::Aim: {
        auto& aim = cfg.rules[entry.rule].target;
        aim = static_cast<MercenaryAutoTarget>(cycle(int(aim), int(kTargets.size())));
        break;
    }
    case TacticField::Condition:
        cfg.rules[entry.rule].condition = static_cast<MercenaryAutoCondition>(cycle(int(cfg.rules[entry.rule].condition), int(kConditions.size())));
        break;
    case TacticField::RuleHp: cfg.rules[entry.rule].hpPercent = 10 + 5 * cycle((cfg.rules[entry.rule].hpPercent - 10) / 5, 19); break;
    case TacticField::Additional:
        cfg.rules[entry.rule].additionalCondition = static_cast<MercenaryAutoCondition>(cycle(int(cfg.rules[entry.rule].additionalCondition), int(kConditions.size())));
        break;
    case TacticField::AdditionalHp:
        cfg.rules[entry.rule].additionalHpPercent = 10 + 5 * cycle((cfg.rules[entry.rule].additionalHpPercent - 10) / 5, 19);
        break;
    case TacticField::Action: {
        std::vector<ActionChoice> choices{{Kind::Wait}, {Kind::Attack}, {Kind::Defend}};
        if (actor->hasInterrupt) choices.push_back({Kind::Interrupt});
        const auto firstSkill = choices.size();
        const auto addSkill = [&](const auto& skill) {
            if (skill.command == kGoldAttackCommand || skill.command == kSelfDestructCommand ||
                skill.command == kSacrificeCommand) return;
            if (skill.tech == kDualFormTech) {
                choices.push_back({Kind::Skill, skill.tech, 1});
                choices.push_back({Kind::Skill, skill.tech, 2});
            } else choices.push_back({Kind::Skill, skill.tech});
        };
        for (const auto& skill : actor->skills) addSkill(skill);
        for (const auto& skill : actor->tacticsSkills) addSkill(skill);
        std::sort(choices.begin() + firstSkill, choices.end(), [](const auto& a, const auto& b) {
            return std::tie(a.tech, a.key) < std::tie(b.tech, b.key);
        });
        choices.erase(std::unique(choices.begin(), choices.end()), choices.end());
        auto& old = cfg.rules[entry.rule].choice;
        const auto found = std::ranges::find_if(choices, [&](const ActionChoice& choice) {
            return choice.kind == old.kind && choice.tech == old.tech && choice.key == old.key;
        });
        old = choices[cycle(found == choices.end() ? 0 : int(found - choices.begin()), int(choices.size()))];
        break;
    }
    case TacticField::Section: entry.section = cycle(entry.section, int(kCustomSections.size())); break;
    case TacticField::SavedMp: limits.reserveMpPercent = 5 * cycle(limits.reserveMpPercent / 5, 21); break;
    case TacticField::AreaHits: limits.minAreaHits = 1 + cycle(limits.minAreaHits - 1, 10); break;
    case TacticField::AllowCp: limits.allowCp = !limits.allowCp; break;
    case TacticField::Focus: limits.focus = !limits.focus; break;
    case TacticField::Chase: limits.chase = cycle(limits.chase, kAutomaticChase + 1); break;
    case TacticField::Approach: limits.approach = !limits.approach; break;
    case TacticField::Warning: limits.avoidWarning = !limits.avoidWarning; break;
    case TacticField::Boss: data.draftTeam.boss = !data.draftTeam.boss; break;
    case TacticField::Fallen: data.draftTeam.fallen = !data.draftTeam.fallen; break;
    case TacticField::Level: data.draftTeam.level = !data.draftTeam.level; break;
    case TacticField::Background: data.draftTeam.background = !data.draftTeam.background; break;
    case TacticField::AutoLink: data.draftTeam.autoLink = !data.draftTeam.autoLink; break;
    case TacticField::SelfHeal: limits.selfHealPercent = 5 * cycle(limits.selfHealPercent / 5, 21); break;
    }
}

bool AnyTacticsEnabled(const MercenaryAutoState& data)
{
    return std::ranges::any_of(data.members, [&](const AutoEntry& row) {
        return row.saved.mode != AutoMode::Manual || (data.open && row.draft.mode != AutoMode::Manual);
    });
}

void CloseTactics(session::ClientSession& session, ControlsState& controls, bool apply, bool stopAll = false)
{
    auto& data = *controls.mercenaryAuto;
    bool saved = true;
    for (auto& entry : data.members) {
        if (entry.actor < 0) continue;
        if (stopAll) {
            entry.draft = entry.saved;
            entry.draftLimits = entry.savedLimits;
            entry.draft.mode = AutoMode::Manual;
        }
        if (!apply) {
            entry.draft = entry.saved;
            entry.draftLimits = entry.savedLimits;
        }
        const bool changed = entry.saved != entry.draft || entry.savedLimits != entry.draftLimits;
        const bool binding = entry.awaitingBinding && (changed || entry.actor == data.selected);
        if (apply && (changed || binding || entry.storageDirty)) {
            entry.saved = entry.draft;
            entry.savedLimits = entry.draftLimits;
            entry.awaitingBinding = false;
            entry.storageDirty = !StoreTactics(entry);
            if (entry.storageDirty) saved = false;
            else if (binding && !entry.fallbackFile.empty() && entry.file != entry.fallbackFile &&
                entry.file.filename().wstring().starts_with(L"MercenaryTactics-mercenary-")) {
                auto archive = entry.fallbackFile;
                archive += L".bound-" + std::to_wstring(entry.identity);
                if (!MoveFileExW(entry.fallbackFile.c_str(), archive.c_str(), MOVEFILE_WRITE_THROUGH)) saved = false;
            }
        }
    }
    if (apply) {
        data.start = 0;
        if (!stopAll) {
            data.savedTeam = data.draftTeam;
            if (!StoreTeamTactics(data)) saved = false;
        } else {
            session.SetBattleAutomation(Automation::Stopped);
        }
        TacticsNotice(controls, data, !saved ? L"本次更改生效，部分设置未写入本地" : stopAll ?
            L"全部参战伙伴已改为手动" : session.GetBattleAutomation() == Automation::Stopped && AnyTacticsEnabled(data) ?
            L"战术已保存，按 Y 启动自动" : L"战斗战术已保存");
    }
    if (!apply) data.draftTeam = data.savedTeam;
    if (!data.field) ui::WindowRuntime_RememberPopupPosition(data.window);
    data.picker = -1;
    data.open = data.dragging = false;
    controls.pointerCaptured = true;
}

void ToggleTactics(session::ClientSession& session, ControlsState& controls)
{
    if (!controls.mercenaryAuto || !session.Tactical().latest) return;
    auto& data = *controls.mercenaryAuto;
    if (data.open) { CloseTactics(session, controls, false); return; }
    if (OtherPanelInFront(session, false)) return;
    controls.selection.reset();
    controls.inspectedAlly = -1;
    EndGamepadInspection(session);
    HideMenus(session, controls);
    auto& window = data.window;
    window.ownerSession = &session;
    window.id = ui::WindowId_BattleCommand;
    window.width = kTacticsWidth;
    window.height = kTacticsHeight;
    window.x = (platform::gWindowWidth - kTacticsWidth) / 2;
    window.y = (platform::gWindowHeight - kTacticsHeight) / 2;
    window.popupPositionBound = false;
    ui::WindowRuntime_UsePopupPosition(window, 0x4D544143u);
    const auto& state = *session.Tactical().latest;
    for (int i = 0; i < kBattleSlots; ++i) {
        auto& entry = data.members[i];
        if (entry.actor < 0) continue;
        if (state.active == entry.actor) data.selected = i;
        entry.draft = entry.saved;
        entry.draftLimits = entry.savedLimits;
        PrepareRules(entry);
    }
    data.row = 1;
    data.teamPage = false;
    data.draftTeam = data.savedTeam;
    data.open = true;
    data.start = 0;
    controls.pointerCaptured = true;
}

std::wstring TacticsHint(const MercenaryAutoState& data, const AutoEntry& entry, const Unit* actor)
{
    if (data.teamPage) {
        const auto fields = TacticLines(data, entry, actor);
        const int selected = data.row - 2;
        return selected >= 0 && selected < int(fields.size()) && fields[selected].field == TacticField::AutoLink
            ? L"普通攻击可升级为连携；依照成员授权，无法连携时照常攻击。"
            : L"所有自动模式共用队伍保护。启动后，后续战斗沿用自动状态。";
    }
    if (!actor) return L"参加一场战棋战斗后，可以在这里编辑上次参战单位。";
    if (entry.awaitingBinding) return L"这是按旧资料读到的佣兵战术。确认当前单位后保存。";
    switch (entry.draft.mode) {
    case AutoMode::Manual: return L"由你为这名伙伴下达指令。其他伙伴仍按各自的设置行动。";
    case AutoMode::Custom:
        switch (entry.section) {
        case 1: return L"设置魔力、CP、群攻和集火条件。";
        case 2: return L"限制追击距离和可以选择的落点。";
        case 3: return L"低于自保血线时优先自救，无法治疗自己时暂停自动。";
        default: return L"从第 1 条起判断，执行首条满足条件且可用的指令。";
        }
    case AutoMode::Smart: return L"按职业、技能、资源、距离、伤势、已知元素倍率与异常状态选择行动。";
    case AutoMode::Repeat: return {};
    }
    return {};
}

struct TacticButton {
    int x, y, width, height, row, step;
    std::wstring_view label;
    std::wstring_view shortcut{};
};

bool ToggleTacticalAutomation(session::ClientSession& session, ControlsState& controls)
{
    if (!controls.mercenaryAuto) return false;
    auto& data = *controls.mercenaryAuto;
    if (!data.field && !ResolveControl(session).isController) return false;
    const auto mode = session.GetBattleAutomation();
    if (mode == Automation::Stopped && !AnyTacticsEnabled(data)) return false;
    const bool pause = mode == Automation::Running;
    session.SetBattleAutomation(pause ? Automation::Paused : Automation::Running);
    data.start = 0;
    if (!pause && (!data.sent || data.sent->action.sequence != data.sequence) &&
        (!data.mpRetry || !data.mpRetry->used)) data.attempted = false;
    TacticsNotice(controls, data, pause ? L"自动战斗已暂停" : L"自动战斗已启动，后续战斗继续自动");
    return true;
}


constexpr int kAllManual = -1, kCancelTactics = -2, kSaveTactics = -3, kToggleAuto = -4;
constexpr int kTeamPage = -5, kOpenPicker = -6, kCopyTactics = -7, kPasteTactics = -8, kSelectTactics = -9;
constexpr int kPickerItem = -100;
constexpr int kFooterY = 482;
constexpr int kRepeatFallbackY = 252, kRepeatFallbackHeight = 42;

int TacticRowHeight(int count)
{
    return std::min(33, 274 / std::max(1, count));
}

std::vector<int> TacticsPickerMembers(const MercenaryAutoState& data)
{
    std::vector<int> entries{-1}; // 队伍设置与单位使用同一选择列表。
    for (const auto& entry : data.members)
        if (entry.actor >= 0) entries.push_back(entry.actor);
    return entries;
}

bool HasTacticsUnits(const MercenaryAutoState& data)
{
    return std::ranges::any_of(data.members, [](const AutoEntry& entry) { return entry.actor >= 0; });
}

std::wstring TacticsUnitLabel(const MercenaryAutoState& data, const AutoEntry& entry, const Snapshot& state)
{
    const auto* actor = TacticsUnit(data, entry);
    if (!actor) return L"单位资料尚未同步";
    const auto* master = FindUnit(state, PetMaster(*actor));
    std::wstring label;
    if (actor->id == actor->owner) label = L"人物 · " + entry.name;
    else if (actor->mercenary) {
        label = L"佣兵 " + std::to_wstring(actor->mercenarySlot) + L" · " + entry.name;
    } else {
        label = master && master->mercenary
            ? L"佣兵 " + std::to_wstring(master->mercenarySlot) + L" 的宠物"
            : std::wstring(L"玩家宠物");
        if (actor->petSlot >= 0) label += L" " + std::to_wstring(actor->petSlot + 1);
        label += L" · " + entry.name;
    }
    if (entry.awaitingBinding) label += L"  待确认";
    return label;
}

void OpenTacticsPicker(MercenaryAutoState& data)
{
    const auto entries = TacticsPickerMembers(data);
    const auto current = std::ranges::find(entries, data.teamPage ? -1 : data.selected);
    data.picker = current == entries.end() ? 0 : static_cast<int>(current - entries.begin());
}

void SelectTacticsPicker(MercenaryAutoState& data)
{
    const auto entries = TacticsPickerMembers(data);
    const int id = entries[std::clamp(data.picker, 0, static_cast<int>(entries.size()) - 1)];
    data.teamPage = id < 0;
    if (id >= 0) data.selected = id;
    data.picker = -1;
    data.row = data.teamPage ? 2 : 1;
}

void CopyPickerTactics(ControlsState& controls, MercenaryAutoState& data, bool paste)
{
    const auto entries = TacticsPickerMembers(data);
    const int id = entries[std::clamp(data.picker, 0, static_cast<int>(entries.size()) - 1)];
    if (id < 0) return;
    auto& member = data.members[id];
    if (!paste) {
        data.clipboard = std::pair{member.draft, member.draftLimits};
        TacticsNotice(controls, data, L"已复制该单位的战术");
        return;
    }
    if (!data.clipboard) return;
    const auto* actor = TacticsUnit(data, member);
    if (!actor) return;
    member.draft = data.clipboard->first;
    member.draftLimits = data.clipboard->second;
    bool missing = false;
    for (auto& rule : member.draft.rules) {
        const bool missingSkill = rule.choice.kind == Kind::Skill && !FindSkill(*actor, rule.choice.tech) &&
            std::ranges::find(actor->tacticsSkills, rule.choice.tech, &TacticsSkill::tech) == actor->tacticsSkills.end();
        if (missingSkill || (rule.choice.kind == Kind::Interrupt && !actor->hasInterrupt)) {
            rule.choice = {Kind::Wait};
            missing = true;
        }
    }
    PrepareRules(member);
    TacticsNotice(controls, data, missing ? L"已粘贴草稿，缺少的技能规则已停用" : L"已粘贴草稿，返回战术面板后可保存");
}

std::vector<TacticButton> TacticButtons(const session::ClientSession& session, const MercenaryAutoState& data, const Snapshot& state, int fields,
    std::vector<std::wstring>& pickerLabels)
{
    constexpr int width = 106;
    if (data.picker >= 0) {
        std::vector<TacticButton> buttons;
        const auto entries = TacticsPickerMembers(data);
        pickerLabels.reserve(entries.size());
        for (const int id : entries)
            pickerLabels.push_back(id < 0 ? L"队伍设置" : TacticsUnitLabel(data, data.members[id], state));
        for (int i = 0; i < int(entries.size()); ++i)
            buttons.push_back({42 + (i % 2) * 287, 181 + (i / 2) * 38, 260, 30,
                kPickerItem - i, 0, pickerLabels[i]});
        const bool unit = entries[std::min(data.picker, static_cast<int>(entries.size()) - 1)] >= 0;
        if (unit) buttons.push_back({28, kFooterY, width, 29, kCopyTactics, 0, L"复制战术", L"X"});
        if (unit && data.clipboard) buttons.push_back({150, kFooterY, width, 29, kPasteTactics, 0, L"粘贴战术", L"Y"});
        buttons.push_back({394, kFooterY, width, 29, kCancelTactics, 0, L"返回", L"B"});
        buttons.push_back({516, kFooterY, width, 29, kSelectTactics, 0, L"选择", L"A"});
        return buttons;
    }

    std::vector<TacticButton> buttons{
        {394, kFooterY, width, 29, kCancelTactics, 0, L"取消", L"B"},
        {516, kFooterY, width, 29, kSaveTactics, 0, L"保存战术", L"A"}};
    if (HasTacticsUnits(data)) {
        buttons.push_back({28, 50, 84, 28, 0, -1, L"上一位"});
        buttons.push_back({538, 50, 84, 28, 0, 1, L"下一位"});
        buttons.push_back({28, kFooterY, width, 29, kAllManual, 0, L"全部手动", L"X"});
        buttons.push_back({272, kFooterY, width, 29, kTeamPage, 0, data.teamPage ? L"单位战术" : L"队伍设置"});
    }
    const auto mode = session.GetBattleAutomation();
    if (mode != Automation::Stopped || AnyTacticsEnabled(data))
        buttons.push_back({150, kFooterY, width, 29, kToggleAuto, 0,
            mode == Automation::Stopped ? L"启动自动" : mode == Automation::Paused ? L"恢复自动" : L"暂停自动", L"Y"});
    if (!data.teamPage && data.members[data.selected].actor >= 0)
        for (int i = 0; i < int(kModes.size()); ++i)
            buttons.push_back({28 + i * 149, 96, 137, 30, 1, i, kModes[i]});
    const bool repeat = !data.teamPage && data.members[data.selected].draft.mode == AutoMode::Repeat;
    const int height = repeat ? kRepeatFallbackHeight : TacticRowHeight(fields);
    const int top = repeat ? kRepeatFallbackY : 181;
    for (int i = 0; i < fields; ++i) {
        const int y = top + i * height + (height - 24) / 2;
        buttons.push_back({219, y, 34, 24, i + 2, -1, L"〈"});
        buttons.push_back({552, y, 34, 24, i + 2, 1, L"〉"});
    }
    return buttons;
}

bool NavigateTacticsEditor(session::ClientSession& session, ControlsState& controls, MercenaryAutoState& data, int dx, int dy, int cycle,
    bool apply, bool cancel, bool stop, bool pause)
{
    if (!data.open) return false;
    if (data.picker >= 0) {
        if (cancel) { data.picker = -1; return true; }
        if (apply) { SelectTacticsPicker(data); return true; }
        if (stop || pause) { CopyPickerTactics(controls, data, pause); return true; }
        const int count = static_cast<int>(TacticsPickerMembers(data).size());
        const int step = cycle ? cycle : dy ? 2 * dy : dx;
        data.picker = (std::min(data.picker, count - 1) + step + count * 2) % count;
        return true;
    }
    if (stop && !HasTacticsUnits(data)) return true;
    const auto& entry = data.members[data.selected];
    const auto* actor = TacticsUnit(data, entry);
    if (cancel || stop || (apply && (data.row != 0 || !HasTacticsUnits(data)))) CloseTactics(session, controls, !cancel, stop);
    else if (apply) OpenTacticsPicker(data);
    else if (pause) ToggleTacticalAutomation(session, controls);
    else if (cycle) {
        data.teamPage = false;
        data.row = 0;
        ChangeTactic(data, cycle);
        if (data.members[data.selected].actor < 0) data.teamPage = true;
        data.row = data.teamPage ? 2 : 1;
    } else if (dy) {
        const int size = 2 + int(TacticLines(data, entry, actor).size());
        data.row = (data.row + size + dy) % size;
        if (data.teamPage && data.row < 2 && (!HasTacticsUnits(data) || data.row == 1)) data.row = dy > 0 ? 2 : (HasTacticsUnits(data) ? 0 : size - 1);
    } else if (dx) ChangeTactic(data, dx);
    return true;
}

bool TacticsEditorClick(session::ClientSession& session, ControlsState& controls, MercenaryAutoState& data,
    ui::WindowInstance& w, int mx, int my)
{
    const int x = mx - w.x, y = my - w.y;
    if (ControlBounds{w.width - skin::CloseInset, skin::CloseY, w.width - skin::CloseInset + skin::CloseSize,
        skin::CloseY + skin::CloseSize}.Contains(x, y)) {
        CloseTactics(session, controls, false);
        return true;
    }
    if (x >= 0 && x < w.width && y >= 0 && y < 35 && data.picker < 0) {
        data.dragging = true; data.dragX = x; data.dragY = y;
        return true;
    }
    if (data.picker < 0 && HasTacticsUnits(data) && ControlBounds{120, 50, 530, 78}.Contains(x, y)) {
        OpenTacticsPicker(data);
        return true;
    }
    const auto& state = data.field ? *data.field : *session.Tactical().latest;
    const auto& entry = data.members[data.selected];
    std::vector<std::wstring> pickerLabels;
    const auto fields = TacticLines(data, entry, TacticsUnit(data, entry));
    for (const auto& b : TacticButtons(session, data, state, int(fields.size()), pickerLabels)) {
        if (!ControlBounds{b.x, b.y, b.x + b.width, b.y + b.height}.Contains(x, y)) continue;
        if (b.row <= kPickerItem) {
            data.picker = kPickerItem - b.row;
            SelectTacticsPicker(data);
        } else if (b.row == kCopyTactics || b.row == kPasteTactics) {
            CopyPickerTactics(controls, data, b.row == kPasteTactics);
        } else if (b.row == kSelectTactics) SelectTacticsPicker(data);
        else if (b.row == kCancelTactics && data.picker >= 0) data.picker = -1;
        else if (b.row == kToggleAuto) ToggleTacticalAutomation(session, controls);
        else if (b.row == kTeamPage) {
            data.teamPage = !data.teamPage || data.members[data.selected].actor < 0;
            data.row = data.teamPage ? 2 : 1;
        } else if (b.row < 0) CloseTactics(session, controls, b.row != kCancelTactics, b.row == kAllManual);
        else if (b.row == 0) NavigateTacticsEditor(session, controls, data, 0, 0, b.step, false, false, false, false);
        else {
            data.row = b.row;
            if (b.row == 1) {
                auto& member = data.members[data.selected];
                member.draft.mode = static_cast<AutoMode>(b.step);
                PrepareRules(member);
            } else ChangeTactic(data, b.step);
        }
        return true;
    }
    return false;
}

bool TacticsEditorInput(session::ClientSession& session, ControlsState& controls, MercenaryAutoState& data,
    ui::WindowInstance& w, bool validMouse)
{
    auto& frame = session.UiFrame();
    const auto* mouse = frame.mouse.state.get();
    const bool foreground = platform::IsSessionInputTarget(session) && platform::IsClientWindowForeground();
    const auto edges = platform::ReadSessionMouseEdgeButtons(session);
    if ((validMouse && (edges & platform::LegacyMouseEdge_RDown)) ||
        (foreground && (platform::ReadSessionKeyState(session, VK_ESCAPE) & 4u))) {
        frame.keyStates[VK_ESCAPE] &= static_cast<std::uint8_t>(~4u);
        return NavigateTacticsEditor(session, controls, data, 0, 0, 0, false, true, false, false);
    }
    const int mx = validMouse && mouse ? mouse->mouseX.Peek() : -1;
    const int my = validMouse && mouse ? mouse->mouseY.Peek() : -1;
    if (data.dragging) {
        if (validMouse && (platform::ReadSessionMouseHeldButtons(session) & platform::LegacyMouseButton_Left)) {
            w.x = mx - data.dragX;
            w.y = my - data.dragY;
            ui::WindowRuntime_ClampPopupPosition(w);
        } else { data.dragging = false; ui::WindowRuntime_RememberPopupPosition(w); }
    } else if (validMouse && (edges & platform::LegacyMouseEdge_LDown) && !controls.pointerCaptured) {
        if (TacticsEditorClick(session, controls, data, w, mx, my)) controls.pointerCaptured = true;
    } else if (foreground) {
        const auto pressed = [&](int key) {
            const bool down = (platform::ReadSessionKeyState(session, key) & 4u) != 0;
            if (down) frame.keyStates[key] &= static_cast<std::uint8_t>(~4u);
            return down;
        };
        NavigateTacticsEditor(session, controls, data, pressed(VK_RIGHT) - pressed(VK_LEFT), pressed(VK_DOWN) - pressed(VK_UP),
            pressed(VK_NEXT) - pressed(VK_PRIOR), pressed(VK_RETURN), false, false, pressed('Y'));
    }
    return true;
}
} // namespace

bool NavigateMercenaryTactics(session::ClientSession& session, int dx, int dy, int cycle,
    bool apply, bool cancel, bool stop, bool pause)
{
    auto* controls = session.Tactical().controls.get();
    if (!controls || !MercenaryTacticsOpen(*controls) || !session.Tactical().latest) return false;
    return NavigateTacticsEditor(session, *controls, *controls->mercenaryAuto, dx, dy, cycle, apply, cancel, stop, pause);
}

namespace {
bool UpdateTacticsInput(session::ClientSession& session, ControlsState& controls, const Snapshot& state)
{
    if (!controls.mercenaryAuto || session.Tactical().ending) return false;
    auto& data = *controls.mercenaryAuto;
    auto& frame = session.UiFrame();
    const auto* mouse = frame.mouse.state.get();
    const bool foreground = platform::IsSessionInputTarget(session) && platform::IsClientWindowForeground();
    const bool validMouse = foreground && mouse && platform::IsPointerInGameClient();
    const int mx = validMouse ? mouse->mouseX.Peek() : -1, my = validMouse ? mouse->mouseY.Peek() : -1;
    const bool click = validMouse && (platform::ReadSessionMouseEdgeButtons(session) & platform::LegacyMouseEdge_LDown)
        && !controls.pointerCaptured;
    if (!data.open && click && !TacticalAutomationToggleLabel(session).empty() &&
        TacticalAutomationToggleBounds().Contains(mx, my) && !ui::WindowRuntime_PointerDragBlocksMouse(session) &&
        !NativeWindowsObscure(session, mx, my, mx + 1, my + 1) && ToggleTacticalAutomation(session, controls)) {
        controls.pointerCaptured = true;
        return true;
    }
    if (state.opening) return false;
    const bool f6 = foreground && frame.focusedInput.winId < 0 && frame.ime.composition.empty()
        && !frame.ime.candidateList && frame.native.inputs.chat.empty() && (platform::ReadSessionKeyState(session, VK_F6) & 4u);
    if (f6 || (click && MercenaryTacticsBounds().Contains(mx, my) && !NativeWindowsObscure(session, mx, my, mx + 1, my + 1))) {
        if (f6) frame.keyStates[VK_F6] &= static_cast<std::uint8_t>(~4u);
        ToggleTactics(session, controls);
        return true;
    }
    if (!data.open) return false;
    ui::WindowRuntime_ClampPopupPosition(data.window);
    return TacticsEditorInput(session, controls, data, data.window, validMouse);
}

constexpr int kTacticCardLeft = 46, kTacticCardWidth = 558;

enum class TacticTextAlign { Left, Center, Right };

void DrawTacticCardText(int x, int y, int width, int height, std::wstring_view text,
    int font = skin::PanelBodyFont, int ink = skin::PanelBodyInk, TacticTextAlign alignment = TacticTextAlign::Left)
{
    const int gap = std::max(0, width - render::TextMeasure(text, font));
    const int left = x + (alignment == TacticTextAlign::Right ? gap : alignment == TacticTextAlign::Center ? gap / 2 : 0);
    const int top = y + std::max(0, (height - render::GetFontMetrics(font).sHeight) / 2);
    const std::array<std::int32_t, 4> clip{x, y, x + width, y + height};
    render::DrawText2_456670(static_cast<std::int16_t>(left), static_cast<std::int16_t>(top), 4,
        static_cast<std::int8_t>(font), static_cast<std::int8_t>(ink), text, 0, &clip);
}

void DrawTacticCard(int x, int y, int width, int height, std::uint32_t fill = 0xFFF8EFDAu,
    std::uint8_t layer = 222)
{
    // The graphic queue draws equal layers in reverse order.
    Box(x + 2, y + 2, width - 4, height - 4, fill, layer);
    Box(x + 1, y + 1, width - 2, height - 2, skin::IvoryGlint, layer);
    Box(x, y, width, height, 0xFFB49460u, layer);
}

void DrawTacticResources(const ui::WindowInstance& window, const MercenaryAutoState& data, const Unit& unit,
    int localY, int height)
{
    const int x = window.x + kTacticCardLeft, y = window.y + localY;
    DrawTacticCard(x, y, kTacticCardWidth, height);
    const bool compact = height < 150;
    auto heading = std::wstring(data.field ? L"上次参战状态" : L"当前状态");
    if (compact && unit.level) heading += std::format(L"  ·  Lv. {}", *unit.level);
    skin::DrawNameplate(x + 8, y + 7, kTacticCardWidth - 16, heading, 4, 3);

    const int portraitX = x + 14, portraitY = y + 39, portraitWidth = 112, portraitHeight = height - 53;
    DrawTacticCard(portraitX, portraitY, portraitWidth, portraitHeight, 0xFF315458u, 223);
    const bool portraitLevel = !compact && unit.level.has_value();
    const int levelSpace = portraitLevel ? 17 : 0;
    const int poseHeight = portraitHeight - 8 - levelSpace;
    const int ring = std::min(portraitWidth - 14, poseHeight);
    const int centerX = portraitX + portraitWidth / 2, centerY = portraitY + 4 + poseHeight / 2;
    static_cast<void>(render::DrawPngImage(L"effects/arcane-ui/battle-dial.png", nullptr,
        centerX - ring / 2, centerY - ring / 2, ring, ring, 0xFFFFFFFFu, 224));
    if (!ui::petVisual::Sprite(unit.graphic, centerX - (ring - 12) / 2, centerY - (ring - 12) / 2, ring - 12, ring - 12))
        ui::petVisual::Icon(centerX - 16, centerY - 16, IsBattleCharacter(unit) ? 6 : 8, 32);
    if (portraitLevel)
        DrawTacticCardText(portraitX + 6, portraitY + portraitHeight - 19, portraitWidth - 12, 16,
            std::format(L"Lv. {}", *unit.level), skin::PanelCompactFont, skin::NoTextShadow, TacticTextAlign::Center);

    struct Gauge { std::wstring_view label; int value, max; std::uint32_t fill, glint; };
    const std::array<Gauge, 3> gauges{{
        {L"生命", unit.hp, unit.maxHp, 0xFFBA5842u, 0xFFF4AA85u},
        {L"魔力", unit.mp, unit.maxMp, 0xFF478A9Bu, 0xFFAADEF0u},
        {L"CP", unit.cp, unit.maxCp, 0xFFC38E38u, 0xFFF5D077u},
    }};
    constexpr int gaugeWidth = 174;
    const int rowHeight = (height - 49) / static_cast<int>(gauges.size());
    for (int i = 0; i < int(gauges.size()); ++i) {
        const auto& gauge = gauges[i];
        const int top = y + 39 + i * rowHeight, trackY = top + (rowHeight - 10) / 2;
        const int trackX = x + 206;
        DrawTacticCardText(x + 156, top, 46, rowHeight, gauge.label);
        const int jewelY = 23 + i * 20;
        const render::PngRectangle jewel{67, jewelY, 79, jewelY + 12};
        static_cast<void>(render::DrawPngImage(L"effects/arcane-ui/battle-party-rows.png", &jewel,
            x + 140, top + (rowHeight - 12) / 2, 12, 12, 0xFFFFFFFFu, 224));

        const int fill = gauge.max > 0 ? static_cast<int>(static_cast<std::int64_t>(std::clamp(gauge.value, 0, gauge.max))
            * (gaugeWidth - 4) / gauge.max) : 0;
        if (fill > 0) {
            Box(trackX + 2, trackY + 2, fill, 1, gauge.glint, 224);
            Box(trackX + 2, trackY + 2, fill, 6, gauge.fill, 224);
        }
        Box(trackX + 2, trackY + 2, gaugeWidth - 4, 6, 0xFF655642u, 223);
        Box(trackX + 1, trackY + 1, gaugeWidth - 2, 8, skin::IvoryGlint, 223);
        Box(trackX, trackY, gaugeWidth, 10, 0xFFA58855u, 222);
        DrawTacticCardText(x + 386, top, 152, rowHeight,
            gauge.max > 0 ? std::format(L"{} / {}", gauge.value, gauge.max) : std::wstring(L"—"),
            skin::PanelBodyFont, skin::PanelTitleInk, TacticTextAlign::Right);
        if (i + 1 < int(gauges.size())) skin::DrawDivider(x + 140, top + rowHeight - 1, 398);
    }
}

void DrawManualTactics(const ui::WindowInstance& window, const MercenaryAutoState& data, const Unit& unit)
{
    DrawTacticResources(window, data, unit, 162, 176);
    const int x = window.x + kTacticCardLeft, y = window.y + 355;
    DrawTacticCard(x, y, kTacticCardWidth, 75);
    ui::petVisual::Icon(x + 16, y + 21, 0, 32);
    DrawTacticCardText(x + 61, y + 10, kTacticCardWidth - 74, 23, L"手动下令", skin::PanelTitleFont, skin::PanelTitleInk);
    DrawTacticCardText(x + 61, y + 36, kTacticCardWidth - 74, 25,
        data.field ? L"进入战斗后，使用指令栏选择行动。" : L"关闭面板后，使用战斗指令栏为该单位下令。");
}

struct RepeatTacticsRecord {
    std::wstring action, target;
    int icon;
};

RepeatTacticsRecord ReadRepeatTacticsRecord(const MercenaryAutoState& data, const AutoEntry& entry, const Unit& actor)
{
    if (data.field) return {L"尚无本场记录", L"进战后开始记录该单位的指令。", 1};
    auto* owner = session::GetClientHost().FindSession(entry.owner.sessionId);
    if (!owner || GetControlIdentity(*owner) != entry.owner)
        return {L"暂无指令记录", L"等待单位资料同步。", 1};
    const auto& battle = owner->Tactical();
    const auto& last = battle.confirmedActions[actor.id];
    if (!last || last->identity != entry.identity)
        return {L"本场暂无指令", L"先手动行动一次，建立重复记录。", 1};

    const auto& command = last->command;
    const auto& current = *battle.latest;
    const ActionChoice choice{command.kind, command.tech, command.key};
    const auto* skill = command.kind == Kind::Skill ? FindSkill(actor, command.tech) : nullptr;
    const int icon = command.kind == Kind::Attack ? 0 : command.kind == Kind::Move ? 5 :
        command.kind == Kind::Defend ? 6 : command.kind == Kind::Interrupt ? 9 : skill && skill->magic ? 2 : 1;
    auto detail = std::wstring(L"执行前重新核对可用性。");
    const auto targetKind = ControlTarget(current, actor, choice);
    if (targetKind == ActionPreview::Target::Unit) {
        const auto* target = FindUnit(current, command.target);
        if (last->targetIdentity && TacticsTargetIdentity(target) == last->targetIdentity)
            detail = L"目标 · " + target->name;
        else detail = L"原目标已失效，使用下方回退设置。";
    } else if (targetKind == ActionPreview::Target::Cell && ValidCell(command.target)) {
        detail = std::format(L"落点 · ({}, {})", command.target % kBoardWidth, command.target / kBoardWidth);
    }
    return {TacticActionName(actor, choice), std::move(detail), icon};
}

void DrawRepeatTactics(const ui::WindowInstance& window, const MercenaryAutoState& data, const AutoEntry& entry,
    const Unit& unit, const TacticLine& fallback)
{
    const int x = window.x + kTacticCardLeft, y = window.y + 155;
    const auto record = ReadRepeatTacticsRecord(data, entry, unit);
    DrawTacticCard(x, y, kTacticCardWidth, 87);
    skin::DrawNameplate(x + 8, y + 6, kTacticCardWidth - 16, L"上次指令", 4, 3);
    ui::petVisual::Icon(x + 16, y + 43, record.icon, 32);
    DrawTacticCardText(x + 61, y + 36, kTacticCardWidth - 75, 22, record.action, skin::PanelTitleFont, skin::PanelTitleInk);
    DrawTacticCardText(x + 61, y + 60, kTacticCardWidth - 75, 22, record.target);

    const int fallbackY = window.y + kRepeatFallbackY;
    DrawTacticCard(x, fallbackY, kTacticCardWidth, kRepeatFallbackHeight, data.row == 2 ? 0xFFF0DCB1u : 0xFFF8EFDAu);
    if (data.row == 2) Box(x + 5, fallbackY + 6, 3, kRepeatFallbackHeight - 12, 0xFF36756Cu, 223);
    DrawTacticCardText(window.x + 53, fallbackY, 160, kRepeatFallbackHeight, fallback.title,
        skin::PanelBodyFont, skin::PanelBodyInk, TacticTextAlign::Center);
    DrawTacticCardText(window.x + 260, fallbackY, 284, kRepeatFallbackHeight, fallback.value,
        skin::PanelBodyFont, skin::PanelTitleInk, TacticTextAlign::Center);
    DrawTacticResources(window, data, unit, 308, 128);
}

void DrawTacticsEditor(session::ClientSession& session, const MercenaryAutoState& data,
    const ui::WindowInstance& w, const Snapshot& state)
{
    const int x = w.x, y = w.y;
    const auto& entry = data.members[data.selected];
    const auto* actor = TacticsUnit(data, entry);
    const auto* mouse = session.UiFrame().mouse.state.get();
    const int mx = mouse ? mouse->mouseX.Peek() - x : -1, my = mouse ? mouse->mouseY.Peek() - y : -1;
    const bool down = platform::ReadSessionMouseHeldButtons(session) & platform::LegacyMouseButton_Left;
    const auto center = [&](int left, int top, int width, std::wstring_view text, int ink = skin::PanelBodyInk) {
        const int size = render::TextMeasure(text, skin::PanelBodyFont);
        const std::array<std::int32_t, 4> clip{x + left, y + top, x + left + width, y + top + 19};
        render::DrawText2_456670(static_cast<std::int16_t>(x + left + std::max(0, (width - size) / 2)),
            static_cast<std::int16_t>(y + top), 4, skin::PanelBodyFont, static_cast<std::int8_t>(ink), text, 0, &clip);
    };
    render::ClearTextQueueTail_456D50(4);
    skin::DrawIvoryFrame(w);
    const auto mode = session.GetBattleAutomation();
    skin::DrawPanelTitle(w, data.field ? L"战前战术" : mode == Automation::Paused ? L"战斗战术 · 自动已暂停" : L"战斗战术");
    const auto name = data.teamPage ? std::wstring(L"队伍设置") :
        actor ? TacticsUnitLabel(data, entry, state) : std::wstring(L"参战单位");
    const bool hasUnits = HasTacticsUnits(data);
    if (hasUnits) {
        ui::detail::arcaneButtonSkin::DrawTextButton(x + 120, y + 50, 410, 28, name + L"  ▾",
            ControlBounds{120, 50, 530, 78}.Contains(mx, my), data.row == 0 && data.picker < 0, false);
    } else skin::DrawNameplate(x + 120, y + 50, 410, name, 4, 4);
    skin::DrawIvoryPane(x + 28, y + 142, 594, 328);
    const auto fields = TacticLines(data, entry, actor);
    const bool manual = !data.teamPage && actor && entry.draft.mode == AutoMode::Manual;
    const bool repeat = !data.teamPage && actor && entry.draft.mode == AutoMode::Repeat;
    if (data.picker < 0 && manual) {
        DrawManualTactics(w, data, *actor);
    } else if (data.picker < 0 && repeat && !fields.empty()) {
        DrawRepeatTactics(w, data, entry, *actor, fields.front());
    } else if (data.picker < 0) {
        center(42, 157, 566, TacticsHint(data, entry, actor));
        const int rowHeight = TacticRowHeight(int(fields.size()));
        for (int i = 0; i < int(fields.size()); ++i) {
            const int top = 181 + rowHeight * i;
            const int textTop = top + (rowHeight - render::GetFontMetrics(skin::PanelBodyFont).sHeight) / 2;
            const bool active = data.row == 2 + i;
            if (active) Box(x + 37, y + top + 1, 576, rowHeight - 2, 0xFFF0DCB1u, 222);
            Box(x + 42, y + top, 566, 1, 0xFFC8A878u, 223);
            if (active) Box(x + 42, y + top + 4, 3, rowHeight - 8, 0xFF36756Cu, 223);
            center(47, textTop, 166, fields[i].title);
            skin::DrawIvoryPane(x + 260, y + top + 4, 284, rowHeight - 8);
            center(261, textTop, 282, fields[i].value, skin::PanelTitleInk);
        }
    } else {
        center(42, 157, 566, data.field ? L"上次参战名单" : L"选择单位或队伍设置");
    }
    std::vector<std::wstring> pickerLabels;
    for (const auto& b : TacticButtons(session, data, state, int(fields.size()), pickerLabels)) {
        const bool hover = ControlBounds{b.x, b.y, b.x + b.width, b.y + b.height}.Contains(mx, my);
        const bool selected = b.row <= kPickerItem ? data.picker == kPickerItem - b.row
            : b.row == 1 && int(entry.draft.mode) == b.step;
        ui::detail::arcaneButtonSkin::DrawTextButton(x + b.x, y + b.y, b.width, b.height,
            b.label, hover, selected, hover && down);
        if (!b.shortcut.empty()) center(b.x, 517, b.width, b.shortcut);
        if (selected && b.row == 1 && data.row == 1)
            Box(x + b.x + 8, y + b.y + b.height + 2, b.width - 16, 2, 0xFF36756Cu, 224);
    }
    if (!data.status.empty()) center(51, 450, 548, data.status, skin::PanelTitleInk);
    else if (data.picker < 0 && (manual || repeat) && entry.awaitingBinding)
        center(51, 450, 548, TacticsHint(data, entry, actor), skin::PanelTitleInk);
    else if (mode == Automation::Running) center(44, 450, 562, L"自动战斗已启用，后续战斗继续自动");
    else if (mode == Automation::Paused) center(44, 450, 562, L"自动战斗已暂停，按 Y 恢复自动");
    else if (data.field) {
        const auto& protocol = session.TacticalProtocol();
        const bool loading = protocol.fieldTacticsPending && platform::ReadTickCount64() - protocol.fieldTacticsRequestedAt < 2500;
        center(44, 450, 562, loading ? L"正在读取当前队伍的战术资料…" : protocol.fieldTactics ?
            L"可在开战前设置招式，出手时按实际技能和资源校验。" : data.fieldRosterRevision ?
            L"当前队伍资料读取失败，请重新打开战前战术。" : hasUnits ?
            L"已读取上次参战资料，出手时重新校验。" : L"暂无单位资料，可先编辑队伍保护。");
    }
    else if (AnyTacticsEnabled(data)) center(44, 450, 562, L"自动战斗待启动");
    center(33, 532, 584, data.picker >= 0 ? L"方向键选择单位或队伍设置" : hasUnits ?
        L"LB/RB 切换单位   ↑↓ 选择   ←→ 调整   名牌上按 A 打开名单" : L"↑↓ 选择   ←→ 调整");
    const auto closeX = w.width - skin::CloseInset;
    const bool overClose = ControlBounds{closeX, skin::CloseY, closeX + skin::CloseSize,
        skin::CloseY + skin::CloseSize}.Contains(mx, my);
    if (overClose) render::DrawPngImage(down ? L"effects/arcane-ui/close-pressed.png" : L"effects/arcane-ui/close-hover.png",
        nullptr, x + closeX, y + skin::CloseY, skin::CloseSize, skin::CloseSize, 0xFFFFFFFFu, 225);
    else skin::DrawClose(w, 2, 225);
    render::ClearTextQueueTail_456D50(4);
}

void DrawTactics(session::ClientSession& session, ControlsState& controls, const Snapshot& state)
{
    auto& data = *controls.mercenaryAuto;
    DrawTacticsEditor(session, data, data.window, state);
}

std::map<session::ClientSession*, ControlsState> fieldTacticsEditors;

void ReadFieldTacticsEntries(session::ClientSession& session, MercenaryAutoState& data, const Snapshot& roster)
{
    const bool hadUnits = HasTacticsUnits(data);
    const auto previousIdentity = data.members[data.selected].identity;
    const auto previousFile = data.members[data.selected].file;
    data.field = roster;
    ControlIdentity id;
    id.connectionId = session.Connection().Id();
    id.bindingEpoch = session.TacticalProtocol().bindingEpoch;
    std::array<AutoEntry, kBattleSlots> members{};
    for (const auto& actor : data.field->units) {
        if (actor.id < 0 || actor.id >= kBattleSlots) continue;
        const auto* master = TacticsMaster(*data.field, actor);
        if (!master) continue;
        auto& entry = members[actor.id];
        entry = ReadTacticsEntry(session, id, *data.field, actor, *master, data);
        PrepareRules(entry);
    }
    data.members = std::move(members);
    const auto selected = std::ranges::find_if(data.members, [&](const auto& entry) {
        return entry.actor >= 0 && entry.identity == previousIdentity && entry.file == previousFile;
    });
    if (selected != data.members.end()) {
        data.selected = static_cast<int>(selected - data.members.begin());
        return;
    }
    const auto first = std::ranges::find_if(data.members, [](const auto& entry) { return entry.actor >= 0; });
    data.teamPage = first == data.members.end() || (hadUnits && data.teamPage);
    data.row = data.teamPage ? 2 : 1;
    data.picker = -1;
    data.selected = first == data.members.end() ? 0 : static_cast<int>(first - data.members.begin());
}

ControlsState& FieldEditor(ui::WindowInstance& window)
{
    auto& session = *window.ownerSession;
    auto& controls = fieldTacticsEditors[&session];
    const bool opening = !controls.mercenaryAuto;
    if (opening) controls.mercenaryAuto = std::make_shared<MercenaryAutoState>();
    auto& data = *controls.mercenaryAuto;
    const auto& protocol = session.TacticalProtocol();
    if (data.fieldRosterRevision != protocol.fieldTacticsRevision) {
        if (protocol.fieldTactics) ReadFieldTacticsEntries(session, data, *protocol.fieldTactics);
        else ReadFieldTacticsEntries(session, data, Snapshot{});
        data.fieldRosterRevision = protocol.fieldTacticsRevision;
    } else if (opening) {
        const auto cached = fieldTacticsRosters.find(TacticsFolder(session));
        ReadFieldTacticsEntries(session, data, cached != fieldTacticsRosters.end() ? cached->second : Snapshot{});
    }
    if (!opening) return controls;
    data.open = true;
    (void)RequestFieldTactics(session);
    ReadTeamOrDefaults(data, session);
    window.x = (platform::gWindowWidth - window.width) / 2;
    window.y = (platform::gWindowHeight - window.height) / 2;
    ui::WindowRuntime_UsePopupPosition(window, 0x4D544144u);
    return controls;
}
} // namespace

std::int32_t UpdateFieldTactics(ui::WindowInstance& window, std::int32_t)
{
    auto& session = *window.ownerSession;
    auto& controls = FieldEditor(window);
    auto& data = *controls.mercenaryAuto;
    if (data.open && ui::WindowRuntime_FieldTacticsFront(session)) {
        const auto* mouse = session.UiFrame().mouse.state.get();
        if ((platform::ReadSessionMouseHeldButtons(session) & platform::LegacyMouseButton_Left) == 0)
            controls.pointerCaptured = false;
        const bool pointer = mouse && platform::IsPointerInGameClient() && platform::IsClientWindowForeground();
        TacticsEditorInput(session, controls, data, window, pointer);
    }
    if (!data.open) {
        ui::WindowRuntime_RememberPopupPosition(window);
        window.state |= 0x8000u;
    }
    return 1;
}

std::int32_t DrawFieldTactics(ui::WindowInstance& window, std::int32_t)
{
    auto& controls = FieldEditor(window);
    const auto& data = *controls.mercenaryAuto;
    if (data.open) DrawTacticsEditor(*window.ownerSession, data, window, *data.field);
    return 1;
}

std::int32_t ReleaseFieldTactics(ui::WindowInstance& window, std::int32_t)
{
    fieldTacticsEditors.erase(window.ownerSession);
    return 1;
}

bool NavigateFieldTactics(session::ClientSession& session, int dx, int dy, int cycle,
    bool apply, bool cancel, bool stop, bool pause)
{
    const auto editor = fieldTacticsEditors.find(&session);
    if (editor == fieldTacticsEditors.end()) return true;
    auto& controls = editor->second;
    return NavigateTacticsEditor(session, controls, *controls.mercenaryAuto, dx, dy, cycle, apply, cancel, stop, pause);
}

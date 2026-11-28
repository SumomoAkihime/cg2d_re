#include "cg/tactical/TacticalProtocol.hpp"

#include "cg/platform/MainLoop.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/text/Encoding.hpp"

#include "../world/ChatHistory.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <initializer_list>
#include <limits>
#include <string>
#include <system_error>
#include <utility>

namespace cg::tactical {
namespace {

constexpr int kMaxAreaRadius = 24;

struct InvalidSnapshot {};

// yaml-cpp 提供节点读取；先限制为服务端的 JSON 字符串、容器及标量语法，拒绝 YAML 扩展和尾随文档。
class JsonSyntax {
public:
    explicit JsonSyntax(std::string_view bytes) : bytes_(bytes) {}

    bool CompleteObject()
    {
        const bool valid = Peek() == '{' && Value(0);
        return valid && Peek() == '\0';
    }

private:
    static bool Digit(char c) { return c >= '0' && c <= '9'; }
    static bool Hex(char c) { return Digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

    char Peek()
    {
        const auto first = bytes_.find_first_not_of(" \t\r\n");
        if (first == bytes_.npos) {
            bytes_ = {};
            return '\0';
        }
        bytes_.remove_prefix(first);
        return bytes_.front();
    }

    bool Take(char c)
    {
        if (Peek() != c) return false;
        bytes_.remove_prefix(1);
        return true;
    }

    bool Word(std::string_view word)
    {
        if (!bytes_.starts_with(word)) return false;
        bytes_.remove_prefix(word.size());
        return true;
    }

    bool Quoted()
    {
        if (!Take('"')) return false;
        while (!bytes_.empty()) {
            const char c = bytes_.front();
            bytes_.remove_prefix(1);
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return false;
            if (c != '\\') continue;
            if (bytes_.empty()) return false;
            const char escape = bytes_.front();
            bytes_.remove_prefix(1);
            if (escape == 'u') {
                if (bytes_.size() < 4 || !std::ranges::all_of(bytes_.substr(0, 4), Hex)) return false;
                bytes_.remove_prefix(4);
            } else if (std::string_view("\"\\/bfnrt").find(escape) == bytes_.npos) {
                return false;
            }
        }
        return false;
    }

    bool Number()
    {
        const auto consume = [&](std::string_view choices) {
            if (bytes_.empty() || choices.find(bytes_.front()) == choices.npos) return false;
            bytes_.remove_prefix(1);
            return true;
        };
        const auto digits = [&] {
            const auto count = bytes_.find_first_not_of("0123456789");
            const auto length = count == bytes_.npos ? bytes_.size() : count;
            bytes_.remove_prefix(length);
            return length != 0;
        };
        consume("-");
        if (!consume("0") && !digits()) return false;
        if (consume(".") && !digits()) return false;
        if (consume("eE")) {
            consume("+-");
            return digits();
        }
        return true;
    }

    bool Container(bool object, int depth)
    {
        const char end = object ? '}' : ']';
        bytes_.remove_prefix(1);
        if (Take(end)) return true;
        do {
            if (object && (!Quoted() || !Take(':'))) return false;
            if (!Value(depth + 1)) return false;
        } while (Take(','));
        return Take(end);
    }

    bool Value(int depth)
    {
        if (depth > 16) return false;
        switch (Peek()) {
        case '{': return Container(true, depth);
        case '[': return Container(false, depth);
        case '"': return Quoted();
        case 't': return Word("true");
        case 'f': return Word("false");
        case 'n': return Word("null");
        default: return Number();
        }
    }

    std::string_view bytes_;
};

void Require(bool condition)
{
    if (!condition) throw InvalidSnapshot {};
}

// 快照的数字以十进制文本直接落入目标整数类型，保留完整 64 位序号和 AT。
template <typename T>
bool ParseDecimal(std::string_view bytes, T& value)
{
    if (bytes.empty()) return false;
    const auto end = bytes.data() + bytes.size();
    const auto result = std::from_chars(bytes.data(), end, value);
    return result.ec == std::errc {} && result.ptr == end;
}

template <typename T>
T Decimal(const YAML::Node& node, bool quoted = false)
{
    T value {};
    Require(node.IsScalar() && node.Tag() == (quoted ? "!" : "?") && ParseDecimal(node.Scalar(), value));
    return value;
}

int Integer(const YAML::Node& map, const char* key)
{
    return Decimal<int>(map[key]);
}

int Integer(const YAML::Node& map, const char* key, int fallback)
{
    const auto node = map[key];
    return node ? Decimal<int>(node) : fallback;
}

int InRange(int value, int low, int high)
{
    Require(value >= low && value <= high);
    return value;
}

bool Boolean(const YAML::Node& map, const char* key, bool fallback = false)
{
    const auto value = map[key];
    if (!value) return fallback;
    Require(value.IsScalar() && value.Tag() == "?" && (value.Scalar() == "true" || value.Scalar() == "false"));
    return value.Scalar() == "true";
}

std::string String(const YAML::Node& node)
{
    Require(node.IsScalar() && node.Tag() == "!" && node.Scalar().find('\0') == std::string::npos);
    return node.Scalar();
}

// 引用模板或动作枚举必须是服务端发布的已知字面值。
template <typename T>
T Choice(const YAML::Node& map, const char* key, T fallback,
    std::initializer_list<std::pair<std::string_view, T>> choices)
{
    const auto node = map[key];
    if (!node) return fallback;
    const std::string value = String(node);
    for (const auto& [text, result] : choices) {
        if (value == text) return result;
    }
    throw InvalidSnapshot {};
}

YAML::Node Sequence(const YAML::Node& map, const char* key, std::size_t limit)
{
    const auto node = map[key];
    Require(node.IsSequence() && node.size() <= limit);
    return node;
}

bool CellValid(int cell) { return cell >= 0 && cell < kBoardCells; }
bool SlotValid(int slot) { return slot >= 0 && slot < kBattleSlots; }

const Unit* FindUnit(const Snapshot& snapshot, int id)
{
    const auto found = std::ranges::find(snapshot.units, id, &Unit::id);
    return found == snapshot.units.end() ? nullptr : &*found;
}

Timing ReadTiming(const YAML::Node& node)
{
    Timing result;
    result.at = Decimal<std::uint64_t>(node["at"]);
    result.order = Decimal<std::uint64_t>(node["order"]);
    if (const auto releaseAt = node["releaseAt"]) {
        result.releaseAt = Decimal<std::uint64_t>(releaseAt);
        result.releaseOrder = Decimal<std::uint64_t>(node["releaseOrder"]);
    }
    return result;
}

// 配置模板可使用公式参数，也可像旧客户端提供按方向分组的棋盘偏移。
Area ReadArea(const YAML::Node& node)
{
    Require(node.IsMap() && node["shape"]);
    Area result;
    result.fromTemplate = true;
    result.shape = Choice(node, "shape", Shape::Single, {
        {"single", Shape::Single}, {"circle", Shape::Circle}, {"line", Shape::Line},
        {"fan", Shape::Fan}, {"all", Shape::All}});
    result.unitTarget = Boolean(node, "unitTarget");
    const bool directed = result.shape == Shape::Line || result.shape == Shape::Fan;
    Require(!result.unitTarget || directed);
    if (result.shape == Shape::Line && node["length"]) {
        result.length = InRange(Integer(node, "length"), 1, kMaxAreaRadius);
    }

    const auto offsets = node["offsetsByDirection"];
    if (offsets) {
        constexpr std::array directions{"E", "SE", "S", "SW", "W", "NW", "N", "NE"};
        Require((directed || result.shape == Shape::Circle) && offsets.IsMap());
        auto& groups = result.offsetsByDirection.emplace();
        const std::size_t expected = directed ? directions.size() : 1;
        Require(offsets.size() == expected);
        for (std::size_t i = 0; i < expected; ++i) {
            auto& group = groups[i];
            for (const auto& pair : Sequence(offsets, directions[i], kBoardCells)) {
                Require(pair.IsSequence() && pair.size() == 2);
                const std::pair offset{
                    InRange(Decimal<int>(pair[0]), -kMaxAreaRadius, kMaxAreaRadius),
                    InRange(Decimal<int>(pair[1]), -kMaxAreaRadius, kMaxAreaRadius)};
                Require(!directed || offset != std::pair{0, 0});
                if (std::ranges::find(group, offset) == group.end()) group.push_back(offset);
            }
        }
    }
    if (result.shape == Shape::Circle && (!offsets || node["diameter"])) {
        result.diameter = InRange(Integer(node, "diameter"), 1, 2 * kMaxAreaRadius + 1);
        Require((result.diameter % 2) == 1);
    } else if (result.shape == Shape::Line && !offsets) {
        result.width = InRange(Integer(node, "width"), 1, 2 * kMaxAreaRadius + 1);
        Require((result.width % 2) == 1);
    } else if (result.shape == Shape::Fan && !offsets) {
        result.radius = InRange(Integer(node, "radius"), 1, kMaxAreaRadius);
    }
    return result;
}

template <typename Entry>
void ReadTargeting(const YAML::Node& node, const YAML::Node& areas, Entry& entry)
{
    entry.aim = Choice(node, "aim", Aim::Enemy, {
        {"enemy", Aim::Enemy}, {"ally", Aim::Ally}, {"cell", Aim::Ground}, {"auto", Aim::Automatic}});
    entry.recipients = Choice(node, "recipients", Recipients::Enemy, {
        {"enemy", Recipients::Enemy}, {"ally", Recipients::Ally}, {"self", Recipients::Self},
        {"all", Recipients::All}, {"battlefield", Recipients::Battlefield}});
    const auto directed = node["unitAreaTemplate"];
    const auto area = node["areaTemplate"];
    if (!directed && !area) return;
    Require(areas.IsMap() && !(directed && area));
    entry.area = ReadArea(areas[String(directed ? directed : area)]);
    Require(entry.area.unitTarget == static_cast<bool>(directed));
}

Preparation ReadPreparation(const YAML::Node& node)
{
    return Choice(node, "prepare", Preparation::None, {
        {"physical", Preparation::Physical}, {"magic", Preparation::Magic}});
}

template <typename Entry>
void ReadCost(const YAML::Node& node, Entry& entry)
{
    entry.cp = Integer(node, "cp", 0);
    entry.mp = Integer(node, "mp", 0);
    entry.cpOwner = InRange(Integer(node, "cpOwner", -1), -1, kBattleSlots - 1);
    entry.cpKnown = Boolean(node, "cpKnown");
    entry.mpKnown = Boolean(node, "mpKnown");
    entry.free = Boolean(node, "free");
}

Skill ReadSkill(const YAML::Node& node, const YAML::Node& areas)
{
    Require(node.IsMap());
    Skill skill;
    skill.tech = Integer(node, "tech");
    Require(skill.tech >= 0);
    skill.name = text::FromUtf8Wide(String(node["name"]));
    skill.command = Integer(node, "command");
    skill.level = Integer(node, "level");
    skill.effectCommand = Integer(node, "effectCommand");
    skill.range = InRange(Integer(node, "range"), 0, kBoardCells);
    skill.radius = InRange(Integer(node, "radius"), 0, kBoardCells);
    skill.cast = Integer(node, "cast");
    skill.recovery = Integer(node, "recovery");
    skill.push = InRange(Integer(node, "push"), 0, kBoardWidth - 1);
    skill.move = Boolean(node, "move");
    skill.unlimitedRange = Boolean(node, "unlimitedRange");
    ReadCost(node, skill);
    ReadTargeting(node, areas, skill);
    skill.prepare = ReadPreparation(node);
    return skill;
}

Unit ReadUnit(const YAML::Node& node, const YAML::Node& areas)
{
    Require(node.IsMap());
    Unit unit;
    unit.id = InRange(Integer(node, "id"), 0, kBattleSlots - 1);
    unit.owner = InRange(Integer(node, "owner"), -1, kBattleSlots - 1);
    unit.cell = InRange(Integer(node, "cell"), 0, kBoardCells - 1);
    unit.name = text::FromUtf8Wide(String(node["name"]));
    unit.graphic = Integer(node, "graphic");
    unit.hp = Integer(node, "hp");
    unit.maxHp = Integer(node, "maxHp");
    unit.mp = Integer(node, "mp");
    unit.maxMp = Integer(node, "maxMp");
    unit.cp = Integer(node, "cp");
    unit.maxCp = Integer(node, "maxCp");
    unit.range = InRange(Integer(node, "range"), 0, kBoardCells);
    unit.enemy = Boolean(node, "enemy");
    unit.pushImmune = Boolean(node, "pushImmune");
    unit.timing = ReadTiming(node);
    Require(unit.graphic >= 0 && unit.hp >= 0 && unit.maxHp >= 0 && unit.mp >= 0 && unit.maxMp >= 0
        && unit.cp >= 0 && unit.cp <= unit.maxCp);
    if (node["skills"]) {
        for (const auto& entry : Sequence(node, "skills", 256)) {
            unit.skills.push_back(ReadSkill(entry, areas));
        }
    }
    if (node["extraSkills"]) {
        for (const auto& entry : Sequence(node, "extraSkills", 256)) {
            auto skill = ReadSkill(entry, areas);
            if (std::ranges::find(unit.skills, skill.tech, &Skill::tech) == unit.skills.end()) {
                unit.skills.push_back(std::move(skill));
            }
        }
    }
    return unit;
}

void ReadEffect(const YAML::Node& node, const YAML::Node& areas, Effect& effect)
{
    Require(node.IsMap());
    effect.unit = InRange(Integer(node, "unit"), 0, kBattleSlots - 1);
    effect.target = InRange(Integer(node, "target"), -1, kBoardCells - 1);
    effect.tech = Integer(node, "tech");
    Require(effect.tech >= 0);
    effect.cell = InRange(Integer(node, "cell", -1), -1, kBoardCells - 1);
    effect.origin = InRange(Integer(node, "origin", -1), -1, kBoardCells - 1);
    effect.direction = InRange(Integer(node, "direction", -1), -1, 8);
    Require(effect.direction != 4);
    effect.command = Integer(node, "command", -1);
    effect.level = Integer(node, "level", 0);
    effect.effectCommand = Integer(node, "effectCommand", -1);
    effect.radius = InRange(Integer(node, "radius", 0), 0, kBoardCells);
    ReadTargeting(node, areas, effect);
    effect.prepare = ReadPreparation(node);
}

Cast ReadCast(const YAML::Node& node, const YAML::Node& areas)
{
    Cast cast;
    ReadEffect(node, areas, cast);
    Require(CellValid(cast.cell) && CellValid(cast.origin) && (cast.target == -1 || SlotValid(cast.target)));
    cast.releaseAt = Decimal<std::uint64_t>(node["releaseAt"]);
    cast.releaseOrder = Decimal<std::uint64_t>(node["releaseOrder"]);
    cast.nextAt = Decimal<std::uint64_t>(node["nextAt"]);
    cast.nextOrder = Decimal<std::uint64_t>(node["nextOrder"]);
    return cast;
}

Action ReadAction(const YAML::Node& node, const YAML::Node& areas)
{
    Action action;
    ReadEffect(node, areas, action);
    action.kind = static_cast<Kind>(InRange(Integer(node, "kind"), 0, static_cast<int>(Kind::Interrupt)));
    action.phase = Choice(node, "phase", Phase::Instant, {
        {"instant", Phase::Instant}, {"cast", Phase::Cast}, {"release", Phase::Release}, {"fizzle", Phase::Fizzle}});
    if (action.kind == Kind::Move || (action.kind == Kind::Skill && action.aim == Aim::Ground)) {
        Require(CellValid(action.target));
    } else {
        Require(action.target == -1 || SlotValid(action.target));
    }
    for (const auto& cell : Sequence(node, "path", kBoardCells)) {
        action.path.push_back(InRange(Decimal<int>(cell), 0, kBoardCells - 1));
    }
    if (node["contacts"]) {
        for (const auto& entry : Sequence(node, "contacts", kBattleSlots)) {
            Require(entry.IsMap());
            action.contacts.push_back({InRange(Integer(entry, "unit"), 0, kBattleSlots - 1), Boolean(entry, "hit")});
        }
    }
    if (const auto push = node["push"]) {
        Require(push.IsMap());
        action.push = Push{InRange(Integer(push, "unit"), 0, kBattleSlots - 1),
            InRange(Integer(push, "from"), 0, kBoardCells - 1), InRange(Integer(push, "to"), 0, kBoardCells - 1)};
    }
    action.interrupted = InRange(Integer(node, "interrupted", -1), -1, kBattleSlots - 1);
    return action;
}

Prediction ReadPrediction(const YAML::Node& node, const YAML::Node& areas)
{
    Require(node.IsMap());
    Prediction result;
    result.timing = ReadTiming(node);
    result.tech = Integer(node, "tech", 0);
    Require(result.tech >= 0);
    result.range = InRange(Integer(node, "range", 0), 0, kBoardCells);
    result.push = InRange(Integer(node, "push", 0), 0, kBoardWidth - 1);
    result.available = Boolean(node, "available", true);
    result.unlimitedRange = Boolean(node, "unlimitedRange");
    ReadTargeting(node, areas, result);
    ReadCost(node, result);
    return result;
}

Preview ReadPreview(const YAML::Node& node, const YAML::Node& areas)
{
    Require(node.IsMap());
    Preview preview;
    preview.wait = ReadPrediction(node["wait"], areas);
    preview.move = ReadPrediction(node["move"], areas);
    preview.attack = ReadPrediction(node["attack"], areas);
    preview.interrupt = ReadPrediction(node["interrupt"], areas);
    for (const auto& entry : Sequence(node, "skills", 256)) {
        preview.skills.push_back(ReadPrediction(entry, areas));
    }
    return preview;
}

// 所有字段和引用先落到独立对象，任一字段失败均不影响当前租约、输入锁或演出。
Snapshot ReadSnapshot(const std::string& text)
{
    Require(JsonSyntax(text).CompleteObject());
    const auto root = YAML::Load(text);
    Require(root.IsMap() && Integer(root, "width") == kBoardWidth && Integer(root, "height") == kBoardWidth);
    Snapshot snapshot;
    snapshot.lease = Decimal<std::uint64_t>(root["lease"], true);
    Require(snapshot.lease != 0);
    snapshot.sequence = Decimal<std::uint64_t>(root["seq"], true);
    snapshot.revision = Decimal<std::uint64_t>(root["revision"]);
    snapshot.now = Decimal<std::uint64_t>(root["now"]);
    snapshot.owner = InRange(Integer(root, "owner"), 0, kBattleSlots - 1);
    snapshot.active = InRange(Integer(root, "active"), -1, kBattleSlots - 1);
    snapshot.movement = InRange(Integer(root, "movement"), 1, kBoardWidth - 1);
    snapshot.timeout = InRange(Integer(root, "timeout"), 1, 300);
    snapshot.remaining = InRange(Integer(root, "remaining"), 0, snapshot.timeout * 1000);
    snapshot.opening = Boolean(root, "opening");
    if (const auto ground = root["ground"]) {
        Require(ground.IsMap());
        constexpr auto maxOrigin = (std::numeric_limits<int>::max)() - kBoardWidth * 4;
        snapshot.ground = Ground{InRange(Integer(ground, "mapType"), 0, 5),
            InRange(Integer(ground, "mapId"), 0, (std::numeric_limits<int>::max)()),
            InRange(Integer(ground, "originX"), 0, maxOrigin), InRange(Integer(ground, "originY"), 0, maxOrigin)};
    }
    for (const auto& entry : Sequence(root, "blocked", kBoardCells)) {
        snapshot.blocked.set(static_cast<std::size_t>(InRange(Decimal<int>(entry), 0, kBoardCells - 1)));
    }

    const auto areas = root["areaTemplates"];
    Require(!areas || areas.IsMap());
    std::bitset<kBattleSlots> identifiers;
    std::bitset<kBoardCells> occupied;
    for (const auto& entry : Sequence(root, "units", kBattleSlots)) {
        auto unit = ReadUnit(entry, areas);
        const auto id = static_cast<std::size_t>(unit.id);
        const auto cell = static_cast<std::size_t>(unit.cell);
        Require(!identifiers.test(id) && (unit.hp == 0 || !occupied.test(cell)));
        identifiers.set(id);
        if (unit.hp > 0) occupied.set(cell);
        snapshot.units.push_back(std::move(unit));
    }
    const auto owner = FindUnit(snapshot, snapshot.owner);
    Require(owner && !owner->enemy && owner->owner == owner->id);
    for (const auto& unit : snapshot.units) {
        const auto player = FindUnit(snapshot, unit.owner);
        Require(unit.enemy ? unit.owner == -1 : player && !player->enemy && player->owner == player->id);
    }
    if (snapshot.active != -1) {
        const auto active = FindUnit(snapshot, snapshot.active);
        Require(active && !active->enemy && active->hp > 0);
    }
    if (root["casts"]) {
        std::bitset<kBattleSlots> casters;
        for (const auto& entry : Sequence(root, "casts", kBattleSlots)) {
            auto cast = ReadCast(entry, areas);
            const auto id = static_cast<std::size_t>(cast.unit);
            Require(identifiers.test(id) && !casters.test(id));
            casters.set(id);
            snapshot.casts.push_back(std::move(cast));
        }
    }
    if (const auto preview = root["preview"]) snapshot.preview = ReadPreview(preview, areas);
    if (const auto action = root["action"]) {
        snapshot.action = ReadAction(action, areas);
        const auto& effect = *snapshot.action;
        Require(FindUnit(snapshot, effect.unit) != nullptr);
        if (effect.target != -1 && effect.kind != Kind::Move && effect.aim != Aim::Ground) {
            Require(FindUnit(snapshot, effect.target) != nullptr);
        }
        for (const auto& contact : effect.contacts) Require(FindUnit(snapshot, contact.unit) != nullptr);
        if (effect.push) Require(FindUnit(snapshot, effect.push->unit) != nullptr);
        if (effect.interrupted != -1) Require(FindUnit(snapshot, effect.interrupted) != nullptr);
    }
    return snapshot;
}

bool WorldSession(session::ClientSession& session)
{
    const auto& scene = session.WorldScene();
    const auto& connection = session.Connection();
    return connection.TacticalEndpoint() && connection.IoEnabled()
        && scene.sceneType == 9 && (scene.pendingSceneType < 0 || scene.pendingSceneType == 9)
        && !session.Disconnected();
}

bool ConnectedWorld(session::ClientSession& session)
{
    const auto& scene = session.WorldScene();
    return WorldSession(session) && scene.battle.entryPending == 0
        && scene.logoutToTownPending == 0 && scene.gameplayRepliesSuppressed == 0;
}

bool ReadyWorld(session::ClientSession& session)
{
    const auto& scene = session.WorldScene();
    return ConnectedWorld(session) && scene.sceneState == 3 && scene.worldEntryRepliesPendingMask == 0;
}

void AcceptSnapshot(session::ClientSession& session, Snapshot snapshot)
{
    auto& battle = session.Tactical();
    if (battle.ending || session.TacticalProtocol().acknowledgeExit || snapshot.lease <= battle.closedLease) return;
    const auto& prior = battle.latest;
    if (!prior && !ReadyWorld(session)) return;
    if (prior) {
        if (prior->lease != snapshot.lease || prior->owner != snapshot.owner || prior->revision > snapshot.revision
            || prior->sequence > snapshot.sequence || prior->now > snapshot.now) return;
        if (prior->sequence == snapshot.sequence && snapshot.active >= 0 && prior->active != snapshot.active) return;
        if (!snapshot.ground) snapshot.ground = prior->ground;
    }
    if (!snapshot.ground) return;
    if (!prior || prior->revision != snapshot.revision) {
        battle.frames.push_back(snapshot);
    } else {
        // 同修订号也可发生开场结束、换轮或队员离开。同步画面状态，但该动作只播放一次。
        auto update = snapshot;
        update.action.reset();
        if (!battle.frames.empty() && battle.frames.back().revision == update.revision && !battle.frames.back().action) {
            battle.frames.back() = std::move(update);
        } else {
            battle.frames.push_back(std::move(update));
        }
    }
    if (!prior || prior->sequence != snapshot.sequence || prior->active != snapshot.active) {
        battle.submitted = false;
        battle.feedback.clear();
    }
    battle.receivedAtMs = platform::ReadTickCount64();
    battle.latest = std::move(snapshot);
}

std::wstring RejectMessage(std::string_view code)
{
    if (code == "TURN_STALE") return L"行动时机已过，请等待下一次行动。";
    if (code == "ACTION_NOT_ALLOWED") return L"当前无法执行这项行动。";
    if (code == "TEAM_NOT_READY") return L"队伍尚未满足参战条件。";
    if (code == "LEADER_REQUIRED") return L"请由队长发起挑战。";
    if (code == "ENEMY_SOURCE_MISSING") return L"敌方配置缺失，暂时无法挑战。";
    if (code == "BOARD_NOT_READY") return L"战棋地图尚未就绪。";
    if (code == "BATTLE_UNAVAILABLE") return L"当前无法开启战斗。";
    return text::FromGbkWide(code);
}

network::SendResult SendCommand(network::CgConnection& connection, std::string_view packet)
{
    return connection.SendPacket(packet.data(), static_cast<std::uint32_t>(packet.size()));
}

void AcknowledgeExit(session::ClientSession& session)
{
    auto& state = session.TacticalProtocol();
    auto& connection = session.Connection();
    if (!state.acknowledgeExit || !connection.IoEnabled() || !connection.TacticalEndpoint()) return;
    // 结算后角色可能已回到原图，沿同一个 eL 入口由服务器按角色状态去重。
    if (connection.AcknowledgeBattleExit(0) == network::SendResult::Queued) state.acknowledgeExit = false;
}

void EndLease(session::ClientSession& session, bool acknowledge) noexcept
{
    auto& battle = session.Tactical();
    battle.closedLease = battle.latest->lease;
    battle.latest.reset();
    battle.submitted = false;
    battle.feedback.clear();
    battle.ending = true;
    session.TacticalProtocol().acknowledgeExit = acknowledge;
}

// NR 文本仅允许其四种转义，检查 GBK 双字节边界后再交给旧解码器。
bool ValidToken(std::string_view token, bool ascii)
{
    if (token.empty()) return false;
    while (!token.empty()) {
        const unsigned char first = static_cast<unsigned char>(token.front());
        token.remove_prefix(1);
        if (first >= 0x80) {
            if (ascii || token.empty() || first == 0xFF) return false;
            const auto second = static_cast<unsigned char>(token.front());
            if (second < 0x40 || second == 0x7F || second == 0xFF) return false;
            token.remove_prefix(1);
        } else if (first == '\\') {
            if (token.empty() || std::string_view("\\Snr").find(token.front()) == token.npos) return false;
            token.remove_prefix(1);
        } else if (first <= 0x20 || first == 0x7F) {
            return false;
        }
    }
    return true;
}

std::string_view ProtocolHeader(std::string_view line) noexcept
{
    const auto header = line.substr(0, line.find_first_of(std::string_view(" \r\n\0", 4)));
    if (header == "TcState" || header == "TcReject" || header == "TcEnd") return header;
    return {};
}

} // namespace

bool IsProtocolLine(std::string_view line) noexcept
{
    return !ProtocolHeader(line).empty();
}

bool ReceiveProtocolLine(network::CgConnection& connection, std::string_view line)
{
    const auto header = ProtocolHeader(line);
    if (header.empty()) return false;
    const auto separator = header.size();

    auto& session = connection.Owner();
    auto& battle = session.Tactical();
    if (!WorldSession(session) || (header != "TcEnd" && !ConnectedWorld(session))
        || session.TacticalProtocol().capability != 2
        || separator == line.size() || line[separator] != ' ' || !line.ends_with(" \n")) return true;
    line.remove_suffix(2);
    if (line.size() <= separator) return true;
    const auto token = line.substr(separator + 1);
    if (!ValidToken(token, header != "TcReject")) return true;
    try {
        const std::string encoded(token);
        const auto text = connection.UnescapeText(encoded.c_str());
        if (header == "TcState") {
            if (!battle.ending) AcceptSnapshot(session, ReadSnapshot(text));
        } else if (header == "TcEnd") {
            std::uint64_t lease = 0;
            if (ParseDecimal(text, lease) && battle.latest && battle.latest->lease == lease) {
                EndLease(session, true);
                AcknowledgeExit(session);
            }
        } else if (!battle.ending && !session.TacticalProtocol().acknowledgeExit) {
            auto feedback = RejectMessage(text);
            battle.submitted = false;
            battle.feedback = std::move(feedback);
            if (!battle.latest) world::AppendChatMessage_44B050(session, battle.feedback, 4, 3);
        }
    } catch (const InvalidSnapshot&) {
        return true;
    } catch (const YAML::Exception&) {
        return true;
    } catch (const std::system_error&) {
        return true;
    }
    return true;
}

void ObserveMapChange(session::ClientSession& session) noexcept
{
    // 简单登出先从战斗移除角色、后发 GmNM，原租约可能没有给该角色的 TcEnd。
    if (session.WorldScene().logoutToTownPending != 0 && session.Tactical().latest) EndLease(session, false);
}

bool SubmitAction(session::ClientSession& session, Kind kind, int target, int tech)
{
    auto& battle = session.Tactical();
    const auto& snapshot = battle.latest;
    if (!snapshot || battle.submitted || !ReadyWorld(session) || session.TacticalProtocol().capability != 2) return false;
    const auto active = FindUnit(*snapshot, snapshot->active);
    if (!active || active->enemy || active->hp <= 0 || active->owner != snapshot->owner) return false;

    switch (kind) {
    case Kind::Wait:
        if (target != -1 || tech != 0) return false;
        break;
    case Kind::Move:
        if (!CellValid(target) || tech != 0) return false;
        break;
    case Kind::Attack:
    case Kind::Interrupt:
        if (!SlotValid(target) || tech != 0) return false;
        break;
    case Kind::Skill: {
        const auto skill = std::ranges::find(active->skills, tech, &Skill::tech);
        if (skill == active->skills.end()) return false;
        switch (skill->aim) {
        case Aim::Ground: if (!CellValid(target)) return false; break;
        case Aim::Automatic: if (target != -1) return false; break;
        case Aim::Enemy:
        case Aim::Ally: if (!SlotValid(target)) return false; break;
        }
        break;
    }
    default: return false;
    }

    const auto lease = snapshot->lease;
    const auto sequence = snapshot->sequence;
    const auto actor = active->id;
    const auto packet = std::format("TcAct {}|{}|{}|{}|{}|{} \n", lease, sequence, actor,
        static_cast<int>(kind), target, tech);
    auto& connection = session.Connection();
    const auto id = connection.Id();
    battle.submitted = true;
    const bool queued = SendCommand(connection, packet) == network::SendResult::Queued;
    // 发送 Hook 可能关闭连接。只有同一连接同一回合才写回入队结果。
    if (connection.Id() == id && battle.latest && battle.latest->lease == lease
        && battle.latest->sequence == sequence && battle.latest->active == actor) {
        battle.submitted = queued;
        if (queued) battle.feedback.clear();
    }
    return queued;
}

void RequestSync(session::ClientSession& session)
{
    const auto& battle = session.Tactical();
    if (!battle.latest || !ConnectedWorld(session) || session.TacticalProtocol().capability != 2) return;
    static_cast<void>(SendCommand(session.Connection(), std::format("TcSync {} \n", battle.latest->lease)));
}

void UpdateProtocol(session::ClientSession& session)
{
    auto& connection = session.Connection();
    if (!connection.TacticalEndpoint()) {
        // Close 已清网络状态，宿主在同一帧关闭窗口后再释放界面对象。
        auto& battle = session.Tactical();
        if (battle.controls || battle.view) ResetBattlePresentation(battle);
        return;
    }
    auto& state = session.TacticalProtocol();
    const auto sceneType = session.WorldScene().sceneType;
    // 普通战斗从世界状态9进入10，已登记的仍是当前角色。其余场景解除角色绑定。
    if (!connection.IoEnabled() || session.Disconnected() || (sceneType != 9 && sceneType != 10)) {
        ResetProtocol(session);
        ResetBattlePresentation(session.Tactical());
        return;
    }
    AcknowledgeExit(session);
    if (!ReadyWorld(session)) return;
    const auto id = connection.Id();
    if (state.capability == 0 && SendCommand(connection, "TcCap 1 \n") == network::SendResult::Queued
        && connection.Id() == id) state.capability = 1;
    if (state.capability == 1 && ReadyWorld(session) && SendCommand(connection, "TcCap 2 \n") == network::SendResult::Queued
        && connection.Id() == id) state.capability = 2;
}

void ResetProtocol(session::ClientSession& session) noexcept
{
    session.TacticalProtocol() = {};
    auto& battle = session.Tactical();
    battle.latest.reset();
    battle.frames.clear();
    battle.receivedAtMs = 0;
    battle.closedLease = 0;
    battle.feedback.clear();
    battle.announced = false;
    battle.submitted = false;
    battle.ending = false;
}
} // namespace cg::tactical

#include "cg/tactical/TacticalProtocol.hpp"
#include "cg/tactical/TacticalPreferences.hpp"
#include "cg/tactical/TacticalLink.hpp"
#include "TacticalLatency.hpp"
#include "cg/tactical/PetTraits.hpp"
#include "cg/audio/LegacyAudio.hpp"
#include "cg/tactical/TacticalBattleControls.hpp"
#include "cg/tactical/TacticalControl.hpp"

#include "cg/platform/MainLoop.hpp"
#include "cg/session/ClientHost.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/text/Encoding.hpp"
#include "cg/ui/GamepadNpcMenu.hpp"
#include "cg/world/PetTechniqueRecord.hpp"
#include "cg/world/PlayerSlots.hpp"

#include "../world/ChatHistory.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <array>
#include <bitset>
#include <charconv>
#include <format>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <string>
#include <system_error>
#include <utility>

namespace cg::tactical {
namespace {

constexpr int kMaxAreaRadius = 24;
constexpr std::size_t kMaxTacticalTechniques = world::kSkillSlotCount * world::kTechniqueSlotCount;
constexpr std::size_t kMaxStatePartBytes = 4096;
constexpr std::size_t kMaxStateParts = 128;
constexpr std::size_t kMaxStateBytes = kMaxStatePartBytes * kMaxStateParts;
// 最长租约 20 位，两个分片数字各最多 3 位，分隔符 3 个。每个未转义字节最多占两个线上字节。
constexpr std::size_t kMaxStatePartTokenBytes = 2 * (kMaxStatePartBytes + 20 + 3 + 3 + 3);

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
    result.gridLength = Boolean(node, "gridLength");
    result.centeredRow = Boolean(node, "centeredRow");
    result.extended = Boolean(node, "extended");
    Require(!result.gridLength || result.shape == Shape::Line);
    const bool directed = result.shape == Shape::Line || result.shape == Shape::Fan;
    Require(!result.unitTarget || directed);
    if (result.shape == Shape::Line && node["length"]) {
        result.length = InRange(Integer(node, "length"), 1, kMaxAreaRadius);
    }

    const auto offsets = node["offsetsByDirection"];
    Require(!result.centeredRow || (result.shape == Shape::Line && result.length > 0 && !offsets));
    Require(!result.extended || (!offsets && !result.centeredRow && !result.gridLength
        && (result.shape == Shape::Circle || result.shape == Shape::Line)));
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

bool IsSacrifice(int command, int tech)
{
    return command == kSacrificeCommand || tech == kSacrificeTech;
}

bool IsSelfDestruct(int command, int tech)
{
    return command == kSelfDestructCommand || tech == kSelfDestructTech;
}

bool RequiresTacticalCapability30(int tech)
{
    const int group = tech / 100;
    const int index = tech % 100;
    return (group >= 19 && group <= 31 && index >= 16 && index <= 25)
        || (group >= 27 && group <= 30 && index == 48)
        || (group >= 19 && group <= 22 && index == 99)
        || ((group == 283 || (group >= 403 && group <= 405)) && index <= 14)
        || tech == 27800;
}

template<class Targeting>
void ValidateRemainingSkills(const Targeting& value)
{
    if (IsResourceAttack(value.command) || IsResourceAttackTech(value.tech)) {
        Require((value.command == kEnergyDrainCommand && value.tech >= 8400 && value.tech <= 8409)
            || (value.command == kGoldAttackCommand && value.tech >= 8700 && value.tech <= 8709));
        Require(value.aim == Aim::Enemy && value.recipients == Recipients::Enemy && value.area.shape == Shape::Single);
    }
    if (value.command == kCopyCommand || IsCopyTech(value.tech)) {
        Require(value.command == kCopyCommand && IsCopyTech(value.tech)
            && value.aim == Aim::Ally && value.recipients == Recipients::Ally && value.area.shape == Shape::Single);
    }
}

template<class Targeting>
bool ValidSelfDestructTargeting(const Targeting& value)
{
    return value.aim == Aim::Automatic && value.recipients == Recipients::Enemy
        && value.area.shape == Shape::Circle && !value.area.offsetsByDirection && value.area.diameter >= 3;
}

template<class Targeting>
bool ValidAttributeDanceTargeting(const Targeting& value, int command)
{
    const bool ally = AttributeDanceAlly(command);
    return value.aim == (ally ? Aim::Ally : Aim::Enemy) && value.recipients == (ally ? Recipients::Ally : Recipients::Enemy)
        && value.area.shape == Shape::Circle && value.area.diameter >= 3 && !value.area.offsetsByDirection;
}

template<class Targeting>
bool ValidDanceReach(const Targeting& value)
{
    if (!value.area.extended) return value.unlimitedRange;
    if (value.unlimitedRange) return false;
    switch (value.area.diameter) {
    case 5: return value.range == 9;
    case 7: return value.range == 8;
    case 11: return value.range == 7;
    default: return false;
    }
}

template<class Targeting>
bool ValidDanceTargeting(const Targeting& value)
{
    return value.aim == Aim::Automatic && value.recipients == Recipients::All && value.area.shape == Shape::All;
}

bool SameSacrificeUnit(const Unit& before, const Unit& after)
{
    return before.enemy == after.enemy && before.mercenary == after.mercenary
        && before.owner == after.owner && before.master == after.master && before.name == after.name;
}

template<class Targeting>
bool ValidSacrificeTargeting(const Targeting& value)
{
    return value.aim == Aim::Automatic && value.recipients == Recipients::Ally && value.area.shape == Shape::All;
}

// 仅校验会改变选人、移动或事件解释的协议字段；CP、AT 和射程沿用本场快照。
struct CraftTargeting {
    Aim aim;
    int diameter; // 0 表示单体。
    bool move;
    bool charge = false;
};

constexpr std::array<CraftTargeting, kRadiantVerdictTech - kGaleSlashTech + 1> kCraftTargeting{{
    {Aim::Enemy, 0, true},        // 疾风斩
    {Aim::Enemy, 5, true, true},  // 剑刃风暴
    {Aim::Ground, 7, false, true}, // 箭雨
    {Aim::Ally, 7, false},        // 集结号令
    {Aim::Enemy, 0, false},       // 钉足箭
    {Aim::Ally, 7, false},        // 急行令
    {Aim::Ally, 0, true},         // 誓约守护
    {Aim::Enemy, 0, true},        // 凿甲
    {Aim::Enemy, 0, true, true},  // 断岳
    {Aim::Enemy, 0, true},        // 推山掌
    {Aim::Ally, 5, false},        // 烟遁
    {Aim::Enemy, 0, true},        // 追命飞刀
    {Aim::Ally, 0, false},        // 急祷
    {Aim::Ground, 5, false},      // 缚影咒
    {Aim::Ally, 5, false},        // 不落枪阵
    {Aim::Ground, 0, false},      // 隔山劲，单独校验直线模板。
    {Aim::Enemy, 0, true},        // 夹影袭
    {Aim::Ally, 3, false},        // 解围刃，选友方、打相邻敌方。
    {Aim::Enemy, 0, true},        // 血誓斩
    {Aim::Enemy, 0, true},        // 归魂刃
    {Aim::Ally, 0, false, true},  // 归途圣歌
    {Aim::Ally, 7, false},        // 一叶结界
    {Aim::Enemy, 0, false},       // 无相弹
    {Aim::Enemy, 7, false, true}, // 七曜共鸣
    {Aim::Ally, 0, false},        // 两仪化身
    {Aim::Ally, 7, false},        // 返璞归真
    {Aim::Enemy, 0, false},       // 洞察破绽
    {Aim::Enemy, 0, false},       // 抢先示警，选敌人，支援其公开落区内的友军。
    {Aim::Ally, 0, false},        // 圣援换位
    {Aim::Enemy, 0, true},        // 辉光裁决
}};

Aim NewCraftAim(int tech)
{
    const auto aim = NewCraft(tech).aim;
    return aim == CraftAim::Ground ? Aim::Ground : aim == CraftAim::Enemy ? Aim::Enemy : Aim::Ally;
}

std::wstring_view PetRelationName(std::string_view key)
{
    if (key == "stranger") return L"陌生";
    if (key == "familiar") return L"熟悉";
    if (key == "trust") return L"信赖";
    if (key == "close") return L"亲密";
    if (key == "friend") return L"挚友";
    if (key == "bond") return L"羁绊";
    return {};
}

// 本人携宠的私有扩展。缺字段、格式不符或槽位不匹配时整组隐藏，不沿用上个响应。
std::array<std::wstring_view, 5> ReadPetRelations(const YAML::Node& node,
    const std::array<std::optional<AilmentResistances>, 6>& subjects)
{
    std::array<std::wstring_view, 5> names{};
    if (!node || !node.IsSequence() || node.size() != names.size()) return {};
    for (std::size_t slot = 0; slot < names.size(); ++slot) {
        const auto entry = node[slot];
        if (entry.IsNull()) continue;
        if (!subjects[slot + 1] || !entry.IsScalar() || entry.Tag() != "!") return {};
        names[slot] = PetRelationName(entry.Scalar());
        if (names[slot].empty()) return {};
    }
    return names;
}

// 战棋候补与世界待命分离。旧服没有该字段，格式有误也只隐藏候补入口。
std::array<PetReserveOption, 5> ReadPetReserve(const YAML::Node& node,
    const std::array<std::optional<AilmentResistances>, 6>& subjects)
{
    std::array<PetReserveOption, 5> choices{};
    if (!node || !node.IsSequence() || node.size() != choices.size()) return {};
    for (std::size_t slot = 0; slot < choices.size(); ++slot) {
        const auto entry = node[slot];
        if (entry.IsNull()) continue;
        if (!subjects[slot + 1] || !entry.IsMap() || entry.size() != 2) return {};
        const auto key = entry["key"], selected = entry["selected"];
        std::uint64_t lease = 0;
        if (!key || !selected || !key.IsScalar() || key.Tag() != "!" || !ParseDecimal(key.Scalar(), lease) || !lease ||
            !selected.IsScalar() || selected.Tag() != "?" ||
            (selected.Scalar() != "true" && selected.Scalar() != "false")) return {};
        if (std::ranges::any_of(choices, [lease](const PetReserveOption& value) { return value.key == lease; })) return {};
        choices[slot] = {lease, selected.Scalar() == "true"};
    }
    return choices;
}

std::optional<ProfessionGuide> ReadProfessionGuide(const YAML::Node& node)
{
    if (!node) return std::nullopt;
    // 可选扩展单独校验。旧服或未来版本的陌生条目不应拖累原人物、宠物属性。
    try {
        Require(node.IsMap());
        ProfessionGuide guide;
        guide.rank = InRange(Integer(node, "rank"), 0, 7);
        const auto rows = node["rows"];
        Require(rows.IsSequence() && rows.size() <= 4 && (guide.rank > 0 || rows.size() == 0));
        for (const auto& row : rows) {
            Require(row.IsSequence() && row.size() == 8);
            ProfessionGuideEntry entry{
                Decimal<int>(row[0]), InRange(Decimal<int>(row[1]), 1, 7),
                InRange(Decimal<int>(row[2]), -3, 5), InRange(Decimal<int>(row[3]), 0, kCpResourceLimit),
                InRange(Decimal<int>(row[4]), 0, kBoardWidth - 1), InRange(Decimal<int>(row[5]), 0, 9999),
                InRange(Decimal<int>(row[6]), 0, 9999), InRange(Decimal<int>(row[7]), -kBoardWidth, kBoardWidth)};
            if (entry.tech == 0) {
                Require(entry.weapon == -1 && !entry.cp && !entry.cast && !entry.recovery &&
                    entry.range > 0 && entry.span >= 0);
            } else if (IsNewCraft(entry.tech)) {
                const auto& profile = NewCraft(entry.tech);
                const bool line = profile.pattern == CraftPattern::Charge || profile.pattern == CraftPattern::Pierce;
                Require(entry.minimumRank == 1 && entry.weapon != 3 && entry.cp > 0 && entry.recovery > 0
                    && (entry.cast > 0) == NewCraftCharged(entry.tech)
                    && (entry.range == 0) == IsSelfCenteredCraft(entry.tech)
                    && entry.span == (entry.tech == kPurifyTech && guide.rank < 3 ? 0 : entry.tech == 97106 && guide.rank >= 3 ? 7 : line ? -profile.span : profile.span));
                entry.aim = NewCraftAim(entry.tech);
            } else {
                Require(IsJobCraftTech(entry.tech) && entry.weapon != 3 && entry.cp > 0);
                if (entry.tech == kBloodOathTech || entry.tech == kSoulReturnTech)
                    Require(entry.weapon == 0 || entry.weapon == -3); // 兼容旧服的持剑条件
                else
                    Require((entry.tech == kRadiantVerdictTech) == (entry.weapon == -3));
                const auto& profile = kCraftTargeting[entry.tech - kGaleSlashTech];
                Require((entry.cast > 0) == profile.charge && (!IsSelfCenteredCraft(entry.tech) || !entry.range));
                Require(entry.tech == kPiercingFistTech ? entry.span < 0 : entry.span == profile.diameter);
                entry.aim = profile.aim;
                entry.move = profile.move;
            }
            // 治愈师的两项施药被动、安神药雾与净化可以共存。
            for (const auto& previous : guide.rows) {
                if (IsNewCraft(entry.tech) || IsNewCraft(previous.tech))
                    Require(IsNewCraft(entry.tech) != IsNewCraft(previous.tech)
                        || (entry.tech == kPurifyTech && previous.tech == 97116)
                        || (entry.tech == 97116 && previous.tech == kPurifyTech));
                else Require(entry.tech ? previous.tech && previous.tech != entry.tech
                    : !previous.tech && (entry.span > 0) != (previous.span > 0));
            }
            guide.rows.push_back(entry);
        }
        if (guide.rows.size() == 4)
            Require(std::ranges::count(guide.rows, 0, &ProfessionGuideEntry::tech) == 2
                && std::ranges::count(guide.rows, kPurifyTech, &ProfessionGuideEntry::tech) == 1
                && std::ranges::count(guide.rows, 97116, &ProfessionGuideEntry::tech) == 1);
        std::stable_sort(guide.rows.begin(), guide.rows.end(), [](const auto& left, const auto& right) {
            return left.minimumRank < right.minimumRank;
        });
        if (const auto extra = node["interrupt"]) {
            Require(guide.rank > 0 && extra.IsSequence() && extra.size() == 2);
            guide.rows.push_back({kInterruptGuideTech, 1, -1,
                InRange(Decimal<int>(extra[0]), 0, kCpResourceLimit), 0, 0,
                InRange(Decimal<int>(extra[1]), 0, 9999), 0, Aim::Enemy, true});
        }
        return guide;
    } catch (const InvalidSnapshot&) {
    } catch (const YAML::Exception&) {
    }
    return std::nullopt;
}

template<class Entry>
void ValidateJobCraft(const Entry& value)
{
    if (IsNewCraft(value.tech)) {
        const auto& profile = NewCraft(value.tech);
        Require(value.command == JobCraftCommand(value.tech) && value.effectCommand == value.tech
            && (value.level == 1 || value.level == 3) && value.aim == NewCraftAim(value.tech)
            && value.recipients == (value.tech == kPurifyTech ? Recipients::Ally : Recipients::Enemy)
            && !value.area.offsetsByDirection
            && value.prepare == (value.tech == 97106 ? Preparation::Magic
                : value.tech == 97117 ? Preparation::Physical : Preparation::None));
        if (value.tech == kPurifyTech && value.level < 3)
            Require(value.area.fromTemplate && value.area.shape == Shape::Single);
        else if (profile.pattern == CraftPattern::Circle)
            Require(value.area.fromTemplate && value.area.shape == Shape::Circle && value.area.diameter == (value.tech == 97106 && value.level >= 3 ? 7 : profile.span));
        else if (profile.pattern == CraftPattern::Charge || profile.pattern == CraftPattern::Pierce)
            Require(value.area.fromTemplate && value.area.shape == Shape::Line && value.area.gridLength
                && value.area.unitTarget && value.area.width == 1 && value.area.length == profile.span
                && !value.area.centeredRow);
        else Require(!value.area.fromTemplate && value.area.shape == Shape::Single);
        return;
    }
    if (!IsJobCraftTech(value.tech)) {
        Require(value.command < 9800 || value.command >= 9800 + static_cast<int>(kNewCrafts.size()));
        Require(value.command < JobCraftCommand(kGaleSlashTech) || value.command > JobCraftCommand(kRadiantVerdictTech));
        return;
    }
    const auto& profile = kCraftTargeting[value.tech - kGaleSlashTech];
    Require(value.command == JobCraftCommand(value.tech)
        && value.level == 1 && value.effectCommand == value.tech
        && value.prepare == (profile.charge ? Preparation::Physical : Preparation::None)
        && value.aim == profile.aim
        && value.recipients == (profile.aim == Aim::Ally && value.tech != kReliefBladeTech ? Recipients::Ally : Recipients::Enemy)
        && value.area.fromTemplate && !value.area.offsetsByDirection);
    // 既有 line 共用 unitAreaTemplate 序列化；点地还是点人看 aim，不能从模板名推断。
    if (value.tech == kPiercingFistTech)
        Require(value.area.shape == Shape::Line && value.area.gridLength && value.area.width == 1
            && value.area.length == 5 && value.area.unitTarget && !value.area.centeredRow);
    else if (profile.diameter == 0) Require(value.area.shape == Shape::Single);
    else Require(value.area.shape == Shape::Circle && value.area.diameter == profile.diameter);
}

Skill ReadSkill(const YAML::Node& node, const YAML::Node& areas, const Unit& unit)
{
    Require(node.IsMap());
    Skill skill;
    skill.tech = Integer(node, "tech");
    Require(skill.tech >= 0);
    skill.name = text::FromUtf8Wide(String(node["name"]));
    skill.command = Integer(node, "command");
    skill.level = Integer(node, "level");
    if (const auto preview = node["statusPreview"]) {
        Require(preview.IsSequence() && preview.size() == 3);
        skill.statusIdentity = InRange(Decimal<int>(preview[0]), 0, static_cast<int>(kStatusResistanceCount) - 1);
        skill.statusChance = InRange(Decimal<int>(preview[1]), 1, 100);
        skill.statusTurns = InRange(Decimal<int>(preview[2]), 1, 4);
    }
    skill.effectCommand = Integer(node, "effectCommand");
    skill.hitSchool = InRange(Integer(node, "hitSchool", -1), -1, 7);
    skill.menuMetadata = static_cast<bool>(node["menuMagic"]);
    if (skill.menuMetadata) {
        Require(node["menuEligible"] && node["menuUsesCp"] && node["menuSchool"]);
        skill.magic = Boolean(node, "menuMagic");
        skill.usesCp = Boolean(node, "menuUsesCp");
        skill.eligible = Boolean(node, "menuEligible");
        skill.school = static_cast<MagicSchool>(InRange(Integer(node, "menuSchool"), -1, 6));
        Require(skill.magic || skill.school == MagicSchool::Unknown);
    }
    skill.skillSlot = InRange(Integer(node, "skillSlot", -1), -1, world::kSkillSlotCount - 1);
    skill.subSlot = InRange(Integer(node, "subSlot", -1), -1, world::kTechniqueSlotCount - 1);
    Require(skill.subSlot < 0 || skill.skillSlot >= 0);
    if (skill.skillSlot >= 0) {
        Require(!unit.enemy && (IsBattleCharacter(unit)
            ? skill.subSlot >= 0 && skill.effectCommand >= 0
            : skill.subSlot < 0 && skill.skillSlot < world::kPetTechniqueSlotCount));
    }
    skill.range = InRange(Integer(node, "range"), 0, kBoardCells);
    skill.radius = InRange(Integer(node, "radius"), 0, kBoardCells);
    skill.cast = Integer(node, "cast");
    skill.recovery = Integer(node, "recovery");
    skill.push = InRange(Integer(node, "push"), 0, kBoardWidth - 1);
    skill.move = Boolean(node, "move");
    skill.melee = Boolean(node, "melee");
    skill.comboAim = Boolean(node, "comboAim");
    Require(!skill.comboAim || (skill.command == 16 && skill.effectCommand == 0 && IsBattleCharacter(unit)));
    skill.moveBonus = InRange(Integer(node, "moveBonus", 0), 0, 16);
    skill.unlimitedRange = Boolean(node, "unlimitedRange");
    ReadCost(node, skill);
    ReadTargeting(node, areas, skill);
    skill.prepare = ReadPreparation(node);
    const auto knifeVolley = node["knifeVolley"];
    if (knifeVolley || node["shotsMin"] || node["shotsMax"]) {
        const bool knives = IsKnifeVolleyTech(skill.tech);
        Require(IsBattleCharacter(unit) && IsMobileVolleyTech(skill.tech)
            && skill.command == (IsBowVolleyTech(skill.tech) ? 24 : 18) && skill.aim == Aim::Enemy && skill.recipients == Recipients::Enemy
            && skill.move && skill.area.shape == Shape::Circle && !skill.unlimitedRange
            && (skill.area.extended ? skill.area.diameter == (skill.level <= 5 ? 7 : 11)
                : skill.area.diameter == 5 || skill.area.diameter == 7));
        Require(knives == static_cast<bool>(knifeVolley));
        if (knives) Require(skill.effectCommand == 400 && knifeVolley.IsMap()
            && !node["shotsMin"] && !node["shotsMax"]);
        const auto& shots = knives ? knifeVolley : node;
        skill.shotsEstimated = Boolean(shots, "shotsEstimated");
        skill.shotsMin = InRange(Integer(shots, "shotsMin"), 1, 40);
        skill.shotsMax = InRange(Integer(shots, "shotsMax"), skill.shotsMin, 40);
    }
    ValidateJobCraft(skill);
    if (IsJobCraftTech(skill.tech)) {
        Require(CopyCharacter(unit) && skill.skillSlot == -1 && skill.subSlot == -1
            && skill.menuMetadata && !skill.magic && skill.usesCp && skill.cpKnown && !skill.free
            && skill.cpOwner == unit.id && skill.cp > 0 && skill.cp <= kCpResourceLimit
            && !skill.unlimitedRange && skill.push == (skill.tech == kMountainPalmTech ? 1 : 0) && skill.moveBonus == 0
            && (IsNewCraft(skill.tech) ? !skill.move : skill.move == kCraftTargeting[skill.tech - kGaleSlashTech].move)
            && (!IsSelfCenteredCraft(skill.tech) || skill.range == 0)
            && (skill.cast > 0) == (skill.prepare != Preparation::None)
            && std::ranges::find(unit.skills, skill.tech, &Skill::tech) == unit.skills.end());
    }
    if (skill.command == 4090) Require(skill.menuMetadata && skill.magic);
    ValidateRemainingSkills(skill);
    if (IsResourceAttack(skill.command) || skill.command == kCopyCommand) Require(skill.push == 0);
    if (IsSacrifice(skill.command, skill.tech)) {
        Require(skill.command == kSacrificeCommand && skill.tech == kSacrificeTech
            && ValidSacrificeTargeting(skill) && !skill.move && skill.push == 0);
    }
    if (IsSelfDestruct(skill.command, skill.tech)) {
        Require(skill.command == kSelfDestructCommand && skill.tech == kSelfDestructTech
            && ValidSelfDestructTargeting(skill) && !skill.move && skill.push == 0);
    }
    if (skill.command == kDanceCommand || IsDanceTech(skill.tech)) {
        Require(skill.command == kDanceCommand && IsDanceTech(skill.tech)
            && ValidDanceTargeting(skill) && !skill.move && skill.push == 0);
    }
    if (IsAttributeDance(skill.command) || IsAttributeDance(AttributeDanceCommand(skill.tech))) {
        Require(skill.command == AttributeDanceCommand(skill.tech) && ValidAttributeDanceTargeting(skill, skill.command)
            && ValidDanceReach(skill) && !skill.move && skill.push == 0);
    }
    return skill;
}

Unit ReadUnit(const YAML::Node& node, const YAML::Node& areas, int capability, bool unifiedAilments, bool sixSeatRules)
{
    Require(node.IsMap());
    Unit unit;
    if (node["petSlot"]) unit.petSlot = InRange(Integer(node, "petSlot"), 0, 4);
    if (node["petTag"]) {
        unit.petTag = String(node["petTag"]);
        Require(unit.petSlot >= 0 && ValidPetTag(unit.petTag));
    }
    if (node["petCapacity"]) unit.petCapacity = InRange(Integer(node, "petCapacity"), 1, 5);
    unit.petTrait = Integer(node, "petTrait", 0);
    unit.wallState = InRange(Integer(node, "wallState", 0), 0, 3);
    unit.petShield = InRange(Integer(node, "petShield", 0), 0, (std::numeric_limits<int>::max)());
    unit.id = InRange(Integer(node, "id"), 0, kBattleSlots - 1);
    unit.owner = InRange(Integer(node, "owner"), -1, kBattleSlots - 1);
    unit.cell = InRange(Integer(node, "cell"), 0, kBoardCells - 1);
    unit.size = InRange(Integer(node, "size", 1), 1, kBoardWidth);
    unit.actions = InRange(Integer(node, "actions", 1), 1, 2);
    if (node["facing"]) {
        unit.facing = InRange(Integer(node, "facing"), 0, 8);
        Require(unit.facing != 4);
    }
    unit.name = text::FromUtf8Wide(String(node["name"]));
    if (node["nameColor"]) unit.nameColor = InRange(Integer(node, "nameColor"), -1, 255);
    if (node["race"]) unit.race = InRange(Integer(node, "race"), 0, (std::numeric_limits<int>::max)());
    unit.graphic = Integer(node, "graphic");
    unit.copied = Boolean(node, "copied");
    unit.swapConsent = Boolean(node, "swapConsent");
    unit.swapTarget = Boolean(node, "swapTarget");
    Require((!unit.swapConsent && !unit.swapTarget) || capability >= kKnightCapability);
    unit.hp = Integer(node, "hp");
    unit.maxHp = Integer(node, "maxHp");
    unit.mp = Integer(node, "mp");
    unit.maxMp = Integer(node, "maxMp");
    unit.cp = Integer(node, "cp");
    unit.maxCp = Integer(node, "maxCp");
    if (node["level"]) unit.level = InRange(Integer(node, "level"), 1, (std::numeric_limits<int>::max)());
    unit.hasInterrupt = Boolean(node, "hasInterrupt");
    unit.melee = Boolean(node, "melee");
    unit.boomerang = Boolean(node, "boomerang");
    unit.knife = Boolean(node, "knife");
    unit.projectileBlocked = Boolean(node, "projectileBlocked");
    if (node["speciesMove"] || node["speciesShape"] || node["speciesTravel"] || node["speciesProjectile"]
        || node["speciesPassive"]) {
        unit.speciesMove = InRange(Integer(node, "speciesMove"), 0, kBoardWidth - 1);
        unit.speciesShape = InRange(Integer(node, "speciesShape"), 0, 5);
        unit.speciesTravel = InRange(Integer(node, "speciesTravel"), 0, 5);
        unit.speciesProjectile = InRange(Integer(node, "speciesProjectile"), 0, 1) != 0;
        unit.speciesPassive = InRange(Integer(node, "speciesPassive", 0), 0, 1) != 0;
    }
    if (node["linkLearned"]) {
        unit.linkLearned = InRange(Integer(node, "linkLearned"), 0, 4);
        Require(unit.linkLearned != 1);
        unit.linkRank = InRange(Integer(node, "linkRank"), 0, 7);
        unit.linkState = InRange(Integer(node, "linkState", 1), 0, 3);
        unit.linkConsent = InRange(Integer(node, "linkConsent", 0), 0, 3);
        if (node["linkAt"]) {
            const auto values = Sequence(node, "linkAt", 4);
            Require(values.size() == 4);
            for (std::size_t i = 0; i < values.size(); ++i) unit.linkAt[i] = Decimal<std::uint64_t>(values[i]);
        }
    }
    unit.range = InRange(Integer(node, "range"), 0, kBoardCells);
    const int attributeRules=InRange(Integer(node,"attributeRules",0),0,1);
    if(attributeRules==1 && Boolean(node,"attributesReady")) {
        unit.combatAttributes=CombatAttributes{
            InRange(Integer(node,"magicAttack"),0,(std::numeric_limits<int>::max)()),
            InRange(Integer(node,"magicDefense"),0,(std::numeric_limits<int>::max)())};
    }
    unit.enemy = Boolean(node, "enemy");
    unit.mercenary = Boolean(node, "mercenary");
    if (node["tacticalIncarnation"]) {
        unit.tacticalIncarnation = Decimal<std::uint64_t>(node["tacticalIncarnation"]);
        Require(unit.tacticalIncarnation != 0);
    }
    if (node["mercenarySlot"] || node["mercenaryJob"]) {
        Require(unit.mercenary && capability >= kMercenaryCapability);
        unit.mercenarySlot = InRange(Integer(node, "mercenarySlot"), 1, 4);
        unit.mercenaryJob = InRange(Integer(node, "mercenaryJob"), -1, 1000000);
    }
    if (node["mercenaryTacticsId"]) {
        unit.mercenaryTacticsId = Decimal<std::uint64_t>(node["mercenaryTacticsId"]);
        Require(unit.mercenary && unit.mercenarySlot >= 1 && unit.mercenaryTacticsId != 0);
    }
    Require(!unit.mercenary || (!unit.enemy && unit.owner >= 0 && unit.owner != unit.id));
    if (node["master"]) {
        Require(capability >= kMercenaryCapability && !unit.enemy && !IsBattleCharacter(unit));
        unit.master = InRange(Integer(node, "master"), 0, kBattleSlots - 1);
        Require(unit.master != unit.id);
    }
    unit.darkness = InRange(Integer(node, "darkness", 0), 0, 10000);
    if (capability >= kStatusRulesCapability) {
        unit.cleanseCount = InRange(Integer(node, "cleanseCount", 0), 0, 10000);
        unit.poisonTick = InRange(Integer(node, "poisonTick", 0), 0, (std::numeric_limits<int>::max)());
        unit.darkValue = InRange(Integer(node, "darkValue", -30), -100, 0);
        unit.skipTurns = InRange(Integer(node, "skipTurns", 0), 0, 10000);
        unit.statusBoss = Boolean(node, "statusBoss");
        unit.mechanicWard = Boolean(node, "mechanicWard");
        if (const auto wards = node["statusWards"]) {
            Require(wards.IsSequence() && wards.size() == unit.statusWards.size());
            for (std::size_t i = 0; i < unit.statusWards.size(); ++i)
                unit.statusWards[i] = InRange(Decimal<int>(wards[i]), 0, 2);
        }
    }
    unit.pushImmune = Boolean(node, "pushImmune");
    unit.defending = Boolean(node, "defending");
    unit.escaped = Boolean(node, "escaped");
    unit.marchReady = Boolean(node, "marchReady");
    if (unit.marchReady) Require(capability >= kProfessionCraftCapability2 && !unit.enemy && EligibleRecipient(unit, false));
    if (node["oathGuard"]) {
        Require(capability >= kProfessionCraftCapability2 && !unit.enemy && EligibleRecipient(unit, false));
        unit.oathGuard = InRange(Integer(node, "oathGuard"), 0, kBattleSlots - 1);
        Require(unit.oathGuard != unit.id);
    }
    if (node["lanceCharges"]) {
        Require(capability >= kProfessionCraftCapability3 && unit.oathGuard >= 0);
        unit.lanceCharges = InRange(Integer(node, "lanceCharges"), 1, 3);
    }
    if (node["dualForm"] || node["formTurns"]) {
        Require(capability >= kProfessionCraftCapability4 && CopyCharacter(unit) && EligibleRecipient(unit, false));
        unit.dualForm = InRange(Integer(node, "dualForm"), 1, 2);
        unit.formTurns = InRange(Integer(node, "formTurns"), 1, 3);
    }
    if (const auto rates = node["elementRates"]) {
        Require(rates.IsSequence() && rates.size() == 7);
        auto& values = unit.elementRates.emplace();
        for (std::size_t i = 0; i < values.size(); ++i)
            values[i] = InRange(Decimal<int>(rates[i]), -100, 200);
        unit.showRates = Boolean(node, "showRates");
        unit.attackSchool = InRange(Integer(node, "attackSchool"), 0, 7);
        unit.enchantTurns = InRange(Integer(node, "enchantTurns", 0), 0, 5);
        Require(unit.enchantTurns == 0 || unit.attackSchool > 0);
    }
    if (node["insightTurns"] || node["affinityMask"]) {
        Require(capability >= kProfessionCraftCapability4 && unit.enemy && EligibleRecipient(unit, false));
        unit.insightTurns = InRange(Integer(node, "insightTurns"), 1, 2);
        unit.affinityMask = InRange(Integer(node, "affinityMask"), 1, 15);
    }
    if (const auto stance = node["stance"]) {
        Require(stance.IsMap());
        const int command = Integer(stance, "command");
        Require((command >= 40 && command <= 44) || command == 2502);
        if (command == 40) {
            const int target = InRange(Integer(stance, "target"), 0, kBattleSlots - 1);
            Require(target != unit.id);
            unit.stance = Stance{command, target, InRange(Integer(stance, "guardReach", 1), 0, kBoardCells)};
        } else {
            Require(!stance["target"]);
            unit.stance = Stance{command};
        }
    }
    unit.protection = static_cast<unsigned>(InRange(Integer(node, "protection", 0), 0, 63));
    unit.ailments = static_cast<unsigned>(InRange(Integer(node, "ailments", 0), 0, 63));
    if (const auto values=node["resistances"]) {
        Require(unifiedAilments && capability>=kUnifiedAilmentCapability && values.IsSequence() &&
            (values.size()>=kAilmentResistanceCount && values.size()<=kStatusResistanceCount));
        unit.instantDeathResistanceKnown=values.size()>kInstantDeathResistance;
        unit.attributeDownResistanceKnown=values.size()>kAttributeDownResistance;
        auto& resistances=unit.statusResistances.emplace();
        for (std::size_t index=0;index<values.size();++index)
            resistances[index]=InRange(Decimal<int>(values[index]),0,100);
        Require((unit.ailments & (sixSeatRules ? 0x08U : 0x28U)) == 0);
    }
    if (const auto effects = node["effects"]) {
        Require(capability >= kMultiStatusCapability && effects.IsSequence()
            && effects.size() <= (sixSeatRules ? kMaxUnitStatuses : 30) * 5 && effects.size() % 5 == 0
            && !node["arcaneEffects"] && !node["attributeDance"]);
        // 状态条数上限为 32；旧减益占用 24～29，命中正负和抗睡另用 30～32。
        std::bitset<33> identities;
        for (std::size_t index = 0; index < effects.size(); index += 5) {
            StatusEffect effect;
            effect.kind = InRange(Decimal<int>(effects[index]), 0, sixSeatRules ? 25 : 23);
            if (unifiedAilments) Require(effect.kind != 15 && (sixSeatRules || effect.kind != 17));
            effect.value = Decimal<int>(effects[index + 1]);
            effect.turns = Decimal<int>(effects[index + 2]);
            effect.sourceTech = InRange(Decimal<int>(effects[index + 3]), 0, (std::numeric_limits<int>::max)());
            effect.sourceUnit = InRange(Decimal<int>(effects[index + 4]), -1, kBattleSlots - 1);
            const bool modifier = effect.kind >= 3 && effect.kind <= 8;
            Require(effect.value != 0 && (effect.turns > 0 ||
                ((effect.kind == 9 || (effect.kind >= 18 && effect.kind <= 23)) && effect.turns == -1)));
            if (!modifier && effect.kind < 18) Require(effect.value == 1);
            if (effect.kind >= 18 && effect.kind <= 23) Require((effect.kind % 2 == 0) == (effect.value > 0));
            if (effect.kind == 25) Require(effect.value > 0);
            const auto identity = static_cast<std::size_t>(effect.kind == 25 ? 32
                : effect.kind == 24 ? (effect.value > 0 ? 30 : 31)
                : modifier && effect.value < 0 ? 24 + effect.kind - 3 : effect.kind);
            Require(!identities.test(identity));
            identities.set(identity);
            unit.effects.push_back(effect);
        }
        unit.unifiedStatus = true;
    }
    if (const auto effects = node["arcaneEffects"]) {
        Require(effects.IsSequence() && effects.size() <= 12);
        std::bitset<12> kinds;
        for (const auto& entry : effects) {
            Require(entry.IsMap());
            const int kind = InRange(Integer(entry, "kind"), 0, 11);
            const int value = InRange(Integer(entry, "value"), -100, 100);
            const int turns = Integer(entry, "turns");
            Require(value != 0 && (turns >= 1 && turns <= 9 || (kind == 9 && turns == -1))
                && !kinds.test(static_cast<std::size_t>(kind)));
            kinds.set(static_cast<std::size_t>(kind));
            unit.arcaneEffects.push_back({kind, value, turns});
        }
    }
    if (const auto attributeDance = node["attributeDance"]) {
        unit.attributeDance = InRange(Decimal<int>(attributeDance), 67, 72);
    }
    if (const auto reversal = node["reversal"]) {
        unit.reversal = Decimal<int>(reversal);
        Require(unit.reversal > 0);
    }
    if (const auto taunt = node["taunt"]) {
        unit.taunt = Decimal<int>(taunt);
        Require(unit.taunt > 0);
    }
    unit.revivable = Boolean(node, "revivable");
    unit.transformed = Boolean(node, "transformed");
    unit.transformMode = InRange(Integer(node, "transformMode", -1), -1, 1);
    Require(!unit.escaped || (!unit.enemy && unit.hp == 0 && unit.graphic == 0));
    Require(!unit.revivable || (unit.hp == 0 && !unit.escaped));
    Require(!unit.copied || (CopyCharacter(unit) && !unit.escaped && unit.graphic > 0));
    Require(!unit.transformed || (CopyCharacter(unit) && !unit.escaped));
    Require(unit.transformMode < 0 || (CopyCharacter(unit) && EligibleRecipient(unit, false)
        && (unit.transformMode == 0) == unit.transformed));
    unit.timing = ReadTiming(node);
    Require(unit.graphic >= 0 && unit.hp >= 0 && unit.maxHp >= 0 && unit.mp >= 0 && unit.maxMp >= 0
        && unit.cp >= 0 && unit.cp <= unit.maxCp);
    if (node["skills"]) {
        for (const auto& entry : Sequence(node, "skills", kMaxTacticalTechniques)) {
            auto skill = ReadSkill(entry, areas, unit);
            if (!IsPausedDanceTech(skill.tech)) unit.skills.push_back(std::move(skill));
        }
    }
    if (node["extraSkills"]) {
        for (const auto& entry : Sequence(node, "extraSkills", kMaxTacticalTechniques)) {
            auto skill = ReadSkill(entry, areas, unit);
            if (!IsPausedDanceTech(skill.tech)
                && std::ranges::find(unit.skills, skill.tech, &Skill::tech) == unit.skills.end()) {
                unit.skills.push_back(std::move(skill));
            }
        }
    }
    Require(unit.skills.size() <= kMaxTacticalTechniques);
    if (unit.unifiedStatus) {
        if (unit.darkness) unit.statusExtras.push_back({26,unit.darkValue,unit.darkness});
        if (unit.taunt) {
            unit.tauntSource = InRange(Integer(node,"tauntSource",-1),-1,kBattleSlots-1);
            unit.statusExtras.push_back({27,1,unit.taunt,0,unit.tauntSource});
        }
        if (const auto extra = node["traitStatuses"]) {
            Require(capability >= kStatusRulesCapability && extra.IsSequence() && extra.size() <= 4*64 && extra.size()%4 == 0);
            for (std::size_t i=0; i<extra.size(); i+=4) {
                const int kind = Decimal<int>(extra[i]);
                Require(kind==8 || (kind>=29 && kind<=31));
                unit.statusExtras.push_back({kind,Decimal<int>(extra[i+1]),
                    InRange(Decimal<int>(extra[i+2]),1,10000),0,InRange(Decimal<int>(extra[i+3]),-1,kBattleSlots-1)});
            }
        }
        if (unit.skipTurns) unit.statusExtras.push_back({28,1,unit.skipTurns});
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
    if (node["warningCells"]) {
        for (const auto& entry : Sequence(node, "warningCells", kBoardCells)) {
            const int cell = InRange(Decimal<int>(entry), 0, kBoardCells - 1);
            Require(!effect.warningCells.test(cell));
            effect.warningCells.set(cell);
        }
        Require(effect.warningCells.any());
    }
    ValidateJobCraft(effect);
    ValidateRemainingSkills(effect);
    if (IsSacrifice(effect.command, effect.tech)) {
        Require(effect.command == kSacrificeCommand && effect.tech == kSacrificeTech
            && effect.target == -1 && ValidSacrificeTargeting(effect));
    }
    if (IsSelfDestruct(effect.command, effect.tech)) {
        Require(effect.command == kSelfDestructCommand && effect.tech == kSelfDestructTech
            && effect.target == -1 && ValidSelfDestructTargeting(effect));
    }
    if (effect.command == kDanceCommand || IsDanceTech(effect.tech)) {
        Require(effect.command == kDanceCommand && IsDanceTech(effect.tech)
            && effect.target == -1 && ValidDanceTargeting(effect));
    }
    if (IsAttributeDance(effect.command) || IsAttributeDance(AttributeDanceCommand(effect.tech))) {
        Require(effect.command == AttributeDanceCommand(effect.tech)
            && ValidAttributeDanceTargeting(effect, effect.command));
    }
    if (const auto side = node["barrierSide"]) {
        Require(effect.command == kBarrierCommand && effect.tech >= 40230 && effect.tech <= 40239
            && effect.aim == Aim::Automatic && effect.target == -1);
        effect.barrierSide = InRange(Decimal<int>(side), 0, 1);
    }
}

bool IsStealEffect(const Effect& effect)
{
    return effect.command == kStealCommand
        && ((effect.effectCommand == 72 && effect.tech >= 7200 && effect.tech <= 7214)
            || (effect.effectCommand == 2017 && effect.tech >= 201700 && effect.tech <= 201709));
}

Cast ReadCast(const YAML::Node& node, const YAML::Node& areas, int capability)
{
    Cast cast;
    ReadEffect(node, areas, cast);
    Require(!node["steal"]);
    if (const auto warning = node["bossWarning"]) {
        Require(capability >= kBossWarningCapability && warning.IsMap() && warning["kind"]
            && cast.prepare == Preparation::Physical && cast.aim == Aim::Enemy
            && cast.recipients == Recipients::Enemy && cast.unit >= kBattleSlots / 2
            && cast.target < kBattleSlots / 2);
        using Pattern = BossWarning::Kind;
        const auto kind = Choice(warning, "kind", Pattern::Duel, {
            {"duel", Pattern::Duel}, {"barrage", Pattern::Barrage}});
        const int inner = Integer(warning, "inner");
        const int outer = Integer(warning, "outer");
        if (kind == Pattern::Duel) {
            Require(cast.command == 17 && cast.tech == 303 && inner == 1 && outer == 1);
        } else {
            Require(cast.command == 18 && cast.tech == 409
                && ((inner == 1 && (outer == 2 || outer == 3)) || ((inner == 2 || inner == 3) && outer == 5)));
        }
        cast.bossWarning = BossWarning{kind, inner, outer};
    }
    const bool lostMissileTarget = cast.command == kMagicMissileCommand && cast.area.shape == Shape::Line
        && cast.cell == -1 && cast.direction == -1;
    const bool lostDeathTarget = cast.command == kDeathCommand && cast.aim == Aim::Enemy
        && cast.area.shape == Shape::Single && SlotValid(cast.target) && cast.cell == -1 && cast.direction == -1;
    const bool automaticBarrier = cast.barrierSide && cast.cell == -1;
    const bool lostAttributeDanceTarget = IsAttributeDance(cast.command)
        && cast.target == -1 && cast.cell == -1 && cast.direction == -1;
    const bool remainingSkill = IsResourceAttack(cast.command) || cast.command == kCopyCommand;
    const bool lostRemainingTarget = remainingSkill && cast.target == -1 && cast.cell == -1 && cast.direction == -1;
    const bool lostStealTarget = IsStealEffect(cast) && cast.prepare == Preparation::Physical
        && cast.aim == Aim::Enemy && cast.recipients == Recipients::Enemy && cast.area.shape == Shape::Single
        && cast.target == -1 && cast.cell == -1 && cast.direction == -1;
    const bool lostCraftTarget = (cast.tech == kBladeStormTech || cast.tech == kMountainCleaverTech
        || cast.tech == kHomeHymnTech || cast.tech == kResonanceTech)
        && cast.target == -1 && cast.cell == -1;
    if (IsJobCraftTech(cast.tech)) {
        Require(capability >= kProfessionCraftCapability
            && cast.prepare == (cast.tech == 97106 ? Preparation::Magic : Preparation::Physical));
        if (cast.tech == kArrowRainTech || NewCraftCharged(cast.tech)) Require(cast.target == -1 && CellValid(cast.cell));
        else Require(lostCraftTarget || (SlotValid(cast.target) && CellValid(cast.cell)));
    }
    if (IsAttributeDance(cast.command)) Require(lostAttributeDanceTarget || SlotValid(cast.target));
    if (remainingSkill) Require(lostRemainingTarget || SlotValid(cast.target));
    Require((CellValid(cast.cell) || lostMissileTarget || lostDeathTarget || automaticBarrier
        || lostAttributeDanceTarget || lostStealTarget || lostRemainingTarget || lostCraftTarget) && CellValid(cast.origin)
        && (cast.target == -1 || SlotValid(cast.target)));
    cast.releaseAt = Decimal<std::uint64_t>(node["releaseAt"]);
    cast.releaseOrder = Decimal<std::uint64_t>(node["releaseOrder"]);
    cast.nextAt = Decimal<std::uint64_t>(node["nextAt"]);
    cast.nextOrder = Decimal<std::uint64_t>(node["nextOrder"]);
    return cast;
}

ItemKind ReadItemKind(const YAML::Node& node)
{
    Require(node.IsMap() && node["type"]);
    return Choice(node, "type", ItemKind::Recovery, {
        {"recovery", ItemKind::Recovery}, {"bomb", ItemKind::Bomb}, {"seal", ItemKind::Seal}});
}

int ReadItemDiameter(const YAML::Node& node, ItemKind type, bool groupMedicine)
{
    const int diameter = InRange(Integer(node, "diameter"), 1, 7);
    Require(diameter == 1 || (type == ItemKind::Bomb && diameter % 2 == 1)
        || (groupMedicine && type == ItemKind::Recovery && diameter == 3));
    return diameter;
}

bool IsMonWindRelease(const Action& action)
{
    return action.kind == Kind::Skill && action.command == kMonWindCommand
        && (action.tech == 40000 || (action.tech >= 40030 && action.tech <= 40039))
        && (action.phase == Phase::Instant || action.phase == Phase::Release);
}

bool IsUltimateAttackRelease(const Action& action)
{
    return action.kind == Kind::Skill && action.command == kUltimateAttackCommand
        && (action.tech == 11201 || action.tech == 11209)
        && (action.phase == Phase::Instant || action.phase == Phase::Release);
}

// 对齐 World 的魔晶普攻、沉默十字和能附加冰冻、气绝、封技或封魔的星盘魔法。
// 打断的是受体正在准备的动作，不能把物理准备（如归途圣歌）一律按吟唱过滤。
bool IsArcaneInterruptSource(const Action& action)
{
    if (action.kind == Kind::Attack)
        return action.tech == 0 && action.command == -1 && action.phase == Phase::Instant;
    if (action.kind != Kind::Skill || (action.phase != Phase::Instant && action.phase != Phase::Release))
        return false;
    const int tech = action.tech;
    if (action.command == 4090) return tech == 96063 || (tech >= 96067 && tech <= 96069);
    return action.command == 46 && (tech == 96015 || tech == 96016 || (tech >= 96027 && tech <= 96029)
        || (tech >= 96033 && tech <= 96036) || tech == 96058);
}

Action ReadAction(const YAML::Node& node, const YAML::Node& areas, int capability)
{
    Action action;
    ReadEffect(node, areas, action);
    if (node["overkill"]) {
        for (const auto& entry : Sequence(node, "overkill", kBattleSlots)) {
            const int unit = InRange(Integer(entry, "unit"), 0, kBattleSlots - 1);
            Require(action.overkill[unit] == 0);
            action.overkill[unit] = InRange(Integer(entry, "extra"), 1, (std::numeric_limits<int>::max)());
        }
    }
    if (Integer(node, "kind") == static_cast<int>(Kind::Link)) {
        Require(capability >= kSixSeatRulesCapability && SlotValid(action.target) && CellValid(action.cell));
        action.kind = Kind::Link;
        std::bitset<kBattleSlots> members;
        for (const auto& value : Sequence(node, "linkMembers", 4)) {
            const int id = InRange(Decimal<int>(value), 0, kBattleSlots - 1);
            Require(!members.test(id) && (id < kBattleSlots / 2) == (action.unit < kBattleSlots / 2));
            members.set(id);
            action.linkMembers.push_back(id);
        }
        Require(action.linkMembers.size() >= 2 && action.linkMembers.front() == action.unit);
    } else {
        Require(!node["linkMembers"]);
        action.kind = static_cast<Kind>(InRange(Integer(node, "kind"), 0, static_cast<int>(Kind::Interrupt)));
    }
    if (Boolean(node, "defend")) {
        Require(action.kind == Kind::Wait && action.target == -1 && action.tech == 0);
        action.kind = Kind::Defend;
    }
    if (const auto escape = node["escape"]) {
        Require(action.kind == Kind::Wait && action.target == -1 && action.tech == 0);
        action.kind = Kind::Escape;
        action.escape = static_cast<EscapeResult>(InRange(Decimal<int>(escape), 0,
            static_cast<int>(EscapeResult::Feigned)));
    }
    action.phase = Choice(node, "phase", Phase::Instant, {
        {"instant", Phase::Instant}, {"cast", Phase::Cast}, {"release", Phase::Release}, {"fizzle", Phase::Fizzle}});
    if (action.kind == Kind::Link) Require(action.phase == Phase::Instant && action.tech == 0);
    if (node["rollPct"]) {
        action.rollPct = InRange(Integer(node, "rollPct"), 10, 60);
        Require(capability >= kSixSeatRulesCapability && action.rollPct % 10 == 0
            && action.kind == Kind::Attack && action.phase == Phase::Instant && action.tech == 0);
    }
    if (node["knifePct"]) {
        action.knifePct = InRange(Integer(node, "knifePct"), 50, 80);
        Require(capability >= kSixSeatRulesCapability && !action.rollPct && action.knifePct % 10 == 0
            && action.kind == Kind::Attack && action.phase == Phase::Instant && action.tech == 0);
    }
    if (node["retargetFrom"]) {
        action.retargetFrom = InRange(Integer(node, "retargetFrom"), 0, kBattleSlots - 1);
        Require(capability >= kSixSeatRulesCapability && action.kind == Kind::Skill
            && (action.phase == Phase::Fizzle || (action.phase == Phase::Release
                && (SlotValid(action.target) || action.target == -1))));
    }
    const bool jobCraft = IsJobCraftTech(action.tech);
    const bool resolvedCraft = jobCraft && (action.phase == Phase::Instant || action.phase == Phase::Release);
    if (jobCraft) {
        Require(capability >= kProfessionCraftCapability && action.kind == Kind::Skill);
        if (action.phase != Phase::Fizzle)
            Require((action.phase == Phase::Instant) == (action.prepare == Preparation::None));
        if (resolvedCraft && IsSelfCenteredCraft(action.tech)) Require(action.target == action.unit);
        if (resolvedCraft && (action.tech == kOathGuardTech || action.tech == kSacredSwapTech)) Require(SlotValid(action.target) && action.target != action.unit);
        if (resolvedCraft && IsFourthJobCraftTech(action.tech)) Require(SlotValid(action.target));
    }
    if (node["craftForm"]) {
        Require(resolvedCraft && (action.tech == kDualFormTech || action.tech == kReturnOriginTech));
        action.craftForm = InRange(Integer(node, "craftForm"), 1, 2);
    }
    if (node["craftElement"]) {
        Require(resolvedCraft && action.tech == kResonanceTech);
        action.craftElement = InRange(Integer(node, "craftElement"), 1, kResonanceSchoolCount);
    }
    Require(action.warningCells.any() == (resolvedCraft && action.tech == kEarlyWarningTech));
    if (resolvedCraft && (action.tech == kDualFormTech || action.tech == kReturnOriginTech))
        Require(action.craftForm != 0);
    if (resolvedCraft && action.tech == kResonanceTech) Require(action.craftElement != 0);
    if (node["craftAllies"]) {
        Require(resolvedCraft && (action.recipients == Recipients::Ally || action.tech == kGaleSlashTech
            || action.tech == kBladeStormTech || action.tech == kSoulReturnTech || action.tech == kEarlyWarningTech
            || action.tech == kRadiantVerdictTech || IsNewCraft(action.tech)));
        const bool allowSelf = IsNewCraft(action.tech) || action.tech == kRallyOrderTech || action.tech == kSmokeVeilTech
            || action.tech == kQuickPrayerTech || action.tech == kSoulReturnTech || action.tech == kLeafWardTech
            || action.tech == kDualFormTech || action.tech == kEarlyWarningTech;
        std::bitset<kBattleSlots> seen;
        for (const auto& entry : Sequence(node, "craftAllies", kBattleSlots / 2)) {
            const int unit = InRange(Decimal<int>(entry), 0, kBattleSlots - 1);
            Require(!seen.test(unit) && (allowSelf || unit != action.unit));
            if (!IsNewCraft(action.tech) && action.aim == Aim::Ally && action.area.shape == Shape::Single) Require(unit == action.target);
            if (action.tech == kSoulReturnTech) Require(unit == action.unit);
            seen.set(unit);
            action.craftAllies.push_back(unit);
        }
        Require((action.tech != kGaleSlashTech && action.tech != kRadiantVerdictTech) || action.craftAllies.size() <= 1);
    }
    if (node["craftTriggers"]) {
        Require(resolvedCraft && (IsSecondJobCraftTech(action.tech) || IsThirdJobCraftTech(action.tech)
            || action.tech == kInsightTech || IsNewCraft(action.tech)));
        std::bitset<kBattleSlots> seen;
        for (const auto& entry : Sequence(node, "craftTriggers", kBattleSlots)) {
            const int unit = InRange(Decimal<int>(entry), 0, kBattleSlots - 1);
            Require(!seen.test(unit));
            if (action.tech == kInsightTech) Require(unit == action.target);
            seen.set(unit);
            action.craftTriggers.push_back(unit);
        }
    }
    if (node["craftHpCost"]) {
        Require(resolvedCraft && action.tech == kBloodOathTech);
        action.craftHpCost = InRange(Integer(node, "craftHpCost"), 1, (std::numeric_limits<int>::max)());
    }
    if (node["craftDrain"]) {
        Require(resolvedCraft && (action.tech == kSoulReturnTech || action.tech == 97113));
        action.craftDrain = InRange(Integer(node, "craftDrain"), 1, (std::numeric_limits<int>::max)());
    }
    if (node["leafBreaks"]) {
        Require(capability >= kProfessionCraftCapability3);
        std::bitset<kBattleSlots> seen;
        for (const auto& entry : Sequence(node, "leafBreaks", kBattleSlots)) {
            const int unit = InRange(Decimal<int>(entry), 0, kBattleSlots - 1);
            Require(!seen.test(unit));
            seen.set(unit);
            action.leafBreaks.push_back(unit);
        }
    }
    Require(!action.barrierSide || action.kind == Kind::Skill);
    if (const auto steal = node["steal"]) {
        Require(steal.IsMap() && action.kind == Kind::Skill && IsStealEffect(action)
            && SlotValid(action.target) && action.target != action.unit
            && (action.phase == Phase::Instant || action.phase == Phase::Release));
        const int result = Integer(steal, "result");
        Require((result >= 746 && result <= 750) || result == 0x2ad);
        Require(steal["physical"].IsDefined());
        action.steal = StealResult{result, Boolean(steal, "physical")};
    }
    if (node["barrierBlocks"]) {
        for (const auto& entry : Sequence(node, "barrierBlocks", kBattleSlots)) {
            const int unit = InRange(Decimal<int>(entry), 0, kBattleSlots - 1);
            Require(!action.barrierBlocks.test(unit));
            action.barrierBlocks.set(unit);
        }
    }
    if (const auto sealed = node["sealedMagic"]) {
        action.sealedMagic = Boolean(node, "sealedMagic");
        Require(action.sealedMagic && action.kind == Kind::Skill && action.phase == Phase::Fizzle);
    }
    if (const auto notes = node["statusNotices"]) {
        Require(capability >= kStatusRulesCapability && notes.IsSequence() && notes.size() <= 420 && notes.size() % 3 == 0);
        for (std::size_t i = 0; i < notes.size(); i += 3) {
            const int target = Decimal<int>(notes[i]);
            Require(SlotValid(target));
            action.statusNotices.push_back({target, InRange(Decimal<int>(notes[i+1]), 1, 12),
                InRange(Decimal<int>(notes[i+2]), 0, (std::numeric_limits<int>::max)())});
        }
    }
    if (const auto recovery = node["statusRecovery"]) {
        Require(recovery.IsMap() && action.phase != Phase::Cast);
        const int before = Integer(recovery, "before");
        const int after = Integer(recovery, "after");
        Require(before >= 0 && after > before);
        action.statusRecovery = StatusRecovery{before, after, InRange(Integer(recovery, "grade"), 0, 9)};
    }
    if (node["cpRecoveries"]) {
        Require(capability >= kCpResourcesCapability && action.phase != Phase::Cast);
        std::bitset<kBattleSlots> units;
        for (const auto& entry : Sequence(node, "cpRecoveries", kBattleSlots)) {
            Require(entry.IsMap());
            const int unit = InRange(Integer(entry, "unit"), 0, kBattleSlots - 1);
            const int before = InRange(Integer(entry, "before"), 0, kCpResourceLimit - 1);
            const int after = InRange(Integer(entry, "after"), 0, kCpResourceLimit);
            // 仅未授权成员会发送两项 0，在完整快照中按战位和授权再验。
            Require(after > before || (capability >= kSixSeatRulesCapability && before == 0 && after == 0));
            Require(!units.test(unit));
            units.set(unit);
            action.cpRecoveries.push_back({unit, before, after});
        }
    }
    if (const auto item = node["item"]) {
        Require(action.kind == Kind::Wait && action.phase == Phase::Instant && SlotValid(action.target));
        const auto type = ReadItemKind(item);
        const bool captured = Boolean(item, "captured");
        Require(!captured || type == ItemKind::Seal);
        action.kind = Kind::Item;
        const int maxMode = type == ItemKind::Recovery && capability >= kCpResourcesCapability ? kCpItemMode : 1;
        const int mode = InRange(Integer(item, "mode"), 0, maxMode);
        action.item = ItemAction{type, mode, captured,
            ReadItemDiameter(item, type, capability >= kProfessionCraftCapability3 && mode != kCpItemMode)};
    }
    if (const auto pet = node["pet"]) {
        Require(action.kind == Kind::Wait && action.phase == Phase::Instant && action.target == -1 && pet.IsMap());
        action.kind = Kind::Pet;
        action.pet = PetAction{InRange(Integer(pet, "unit"), 0, kBattleSlots - 1),
            Boolean(pet, "removed"), Boolean(pet, "added")};
    }
    if (const auto transform = node["transform"]) {
        Require(action.kind == Kind::Wait && action.phase == Phase::Instant && action.target == -1 && action.tech == 0);
        action.kind = Kind::Transform;
        action.transformMode = InRange(Decimal<int>(transform), 0, 1);
    }
    if (action.kind == Kind::Move || (action.kind == Kind::Skill && action.aim == Aim::Ground)) {
        Require(CellValid(action.target));
    } else {
        Require(action.target == -1 || SlotValid(action.target));
    }
    for (const auto& cell : Sequence(node, "path", kBoardCells)) {
        action.path.push_back(InRange(Decimal<int>(cell), 0, kBoardCells - 1));
    }
    if (const auto dance = node["dance"]) {
        Require(dance.IsMap() && action.kind == Kind::Skill && action.command == kDanceCommand
            && (action.phase == Phase::Instant || action.phase == Phase::Release));
        auto& result = action.dance.emplace();
        result.effect = InRange(Integer(dance, "effect"), 0, 17);
        result.focus = InRange(Integer(dance, "focus", -1), -1, kBattleSlots - 1);
        Require(result.focus < 0 || result.effect == 12 || result.effect == 13);
        if (dance["moves"]) {
            Require(result.effect == 7);
            std::bitset<kBattleSlots> units;
            std::bitset<kBoardCells> origins, destinations;
            for (const auto& entry : Sequence(dance, "moves", kBattleSlots)) {
                Require(entry.IsMap());
                const DanceMove move{InRange(Integer(entry, "unit"), 0, kBattleSlots - 1),
                    InRange(Integer(entry, "from"), 0, kBoardCells - 1),
                    InRange(Integer(entry, "to"), 0, kBoardCells - 1)};
                Require(move.from != move.to && !units.test(move.unit)
                    && !origins.test(move.from) && !destinations.test(move.to));
                units.set(move.unit);
                origins.set(move.from);
                destinations.set(move.to);
                result.moves.push_back(move);
            }
            Require(!result.moves.empty());
        }
        if (dance["departed"]) {
            Require(result.effect == 9);
            std::bitset<kBattleSlots> seen;
            for (const auto& entry : Sequence(dance, "departed", kBattleSlots)) {
                const int unit = InRange(Decimal<int>(entry), 0, kBattleSlots - 1);
                Require(!seen.test(unit));
                seen.set(unit);
                result.departed.push_back(unit);
            }
            Require(!result.departed.empty());
        }
    }
    if (node["contacts"]) {
        constexpr int kMaxContacts = 256;
        const bool acidRelease = action.kind == Kind::Skill && action.command == kAcidCommand
            && action.tech >= 40130 && action.tech <= 40139
            && (action.phase == Phase::Instant || action.phase == Phase::Release);
        for (const auto& entry : Sequence(node, "contacts", kMaxContacts)) {
            Require(entry.IsMap());
            Contact contact;
            contact.unit = InRange(Integer(entry, "unit"), 0, kBattleSlots - 1);
            contact.hit = Boolean(entry, "hit");
            if (entry["source"]) contact.source = InRange(Integer(entry, "source"), 0, kBattleSlots - 1);
            if (entry["intended"]) contact.intended = InRange(Integer(entry, "intended"), 0, kBattleSlots - 1);
            if (entry["guard"]) contact.guard = InRange(Integer(entry, "guard"), 0, kBattleSlots - 1);
            if (entry["counter"]) contact.counter = Boolean(entry, "counter");
            if (entry["oathGuard"]) {
                contact.oathGuard = Boolean(entry, "oathGuard");
                Require(capability >= kProfessionCraftCapability2 && contact.oathGuard
                    && contact.guard >= 0 && contact.intended >= 0 && contact.guard != contact.intended);
            }
            if (jobCraft) {
                Require(resolvedCraft && action.recipients == Recipients::Enemy && action.tech != kShadowBindTech
                    && action.tech != kInsightTech && action.tech != kEarlyWarningTech);
                if (contact.counter) Require(!entry["craftStep"]);
                else contact.craftStep = InRange(Integer(entry, "craftStep"), 1, action.tech == kGaleSlashTech ? 2 : 1);
                contact.hpAfter = InRange(Integer(entry, "hpAfter"), 0, (std::numeric_limits<int>::max)());
                if (entry["barrierBlocked"]) {
                    contact.barrierBlocked = Boolean(entry, "barrierBlocked");
                    Require(contact.barrierBlocked && entry["hit"].IsDefined() && !contact.hit);
                }
            } else {
                Require(!entry["craftStep"]);
                if (entry["barrierBlocked"]) {
                    contact.barrierBlocked = Boolean(entry, "barrierBlocked");
                    Require(action.kind == Kind::Link && contact.barrierBlocked && entry["hit"].IsDefined() && !contact.hit);
                }
                if (entry["hpAfter"]) {
                    Require(action.kind == Kind::Link);
                    contact.hpAfter = InRange(Integer(entry, "hpAfter"), 0, (std::numeric_limits<int>::max)());
                }
                if (action.kind == Kind::Link && !contact.counter) {
                    Require(std::ranges::find(action.linkMembers, contact.source) != action.linkMembers.end());
                }
            }
            if (entry["linked"]) {
                contact.linked = Boolean(entry, "linked");
                Require(contact.linked && action.command == kWattackCommand && !contact.counter);
            }
            if (entry["returning"]) {
                contact.returning = Boolean(entry, "returning");
                Require(contact.returning && !contact.counter
                    && (action.command == kMadmaxCommand || action.command == kKarmaCycleCommand));
            }
            if (entry["reaction"]) contact.reaction = static_cast<Reaction>(InRange(Integer(entry, "reaction"), 1, 3));
            if (entry["physicalProtection"]) {
                contact.physicalProtection = Boolean(entry, "physicalProtection");
                Require(contact.physicalProtection && action.command == kMagicMissileCommand
                    && contact.reaction != Reaction::None);
            }
            if (entry["rebirthGuard"]) {
                contact.rebirthGuard = Boolean(entry, "rebirthGuard");
                Require(IsMonWindRelease(action) && contact.rebirthGuard && !contact.hit
                    && contact.reaction == Reaction::None);
            }
            if (entry["acidGuard"]) {
                contact.acidGuard = Boolean(entry, "acidGuard");
                Require(acidRelease && contact.acidGuard && !contact.hit);
            }
            if (entry["acidWear"]) {
                Require(acidRelease && contact.hit);
                contact.acidWear = InRange(Integer(entry, "acidWear"), 1, 8);
            }
            if (entry["equipBreak"]) {
                Require(IsEquipBreakPrimary(action, contact) && contact.hit);
                contact.equipBreak = InRange(Integer(entry, "equipBreak"), 1, 3);
            }
            if (entry["ailment"]) {
                Require(action.command == 25 || action.command == 74 || (action.command == 48 && contact.hit));
                contact.ailment = InRange(Integer(entry, "ailment"), 0, 5);
            }
            if (entry["reviveCell"]) {
                Require(action.dance && action.dance->effect == 11);
                contact.reviveCell = InRange(Integer(entry, "reviveCell"), 0, kBoardCells - 1);
            }
            action.contacts.push_back(contact);
        }
    }
    if (action.tech == kGaleSlashTech) {
        int step = 0;
        for (const auto& contact : action.contacts) {
            if (contact.counter) continue;
            ++step;
            Require(contact.craftStep == step);
        }
    }
    if (node["summoned"]) {
        Require(action.kind == Kind::Skill && action.command == kSummonCommand && action.tech >= 9300 && action.tech <= 9309
            && action.target == -1 && action.aim == Aim::Automatic && action.recipients == Recipients::Self
            && action.area.shape == Shape::Single && (action.phase == Phase::Instant || action.phase == Phase::Release));
        constexpr int enemySlots = kBattleSlots / 2;
        std::bitset<kBattleSlots> seen;
        for (const auto& entry : Sequence(node, "summoned", enemySlots)) {
            const int unit = InRange(Decimal<int>(entry), kBattleSlots - enemySlots, kBattleSlots - 1);
            Require(unit != action.unit && !seen.test(unit));
            seen.set(unit);
            action.summoned.push_back(unit);
        }
        Require(!action.summoned.empty());
    }
    if (node["bounceOut"]) {
        std::bitset<kBattleSlots> seen;
        for (const auto& entry : Sequence(node, "bounceOut", kBattleSlots)) {
            Require(entry.IsMap());
            const int unit = InRange(Integer(entry, "unit"), 0, kBattleSlots - 1);
            Require(!seen.test(static_cast<std::size_t>(unit)));
            seen.set(static_cast<std::size_t>(unit));
            action.bounceOut.push_back({unit, InRange(Integer(entry, "source"), -1, kBattleSlots - 1)});
        }
    }
    if (node["recalledPets"]) {
        Require(IsMonWindRelease(action) || IsUltimateAttackRelease(action)
            || (action.dance && (action.dance->effect == 8 || action.dance->effect == 12 || action.dance->effect == 13))
            || ((action.command == kSacrificeCommand || action.command == kSelfDestructCommand)
                && (action.phase == Phase::Instant || action.phase == Phase::Release)));
        constexpr int allySlots = kBattleSlots / 2;
        std::bitset<kBattleSlots> seen;
        for (const auto& entry : Sequence(node, "recalledPets", allySlots)) {
            const int unit = InRange(Decimal<int>(entry), 0, allySlots - 1);
            Require(unit != action.unit && !seen.test(unit)
                && std::ranges::find(action.bounceOut, unit, &BounceOut::unit) == action.bounceOut.end());
            seen.set(unit);
            action.recalledPets.push_back(unit);
        }
        Require(!action.recalledPets.empty());
    }
    if (action.command == kUltimateAttackCommand) {
        Require(action.kind == Kind::Skill && (action.tech == 11201 || action.tech == 11209)
            && action.aim == Aim::Enemy && action.recipients == Recipients::Enemy && action.area.shape == Shape::Single);
        if (IsUltimateAttackRelease(action) && !action.contacts.empty()) {
            Require(SlotValid(action.target) && action.target != action.unit && action.contacts.size() == 1);
            const auto& contact = action.contacts.front();
            const bool reflected = contact.reaction == Reaction::Reflect;
            const bool canBlowOut = reflected || contact.reaction == Reaction::None;
            Require(contact.source == action.unit && contact.intended == action.target
                && contact.unit == (reflected ? action.unit : action.target)
                && contact.guard < 0 && !contact.counter && !contact.linked && !contact.returning
                && (!contact.hit || canBlowOut)
                && action.bounceOut.size() == static_cast<std::size_t>(contact.hit));
            if (contact.hit) {
                const auto& result = action.bounceOut.front();
                Require(result.unit == contact.unit && result.source == (reflected ? action.target : action.unit));
            }
            Require(action.recalledPets.empty() || canBlowOut);
        } else {
            Require(action.contacts.empty() && action.bounceOut.empty() && action.recalledPets.empty());
        }
    }
    if (const auto push = node["push"]) {
        Require(push.IsMap());
        action.push = Push{InRange(Integer(push, "unit"), 0, kBattleSlots - 1),
            InRange(Integer(push, "from"), 0, kBoardCells - 1), InRange(Integer(push, "to"), 0, kBoardCells - 1)};
    }
    if (node["pushes"]) {
        // 风之枪击退、暗物质·改牵引同样走 World 的逐目标位移表。
        const int arcaneLimit = capability >= kFullArcaneCapability && action.command == 46
            ? (action.tech == 96030 ? 3 : action.tech == 96041 ? 2 : 0) : 0;
        const bool careerPush = resolvedCraft && (action.tech == 97101 || action.tech == 97102
            || action.tech == 97104 || action.tech == 97112 || action.tech == 97117 || action.tech == 97127
            || action.tech == 97132 || action.tech == 97141);
        Require((action.command == kMagicMissileCommand || arcaneLimit > 0 || careerPush)
            && action.kind == Kind::Skill && !action.push
            && (action.phase == Phase::Instant || action.phase == Phase::Release));
        std::bitset<kBattleSlots> seen;
        for (const auto& entry : Sequence(node, "pushes", kBattleSlots)) {
            Require(entry.IsMap());
            const Push push{InRange(Integer(entry, "unit"), 0, kBattleSlots - 1),
                InRange(Integer(entry, "from"), 0, kBoardCells - 1), InRange(Integer(entry, "to"), 0, kBoardCells - 1)};
            if (arcaneLimit || careerPush) Require(FootprintDistance(push.from, 1, push.to, 1) <= (careerPush ? 1 : arcaneLimit));
            Require(push.from != push.to && !seen.test(push.unit)
                && std::ranges::any_of(action.contacts, [&](const Contact& contact) {
                    return contact.unit == push.unit && contact.hit && contact.reaction == Reaction::None && !contact.counter
                        && (!arcaneLimit || (contact.source == action.unit && !contact.returning));
                }));
            seen.set(push.unit);
            action.pushes.push_back(push);
        }
    }
    if (const auto assassin = node["assassin"]) {
        Require(assassin.IsMap() && action.kind == Kind::Attack && action.phase == Phase::Instant
            && action.tech == 0 && SlotValid(action.target) && action.target != action.unit && !action.push);
        const int tech = Integer(assassin, "tech");
        const int facing = InRange(Integer(assassin, "facing"), 0, 8);
        Require(tech > 0 && facing != 4
            && std::ranges::find(action.bounceOut, action.target, &BounceOut::unit) == action.bounceOut.end());
        action.assassin = AssassinAction{tech, InRange(Integer(assassin, "targetCell"), 0, kBoardCells - 1),
            facing, InRange(Integer(assassin, "rear", -1), -1, kBoardCells - 1),
            InRange(Integer(assassin, "landing"), 0, kBoardCells - 1)};
    }
    action.interrupted = InRange(Integer(node, "interrupted", -1), -1, kBattleSlots - 1);
    if (node["interruptedUnits"]) {
        Require((action.kind == Kind::Skill && action.command == kEarthquakeCommand)
            || (capability >= kFullArcaneCapability && IsArcaneInterruptSource(action)));
        std::bitset<kBattleSlots> seen;
        for (const auto& entry : Sequence(node, "interruptedUnits", kBattleSlots)) {
            const int unit = InRange(Decimal<int>(entry), 0, kBattleSlots - 1);
            Require(!seen.test(static_cast<std::size_t>(unit)));
            seen.set(static_cast<std::size_t>(unit));
            action.interruptedUnits.push_back(unit);
        }
    }
    if (action.command == kSacrificeCommand) {
        Require(action.kind == Kind::Skill && !action.push && action.pushes.empty() && action.barrierBlocks.none()
            && !action.sealedMagic && action.interrupted == -1 && action.interruptedUnits.empty()
            && (action.phase == Phase::Fizzle ? action.path.size() <= 1
                : std::ranges::all_of(action.path, [&](int cell) { return cell == action.origin; })));
        if (action.phase == Phase::Cast || action.phase == Phase::Fizzle) {
            Require(action.contacts.empty() && action.bounceOut.empty() && action.recalledPets.empty());
        }
        Require(action.bounceOut.size() <= 1);
        if (!action.bounceOut.empty()) {
            const auto& out = action.bounceOut.front();
            Require(out.unit == action.unit && out.source == action.unit);
        }
        constexpr int sideSlots = kBattleSlots / 2;
        Require(action.recalledPets.empty() || action.unit < sideSlots);
        std::bitset<kBattleSlots> seen;
        for (const auto& contact : action.contacts) {
            Require(contact.unit / sideSlots == action.unit / sideSlots && contact.unit != action.unit && contact.intended == contact.unit && contact.source == action.unit
                && contact.hit && !seen.test(contact.unit) && contact.guard < 0 && !contact.counter
                && contact.reaction == Reaction::None);
            seen.set(contact.unit);
        }
    }
    if (action.command == kSelfDestructCommand) {
        Require(action.kind == Kind::Skill && !action.push && action.pushes.empty() && action.barrierBlocks.none()
            && !action.sealedMagic && action.interrupted == -1 && action.interruptedUnits.empty());
        const bool released = action.phase == Phase::Instant || action.phase == Phase::Release;
        if (released) {
            Require(CellValid(action.origin) && action.cell == action.origin
                && action.path.size() == 1 && action.path.front() == action.origin);
        } else {
            Require(action.path.size() <= 1 && action.contacts.empty()
                && action.bounceOut.empty() && action.recalledPets.empty());
        }
        constexpr int sideSlots = kBattleSlots / 2;
        std::bitset<kBattleSlots> seen;
        for (const auto& contact : action.contacts) {
            Require(contact.unit / sideSlots != action.unit / sideSlots && contact.intended == contact.unit
                && contact.source == action.unit && contact.hit && !seen.test(contact.unit)
                && contact.guard < 0 && !contact.counter && contact.reaction == Reaction::None);
            seen.set(contact.unit);
        }
        for (const auto& out : action.bounceOut) {
            Require(out.source == action.unit && (out.unit == action.unit || seen.test(out.unit)));
        }
    }
    if (action.command == kDanceCommand) {
        Require(action.kind == Kind::Skill && action.path.size() <= 1 && !action.push && action.pushes.empty()
            && action.barrierBlocks.none() && !action.sealedMagic && action.interrupted == -1
            && action.interruptedUnits.empty());
        if (action.dance) {
            const auto& dance = *action.dance;
            const bool focused = dance.effect == 12 || dance.effect == 13;
            const int source = focused ? dance.focus : action.unit;
            Require(!focused || source >= 0 || (action.contacts.empty() && action.bounceOut.empty()
                && action.recalledPets.empty()));
            Require(dance.effect < 14 || action.contacts.empty());
            constexpr int sideSlots = kBattleSlots / 2;
            std::bitset<kBattleSlots> contacts;
            std::bitset<kBoardCells> revivals;
            for (const auto& contact : action.contacts) {
                Require(contact.hit && contact.source == source && contact.intended == contact.unit
                    && contact.guard < 0 && !contact.counter && contact.reaction == Reaction::None
                    && !contacts.test(contact.unit) && ((contact.reviveCell >= 0) == (dance.effect == 11)));
                if (focused) {
                    Require(contact.unit != source && ((contact.unit / sideSlots == source / sideSlots) == (dance.effect == 13)));
                }
                if (contact.reviveCell >= 0) {
                    Require(!revivals.test(contact.reviveCell));
                    revivals.set(contact.reviveCell);
                }
                contacts.set(contact.unit);
            }
            for (const int unit : dance.departed) Require(contacts.test(unit));
            for (const auto& out : action.bounceOut) {
                Require(focused && out.source == source
                    && (out.unit == source || (dance.effect == 12 && contacts.test(out.unit))));
            }
        } else {
            Require(action.contacts.empty() && action.bounceOut.empty() && action.recalledPets.empty());
        }
    }
    if (IsAttributeDance(action.command)) {
        Require(action.kind == Kind::Skill && action.path.size() <= 1 && !action.push && action.pushes.empty()
            && action.barrierBlocks.none() && !action.sealedMagic && action.interrupted == -1
            && action.interruptedUnits.empty() && action.bounceOut.empty() && action.recalledPets.empty());
        const bool released = action.phase == Phase::Instant || action.phase == Phase::Release;
        if (released) {
            Require(CellValid(action.origin) && CellValid(action.cell) && (SlotValid(action.target) || action.direction == -1)
                && (action.path.empty() || action.path.front() == action.origin));
        } else {
            Require(action.contacts.empty() && (SlotValid(action.target) ? CellValid(action.cell)
                : action.cell == -1 && action.direction == -1));
        }
        constexpr int sideSlots = kBattleSlots / 2;
        const auto sameSide = [&](int unit) { return unit / sideSlots == action.unit / sideSlots; };
        const bool ally = AttributeDanceAlly(action.command);
        if (SlotValid(action.target)) Require(sameSide(action.target) == ally);
        std::bitset<kBattleSlots> seen;
        for (const auto& contact : action.contacts) {
            Require(contact.hit && contact.source == action.unit && contact.intended == contact.unit
                && contact.guard < 0 && !contact.counter && contact.reaction == Reaction::None
                && sameSide(contact.unit) == ally && !seen.test(contact.unit));
            seen.set(contact.unit);
        }
    }
    if (action.steal && !action.steal->physical) {
        Require(std::ranges::all_of(action.contacts, [](const Contact& contact) { return contact.counter; }));
    }
    if (IsResourceAttack(action.command) || action.command == kCopyCommand) {
        Require(action.kind == Kind::Skill && !action.push && action.pushes.empty());
    }
    if (action.command == kCopyCommand) {
        Require(action.contacts.empty() && (SlotValid(action.target) ? CellValid(action.cell)
            : action.cell == -1 && action.direction == -1));
    }
    return action;
}

Prediction ReadPrediction(const YAML::Node& node, const YAML::Node& areas)
{
    Require(node.IsMap());
    Prediction result;
    result.timing = ReadTiming(node);
    result.timing.atEstimated = Boolean(node, "atEstimated");
    result.tech = Integer(node, "tech", 0);
    Require(result.tech >= 0);
    result.range = InRange(Integer(node, "range", 0), 0, kBoardCells);
    result.push = InRange(Integer(node, "push", 0), 0, kBoardWidth - 1);
    result.available = Boolean(node, "available", true);
    result.unlimitedRange = Boolean(node, "unlimitedRange");
    ReadTargeting(node, areas, result);
    ReadCost(node, result);
    if (result.tech == kSacrificeTech) Require(ValidSacrificeTargeting(result) && result.push == 0);
    if (result.tech == kSelfDestructTech) Require(ValidSelfDestructTargeting(result) && result.push == 0);
    if (IsDanceTech(result.tech)) Require(ValidDanceTargeting(result) && result.push == 0);
    if (const int command = AttributeDanceCommand(result.tech); IsAttributeDance(command)) {
        Require(ValidAttributeDanceTargeting(result, command) && ValidDanceReach(result) && result.push == 0);
    }
    return result;
}

Preview ReadPreview(const YAML::Node& node, const YAML::Node& areas)
{
    Require(node.IsMap());
    Preview preview;
    preview.wait = ReadPrediction(node["wait"], areas);
    if (const auto defend = node["defend"]) preview.defend = ReadPrediction(defend, areas);
    if (const auto escape = node["escape"]) preview.escape = ReadPrediction(escape, areas);
    preview.move = ReadPrediction(node["move"], areas);
    preview.attack = ReadPrediction(node["attack"], areas);
    preview.interrupt = ReadPrediction(node["interrupt"], areas);
    for (const auto& entry : Sequence(node, "skills", kMaxTacticalTechniques)) {
        auto skill = ReadPrediction(entry, areas);
        if (!IsPausedDanceTech(skill.tech)) preview.skills.push_back(std::move(skill));
    }
    return preview;
}

void ReadCommandOptions(const YAML::Node& root, Snapshot& snapshot)
{
    const auto* actor = FindUnit(snapshot, snapshot.active);
    const bool mercenary = snapshot.mercenaryActors && actor && actor->mercenary;
    const bool ownsOptions = actor && actor->owner == snapshot.owner && IsBattleCharacter(*actor) &&
        (actor->id == snapshot.owner || mercenary);
    const auto page = root["bagPage"];
    if (page) {
        snapshot.bagPage = Decimal<int>(page);
        Require(*snapshot.bagPage >= 0);
    }
    if (const auto pages = root["bagPages"]) {
        snapshot.bagPages = Decimal<int>(pages);
        Require(snapshot.bagPage && *snapshot.bagPages > 0);
    }
    if (mercenary && (root["items"] || root["pets"])) {
        Require(!snapshot.bagPage || *snapshot.bagPage == 0);
        Require(!snapshot.bagPages || *snapshot.bagPages == 1);
    }
    if (root["items"]) {
        Require(ownsOptions && snapshot.bagPage.has_value());
        auto& items = snapshot.items.emplace();
        std::bitset<20> seen;
        for (const auto& entry : Sequence(root, "items", seen.size())) {
            const auto type = ReadItemKind(entry);
            const int slot = InRange(Integer(entry, "slot"), 8, 27);
            const auto key = Decimal<std::uint64_t>(entry["key"], true);
            Require(key != 0 && !seen.test(slot - 8));
            seen.set(slot - 8);
            const int range = Integer(entry, "range");
            Require(range == (type == ItemKind::Bomb ? 3 : 2)
                || (snapshot.professionCrafts2 && type == ItemKind::Recovery && range == 5));
            auto& item = items.emplace_back(ItemOption{slot, key, type, range,
                ReadItemDiameter(entry, type, snapshot.professionCrafts3 && range == 5), ReadTiming(entry)});
            if (const auto name = entry["name"]) item.name = text::FromUtf8Wide(String(name));
            item.graphic = InRange(Integer(entry, "graphic", 0), 0, (std::numeric_limits<int>::max)());
            item.count = InRange(Integer(entry, "count", 0), 0, (std::numeric_limits<int>::max)());
        }
    }
    if (root["petSlots"]) {
        Require(snapshot.multiPet && ownsOptions);
        snapshot.petTraining = InRange(Integer(root, "petTraining", -1), -1, 255);
        snapshot.petNext = InRange(Integer(root, "petNext", 0), 0, 255);
        auto& slots = snapshot.petSlots.emplace();
        for (const auto& entry : Sequence(root, "petSlots", slots.size())) {
            Require(entry.IsMap());
            const int slot = InRange(Integer(entry, "slot"), 0, 4);
            Require(!slots[slot]);
            auto& info = slots[slot].emplace();
            info.name = text::FromUtf8Wide(String(entry["name"]));
            info.graphic = InRange(Integer(entry, "graphic", 0), 0, (std::numeric_limits<int>::max)());
            if (entry["relation"]) info.relation = PetRelationName(String(entry["relation"]));
            info.loyalty = InRange(Integer(entry, "loyalty", -1), -1, 100);
            const auto reason = String(entry["reason"]);
            if (reason == "far") info.reason = L"距离超过5格";
            else if (reason == "down") info.reason = L"已倒地";
            else if (reason == "reserve") info.reason = L"未入候补";
            else if (reason == "full") info.reason = L"无可用席位";
            else if (reason == "unready") info.reason = L"状态不符";
            else if (reason == "noCell") info.reason = L"无可用落点";
            else if (reason == "blocked") info.reason = L"调度受限";
            else if (reason != "ready" && reason != "active") info.reason = L"暂不可选";
        }
    }
    if (root["pets"]) {
        Require(ownsOptions);
        auto& pets = snapshot.pets.emplace();
        std::bitset<6 * (kBattleSlots + 1)> seen;
        for (const auto& entry : Sequence(root, "pets", snapshot.multiPet ? seen.size() : 6)) {
            Require(entry.IsMap());
            const int slot = Integer(entry, "slot");
            const bool recall = slot == 255;
            const int out = snapshot.multiPet ? InRange(Integer(entry, "out"), -1, kBattleSlots - 1) : -1;
            if (out >= 0) {
                const auto* leaving = FindUnit(snapshot, out);
                Require(leaving && !leaving->enemy && !IsBattleCharacter(*leaving) && !leaving->escaped
                    && leaving->owner == snapshot.owner && PetMaster(*leaving) == actor->id);
            } else Require(!snapshot.multiPet || !recall);
            const int index = (out + 1) * 6 + (recall ? 5 : InRange(slot, 0, 4));
            const auto key = Decimal<std::uint64_t>(entry["key"], true);
            const int cell = Integer(entry, "cell");
            Require(key != 0 && !seen.test(index) && (recall ? cell == -1 : CellValid(cell)));
            seen.set(index);
            auto& pet = pets.emplace_back(PetOption{slot, key, cell, ReadTiming(entry)});
            pet.out = out;
            if (snapshot.multiPet && recall && entry["giveTo"]) {
                std::bitset<kBattleSlots> receivers;
                for (const auto& value : Sequence(entry, "giveTo", 4)) {
                    const int id = InRange(Decimal<int>(value), 0, kBattleSlots - 1);
                    const auto* receiver = FindUnit(snapshot, id);
                    Require(receiver && IsBattleCharacter(*receiver) && !receiver->escaped
                        && receiver->hp > 0 && id != actor->id && !receivers.test(id));
                    receivers.set(id);
                    pet.giveTo.push_back(id);
                }
            }
            if (const auto name = entry["name"]) pet.name = text::FromUtf8Wide(String(name));
            pet.graphic = InRange(Integer(entry, "graphic", 0), 0, (std::numeric_limits<int>::max)());
        }
    }
}

// 所有字段和引用先落到独立对象，任一字段失败均不影响当前租约、输入锁或演出。
void ValidateCpRecoveries(const Snapshot& snapshot, const Snapshot* prior, const Unit* actor)
{
    const auto& action = *snapshot.action;
    const bool recoveryItem = action.item && action.item->type == ItemKind::Recovery;
    if (recoveryItem && action.item->mode == kCpItemMode) {
        Require(std::ranges::find(action.cpRecoveries, action.target, &CpRecovery::unit) != action.cpRecoveries.end()
            && std::ranges::any_of(action.contacts, [&](const Contact& contact) {
                return contact.unit == action.target && contact.hit;
            }));
    }
    if (action.cpRecoveries.empty()) return;

    Require(actor && !actor->enemy);
    if (prior) {
        const auto* previousActor = FindUnit(*prior, action.unit);
        Require(previousActor && SameSacrificeUnit(*previousActor, *actor) && EligibleRecipient(*previousActor, false));
    }
    for (const auto& recovery : action.cpRecoveries) {
        const bool itemTarget = recoveryItem && recovery.unit == action.target
            && std::ranges::any_of(action.contacts, [&](const Contact& contact) {
                return contact.unit == recovery.unit && contact.hit;
            });
        Require(recovery.unit == action.unit || itemTarget);
        const auto* member = FindUnit(snapshot, recovery.unit);
        Require(member && member->enemy == actor->enemy && EligibleRecipient(*member, false) && member->cp == recovery.after);
        const bool hidden = snapshot.linkEnabled && member->linkState == 3;
        Require(hidden ? recovery.before == 0 && recovery.after == 0 : recovery.after > recovery.before);
        if (prior) {
            const auto* previous = FindUnit(*prior, recovery.unit);
            Require(previous && SameSacrificeUnit(*previous, *member) && EligibleRecipient(*previous, false));
            // 行动者可能已支付 CP 或取得攻击收益，before 对应其道具或装备回复开始时的值。
            if (recovery.unit != action.unit && !hidden && previous->linkState != 3)
                Require(previous->cp == recovery.before);
        }
    }
}

AtBonusTrack ReadAtBonus(const YAML::Node& node, const Snapshot& snapshot)
{
    Require(node.IsMap() && node["boss"].IsDefined());
    AtBonusTrack track;
    track.cursor = Decimal<std::uint64_t>(node["cursor"]);
    track.boss = Boolean(node, "boss");
    track.current = InRange(Integer(node, "current"), -1, kBattleSlots - 1);
    if (track.current >= 0) {
        const auto* current = FindUnit(snapshot, track.current);
        Require(track.cursor != 0 && current && EligibleRecipient(*current, false));
    }
    const int maxKind = static_cast<int>(AtBonusKind::Critical);
    const auto slots = Sequence(node, "slots", track.slots.size());
    Require(slots.size() == track.slots.size());
    for (std::size_t index = 0; index < track.slots.size(); ++index) {
        track.slots[index] = static_cast<AtBonusKind>(InRange(Decimal<int>(slots[index]), 0, maxKind));
    }
    if (const auto reward = node["award"]) {
        Require(reward.IsMap());
        const AtBonusAward award{Decimal<std::uint64_t>(reward["serial"]),
            InRange(Integer(reward, "unit"), 0, kBattleSlots - 1),
            static_cast<AtBonusKind>(InRange(Integer(reward, "kind"), 1, maxKind)),
            Integer(reward, "before"), Integer(reward, "after")};
        const auto* unit = FindUnit(snapshot, award.unit);
        Require(award.serial < track.cursor && unit && EligibleRecipient(*unit, false)
            && award.before >= 0 && award.before <= award.after);
        if (track.current >= 0 && award.serial == track.cursor - 1) Require(award.unit == track.current);
        switch (award.kind) {
        case AtBonusKind::Hp: Require(award.after == unit->hp && award.after <= unit->maxHp); break;
        case AtBonusKind::Mp: Require(award.after == unit->mp && award.after <= unit->maxMp); break;
        case AtBonusKind::Cp:
            Require(award.after == unit->cp && award.after <= unit->maxCp && award.after <= kCpResourceLimit);
            break;
        case AtBonusKind::Critical: Require(award.before == 0 && award.after == 1); break;
        case AtBonusKind::None: Require(false); break;
        }
        track.award = award;
    }
    return track;
}

void ValidateAtBonusSequence(const Snapshot& prior, const Snapshot& current)
{
    const auto& before = *prior.atBonus;
    const auto& after = *current.atBonus;
    Require(after.cursor >= before.cursor && after.boss == before.boss);
    const auto advanced = after.cursor - before.cursor;
    if (advanced < before.slots.size()) {
        const auto dropped = static_cast<std::size_t>(advanced);
        for (std::size_t index = dropped; index < before.slots.size(); ++index) {
            Require(before.slots[index] == after.slots[index - dropped]);
        }
    }
    if (after.award && after.award->serial >= before.cursor) {
        const auto offset = after.award->serial - before.cursor;
        if (offset < before.slots.size()) {
            Require(after.award->kind == before.slots[static_cast<std::size_t>(offset)]);
        }
    }
    if (before.award && after.award && after.award->serial == before.award->serial) {
        if (*before.award == *after.award) return;
        // 同一笔 CP 奖励随授权切换而显隐，序号、成员和种类仍必须完全一致。
        const auto* oldUnit = FindUnit(prior, before.award->unit);
        const auto* newUnit = FindUnit(current, after.award->unit);
        Require(prior.linkEnabled && current.linkEnabled && oldUnit && newUnit
            && before.award->kind == AtBonusKind::Cp && after.award->kind == AtBonusKind::Cp
            && before.award->unit == after.award->unit && SameSacrificeUnit(*oldUnit, *newUnit)
            && (oldUnit->linkState == 3) != (newUnit->linkState == 3));
        const auto& masked = oldUnit->linkState == 3 ? *before.award : *after.award;
        Require(masked.before == 0 && masked.after == 0);
    }
}

bool NewAtBonusAward(const Snapshot& before, const Snapshot& after)
{
    const auto* award = LatestAtBonusAward(after);
    if (!award || award->serial != AtBonusCursor(before) || after.atBonus->current != award->unit) return false;
    const auto* oldUnit = FindUnit(before, award->unit);
    const auto* newUnit = FindUnit(after, award->unit);
    return oldUnit && newUnit && EligibleRecipient(*oldUnit, false) && SameSacrificeUnit(*oldUnit, *newUnit);
}

std::vector<TacticsSkill> ReadTacticsSkills(const YAML::Node& rows)
{
    Require(rows.IsSequence() && rows.size() <= 1024);
    std::vector<TacticsSkill> skills;
    skills.reserve(rows.size());
    for (const auto& row : rows) {
        Require(row.IsSequence() && row.size() == 4);
        TacticsSkill skill;
        skill.tech = Decimal<int>(row[0]);
        skill.command = Decimal<int>(row[1]);
        skill.level = InRange(Decimal<int>(row[2]), 0, 999);
        const auto name = String(row[3]);
        Require(skill.tech >= 0 && name.size() <= 255);
        skill.name = text::FromUtf8Wide(name);
        skills.push_back(std::move(skill));
    }
    return skills;
}

Snapshot ReadSnapshot(const std::string& text, const Snapshot* prior, int capability)
{
    Require(JsonSyntax(text).CompleteObject());
    const auto root = YAML::Load(text);
    Require(root.IsMap() && Integer(root, "width") == kBoardWidth && Integer(root, "height") == kBoardWidth);
    Snapshot snapshot;
    const int statusRules=Integer(root,"statusRules",0);
    Require(statusRules==0 || (statusRules==kUnifiedAilmentCapability && capability>=kUnifiedAilmentCapability));
    snapshot.unifiedAilments=statusRules>=kUnifiedAilmentCapability;
    snapshot.lease = Decimal<std::uint64_t>(root["lease"], true);
    Require(snapshot.lease != 0);
    snapshot.sequence = Decimal<std::uint64_t>(root["seq"], true);
    snapshot.revision = Decimal<std::uint64_t>(root["revision"]);
    snapshot.now = Decimal<std::uint64_t>(root["now"]);
    const auto serverInstance = root["serverInstance"];
    const auto leader = root["leader"];
    Require(static_cast<bool>(serverInstance) == static_cast<bool>(leader));
    if (serverInstance) {
        Require(capability >= kCentralControlCapability);
        const auto id = String(serverInstance);
        Require(id.size() == snapshot.serverInstance.size() && std::ranges::all_of(id, [](char ch) {
            return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
        }));
        std::ranges::copy(id, snapshot.serverInstance.begin());
        snapshot.leader = InRange(Decimal<int>(leader), 0, kBattleSlots - 1);
    }
    if (const auto wave = root["wave"]) {
        Require(capability >= kWaveCapability);
        snapshot.wave = Decimal<std::uint64_t>(wave);
        Require(snapshot.wave > 0);
    }
    if (const auto field = root["elementField"]) {
        Require(field.IsMap());
        snapshot.elementField = ElementField{InRange(Integer(field, "mode"), 1, 31),
            Integer(field, "strength"), Decimal<std::uint64_t>(field["until"])};
    }
    if (root["barriers"]) {
        for (const auto& entry : Sequence(root, "barriers", snapshot.barriers.size())) {
            Require(entry.IsMap());
            const int side = InRange(Integer(entry, "side"), 0, 1);
            const auto until = Decimal<std::uint64_t>(entry["until"]);
            Require(!snapshot.barriers[side] && until > snapshot.now);
            snapshot.barriers[side] = Barrier{InRange(Integer(entry, "tech"), 40230, 40239), until};
        }
    }
    snapshot.owner = InRange(Integer(root, "owner"), 0, kBattleSlots - 1);
    snapshot.active = InRange(Integer(root, "active"), -1, kBattleSlots - 1);
    snapshot.strikePass = Boolean(root, "strikePass");
    snapshot.openingSteps = InRange(Integer(root, "openingSteps", 0), 0, 3);
    snapshot.movement = InRange(Integer(root, "movement"), 0, kBoardWidth - 1);
    snapshot.timeout = InRange(Integer(root, "timeout"), 1, 300);
    snapshot.remaining = InRange(Integer(root, "remaining"), 0, snapshot.timeout * 1000);
    if (root["inputPending"]) {
        Require(capability >= kPresentationClockCapability);
        snapshot.inputPending = Boolean(root, "inputPending");
        Require(!snapshot.inputPending || (snapshot.active >= 0 && snapshot.remaining == snapshot.timeout * 1000));
    }
    snapshot.opening = Boolean(root, "opening");
    snapshot.craftShowcase = Boolean(root, "craftShowcase");
    snapshot.professionCrafts = Boolean(root, "professionCrafts");
    Require(!snapshot.professionCrafts || capability >= kProfessionCraftCapability);
    snapshot.professionCrafts2 = Boolean(root, "professionCrafts2");
    Require(!snapshot.professionCrafts2 || (snapshot.professionCrafts && capability >= kProfessionCraftCapability2));
    snapshot.professionCrafts3 = Boolean(root, "professionCrafts3");
    Require(!snapshot.professionCrafts3 || (snapshot.professionCrafts2 && capability >= kProfessionCraftCapability3));
    snapshot.professionCrafts4 = Boolean(root, "professionCrafts4");
    Require(!snapshot.professionCrafts4 || (snapshot.professionCrafts3 && capability >= kProfessionCraftCapability4));
    snapshot.petRoster = Boolean(root, "petRoster");
    snapshot.multiPet = Boolean(root, "multiPet");
    Require(!snapshot.multiPet || snapshot.petRoster);
    if (snapshot.multiPet) snapshot.rosterPeople = InRange(Integer(root, "rosterPeople", 0), 0, 5);
    snapshot.mercenaryActors = Boolean(root, "mercenaryActors");
    Require(!snapshot.mercenaryActors || capability >= kMercenaryCapability);
    snapshot.sixSeatRules = Boolean(root, "sixSeatRules");
    snapshot.statusV2 = Boolean(root, "statusV2");
    Require(!snapshot.statusV2 || (snapshot.sixSeatRules && capability >= kStatusRulesCapability));
    snapshot.newCrafts = Boolean(root, "newCrafts");
    Require(!snapshot.newCrafts || snapshot.sixSeatRules);
    snapshot.linkEnabled = Boolean(root, "linkEnabled");
    Require(!snapshot.linkEnabled || snapshot.sixSeatRules);
    Require(!snapshot.sixSeatRules || capability >= kSixSeatRulesCapability);
    snapshot.knightCrafts = Boolean(root, "knightCrafts");
    Require(!snapshot.knightCrafts || (snapshot.professionCrafts4 && capability >= kKnightCapability));
    snapshot.leftBattle = Boolean(root, "leftBattle");
    if (const auto ground = root["ground"]) {
        Require(ground.IsMap());
        constexpr auto maxOrigin = (std::numeric_limits<int>::max)() - kBoardWidth * 4;
        snapshot.ground = Ground{InRange(Integer(ground, "mapType"), 0, 5),
            InRange(Integer(ground, "mapId"), 0, (std::numeric_limits<int>::max)()),
            InRange(Integer(ground, "originX"), 0, maxOrigin), InRange(Integer(ground, "originY"), 0, maxOrigin),
            InRange(Integer(ground, "arena", 0), 0, 2), InRange(Integer(ground, "theme", 0), 0, 65535),
            Boolean(ground, "passAllies")};
        const int scene = Integer(ground, "bossScene", 0);
        auto& map = *snapshot.ground;
        if (capability >= kBossSceneCapability && map.mapType == 0 &&
            ((scene == 1100401 && map.mapId == 11004 && map.arena == 1) ||
             (scene == 1550701 && map.mapId == 15507 && map.arena == 2) ||
             (capability >= kStorySceneCapability && map.arena == 2 &&
                ((scene == 1651101 && map.mapId == 16511) || (scene == 2400101 && map.mapId == 24001))) ||
             (capability >= kCurseSceneCapability && map.arena == 2 &&
                map.mapId >= 24018 && map.mapId <= 24068 && (map.mapId - 24018) % 10 == 0 &&
                scene == map.mapId * 100 + 1) ||
             (capability >= kIceWindSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                (scene == 450101 || scene == 2052701 || scene == 2041401 ||
                 scene == 2030601 || scene == 2030602 || scene == 2000201)) ||
             (capability >= kSixTowerCapability && map.arena == 2 && map.mapId == scene / 100 &&
                (scene == 200001 || scene == 2000401 || scene == 2011201 || scene == 2011401 ||
                 scene == 2011601 || scene == 2012001 || scene == 2015001 || scene == 2015201 ||
                 scene == 2015401 || scene == 2015601 || scene == 2015801 || scene == 2016001 ||
                 scene == 2016101 || scene == 2016401 || scene == 2016601 || scene == 2016801)) ||
             (capability >= kDragonSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsDragonScene(scene)) ||
             (capability >= kMedalSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsMedalScene(scene)) ||
             (capability >= kAmberSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsAmberScene(scene)) ||
             (capability >= kSingerSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsSingerScene(scene)) ||
             (capability >= kDawnSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsDawnScene(scene)) ||
             (capability >= kBaptismSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsBaptismScene(scene)) ||
             (capability >= kHillsideSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsHillsideScene(scene)) ||
             (capability >= kVillageSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsVillageScene(scene)) ||
             (capability >= kSenroSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsSenroScene(scene)) ||
             (capability >= kWonderSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsWonderScene(scene)) ||
             (capability >= kSinsSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsSinsScene(scene)) ||
             (capability >= kBondsSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsBondsScene(scene)) ||
             (capability >= kTrigramsSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsTrigramsScene(scene)) ||
             (capability >= kVortexSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsVortexScene(scene)) ||
             (capability >= kAlchemySceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsAlchemyScene(scene)) ||
             (capability >= kUndercurrentSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsUndercurrentScene(scene)) ||
             (capability >= kKecunSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsKecunScene(scene)) ||
             (capability >= kKangouSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsKangouScene(scene)) ||
             (capability >= kPrincessSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsPrincessScene(scene)) ||
             (capability >= kFlowerSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsFlowerScene(scene)) ||
             (capability >= kColeusSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsColeusScene(scene)) ||
             (capability >= kMoleSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsMoleScene(scene)) ||
             (capability >= kStarleafSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsStarleafScene(scene)) ||
             (capability >= kMoonstoneSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsMoonstoneScene(scene)) ||
             (capability >= kSkyIsleSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsSkyIsleScene(scene)) ||
             (capability >= kSnowLadySceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsSnowLadyScene(scene)) ||
             (capability >= kFairyTaleSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                scene != 114801 && IsFairyTaleScene(scene)) ||
             (capability >= kDangerGameSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsDangerGameScene(scene)) ||
             (capability >= kSkyCitySceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsSkyCityScene(scene)) ||
             (capability >= kArgosSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsArgosScene(scene)) ||
             (capability >= kLightDarkSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsLightDarkScene(scene)) ||
             (capability >= kClassicSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsClassicScene(scene)) ||
             (capability >= kDojoSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                IsDojoScene(scene)) ||
             (capability >= kExpeditionSceneCapability && map.arena == 2 && map.mapId == scene / 100 &&
                !IsDungeonExpedition(scene) && IsExpeditionScene(scene))))
            map.bossScene = scene;
        if (capability >= kExpeditionSceneCapability && map.mapType == 1 && map.arena == 2 &&
            IsDungeonExpedition(scene)) map.bossScene = scene;
        // 神秘洞窟由服务端核对副本配置，保留实例的真实楼层号。
        if (capability >= kFairyTaleSceneCapability && map.mapType == 1 && map.arena == 2 && scene == 114801)
            map.bossScene = scene;
    }
    for (const auto& entry : Sequence(root, "blocked", kBoardCells)) {
        snapshot.blocked.set(static_cast<std::size_t>(InRange(Decimal<int>(entry), 0, kBoardCells - 1)));
    }

    if (root["lowObstacles"]) {
        for (const auto& entry : Sequence(root, "lowObstacles", kBoardCells)) {
            const int cell = InRange(Decimal<int>(entry), 0, kBoardCells - 1);
            Require(snapshot.blocked.test(cell) && !snapshot.lowObstacles.test(cell));
            snapshot.lowObstacles.set(cell);
        }
    }
    const auto areas = root["areaTemplates"];
    Require(!areas || areas.IsMap());
    std::bitset<kBattleSlots> identifiers;
    auto occupied = snapshot.blocked;
    for (const auto& entry : Sequence(root, "units", kBattleSlots)) {
        auto unit = ReadUnit(entry, areas, capability, snapshot.unifiedAilments, snapshot.sixSeatRules);
        // 模型沿用 -1 表示主人就是操作者，避免本人宠物走佣兵宠物的显示与技能分支。
        if (unit.master >= 0 && unit.master == unit.owner) {
            Require(snapshot.multiPet);
            unit.master = -1;
        }
        if (unit.enemy || unit.mercenary || unit.master >= 0 || unit.id == unit.owner
            || PetTrait(unit.petTrait).name.empty()) unit.petTrait = 0;
        if (unit.wallState) {
            Require(!unit.enemy && !IsBattleCharacter(unit));
            Require(unit.wallState == 3 ? unit.master >= 0 : unit.petTrait == 722);
        }
        if (unit.marchReady) Require(snapshot.professionCrafts2 && snapshot.active >= 0 && unit.id != snapshot.active);
        if (unit.lanceCharges > 0) Require(snapshot.professionCrafts3);
        if (unit.dualForm || unit.insightTurns) Require(snapshot.professionCrafts4);
        Require(!unit.boomerang || snapshot.sixSeatRules);
        Require(!unit.knife || (snapshot.sixSeatRules && !unit.boomerang && IsBattleCharacter(unit)));
        Require(unit.linkLearned < 0 || (snapshot.linkEnabled && !unit.enemy));
        if (unit.linkState == 3) Require(unit.cp == 0);
        for (const auto& skill : unit.skills) {
            Require((!skill.shotsMin && !skill.comboAim) || snapshot.sixSeatRules);
            if (IsJobCraftTech(skill.tech)) Require(JobCraftEnabled(snapshot, skill.tech));
        }
        for (const auto& effect : unit.effects)
            if (IsJobCraftTech(effect.sourceTech)) Require(JobCraftEnabled(snapshot, effect.sourceTech));
        const auto id = static_cast<std::size_t>(unit.id);
        const auto cells = Footprint(unit);
        const bool alive = EligibleRecipient(unit, false);
        Require(!identifiers.test(id) && cells.any() && (!alive || (occupied & cells).none()));
        identifiers.set(id);
        if (alive) occupied |= cells;
        snapshot.units.push_back(std::move(unit));
    }
    if (root["tacticsSkills"]) {
        // 可选的编辑资料解析失败时，仍保留本帧正常战斗快照和原有技能。
        try {
            for (const auto& row : Sequence(root, "tacticsSkills", kBattleSlots)) {
                Require(row.IsSequence() && row.size() == 2);
                const int id = InRange(Decimal<int>(row[0]), 0, kBattleSlots - 1);
                auto unit = std::ranges::find(snapshot.units, id, &Unit::id);
                Require(unit != snapshot.units.end() && !unit->enemy && unit->owner == snapshot.owner);
                unit->tacticsSkills = ReadTacticsSkills(row[1]);
            }
        } catch (const InvalidSnapshot&) {
            for (auto& unit : snapshot.units) unit.tacticsSkills.clear();
        } catch (const YAML::Exception&) {
            for (auto& unit : snapshot.units) unit.tacticsSkills.clear();
        }
    }
    if (root["enemyIntel"]) {
        for (const auto& row : Sequence(root, "enemyIntel", kBattleSlots)) {
            Require(row.IsSequence() && row.size() == 6);
            const int id = InRange(Decimal<int>(row[0]), 0, kBattleSlots - 1);
            auto enemy = std::ranges::find(snapshot.units, id, &Unit::id);
            Require(enemy != snapshot.units.end() && enemy->enemy && !enemy->intel);
            enemy->intel = EnemyIntel{Decimal<int>(row[1]), Decimal<int>(row[2]), Decimal<int>(row[3]),
                Decimal<int>(row[4]), InRange(Decimal<int>(row[5]), 0, 16)};
        }
    }
    const auto owner = FindUnit(snapshot, snapshot.owner);
    Require(owner && !owner->enemy && owner->owner == owner->id);
    if (root["ownerJob"]) {
        const auto member = std::ranges::find(snapshot.units, snapshot.owner, &Unit::id);
        member->mercenaryJob = InRange(Integer(root, "ownerJob"), -1, 1000000);
    }
    for (const auto& unit : snapshot.units) {
        const auto player = FindUnit(snapshot, unit.owner);
        Require(unit.enemy ? unit.owner == -1 : player && !player->enemy && player->owner == player->id);
        if (unit.mercenary && !snapshot.mercenaryActors) Require(unit.skills.empty());
        if (unit.petCapacity) Require(IsBattleCharacter(unit) && unit.owner == snapshot.owner);
        if (unit.mercenaryTacticsId) Require(unit.mercenary && unit.owner == snapshot.owner);
        if (unit.petSlot >= 0) {
            Require(!unit.enemy && !IsBattleCharacter(unit) && unit.owner == snapshot.owner);
            Require(unit.petTag.empty() || snapshot.multiPet);
            if (!unit.escaped)
                Require(FindOwnedBattlePet(snapshot, PetMaster(unit), unit.petSlot, false) == &unit);
        }
        if (unit.master >= 0) {
            const auto* master = FindUnit(snapshot, unit.master);
            Require(snapshot.mercenaryActors && master && master->mercenary && master->owner == unit.owner);
        }
        if (unit.stance && unit.stance->command == 40) {
            const auto* target = FindUnit(snapshot, unit.stance->target);
            Require(target && target->hp > 0 && !target->escaped && target->enemy == unit.enemy);
        }
        if (unit.oathGuard >= 0) {
            const auto* knight = FindUnit(snapshot, unit.oathGuard);
            Require(snapshot.professionCrafts2 && knight && CopyCharacter(*knight) && EligibleRecipient(*knight, false));
        }
    }
    if (snapshot.active != -1) {
        const auto active = FindUnit(snapshot, snapshot.active);
        Require(active && !active->enemy && active->hp > 0);
    }
    if (root["traitEvents"]) {
        for (const auto& entry : Sequence(root, "traitEvents", 128)) {
            const int base = Decimal<int>(entry);
            if (!PetTrait(base).name.empty()) snapshot.traitEvents.push_back(base);
        }
    }
    if (const auto shared = root["wallShared"]) {
        snapshot.wallShared = Decimal<std::int64_t>(shared);
        Require(snapshot.wallShared > 0 && std::ranges::find(snapshot.traitEvents, 722) != snapshot.traitEvents.end());
    }
    if (root["traitMoves"] && root["traitAttacks"]) {
        const auto* mover=FindUnit(snapshot,snapshot.active);
        Require(mover && mover->petTrait);
        snapshot.traitPaths=true;
        for (const auto& entry:Sequence(root,"traitMoves",kBoardCells)) {
            const int cell=Decimal<int>(entry);
            Require(CellValid(cell) && !occupied.test(cell));
            snapshot.traitMoves.push_back(cell);
        }
        for (const auto& entry:Sequence(root,"traitAttacks",kBattleSlots)) {
            const int slot=Decimal<int>(entry);
            const auto* opponent=FindUnit(snapshot,slot);
            Require(opponent && opponent->enemy && EligibleRecipient(*opponent,false));
            snapshot.traitAttacks.push_back(slot);
        }
        if (root["traitMoveSteps"] || root["traitAttackSteps"] || root["traitAttackOrigins"]) {
            const auto readCosts=[&](const char* key,std::size_t count,int minimum,std::vector<int>& values) {
                const auto list=Sequence(root,key,count);
                Require(list.size()==count);
                for (const auto& value:list)
                    values.push_back(InRange(Decimal<int>(value),minimum,kBoardCells-1));
            };
            readCosts("traitMoveSteps",snapshot.traitMoves.size(),1,snapshot.traitMoveSteps);
            readCosts("traitAttackSteps",snapshot.traitAttacks.size(),0,snapshot.traitAttackSteps);
            readCosts("traitAttackOrigins",snapshot.traitAttacks.size(),0,snapshot.traitAttackOrigins);
        }
    }
    if (root["traitChoices"]) {
        const auto* actor = FindUnit(snapshot, snapshot.active);
        for (const auto& entry : Sequence(root, "traitChoices", kBoardCells)) {
            Require(actor && PetTraitCommand(actor->petTrait) != Kind::Wait);
            const int target = Decimal<int>(entry);
            if (PetTraitCommand(actor->petTrait) == Kind::Move) {
                Require(CellValid(target) && !occupied.test(target));
            } else {
                const auto* victim = FindUnit(snapshot, target);
                Require(victim && victim->enemy && EligibleRecipient(*victim, false));
            }
            snapshot.traitChoices.push_back(target);
        }
    }
    if (const auto atBonus = root["atBonus"]) {
        Require(capability >= kAtBonusCapability);
        snapshot.atBonus = ReadAtBonus(atBonus, snapshot);
    }
    if (root["casts"]) {
        std::bitset<kBattleSlots> casters;
        for (const auto& entry : Sequence(root, "casts", kBattleSlots)) {
            auto cast = ReadCast(entry, areas, capability);
            if (cast.warningCells.any()) {
                const auto* enemy = FindUnit(snapshot, cast.unit);
                Require(snapshot.professionCrafts4 && enemy && enemy->enemy && EligibleRecipient(*enemy, false)
                    && cast.prepare != Preparation::None && enemy->cell == cast.origin);
                // 封包给定实际落区；只核对公开的固定地格准备或首领弹幕，不从跟人技能推导范围。
                if (cast.bossWarning) Require(cast.bossWarning->kind == BossWarning::Kind::Barrage);
                else Require(cast.aim == Aim::Ground && cast.recipients == Recipients::Enemy
                    && cast.area.shape != Shape::All && cast.command != kMagicMissileCommand);
            }
            if (IsJobCraftTech(cast.tech)) {
                const auto* caster = FindUnit(snapshot, cast.unit);
                Require(JobCraftEnabled(snapshot, cast.tech) && caster && CopyCharacter(*caster));
            }
            const auto id = static_cast<std::size_t>(cast.unit);
            Require(identifiers.test(id) && !casters.test(id));
            casters.set(id);
            snapshot.casts.push_back(std::move(cast));
        }
    }
    if (const auto preview = root["preview"]) {
        snapshot.preview = ReadPreview(preview, areas);
        const auto* active = FindUnit(snapshot, snapshot.active);
        std::bitset<kCraftTargeting.size() + kNewCrafts.size()> seen;
        for (const auto& prediction : snapshot.preview->skills) {
            if (!IsJobCraftTech(prediction.tech)) continue;
            const auto index = IsNewCraft(prediction.tech)
                ? kCraftTargeting.size() + static_cast<std::size_t>(prediction.tech - kFirstNewCraft)
                : static_cast<std::size_t>(prediction.tech - kGaleSlashTech);
            Require(JobCraftEnabled(snapshot, prediction.tech) && active && CopyCharacter(*active) && !seen.test(index));
            seen.set(index);
            const auto skill = std::ranges::find(active->skills, prediction.tech, &Skill::tech);
            Require(skill != active->skills.end() && prediction.range == skill->range && !prediction.unlimitedRange
                && prediction.aim == skill->aim && prediction.recipients == skill->recipients
                && prediction.area.shape == skill->area.shape && prediction.area.diameter == skill->area.diameter
                && prediction.area.fromTemplate == skill->area.fromTemplate && !prediction.area.offsetsByDirection
                && prediction.area.width == skill->area.width && prediction.area.length == skill->area.length
                && prediction.area.gridLength == skill->area.gridLength && prediction.area.unitTarget == skill->area.unitTarget
                && prediction.area.centeredRow == skill->area.centeredRow
                && prediction.area.extended == skill->area.extended
                && prediction.cpKnown && !prediction.free && prediction.cpOwner == active->id
                && prediction.cp == skill->cp && prediction.timing.releaseAt.has_value() == (skill->cast > 0));
        }
    }
    if (root["resonancePreview"]) {
        const auto* caster = FindUnit(snapshot, snapshot.active);
        Require(snapshot.professionCrafts4 && caster && CopyCharacter(*caster) && caster->owner == snapshot.owner);
        const auto skill = std::ranges::find(caster->skills, kResonanceTech, &Skill::tech);
        Require(skill != caster->skills.end());
        for (const auto& pair : Sequence(root, "resonancePreview", kBattleSlots / 2)) {
            Require(pair.IsSequence() && pair.size() == 2);
            const int id = InRange(Decimal<int>(pair[0]), 0, kBattleSlots - 1);
            const auto* target = FindUnit(snapshot, id);
            Require(!snapshot.resonancePreview[id] && target && target->enemy && EligibleRecipient(*target, false)
                && FootprintDistance(caster->cell, caster->size, target->cell, target->size) <= skill->range);
            snapshot.resonancePreview[id] = InRange(Decimal<int>(pair[1]), 1, kResonanceSchoolCount);
        }
    }
    if (snapshot.multiPet && root["seatHolds"]) {
        for (const auto& entry : Sequence(root, "seatHolds", 5)) {
            const auto* receiver = FindUnit(snapshot, Decimal<int>(entry));
            Require(receiver && IsBattleCharacter(*receiver) && !receiver->escaped);
            snapshot.seatHolds.push_back(receiver->id);
        }
    }
    ReadCommandOptions(root, snapshot);
    if (const auto action = root["action"]) {
        snapshot.action = ReadAction(action, areas, capability);
        const auto& effect = *snapshot.action;
        Require(snapshot.sixSeatRules || (!effect.rollPct && !effect.knifePct && effect.retargetFrom < 0));
        Require(effect.kind != Kind::Link || snapshot.linkEnabled);
        const auto* actor = FindUnit(snapshot, effect.unit);
        const bool wind = IsMonWindRelease(effect);
        const bool ultimate = IsUltimateAttackRelease(effect);
        const bool sacrifice = effect.command == kSacrificeCommand;
        const bool selfDestruct = effect.command == kSelfDestructCommand;
        const bool hasPrior = prior && prior->lease == snapshot.lease && prior->wave == snapshot.wave;
        const bool contiguous = hasPrior && snapshot.revision > prior->revision && snapshot.revision - prior->revision == 1;
        const auto* previousActor = hasPrior ? FindUnit(*prior, effect.unit) : nullptr;
        const bool enemyEscape = IsEnemyEscape(effect);
        if (enemyEscape) {
            Require(capability >= kEnemyAiCapability && effect.phase == Phase::Instant
                && effect.tech == 0 && effect.target == -1 && effect.command == -1
                && effect.cell == -1 && effect.origin == -1 && effect.direction == -1 && effect.path.size() == 1
                && effect.contacts.empty() && effect.bounceOut.empty() && !effect.push && effect.pushes.empty()
                && effect.interrupted == -1 && effect.interruptedUnits.empty() && effect.barrierBlocks.none());
            const auto atEscapeCell = [&](const Unit* unit) {
                return unit && unit->enemy && unit->owner == -1 && EligibleRecipient(*unit, false)
                    && unit->cell == effect.path.front();
            };
            if (effect.escape == EscapeResult::Escaped) Require(!actor);
            else Require(effect.escape == EscapeResult::Failed && atEscapeCell(actor));
            // 连续帧核对原战位的活体及棋格。断片后的快照只用于同步结果。
            if (contiguous) Require(atEscapeCell(previousActor) && (!actor || SameSacrificeUnit(*previousActor, *actor)));
        } else if (effect.escape) {
            Require(actor && CopyCharacter(*actor) && actor->escaped == (*effect.escape != EscapeResult::Failed));
        }
        const auto removedByHit = [&](int unit) {
            return std::ranges::find(effect.bounceOut, unit, &BounceOut::unit) != effect.bounceOut.end()
                && ((hasPrior && FindUnit(*prior, unit)) || ((wind || ultimate || sacrifice || selfDestruct || effect.dance) && !contiguous));
        };
        const bool danceDeath = effect.dance
            && std::ranges::find(effect.dance->departed, effect.unit) != effect.dance->departed.end();
        Require(actor || enemyEscape || removedByHit(effect.unit) || danceDeath);
        if (!effect.leafBreaks.empty()) {
            Require(snapshot.professionCrafts3);
            for (const int id : effect.leafBreaks)
                Require(FindUnit(snapshot, id) || removedByHit(id) || (hasPrior && FindUnit(*prior, id)));
        }
        if (IsJobCraftTech(effect.tech)) {
            const auto* source = actor ? actor : previousActor;
            Require(JobCraftEnabled(snapshot, effect.tech) && source && CopyCharacter(*source));
            if (effect.tech == kSacredSwapTech && effect.phase == Phase::Instant) {
                const auto* rescued = FindUnit(snapshot, effect.target);
                Require(actor && rescued && effect.craftAllies.size() == 1 && effect.craftAllies.front() == effect.target);
                if (contiguous && previousActor) {
                    const auto* previousTarget = FindUnit(*prior, effect.target);
                    Require(previousTarget && actor->cell == previousTarget->cell && rescued->cell == previousActor->cell);
                }
            }
            for (const int id : effect.craftAllies) {
                const auto* member = FindUnit(snapshot, id);
                // 归魂刃先吸血，随后可能被同次反击打飞；仅沿已核实的离场记录回看本人。
                if (!member && (effect.tech == kSoulReturnTech || IsNewCraft(effect.tech))
                    && id == effect.unit && removedByHit(id))
                    member = previousActor;
                Require(member && !member->enemy);
            }
            for (const int id : effect.craftTriggers) Require(FindUnit(snapshot, id) || removedByHit(id));
        }
        if (effect.kind == Kind::Transform) {
            Require(actor && CopyCharacter(*actor) && (effect.transformMode == 1) == actor->transformed);
        }
        const bool attributeDance = IsAttributeDance(effect.command);
        if (attributeDance) {
            constexpr int sideSlots = kBattleSlots / 2;
            Require(actor && actor->enemy == (effect.unit >= sideSlots));
            if (contiguous && previousActor) Require(SameSacrificeUnit(*previousActor, *actor));
            if (!effect.path.empty()) Require(effect.path.front() == actor->cell);
            if (SlotValid(effect.target)) {
                const auto* center = FindUnit(snapshot, effect.target);
                const auto* oldCenter = contiguous ? FindUnit(*prior, effect.target) : nullptr;
                Require(center && (center->enemy == actor->enemy) == AttributeDanceAlly(effect.command));
                if (effect.phase != Phase::Fizzle) {
                    Require(EligibleRecipient(*center, false));
                    if (oldCenter) Require(SameSacrificeUnit(*oldCenter, *center));
                }
            }
        }
        if (effect.command == kDanceCommand) {
            const auto* frameActor = contiguous ? previousActor : actor;
            if (actor && previousActor && contiguous) Require(SameSacrificeUnit(*previousActor, *actor));
            int actionCell = frameActor ? frameActor->cell : -1;
            if (!contiguous && effect.dance) {
                const auto moved = std::ranges::find(effect.dance->moves, effect.unit, &DanceMove::unit);
                if (moved != effect.dance->moves.end()) actionCell = moved->from;
            }
            if (CellValid(actionCell) && !effect.path.empty()) Require(effect.path.front() == actionCell);
            if (effect.dance) {
                const auto& dance = *effect.dance;
                if (SlotValid(dance.focus)) {
                    const auto* center = FindUnit(snapshot, dance.focus);
                    const auto* oldCenter = contiguous ? FindUnit(*prior, dance.focus) : nullptr;
                    Require(center || !contiguous || oldCenter);
                    if (oldCenter) Require(EligibleRecipient(*oldCenter, false)
                        && (!center || SameSacrificeUnit(*oldCenter, *center)));
                }
                for (const int unit : dance.departed) {
                    const auto* member = FindUnit(snapshot, unit);
                    Require(!member || member->hp == 0);
                }
                for (const auto& move : dance.moves) {
                    const auto* member = FindUnit(snapshot, move.unit);
                    const auto* oldMember = contiguous ? FindUnit(*prior, move.unit) : nullptr;
                    Require(member && member->cell == move.to && (snapshot.blocked & Footprint(*member)).none());
                    if (oldMember) {
                        Require(oldMember->cell == move.from && EligibleRecipient(*oldMember, false)
                            && SameSacrificeUnit(*oldMember, *member));
                    }
                    if (contiguous) {
                        const auto destination = Footprint(*member);
                        for (const auto& unit : prior->units) {
                            if (unit.id == move.unit || !EligibleRecipient(unit, false)
                                || (destination & Footprint(unit)).none()) continue;
                            const auto reverse = std::ranges::find(dance.moves, unit.id, &DanceMove::unit);
                            Require(reverse != dance.moves.end() && reverse->from == move.to && reverse->to == move.from);
                        }
                    }
                }
            }
        }
        if (selfDestruct) {
            constexpr int sideSlots = kBattleSlots / 2;
            if (actor) Require(actor->enemy == (effect.unit >= sideSlots));
            if (contiguous) {
                Require(previousActor && previousActor->enemy == (effect.unit >= sideSlots)
                    && (!actor || SameSacrificeUnit(*previousActor, *actor)));
            }
            const bool released = effect.phase == Phase::Instant || effect.phase == Phase::Release;
            const auto* caster = contiguous ? previousActor : actor;
            if (released && caster) Require(effect.origin == caster->cell);
            if (!released && actor && !effect.path.empty()) Require(effect.path.front() == actor->cell);
        }
        if (sacrifice && actor) {
            Require(actor->enemy == (effect.unit >= kBattleSlots / 2));
            if (effect.phase == Phase::Fizzle && !effect.path.empty()) Require(effect.path.front() == actor->cell);
        }
        if (sacrifice && contiguous) {
            Require(previousActor);
            if (!effect.contacts.empty() || !effect.bounceOut.empty() || !effect.recalledPets.empty()) {
                Require(EligibleRecipient(*previousActor, false));
            }
            Require(!actor || (SameSacrificeUnit(*previousActor, *actor) && actor->cell == previousActor->cell));
        }
        if (ultimate) {
            const auto* target = FindUnit(snapshot, effect.target);
            const auto* previousTarget = hasPrior ? FindUnit(*prior, effect.target) : nullptr;
            const auto* sourceIdentity = actor ? actor : previousActor;
            const auto* targetIdentity = target ? target : previousTarget;
            Require(!sourceIdentity || !targetIdentity || sourceIdentity->enemy != targetIdentity->enemy);
        }
        for (const int unit : effect.summoned) {
            const auto* summoned = FindUnit(snapshot, unit);
            Require((!actor || actor->enemy) && summoned && summoned->enemy
                && EligibleRecipient(*summoned, false) && CellValid(summoned->cell));
        }
        if (effect.statusRecovery) {
            Require(actor && !actor->escaped);
        }
        if (effect.item || effect.pet) Require(actor && IsBattleCharacter(*actor));
        if (effect.item && effect.item->type == ItemKind::Recovery && effect.item->diameter == 3) {
            Require(snapshot.professionCrafts3);
            std::bitset<kBattleSlots> seen;
            for (const auto& contact : effect.contacts) {
                const auto* member = FindUnit(snapshot, contact.unit);
                Require(member && !member->enemy && !seen.test(contact.unit));
                seen.set(contact.unit);
            }
            Require(seen.test(effect.target));
        }
        ValidateCpRecoveries(snapshot, contiguous ? prior : nullptr, actor);
        const bool captured = effect.item && effect.item->captured;
        if (effect.assassin) {
            const auto* target = FindUnit(snapshot, effect.target);
            Require(actor && actor->cell == effect.assassin->landing && (!target || target->hp == 0));
        }
        if (effect.target != -1 && effect.kind != Kind::Move && effect.aim != Aim::Ground) {
            Require(captured || effect.assassin || FindUnit(snapshot, effect.target) || removedByHit(effect.target));
        }
        for (const auto& contact : effect.contacts) {
            if (contact.oathGuard) Require(snapshot.professionCrafts2);
            if (attributeDance) {
                const auto* target = FindUnit(snapshot, contact.unit);
                const auto* oldTarget = contiguous ? FindUnit(*prior, contact.unit) : nullptr;
                if (target) Require((target->enemy == actor->enemy) == AttributeDanceAlly(effect.command));
                if (oldTarget) {
                    const auto area = TacticalAreaCells(effect.area, effect.cell, effect.cell, 0);
                    Require((oldTarget->enemy == actor->enemy) == AttributeDanceAlly(effect.command)
                        && EligibleRecipient(*oldTarget, false) && (area & Footprint(*oldTarget)).any()
                        && (!target || SameSacrificeUnit(*oldTarget, *target)));
                }
                continue;
            }
            if (effect.dance) {
                const auto* member = FindUnit(snapshot, contact.unit);
                const auto* oldMember = contiguous ? FindUnit(*prior, contact.unit) : nullptr;
                if (member) Require(member->enemy == (contact.unit >= kBattleSlots / 2));
                if (oldMember) {
                    Require(oldMember->enemy == (contact.unit >= kBattleSlots / 2)
                        && (contact.reviveCell >= 0 ? EligibleRecipient(*oldMember, true)
                            : EligibleRecipient(*oldMember, false))
                        && (!member || SameSacrificeUnit(*oldMember, *member)));
                }
                if (contact.reviveCell >= 0) {
                    Require(member && EligibleRecipient(*member, false) && member->cell == contact.reviveCell);
                }
                continue;
            }
            if (selfDestruct) {
                const auto* recipient = FindUnit(snapshot, contact.unit);
                const auto* previous = contiguous ? FindUnit(*prior, contact.unit) : nullptr;
                if (recipient) Require(recipient->enemy == (contact.unit >= kBattleSlots / 2));
                if (previous) {
                    const auto area = TacticalAreaCells(effect.area, effect.origin, effect.origin, 0);
                    Require(previous->enemy == (contact.unit >= kBattleSlots / 2) && EligibleRecipient(*previous, false)
                        && (area & Footprint(*previous)).any()
                        && (!recipient || SameSacrificeUnit(*previous, *recipient)));
                }
                Require(!contiguous || recipient || previous);
                continue;
            }
            if (sacrifice) {
                const auto* recipient = FindUnit(snapshot, contact.unit);
                const auto* previous = hasPrior ? FindUnit(*prior, contact.unit) : nullptr;
                const bool recalled = std::ranges::find(effect.recalledPets, contact.unit) != effect.recalledPets.end();
                const auto* sourceIdentity = actor ? actor : contiguous ? previousActor : nullptr;
                const auto* identity = recipient ? recipient : contiguous ? previous : nullptr;
                Require((!contiguous || recipient || recalled || previous)
                    && (!identity || !sourceIdentity || identity->enemy == sourceIdentity->enemy));
                Require(!recipient || recipient->enemy == (contact.unit >= kBattleSlots / 2));
                if (contiguous) {
                    Require(!previous || (EligibleRecipient(*previous, false) && previous->enemy == previousActor->enemy
                        && (!recipient || SameSacrificeUnit(*previous, *recipient))));
                }
                continue;
            }
            Require(((captured || effect.assassin) && contact.unit == effect.target)
                || FindUnit(snapshot, contact.unit) || removedByHit(contact.unit));
            for (const int slot : {contact.source, contact.intended, contact.guard}) {
                Require(slot < 0 || FindUnit(snapshot, slot) || removedByHit(slot));
            }
        }
        if (effect.pet && effect.pet->added) {
            const auto* pet = FindUnit(snapshot, effect.pet->unit);
            Require(pet && !pet->enemy && !IsBattleCharacter(*pet) && PetMaster(*pet) == actor->id);
        }
        if (effect.push) Require(FindUnit(snapshot, effect.push->unit) || removedByHit(effect.push->unit));
        for (const auto& push : effect.pushes) {
            const auto* recipient = FindUnit(snapshot, push.unit);
            Require(recipient && EligibleRecipient(*recipient, false) && recipient->cell == push.to);
        }
        if (effect.interrupted != -1) Require(FindUnit(snapshot, effect.interrupted) != nullptr);
        for (const int unit : effect.interruptedUnits) {
            const auto* target = FindUnit(snapshot, unit);
            const bool crystal = effect.kind == Kind::Attack;
            const auto* source = crystal && !actor && removedByHit(effect.unit) ? previousActor : actor;
            Require(source && target && source->enemy != target->enemy && (!crystal || CopyCharacter(*source))
                && std::ranges::any_of(effect.contacts, [&](const Contact& contact) {
                    // 护卫、改目标和多次命中都以实际接触为准，反击、回程不能替主击作证。
                    if (contact.unit != unit || !contact.hit) return false;
                    if (effect.command == kEarthquakeCommand) return true;
                    return contact.source == effect.unit && !contact.counter && !contact.returning
                        && (crystal || contact.reaction == Reaction::None);
                }));
        }
        for (const int id : effect.recalledPets) {
            const auto* recipient = FindUnit(snapshot, id);
            const auto* previous = hasPrior ? FindUnit(*prior, id) : nullptr;
            const auto* identity = recipient ? recipient : ((!sacrifice && !selfDestruct && !effect.dance) || contiguous) ? previous : nullptr;
            Require(id != snapshot.owner && (!recipient || recipient->hp == 0)
                && (identity ? !identity->enemy && !IsBattleCharacter(*identity) && SlotValid(PetMaster(*identity)) : !contiguous));
            if (ultimate && identity) Require(PetMaster(*identity) == effect.contacts.front().unit);
            if (effect.dance && identity) {
                const int ownerId = PetMaster(*identity);
                const auto* oldOwner = contiguous ? FindUnit(*prior, ownerId) : nullptr;
                const auto* currentOwner = FindUnit(snapshot, ownerId);
                const bool focused = effect.dance->effect != 8;
                Require((focused && ownerId == effect.dance->focus)
                    || std::ranges::find(effect.contacts, ownerId, &Contact::unit) != effect.contacts.end()
                    || (!focused && std::ranges::find(effect.contacts, id, &Contact::unit) != effect.contacts.end()));
                Require(!currentOwner || IsBattleCharacter(*currentOwner));
                if (contiguous) Require(previous && SameSacrificeUnit(*previous, *identity)
                    && oldOwner && IsBattleCharacter(*oldOwner)
                    && (!currentOwner || SameSacrificeUnit(*oldOwner, *currentOwner)));
            }
            if (selfDestruct && identity) {
                const int ownerId = PetMaster(*identity);
                const bool affected = ownerId == effect.unit
                    || std::ranges::find(effect.contacts, ownerId, &Contact::unit) != effect.contacts.end();
                Require(affected && (!contiguous || (previous && SameSacrificeUnit(*previous, *identity))));
                const auto* ownerIdentity = contiguous ? FindUnit(*prior, ownerId) : FindUnit(snapshot, ownerId);
                Require(!ownerIdentity || IsBattleCharacter(*ownerIdentity));
            }
            if (sacrifice) {
                const auto* sourceIdentity = actor ? actor : contiguous ? previousActor : nullptr;
                Require(!sourceIdentity || (!sourceIdentity->enemy && PetMaster(*sourceIdentity) == effect.unit));
                Require(!recipient || PetMaster(*recipient) == effect.unit);
                if (contiguous) Require(previous && !previous->enemy && PetMaster(*previous) == effect.unit
                    && (!recipient || SameSacrificeUnit(*previous, *recipient)));
            }
        }
        for (const auto& result : effect.bounceOut) {
            const auto* recipient = FindUnit(snapshot, result.unit);
            Require(recipient ? recipient->hp == 0 : removedByHit(result.unit));
            if (wind) Require(std::ranges::any_of(effect.contacts, [&](const Contact& contact) {
                return contact.unit == result.unit && contact.hit;
            }));
        }
        if (wind) {
            std::bitset<kBattleSlots> seen;
            for (const auto& contact : effect.contacts) {
                Require(!seen.test(contact.unit) && contact.hit ==
                    (std::ranges::find(effect.bounceOut, contact.unit, &BounceOut::unit) != effect.bounceOut.end()));
                seen.set(contact.unit);
            }
        }
        // 天性可移动自己、友方或旁边的单位。只附加演出，落点由已验证的棋盘决定。
        if (action["traitDisplacements"]) {
            auto& moves = snapshot.action->pushes;
            std::bitset<kBattleSlots> seen;
            for (const auto& move : moves) seen.set(move.unit);
            for (const auto& entry : Sequence(action, "traitDisplacements", kBattleSlots)) {
                Require(entry.IsMap());
                const Push move{InRange(Integer(entry, "unit"), 0, kBattleSlots - 1),
                    InRange(Integer(entry, "from"), 0, kBoardCells - 1),
                    InRange(Integer(entry, "to"), 0, kBoardCells - 1)};
                const auto* moved = FindUnit(snapshot, move.unit);
                Require(move.from != move.to && moved && moved->cell == move.to);
                if (!seen.test(move.unit)) moves.push_back(move);
                seen.set(move.unit);
            }
        }
    }
    if (snapshot.leftBattle) {
        Require(snapshot.action.has_value());
        const auto& action = *snapshot.action;
        const bool escaped = owner->escaped && action.unit == snapshot.owner && action.escape &&
            *action.escape != EscapeResult::Failed;
        const bool danceDeath = action.dance && owner->hp == 0
            && std::ranges::find(action.dance->departed, snapshot.owner) != action.dance->departed.end();
        Require(escaped || danceDeath || std::ranges::find(action.bounceOut, snapshot.owner, &BounceOut::unit)
            != action.bounceOut.end());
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

void EndLease(session::ClientSession& session, bool acknowledge) noexcept;

// 已确认离场时撤销旧演出，保留当前连接的能力、角色绑定和已关闭租约水位。
void FinishPresentation(session::ClientSession& session)
{
    auto& battle = session.Tactical();
    battle.frames.clear();
    battle.ending = false;
    battle.announced = false;
    battle.receivedAtMs = 0;
    session.TacticalProtocol().recoveryVisuals = {};
    session.TacticalProtocol().acknowledgeExit = false;
    audio::StopFileSounds(session);
    ResetControls(session);
    ResetBattlePresentation(battle);
}

void AcceptSnapshot(session::ClientSession& session, Snapshot snapshot)
{
    auto& battle = session.Tactical();
    if (snapshot.lease <= battle.closedLease) return;
    const auto& prior = battle.latest;
    const bool newWave = prior && snapshot.wave > prior->wave;
    const bool supportedExit = snapshot.leftBattle && snapshot.action
        && (snapshot.action->command == kSacrificeCommand || snapshot.action->command == kSelfDestructCommand
            || snapshot.action->command == kDanceCommand);
    auto& deferred = session.TacticalProtocol().deferredOpening;
    if (!prior) {
        if (snapshot.lease < deferred.lease || (!supportedExit && snapshot.leftBattle)) return;
        if (!ReadyWorld(session)) {
            // pg 的转场状态 200..205 及最后一帧 20 仍处理网络。此时不能抢占地图演出。
            const auto scene = session.WorldScene().sceneState;
            if (ConnectedWorld(session) && (scene == 20 || (scene >= 200 && scene <= 205))
                && snapshot.ground && !snapshot.leftBattle && snapshot.lease > deferred.lease) {
                deferred = {snapshot.lease, session.Connection().Id(), 0};
            }
            return;
        }
    }
    if (prior) {
        if (prior->lease != snapshot.lease || prior->owner != snapshot.owner || prior->revision > snapshot.revision
            || (prior->serverInstance.front() != '\0' && prior->serverInstance != snapshot.serverInstance)
            || prior->sequence > snapshot.sequence || prior->now > snapshot.now || prior->wave > snapshot.wave
            || (newWave && prior->revision == snapshot.revision)) return;
        if (prior->sequence == snapshot.sequence && snapshot.active >= 0
            && (newWave || prior->active != snapshot.active)) return;
        if (!snapshot.ground) snapshot.ground = prior->ground;
        if (!newWave && prior->atBonus) {
            Require(snapshot.atBonus.has_value());
            ValidateAtBonusSequence(*prior, snapshot);
        }
    }
    if (!snapshot.ground) return;
    if (battle.ending || session.TacticalProtocol().acknowledgeExit) {
        // 只有通过完整开场校验的新战斗可接管。旧场 eL 不得再发给下一场。
        if (prior || snapshot.leftBattle) return;
        FinishPresentation(session);
    }
    if (!prior) {
        deferred = {};
        session.TacticalProtocol().roster.reset(); // 进战作废未提交草稿，不能在战后沿用旧队伍令牌。
        session.TacticalProtocol().linkConsent = {};
    }
    if (!prior || newWave) battle.traitHistory.clear();
    if (!snapshot.traitEvents.empty() &&
        (battle.traitHistory.empty() || battle.traitHistory.back().revision != snapshot.revision)) {
        battle.traitHistory.push_back({snapshot.revision, snapshot.traitEvents});
        if (battle.traitHistory.size() > 32) battle.traitHistory.pop_front();
    }
    snapshot.presentationSoundEpoch = !prior ? 0 : prior->revision == snapshot.revision
        ? prior->presentationSoundEpoch : audio::FileSoundEpoch(session);
    if (!prior || prior->revision != snapshot.revision) {
        battle.frames.push_back(snapshot);
    } else {
        // 同修订号也可发生开场结束、换轮或队员离开。同步画面状态，但该动作只播放一次。
        auto update = snapshot;
        update.action.reset();
        update.playAtAward = NewAtBonusAward(*prior, update);
        if (!update.playAtAward && !battle.frames.empty() && battle.frames.back().revision == update.revision
            && !battle.frames.back().action && !battle.frames.back().playAtAward) {
            battle.frames.back() = std::move(update);
        } else {
            battle.frames.push_back(std::move(update));
        }
    }
    RecordTacticalAction(battle, snapshot);
    if (!prior || newWave || prior->sequence != snapshot.sequence || prior->active != snapshot.active) {
        battle.submitted = false;
        battle.pendingSubmission.reset();
        battle.inputReady.reset();
        battle.feedback.clear();
    }
    const auto* active = FindUnit(snapshot, snapshot.active);
    const bool mercenaryBag = snapshot.mercenaryActors && active && active->mercenary && active->owner == snapshot.owner;
    if (newWave || mercenaryBag) battle.pendingBagPage.reset();
    if (!mercenaryBag && snapshot.bagPage && (!battle.pendingBagPage || snapshot.bagPage == battle.pendingBagPage)) {
        session.UiFrame().native.business.bagCurrentPage = *snapshot.bagPage;
        battle.pendingBagPage.reset();
    }
    battle.receivedAtMs = platform::ReadTickCount64();
    battle.latest = std::move(snapshot);
    if (battle.latest->leftBattle) EndLease(session, true);
}

std::wstring RejectMessage(std::string_view code)
{
    if (code == "TURN_STALE") return L"行动时机已过，请等待下一次行动。";
    if (code == "ACTION_NOT_ALLOWED") return L"当前无法执行这项行动。";
    if (code == "INSUFFICIENT_MP") return L"魔力不足，无法施放技能。";
    if (code == "MERCENARY_CLIENT_REQUIRED") return L"队伍中有人需要更新客户端，才能带佣兵进入战棋。";
    if (code == "TEAM_NOT_READY") return L"队伍尚未满足参战条件。";
    if (code == "LEADER_REQUIRED") return L"请由队长发起挑战。";
    if (code == "ENEMY_SOURCE_MISSING") return L"敌方配置缺失，暂时无法挑战。";
    if (code == "BOARD_NOT_READY") return L"战棋地图尚未就绪。";
    if (code == "BATTLE_UNAVAILABLE") return L"当前无法开启战斗。";
    return text::FromGbkWide(code);
}

void ReceiveRejection(session::ClientSession& session, const std::string& payload)
{
    auto& battle = session.Tactical();
    std::string reason;
    const bool correlated = payload.starts_with('{');
    bool settleSubmission = !battle.latest || battle.latest->serverInstance.front() == '\0';
    if (correlated) {
        Require(session.TacticalProtocol().capability >= kCentralControlCapability
            && JsonSyntax(payload).CompleteObject());
        const auto root = YAML::Load(payload);
        Require(root.IsMap() && root.size() == 4);
        const auto lease = Decimal<std::uint64_t>(root["lease"], true);
        const auto sequence = Decimal<std::uint64_t>(root["seq"], true);
        const auto actor = Integer(root, "actor");
        const auto& submission = battle.pendingSubmission;
        if (!submission || submission->lease != lease || submission->sequence != sequence
            || submission->actor != actor) return;
        reason = String(root["reason"]);
        settleSubmission = true;
    }
    const auto code = correlated ? std::string_view(reason) : std::string_view(payload);
    bool retry = false;
    if (settleSubmission) {
        retry = HandleRejectedTacticalAutomation(session, code, correlated);
        battle.submitted = false;
        const auto submission = std::exchange(battle.pendingSubmission, std::nullopt);
        if (submission && battle.latest) {
            if (submission->kind == Kind::Item) battle.latest->items.reset();
            if (submission->kind == Kind::Pet) battle.latest->pets.reset();
        }
    }
    battle.feedback = retry ? std::wstring{} : RejectMessage(code);
    if (!battle.latest) world::AppendChatMessage_44B050(session, battle.feedback, 4, 3);
}

network::SendResult SendCommand(network::CgConnection& connection, std::string_view packet)
{
    return connection.SendPacket(packet.data(), static_cast<std::uint32_t>(packet.size()));
}

constexpr wchar_t kLinkConsentFile[] = L"TacticalLinkConsent.txt";

// 文件中两个数字分别表示混队和纯同容器队伍的选择。人物位 1，宠物位 2。
struct LinkConsentMasks {
    int mixed = 0;
    int local = 3;
};

std::optional<LinkConsentMasks> ReadLinkConsent(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::error_code error;
        if (!std::filesystem::exists(path, error) && !error) return LinkConsentMasks{};
        return {};
    }
    // ASCII「混队 同容器」，兼容旧单数字及无换行、LF、CRLF。损坏时不自动授权。
    std::array<char, 6> bytes{};
    file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    std::string_view value(bytes.data(), static_cast<std::size_t>(file.gcount()));
    if (!file.eof() || file.bad()) return {};
    if (value.ends_with("\r\n")) value.remove_suffix(2);
    else if (value.ends_with('\n')) value.remove_suffix(1);
    if (value.empty() || value[0] < '0' || value[0] > '3') return {};
    LinkConsentMasks masks;
    masks.mixed = value[0] - '0';
    if (value.size() == 1) return masks;
    if (value.size() != 3 || value[1] != ' ' || value[2] < '0' || value[2] > '3') return {};
    masks.local = value[2] - '0';
    return masks;
}

const Unit* LinkConsentOwner(session::ClientSession& session)
{
    const auto& battle = session.Tactical();
    if (!battle.latest || !battle.latest->linkEnabled || battle.latest->leftBattle || battle.ending
        || !ConnectedWorld(session)) return nullptr;
    const auto* owner = FindUnit(*battle.latest, battle.latest->owner);
    return owner && !owner->escaped && !owner->mercenary && owner->linkLearned >= 0 ? owner : nullptr;
}

enum class LinkParty { Solo, Local, Mixed };

LinkParty LinkPartyOf(session::ClientSession& session)
{
    const auto& battle = *session.Tactical().latest;
    std::bitset<kBattleSlots> others;
    for (const auto& unit : battle.units) {
        if (!unit.enemy && !unit.escaped && unit.id == unit.owner && unit.id != battle.owner)
            others.set(unit.id);
    }
    if (others.none()) return LinkParty::Solo;
    // 现服授权对全队生效。必须逐一确认所有真人队友，不能只看是否开启集中操作。
    const auto self = GetControlIdentity(session);
    if (!self || self->serverInstance.front() == '\0') return LinkParty::Mixed;
    for (auto& page : cg::session::GetClientHost().Sessions()) {
        if (!page.initialized || &page.session == &session) continue;
        const auto peer = GetControlIdentity(page.session);
        if (!peer || peer->serverInstance != self->serverInstance || peer->lease != self->lease
            || peer->owner / (kBattleSlots / 2) != self->owner / (kBattleSlots / 2)) continue;
        if (!others.test(peer->owner)) return LinkParty::Mixed;
        others.reset(peer->owner);
    }
    return others.none() ? LinkParty::Local : LinkParty::Mixed;
}

void SendLinkConsent(session::ClientSession& session, int current, int target, bool local, bool saveFailed)
{
    const auto id = session.Connection().Id();
    const auto binding = session.TacticalProtocol().bindingEpoch;
    const auto lease = session.Tactical().latest->lease;
    auto& consent = session.TacticalProtocol().linkConsent;
    const int previous = consent.localParty == local && consent.target >= 0 ? consent.target : current;
    consent = {target, local, 0};
    const bool queued = SendCommand(session.Connection(),
        std::format("TcSync {},L,{} \n", lease, target)) == network::SendResult::Queued;
    // 发送钩子可能切换连接。不得在下一场或别的角色上写回结果。
    if (session.Connection().Id() != id || session.TacticalProtocol().bindingEpoch != binding
        || !session.Tactical().latest || session.Tactical().latest->lease != lease
        || consent.target != target || consent.localParty != local) return;
    if (!queued) {
        consent.target = previous;
        world::AppendChatMessage_44B050(session, L"本场连携授权未能发送，请核对授权开关。", 4, 3);
    }
    if (saveFailed)
        world::AppendChatMessage_44B050(session, L"连携授权偏好保存失败，下场战斗可能沿用旧设置。", 4, 3);
}

void RestoreLinkConsent(session::ClientSession& session)
{
    const auto* owner = LinkConsentOwner(session);
    if (!owner) return;
    const auto party = LinkPartyOf(session);
    if (party == LinkParty::Solo) return;
    const bool local = party == LinkParty::Local;
    auto& consent = session.TacticalProtocol().linkConsent;
    if (consent.target >= 0 && consent.localParty == local) return;
    if (!local && consent.target < 0) {
        // 多个分页会分帧收到开场。先等同容器角色到齐，不要提前套用混队设置。
        const auto now = platform::ReadTickCount64();
        if (!consent.waitUntil) consent.waitUntil = now + 1500;
        if (now < consent.waitUntil) return;
    }
    const auto path = PreferencePath(session, kLinkConsentFile);
    if (path.empty()) return;
    const auto masks = ReadLinkConsent(path).value_or(LinkConsentMasks{0, 0});
    const int target = local ? masks.local : masks.mixed;
    // 类型变化时还要覆盖可能在途的旧请求，即使当前快照暂时与目标一致。
    if (target == owner->linkConsent && (consent.target < 0 || target == consent.target))
        consent = {target, local, 0};
    else SendLinkConsent(session, owner->linkConsent, target, local, false);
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
    auto& deferred = session.TacticalProtocol().deferredOpening;
    // 尚未展示就结束的战斗也要回 eL，但没有需要播放的战斗尾帧。
    battle.ending = battle.ending || battle.latest.has_value();
    battle.closedLease = battle.latest ? battle.latest->lease : deferred.lease;
    deferred = {};
    battle.latest.reset();
    battle.pendingBagPage.reset();
    battle.submitted = false;
    battle.pendingSubmission.reset();
    battle.confirmedActions = {};
    battle.inputReady.reset();
    battle.feedback.clear();
    auto& state = session.TacticalProtocol();
    state.parts = {};
    state.linkConsent = {};
    state.acknowledgeExit = acknowledge;
    // 结算可能改变关系。作废战中的在途响应，回图后复用原属性请求重新确认。
    state.statusResistances.petRelations = {};
    state.statusResistances.petReserve = {};
    state.statusResistances.pendingReserveSlot = -1;
    InvalidateStatusResistances(session);
}

void AcceptStateText(session::ClientSession& session, const std::string& text, std::uint64_t partLease = 0)
{
    const auto received = platform::ReadTickCount64();
    const auto& prior = session.Tactical().latest;
    auto snapshot = ReadSnapshot(text, prior ? &*prior : nullptr, session.TacticalProtocol().capability);
    if (snapshot.action && (!prior || snapshot.revision > prior->revision))
        RecordActionLatency("state-parsed",snapshot.lease,snapshot.sequence,snapshot.revision,snapshot.action->unit,
            static_cast<std::int64_t>(platform::ReadTickCount64()-received));
    Require(partLease == 0 || snapshot.lease == partLease);
    if (session.TacticalProtocol().capability < kFullArcaneCapability) {
        const auto requiresFullArcane = [](const auto& effect) { return effect.tech >= 96008 && effect.tech <= 96127; };
        Require(!snapshot.action || !requiresFullArcane(*snapshot.action));
        Require(std::ranges::none_of(snapshot.casts, requiresFullArcane));
        for (const auto& unit : snapshot.units) {
            Require(std::ranges::none_of(unit.skills, requiresFullArcane));
        }
        if (snapshot.preview) {
            Require(std::ranges::none_of(snapshot.preview->skills, requiresFullArcane));
        }
    }
    if (session.TacticalProtocol().capability < kNativeMenuCapability) {
        Require(!snapshot.action || snapshot.action->kind != Kind::Transform);
        for (const auto& unit : snapshot.units) {
            Require(unit.transformMode < 0 && !unit.transformed);
            Require(std::ranges::none_of(unit.skills, [](const Skill& skill) { return skill.skillSlot >= 0; }));
        }
    }
    if (session.TacticalProtocol().capability < 30) {
        const auto requiresCapability30 = [](const auto& effect) {
            return RequiresTacticalCapability30(effect.tech);
        };
        Require(!snapshot.action || !requiresCapability30(*snapshot.action));
        Require(std::ranges::none_of(snapshot.casts, requiresCapability30));
        for (const auto& unit : snapshot.units) {
            Require(std::ranges::none_of(unit.skills, requiresCapability30));
        }
        if (snapshot.preview) Require(std::ranges::none_of(snapshot.preview->skills, requiresCapability30));
    }
    if (session.TacticalProtocol().capability < 29) {
        const auto remaining = [](const auto& effect) {
            return IsResourceAttack(effect.command) || effect.command == kCopyCommand;
        };
        Require(!snapshot.action || !remaining(*snapshot.action));
        Require(std::ranges::none_of(snapshot.casts, remaining));
        for (const auto& unit : snapshot.units) {
            Require(!unit.copied && std::ranges::none_of(unit.skills, remaining));
        }
        if (snapshot.preview) Require(std::ranges::none_of(snapshot.preview->skills, [](const Prediction& prediction) {
            return IsResourceAttackTech(prediction.tech) || IsCopyTech(prediction.tech);
        }));
    }
    if (session.TacticalProtocol().capability < 28) {
        Require(!snapshot.action || snapshot.action->command != kStealCommand);
        Require(std::ranges::none_of(snapshot.casts, [](const Cast& cast) { return cast.command == kStealCommand; }));
        for (const auto& unit : snapshot.units) {
            Require(std::ranges::none_of(unit.skills, [](const Skill& skill) { return skill.command == kStealCommand; }));
        }
    }
    if (session.TacticalProtocol().capability < 27) {
        Require(!snapshot.action || snapshot.action->command != kTauntCommand);
        Require(std::ranges::none_of(snapshot.casts, [](const Cast& cast) { return cast.command == kTauntCommand; }));
        for (const auto& unit : snapshot.units) {
            Require(unit.taunt == 0 && std::ranges::none_of(unit.skills,
                [](const Skill& skill) { return skill.command == kTauntCommand; }));
        }
    }
    if (session.TacticalProtocol().capability < 25) {
        Require(!snapshot.action || !IsAttributeDance(snapshot.action->command));
        Require(std::ranges::none_of(snapshot.casts, [](const Cast& cast) { return IsAttributeDance(cast.command); }));
        for (const auto& unit : snapshot.units) {
            Require(unit.attributeDance == 0 && std::ranges::none_of(unit.skills,
                [](const Skill& skill) { return IsAttributeDance(skill.command); }));
        }
    }
    if (session.TacticalProtocol().capability < 24) {
        Require(!snapshot.action || snapshot.action->command != kDanceCommand);
        Require(std::ranges::none_of(snapshot.casts, [](const Cast& cast) { return cast.command == kDanceCommand; }));
        for (const auto& unit : snapshot.units) {
            Require(std::ranges::none_of(unit.skills, [](const Skill& skill) { return IsDanceTech(skill.tech); }));
        }
    }
    if (session.TacticalProtocol().capability < 23) {
        Require(!snapshot.action || snapshot.action->command != kSelfDestructCommand);
        Require(std::ranges::none_of(snapshot.casts, [](const Cast& cast) { return cast.command == kSelfDestructCommand; }));
        for (const auto& unit : snapshot.units) {
            Require(std::ranges::find(unit.skills, kSelfDestructTech, &Skill::tech) == unit.skills.end());
        }
    }
    if (session.TacticalProtocol().capability < 22) {
        Require(!snapshot.action || snapshot.action->command != kSacrificeCommand);
        Require(std::ranges::none_of(snapshot.casts, [](const Cast& cast) { return cast.command == kSacrificeCommand; }));
        for (const auto& unit : snapshot.units) {
            Require(std::ranges::find(unit.skills, kSacrificeTech, &Skill::tech) == unit.skills.end());
        }
    }
    if (snapshot.leftBattle || ConnectedWorld(session)) AcceptSnapshot(session, std::move(snapshot));
}

void ReceiveStatePart(network::CgConnection& connection, std::string_view slice)
{
    auto& session = connection.Owner();
    auto& parts = session.TacticalProtocol().parts;
    std::array<std::string_view, 3> fields;
    for (auto& field : fields) {
        const auto split = slice.find('|');
        if (split == slice.npos) {
            parts = {};
            return;
        }
        field = slice.substr(0, split);
        slice.remove_prefix(split + 1);
    }
    std::uint64_t lease = 0;
    std::size_t index = 0, count = 0;
    const auto& battle = session.Tactical();
    if (!ParseDecimal(fields[0], lease) || lease <= battle.closedLease ||
        (battle.latest && battle.latest->lease != lease) ||
        !ParseDecimal(fields[1], index) || !ParseDecimal(fields[2], count) ||
        count > kMaxStateParts || index >= count || slice.empty() || slice.size() > kMaxStatePartBytes) {
        parts = {};
        return;
    }
    const auto id = connection.Id();
    if (index == 0) {
        RecordActionLatency("parts-begin",lease,0,0,-1,static_cast<std::int64_t>(count));
        parts = {id, lease, 0, count, {}};
    }
    if (id != parts.connection || lease != parts.lease || count != parts.count ||
        index != parts.next || slice.size() > kMaxStateBytes - parts.text.size()) {
        parts = {};
        return;
    }
    parts.text.append(slice);
    if (++parts.next == count) {
        auto complete = std::exchange(parts, {});
        AcceptStateText(session, complete.text, lease);
    }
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

void ReceivePetBond(session::ClientSession& session, int slot, std::wstring_view relation)
{
    auto& stats = session.TacticalProtocol().statusResistances;
    std::wstring_view name;
    // 私有战斗槽按实际主人匹配，不能拿佣兵的同号宠物或世界默认出战宠替代。
    if (const auto& snapshot = session.Tactical().latest; snapshot && !snapshot->leftBattle) {
        if (const auto* pet = FindOwnedBattlePet(*snapshot, snapshot->owner, slot, false)) name = pet->name;
    }
    // 结算会先发原槽完整主属性，关系快照此时可能已清。不能依据经过排序的界面行号猜名字。
    const auto& pets = session.WorldScene().petRecords;
    if (name.empty() && pets && stats.petNameConfirmed[slot]) {
        const auto& pet = (*pets)[slot];
        if (pet.used == 1) name = pet.name6BD.empty() ? pet.name6AC : pet.name6BD;
    }
    const auto message = name.empty() || name.find_first_of(L"\r\n") != name.npos
        ? std::format(L"第 {} 栏宠物与你的关系变为{}。", slot + 1, relation)
        : std::format(L"「{}」与你的关系变为{}。", name, relation);
    // 通知仅用于提示。作废旧查询，槽位状态以新的本人 TcRes 为准。
    stats.petRelations[slot] = {};
    stats.petBondRefreshPending = true;
    InvalidateStatusResistances(session);
    world::AppendChatMessage_44B050(session, message, 4, 3);
    (void)RequestStatusResistances(session);
}

Roster ReadRoster(const std::string& payload)
{
    Require(JsonSyntax(payload).CompleteObject());
    const auto root = YAML::Load(payload);
    Require(root.IsMap());
    Roster roster;
    roster.token = Decimal<std::uint64_t>(root["token"], true);
    Require(roster.token != 0);
    roster.leader = Boolean(root, "leader");
    std::bitset<5> members;
    bool local = false;
    for (const auto& row : Sequence(root, "members", 5)) {
        Require(row.IsMap());
        auto& member = roster.members.emplace_back();
        member.id = InRange(Integer(row, "id"), 0, 4);
        Require(!members.test(member.id));
        members.set(member.id);
        member.name = text::FromUtf8Wide(String(row["name"]));
        member.mine = Boolean(row, "mine");
        if (row["linkLearned"]) {
            member.linkLearned = InRange(Integer(row, "linkLearned"), 0, 4);
            member.linkRank = InRange(Integer(row, "linkRank"), 0, 7);
            Require(member.mine && member.linkLearned != 1);
        }
        member.mercenary = Boolean(row, "merc");
        member.active = Boolean(row, "active");
        member.capacity = InRange(Integer(row, "capacity"), 0, 5);
        member.quota = InRange(Integer(row, "quota"), 0, member.capacity);
        member.training = InRange(Integer(row, "petTraining", -1), -1, 255);
        member.next = InRange(Integer(row, "petNext", 0), 0, 255);
        member.missing = InRange(Integer(row, "missing", 0), 0, 5);
        Require(member.active || (member.mercenary && member.quota == 0));
        if (member.mine && !member.mercenary) {
            Require(!local);
            local = true;
            roster.selected = static_cast<int>(roster.members.size()) - 1;
        }
        std::bitset<5> slots, ranks;
        for (const auto& entry : Sequence(row, "pets", member.mine ? 5 : 0)) {
            Require(entry.IsMap());
            auto& pet = member.pets.emplace_back();
            pet.slot = InRange(Integer(entry, "slot"), 0, 4);
            Require(!slots.test(pet.slot));
            slots.set(pet.slot);
            pet.name = text::FromUtf8Wide(String(entry["name"]));
            pet.ready = Boolean(entry, "ready");
            pet.reserve = Boolean(entry, "reserve");
            pet.rank = InRange(Integer(entry, "rank"), 0, 5);
            if (entry["linkLearned"]) {
                pet.linkLearned = InRange(Integer(entry, "linkLearned"), 0, 4);
                pet.linkRank = InRange(Integer(entry, "linkRank"), 0, 7);
                Require(pet.linkLearned != 1 && member.mine);
            }
            if (pet.rank > 0) {
                Require(!ranks.test(pet.rank - 1));
                ranks.set(pet.rank - 1);
            }
        }
        Require(ranks.to_ulong() == (1ul << ranks.count()) - 1);
    }
    Require(local);
    return roster;
}

Snapshot ReadFieldTactics(const std::string& payload)
{
    Require(JsonSyntax(payload).CompleteObject());
    const auto root = YAML::Load(payload);
    Snapshot snapshot;
    snapshot.owner = 0;
    snapshot.multiPet = Boolean(root, "multiPet");
    std::bitset<10> ids;
    for (const auto& row : Sequence(root, "units", ids.size())) {
        Require(row.IsMap());
        auto& unit = snapshot.units.emplace_back();
        unit.id = InRange(Integer(row, "id"), 0, static_cast<int>(ids.size()) - 1);
        Require(!ids.test(unit.id));
        ids.set(unit.id);
        unit.owner = snapshot.owner;
        unit.name = text::FromUtf8Wide(String(row["name"]));
        unit.graphic = Integer(row, "graphic", 0);
        Require(unit.graphic >= 0);
        unit.maxHp = std::max(0, Integer(row, "maxHp", 0));
        unit.maxMp = std::max(0, Integer(row, "maxMp", 0));
        unit.hp = std::clamp(Integer(row, "hp", 0), 0, unit.maxHp);
        unit.mp = std::clamp(Integer(row, "mp", 0), 0, unit.maxMp);
        unit.level = InRange(Integer(row, "level", 0), 0, 999);
        unit.hasInterrupt = Boolean(row, "hasInterrupt");
        if (unit.id >= 5) {
            unit.master = InRange(Integer(row, "master"), 0, 4);
            unit.petSlot = InRange(Integer(row, "petSlot"), 0, 4);
            if (snapshot.multiPet) {
                unit.petTag = String(row["petTag"]);
                Require(ValidPetTag(unit.petTag));
            }
        } else if (unit.id != snapshot.owner) {
            unit.mercenary = true;
            unit.mercenarySlot = InRange(Integer(row, "mercenarySlot"), 1, 4);
            unit.mercenaryJob = Integer(row, "mercenaryJob", -1);
            if (row["mercenaryTacticsId"]) {
                unit.mercenaryTacticsId = Decimal<std::uint64_t>(row["mercenaryTacticsId"]);
                Require(unit.mercenaryTacticsId != 0);
            }
        }
        unit.tacticsSkills = ReadTacticsSkills(row["skills"]);
    }
    Require(ids.test(snapshot.owner));
    for (const auto& unit : snapshot.units)
        if (unit.id >= 5) Require(ids.test(static_cast<std::size_t>(unit.master)));
    return snapshot;
}

void AcceptFieldTactics(ProtocolState& state, const std::string& payload)
{
    state.fieldTacticsPending = false;
    state.fieldTacticsParts = {};
    state.fieldTactics.reset();
    ++state.fieldTacticsRevision;
    if (payload == "ERR") return;
    auto snapshot = ReadFieldTactics(payload);
    snapshot.revision = state.fieldTacticsRevision;
    state.fieldTactics = std::move(snapshot);
}

void ReceiveFieldTacticsPart(network::CgConnection& connection, ProtocolState& state, std::string_view slice)
{
    auto& parts = state.fieldTacticsParts;
    std::array<std::string_view, 3> fields;
    for (auto& field : fields) {
        const auto delimiter = slice.find('|');
        if (delimiter == slice.npos) { parts = {}; return; }
        field = slice.substr(0, delimiter);
        slice.remove_prefix(delimiter + 1);
    }
    std::size_t index = 0, count = 0;
    if (fields[0] != "1" || !ParseDecimal(fields[1], index) || !ParseDecimal(fields[2], count) ||
        count > kMaxStateParts || index >= count || slice.empty() || slice.size() > kMaxStatePartBytes) {
        parts = {};
        return;
    }
    const auto id = connection.Id();
    if (index == 0) parts = {id, 1, 0, count, {}};
    if (parts.connection != id || parts.count != count || parts.next != index ||
        slice.size() > kMaxStateBytes - parts.text.size()) {
        parts = {};
        return;
    }
    parts.text.append(slice);
    if (++parts.next == count) {
        auto complete = std::exchange(parts, {});
        AcceptFieldTactics(state, complete.text);
    }
}

std::string_view ProtocolHeader(std::string_view line) noexcept
{
    const auto header = line.substr(0, line.find_first_of(std::string_view(" \r\n\0", 4)));
    if (header == "TcState" || header == "TcStatePart" || header == "TcReject" || header == "TcEnd"
        || header == "TcPassive" || header == "TcRes" || header == "TcReserve" || header == "TcBond"
        || header == "TcRosterV" || header == "TcRoster" || header == "TcRosterSet" || header == "TcRosterCompat" || header == "TcRosterShort"
        || header == "TcNpcV" || header == "TcNpcL" || header == "TcMercV" || header == "TcTactics" || header == "TcTacticsPart"
        || header == "ArWear" || header == "ArState" || header == "ArStatePart") return header;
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
    auto& state = session.TacticalProtocol();
    if (header == "TcTactics" || header == "TcTacticsPart") {
        if (!state.fieldTacticsPending || !ReadyWorld(session) || battle.Active() ||
            line.size() <= separator + 3 || line[separator] != ' ' || !line.ends_with(" \n")) return true;
        const auto token = line.substr(separator + 1, line.size() - separator - 3);
        const auto limit = header == "TcTacticsPart" ? kMaxStatePartTokenBytes : kMaxStateBytes * 2;
        if (token.size() > limit || !ValidToken(token, true)) return true;
        try {
            const auto text = connection.UnescapeText(std::string(token).c_str());
            if (header == "TcTacticsPart") ReceiveFieldTacticsPart(connection, state, text);
            else AcceptFieldTactics(state, text);
        } catch (const InvalidSnapshot&) {
        } catch (const YAML::Exception&) {
        } catch (const std::system_error&) {
        }
        return true;
    }
    if (header == "TcMercV") return true; // The server gates the catalogue payload on this probe.
    if (header == "TcNpcV" || header == "TcNpcL") {
        if (!ConnectedWorld(session) || !WorldSession(session) || !state.npcDialogueProbeSent
            || line.size() <= separator + 3 || line.size() > 8192 || line[separator] != ' '
            || !line.ends_with(" \n")) return true;
        const auto payload = line.substr(separator + 1, line.size() - separator - 3);
        if (!ValidToken(payload, true)) return true;
        if (header == "TcNpcV") {
            state.npcDialogueAvailable = payload == "1";
        } else if (state.npcDialogueAvailable) {
            ui::ReceiveGamepadNpcChoices(session, payload);
        }
        return true;
    }
    if (header == "TcPassive") {
        if (!WorldSession(session) || session.WorldScene().logoutToTownPending != 0) return true;
        using Recovery = ProtocolState::Recovery;
        constexpr std::uint64_t waitMs = 8000;
        auto& visual = state.recoveryVisuals;
        const auto until = platform::ReadTickCount64() + waitMs;
        if ((line == "TcPassive hp\n" || line == "TcPassive both\n") && visual.playing != Recovery::Hp) {
            visual.hpUntil = until;
        }
        if ((line == "TcPassive mp\n" || line == "TcPassive both\n") && visual.playing != Recovery::Mp) {
            visual.mpUntil = until;
        }
        return true;
    }
    if (header == "TcRosterShort") {
        if (WorldSession(session) && state.rosterAvailable && line == "TcRosterShort 1 \n") {
            state.roster.reset();
            world::AppendChatMessage_44B050(session, L"部分首发宠物已不在身边或无法出战，本场已留空。战后可在「战棋编队」调整。", 4, 3);
        }
        return true;
    }
    if (header == "TcRosterCompat") {
        if (WorldSession(session) && state.rosterAvailable && line == "TcRosterCompat 1 \n") {
            state.roster.reset();
            world::AppendChatMessage_44B050(session, L"队伍中有成员使用旧版客户端，本场每人最多出战一只宠物。", 4, 3);
        }
        return true;
    }
    if (header == "TcRosterV") {
        if (ConnectedWorld(session) && state.npcDialogueProbeSent && line == "TcRosterV 1 \n")
            state.rosterAvailable = true;
        return true;
    }
    if (header == "TcRosterSet") {
        if (!state.rosterSaving || !ConnectedWorld(session) ||
            (line != "TcRosterSet OK \n" && line != "TcRosterSet ERR \n")) return true;
        state.rosterSaving = false;
        const bool ok = line == "TcRosterSet OK \n";
        if (state.trainingMember >= 0) {
            if (!ok) world::AppendChatMessage_44B050(session, L"连携学习未完成，请核对职阶和当前编队。", 4, 3);
            // 学习由服务器紧随结果主动回传整张编队表，不能再次提交草稿。
            state.rosterLoading = true;
            state.roster.reset();
        } else {
            world::AppendChatMessage_44B050(session, ok ? L"战棋编队已保存。" : L"编队有变化或名额不符，正在刷新。", 4, 3);
            (void)RequestRoster(session);
        }
        return true;
    }
    if (header == "TcRoster") {
        if ((!state.rosterLoading && !(state.rosterSaving && state.trainingMember >= 0)) || !ConnectedWorld(session)) return true;
        const int trained = state.trainingMember;
        state.trainingMember = -1;
        state.rosterLoading = state.rosterSaving = false;
        state.roster.reset();
        if (battle.Active()) return true;
        try {
            Require(line.size() > separator + 3 && line.size() <= 16384 && line[separator] == ' ' && line.ends_with(" \n"));
            const auto token = line.substr(separator + 1, line.size() - separator - 3);
            Require(token != "ERR" && ValidToken(token, true));
            state.roster = ReadRoster(connection.UnescapeText(std::string(token).c_str()));
            if (trained >= 0) {
                auto& roster = *state.roster;
                const auto it = std::ranges::find(roster.members, trained, &RosterMember::id);
                if (it != roster.members.end() && it->mine && (it->linkLearned >= 0
                    || std::ranges::any_of(it->pets, [](const auto& pet) { return pet.linkLearned >= 0; }))) {
                    roster.selected = static_cast<int>(it - roster.members.begin());
                    roster.trainingView = true;
                }
            }
            return true;
        } catch (const InvalidSnapshot&) {
        } catch (const YAML::Exception&) {
        } catch (const std::system_error&) {
        }
        world::AppendChatMessage_44B050(session, L"当前暂不可编队或队伍已变化，请刷新。", 4, 3);
        return true;
    }
    if (header == "TcBond") {
        // TcCap 59 与其余独立能力同批发送。合法单串只含一位槽号、竖线和 ASCII 档名，NR 转义后不变。
        if (!ConnectedWorld(session) || !state.npcDialogueProbeSent || line.size() < separator + 6 ||
            line[separator] != ' ' || !line.ends_with(" \n")) return true;
        const auto token = line.substr(separator + 1, line.size() - separator - 3);
        if (token[0] < '0' || token[0] > '4' || token[1] != '|') return true;
        const auto relation = PetRelationName(token.substr(2));
        if (!relation.empty()) ReceivePetBond(session, token[0] - '0', relation);
        return true;
    }
    if (header == "TcReserve") {
        if (!ConnectedWorld(session) || state.statusResistances.pendingReserveSlot < 0 ||
            (line != "TcReserve OK \n" && line != "TcReserve ERR \n")) return true;
        // 回执不含宠物身份，不能据此改变任何勾选。只采纳新一轮私有状态。
        InvalidateStatusResistances(session);
        if (line == "TcReserve ERR \n")
            world::AppendChatMessage_44B050(session, L"战棋候补未能更新，正在重新读取宠物状态。", 4, 3);
        (void)RequestStatusResistances(session);
        return true;
    }
    if(header=="TcRes") {
        auto& resistances=state.statusResistances;
        if(!WorldSession(session) || !ConnectedWorld(session) || state.capability<kUnifiedAilmentCapability ||
            separator==line.size() || line[separator]!=' ' || !line.ends_with(" \n") || line.size()>4096)return true;
        line.remove_suffix(2);
        const auto token=line.substr(separator+1);
        if(!ValidToken(token,true))return true;
        try {
            const auto payload=connection.UnescapeText(std::string(token).c_str());
            Require(JsonSyntax(payload).CompleteObject());
            const auto root=YAML::Load(payload);
            Require(root.IsMap() && Integer(root,"schema")==1);
            const auto request=Decimal<std::uint64_t>(root["request"],true);
            if(!resistances.pending || request!=resistances.request)return true;
            const auto values=root["values"];
            Require(values.IsSequence() && values.size()==resistances.subjects.size());
            std::array<std::optional<AilmentResistances>,6> subjects;
            std::array<bool,6> instantDeathKnown{};
            std::array<bool,6> attributeDownKnown{};
            std::array<std::optional<CombatAttributes>,6> attributes;
            std::array<std::optional<CombatDistances>,6> distances;
            for(std::size_t subject=0;subject<subjects.size();++subject) {
                if(values[subject].IsNull())continue;
                Require(values[subject].IsSequence() &&
                    (values[subject].size()>=kAilmentResistanceCount && values[subject].size()<=kStatusResistanceCount));
                instantDeathKnown[subject]=values[subject].size()>kInstantDeathResistance;
                attributeDownKnown[subject]=values[subject].size()>kAttributeDownResistance;
                auto& current=subjects[subject].emplace();
                for(std::size_t index=0;index<values[subject].size();++index)
                    current[index]=InRange(Decimal<int>(values[subject][index]),0,100);
            }
            Require(subjects[0].has_value());
            const int attributeRules=InRange(Integer(root,"attributeRules",0),0,1);
            if(const auto entries=root["attributes"]) {
                Require(entries.IsSequence() && entries.size()==attributes.size());
                for(std::size_t subject=0;subject<attributes.size();++subject) {
                    if(entries[subject].IsNull())continue;
                    Require(attributeRules==1 && subjects[subject].has_value() && entries[subject].IsMap());
                    attributes[subject]=CombatAttributes{
                        InRange(Integer(entries[subject],"magicAttack"),0,(std::numeric_limits<int>::max)()),
                        InRange(Integer(entries[subject],"magicDefense"),0,(std::numeric_limits<int>::max)())};
                }
            }
            if(const auto entries=root["distances"]) {
                Require(entries.IsSequence() && entries.size()==distances.size());
                for(std::size_t subject=0;subject<distances.size();++subject) {
                    const auto row=entries[subject];
                    if(!subjects[subject]) {Require(row.IsNull());continue;}
                    Require(row.IsSequence() && row.size()==2);
                    distances[subject]=CombatDistances{
                        InRange(Decimal<int>(row[0]),0,kBoardWidth-1),
                        InRange(Decimal<int>(row[1]),1,kBoardWidth-1)};
                }
            }
            std::array<int,5> petTraits{};
            if(const auto entries=root["petTraits"]) {
                Require(entries.IsSequence() && entries.size()==petTraits.size());
                for(std::size_t slot=0;slot<petTraits.size();++slot) {
                    petTraits[slot]=InRange(Decimal<int>(entries[slot]),0,(std::numeric_limits<int>::max)());
                    Require(subjects[slot+1] || petTraits[slot]==0);
                }
            }
            const auto petRelations=ReadPetRelations(root["petRelations"],subjects);
            const auto petReserve=ReadPetReserve(root["petReserve"],subjects);
            resistances.profession=ReadProfessionGuide(root["profession"]);
            resistances.petTraits=petTraits;
            resistances.petRelations=petRelations;
            resistances.petBondRefreshPending=false;
            resistances.petReserve=petReserve;
            resistances.pendingReserveSlot=-1;
            resistances.subjects=std::move(subjects);
            resistances.instantDeathKnown=instantDeathKnown;
            resistances.attributeDownKnown=attributeDownKnown;
            resistances.attributes=std::move(attributes);
            resistances.distances=std::move(distances);
            resistances.pending=false;
            resistances.enabled=true;
        } catch(const InvalidSnapshot&) {
        } catch(const YAML::Exception&) {
        } catch(const std::system_error&) {
        }
        return true;
    }
    if(header=="ArWear") {
        // 磨损可在战斗内发生。独立包不占用 ArState 分片缓存，也不作为装卸或工房的回执。
        if(!WorldSession(session) || !ConnectedWorld(session) || state.capability<kArcaneWearCapability ||
            separator==line.size() || line[separator]!=' ' || !line.ends_with(" \n") || line.size()>4096)return true;
        line.remove_suffix(2);
        const auto token=line.substr(separator+1);
        if(ValidToken(token,true)) {
            const auto payload=connection.UnescapeText(std::string(token).c_str());
            arcane::AcceptWear(session,JsonSyntax(payload).CompleteObject()?std::string_view(payload):std::string_view{});
        } else arcane::AcceptWear(session,{});
        return true;
    }
    if(header=="ArState"||header=="ArStatePart") {
        auto& parts=state.arcaneParts;
        if(!WorldSession(session)||!ConnectedWorld(session)||state.capability<kArcaneCapability||
            separator==line.size()||line[separator]!=' '||!line.ends_with(" \n")){parts={};return true;}
        line.remove_suffix(2);const auto token=line.substr(separator+1);
        if(token.size()>kMaxStateBytes*2||!ValidToken(token,true)){parts={};return true;}
        const auto text=connection.UnescapeText(std::string(token).c_str());
        const auto accept=[&](std::string_view payload){if(JsonSyntax(payload).CompleteObject())arcane::AcceptState(session,payload);};
        if(header=="ArState"){parts={};accept(text);return true;}
        std::string_view slice(text);std::array<std::string_view,3> fields;
        for(auto& field:fields){const auto split=slice.find('|');if(split==slice.npos){parts={};return true;}field=slice.substr(0,split);slice.remove_prefix(split+1);}
        std::uint64_t lease=0;std::size_t index=0,count=0;
        if(!ParseDecimal(fields[0],lease)||!lease||!ParseDecimal(fields[1],index)||!ParseDecimal(fields[2],count)||
            count>kMaxStateParts||index>=count||slice.empty()||slice.size()>kMaxStatePartBytes){parts={};return true;}
        const auto id=connection.Id();if(index==0)parts={id,lease,0,count,{}};
        if(parts.connection!=id||parts.lease!=lease||parts.count!=count||parts.next!=index||slice.size()>kMaxStateBytes-parts.text.size()){parts={};return true;}
        parts.text.append(slice);if(++parts.next==count){auto complete=std::exchange(parts,{});accept(complete.text);}return true;
    }
    const bool part = header == "TcStatePart";
    if (header == "TcState" || header == "TcEnd") state.parts = {};
    const bool mayCloseCurrentBattle = header == "TcState" && battle.latest.has_value();
    if (!WorldSession(session) || (!part && header != "TcEnd" && !mayCloseCurrentBattle && !ConnectedWorld(session))
        || state.capability < (part ? 3 : 2)
        || separator == line.size() || line[separator] != ' ' || !line.ends_with(" \n")) {
        if (part) state.parts = {};
        return true;
    }
    line.remove_suffix(2);
    const auto token = line.size() > separator ? line.substr(separator + 1) : std::string_view {};
    if ((part && token.size() > kMaxStatePartTokenBytes) || !ValidToken(token, header != "TcReject")) {
        if (part) state.parts = {};
        return true;
    }
    try {
        const std::string encoded(token);
        const auto text = connection.UnescapeText(encoded.c_str());
        if (header == "TcState") {
            AcceptStateText(session, text);
        } else if (part) {
            ReceiveStatePart(connection, text);
        } else if (header == "TcEnd") {
            std::uint64_t lease = 0;
            if (ParseDecimal(text, lease) && lease != 0 &&
                (battle.latest ? battle.latest->lease == lease :
                    state.deferredOpening.connection == connection.Id() && state.deferredOpening.lease == lease)) {
                EndLease(session, true);
                AcknowledgeExit(session);
            }
        } else if (!battle.ending && !session.TacticalProtocol().acknowledgeExit) {
            ReceiveRejection(session, text);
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
    if (session.WorldScene().logoutToTownPending != 0) {
        session.TacticalProtocol().parts = {};
        session.TacticalProtocol().recoveryVisuals = {};
        auto& battle = session.Tactical();
        if (battle.latest || session.TacticalProtocol().deferredOpening.lease) EndLease(session, false);
        if (battle.ending || battle.view || !battle.frames.empty() || battle.controls)
            FinishPresentation(session);
    }
}

bool TacticalRoleReady(session::ClientSession& session) noexcept
{
    auto& connection = session.Connection();
    return connection.Active() && connection.Id() != 0 && connection.DisconnectState() == 0
        && ReadyWorld(session) && session.TacticalProtocol().capability >= 2;
}

bool AcknowledgeInputReady(session::ClientSession& presentation)
{
    const auto control = ResolveControl(presentation);
    if (!control.commandSession || !control.synchronized) return false;
    auto& session = *control.commandSession;
    auto& battle = session.Tactical();
    if (!battle.latest) return false;
    if (!battle.latest->inputPending) return true;
    if (session.TacticalProtocol().capability < kPresentationClockCapability
        || !TacticalRoleReady(session) || !CommandFrameReady(presentation)) return false;
    const auto& snapshot = *battle.latest;
    const BattleSession::ReadyInput identity{snapshot.lease, snapshot.sequence, snapshot.wave,
        snapshot.revision, snapshot.active};
    if (battle.inputReady == identity) return true;
    const auto packet = std::format("TcReady {}|{}|{}|{}|{} \n", identity.lease, identity.sequence,
        identity.actor, identity.wave, identity.revision);
    auto& connection = session.Connection();
    const auto id = connection.Id();
    const auto binding = session.TacticalProtocol().bindingEpoch;
    if (SendCommand(connection, packet) != network::SendResult::Queued || connection.Id() != id
        || session.TacticalProtocol().bindingEpoch != binding || !battle.latest
        || battle.latest->lease != identity.lease || battle.latest->wave != identity.wave
        || battle.latest->sequence != identity.sequence || battle.latest->revision != identity.revision
        || battle.latest->active != identity.actor) return false;
    battle.inputReady = identity;
    return true;
}

bool SubmitAction(session::ClientSession& presentation, Kind kind, int target, int tech, std::uint64_t key,
    const std::vector<int>& linkMembers)
{
    const auto control = ResolveControl(presentation);
    if (!control.commandSession || !control.synchronized
        || (control.centralized && !CommandFrameReady(presentation))) return false;
    auto& session = *control.commandSession;
    auto& battle = session.Tactical();
    const auto& snapshot = battle.latest;
    if (!snapshot || battle.submitted || !TacticalRoleReady(session)) return false;
    const auto active = FindUnit(*snapshot, snapshot->active);
    if (!active || active->enemy || active->hp <= 0 || active->owner != snapshot->owner) return false;

    const bool dualForm = kind == Kind::Skill && tech == kDualFormTech;
    const bool option=key==86 && snapshot->traitChoices.empty() && PetTraitOption(active->petTrait,kind,tech);
    const bool firingCell = kind == Kind::Skill && snapshot->sixSeatRules && IsMobileVolleyTech(tech)
        && key > 0 && key <= kBoardCells && std::ranges::any_of(active->skills, [tech](const Skill& skill) {
            return skill.tech == tech && skill.shotsMin > 0;
        });
    const bool craftStep = kind == Kind::Skill && snapshot->newCrafts && HasCraftStep(tech) && key && key <= kBoardCells;
    const bool usesKey = kind == Kind::Item || kind == Kind::Pet || dualForm || option || firingCell || craftStep;
    if (!snapshot->traitChoices.empty() && (tech != 0 || key != 0
        || !ValidPetTraitChoice(*snapshot, *active, kind, target))) return false;
    if ((kind != Kind::Link && !linkMembers.empty()) || usesKey != (key != 0)) return false;
    if (dualForm && (key > 2 || static_cast<int>(key) == active->dualForm)) return false;
    switch (kind) {
    case Kind::Link: {
        if (linkMembers.size() < 2 || linkMembers.size() > 4 || !SlotValid(target)
            || tech < 0 || tech > kBoardCells || session.TacticalProtocol().capability < kSixSeatRulesCapability)
            return false;
        const auto evaluation = link::Check(*snapshot, linkMembers);
        const auto* recipient = FindUnit(*snapshot, target);
        if (!evaluation.Valid() || !evaluation.targets.test(target) || !recipient
            || (tech && (!evaluation.common.test(tech - 1) || !Footprint(*recipient).test(tech - 1)))) return false;
        break;
    }
    case Kind::Defend:
        if (!snapshot->traitChoices.empty()) break;
        if (target != -1 || tech != 0 || !snapshot->preview ||
            !snapshot->preview->defend || !snapshot->preview->defend->available) return false;
        break;
    case Kind::Escape:
        if (active->id != active->owner || target != -1 || tech != 0 || !snapshot->preview ||
            !snapshot->preview->escape || !snapshot->preview->escape->available) return false;
        break;
    case Kind::Transform:
        if (session.TacticalProtocol().capability < kNativeMenuCapability || !CopyCharacter(*active)
            || target < 0 || target != active->transformMode || tech != 0) return false;
        break;
    case Kind::Move:
        if (!CellValid(target) || tech != 0) return false;
        break;
    case Kind::Attack:
    case Kind::Interrupt:
        if (!SlotValid(target) || tech != 0) return false;
        if (kind == Kind::Interrupt && snapshot->statusV2) {
            const auto* recipient = FindUnit(*snapshot, target);
            if (recipient && recipient->mechanicWard) return false;
        }
        break;
    case Kind::Skill: {
        const auto skill = std::ranges::find(active->skills, tech, &Skill::tech);
        if (skill == active->skills.end() || (tech == kSacrificeTech && session.TacticalProtocol().capability < 22)
            || (tech == kSelfDestructTech && session.TacticalProtocol().capability < 23)
            || IsPausedDanceTech(tech) || (IsDanceTech(tech) && session.TacticalProtocol().capability < 24)
            || (IsAttributeDance(skill->command) && session.TacticalProtocol().capability < 25)
            || (skill->command == kTauntCommand && session.TacticalProtocol().capability < 27)
            || (skill->command == kStealCommand && session.TacticalProtocol().capability < 28)
            || (session.TacticalProtocol().capability < 29 && (IsResourceAttack(skill->command)
                || skill->command == kCopyCommand))
            || (session.TacticalProtocol().capability < 30 && RequiresTacticalCapability30(tech))
            || (skill->command == kCopyCommand && (!CopyCharacter(*active) || active->copied))) return false;
        if (IsJobCraftTech(tech)) {
            const int required = IsNewCraft(tech) ? kSixSeatRulesCapability : tech >= kSacredSwapTech ? kKnightCapability
                : IsFourthJobCraftTech(tech) ? kProfessionCraftCapability4
                : IsThirdJobCraftTech(tech) ? kProfessionCraftCapability3
                : IsSecondJobCraftTech(tech) ? kProfessionCraftCapability2 : kProfessionCraftCapability;
            if (session.TacticalProtocol().capability < required || !JobCraftEnabled(*snapshot, tech)
                || !CopyCharacter(*active) || !skill->eligible || !snapshot->preview || active->cp < skill->cp) return false;
            if (IsNewCraft(tech) && !ValidNewCraftChoice(*snapshot, *active, *skill, target, key)) return false;
            if (tech == kBloodOathTech && active->hp <= BloodOathCost(*active)) return false;
            const auto& predictions = snapshot->preview->skills;
            const auto prediction = std::ranges::find(predictions, tech, &Prediction::tech);
            if (prediction == predictions.end() || !prediction->available) return false;
        }
        switch (skill->aim) {
        case Aim::Ground:
            if (!CellValid(target)) return false;
            if (IsJobCraftTech(tech) && FootprintDistance(active->cell, 1, target, 1) > skill->range) return false;
            if (snapshot->statusV2 && IsPurifySpell(tech)) {
                const auto area = TacticalAreaCells(skill->area, active->cell, target, kBoardWidth - 1);
                if (std::ranges::none_of(snapshot->units, [&](const Unit& unit) {
                    return unit.enemy == active->enemy && CanCleanse(unit) && (area & Footprint(unit)).any();
                })) return false;
            }
            if (tech == kPiercingFistTech && PiercingFistTargets(*snapshot, *active, target, skill->range)[0] < 0) return false;
            if (tech == kShadowBindTech) {
                const auto area = TacticalAreaCells(skill->area, active->cell, target, skill->range);
                if (std::ranges::none_of(snapshot->units, [&](const Unit& unit) {
                    return unit.enemy != active->enemy && EligibleRecipient(unit, false) && (area & Footprint(unit)).any();
                })) return false;
            }
            break;
        case Aim::Automatic: if (target != -1) return false; break;
        case Aim::Enemy:
        case Aim::Ally: {
            const auto* recipient = FindUnit(*snapshot, target);
            if (!SlotValid(target) || !recipient || !EligibleRecipient(*recipient, TargetsFallenAlly(*skill))
                || !SelectableSkillRecipient(skill->command, *active, *recipient)
                || ((recipient->enemy != active->enemy) != (skill->aim == Aim::Enemy))) return false;
            if (snapshot->statusV2 && IsPurifySpell(tech) && !CanCleanse(*recipient)) return false;
            if (tech == kReliefBladeTech && !ReliefBladeHasTarget(*snapshot, *recipient)) return false;
            if (tech == kResonanceTech && !snapshot->resonancePreview[target]) return false;
            if (tech == kEarlyWarningTech && !EarlyWarningCast(*snapshot, *active, *recipient)) return false;
            if (tech == kReturnOriginTech && !active->dualForm) return false;
            if ((tech == kLanceWallTech || tech == kReturnOriginTech)
                && !HasOtherCraftAlly(*snapshot, *active, *skill)) return false;
            if (IsJobCraftTech(tech) && !skill->move
                && FootprintDistance(active->cell, active->size, recipient->cell, recipient->size) > skill->range) return false;
            break;
        }
        }
        break;
    }
    case Kind::Item: {
        if (!IsBattleCharacter(*active) || !snapshot->items || !SlotValid(target)) return false;
        if (active->mercenary) {
            if (!snapshot->mercenaryActors || snapshot->bagPage != 0) return false;
        } else if (battle.pendingBagPage || snapshot->bagPage != session.UiFrame().native.business.bagCurrentPage) {
            return false;
        }
        const auto entry = std::ranges::find(*snapshot->items, tech, &ItemOption::slot);
        const auto* recipient = FindUnit(*snapshot, target);
        if (entry == snapshot->items->end() || entry->key != key || !recipient || recipient->hp <= 0 ||
            recipient->enemy == (entry->type == ItemKind::Recovery)) return false;
        break;
    }
    case Kind::Pet: {
        if (!IsBattleCharacter(*active) || (active->mercenary && !snapshot->mercenaryActors) ||
            !snapshot->pets || (!snapshot->multiPet && target != -1)) return false;
        const auto* entry = FindPetAction(*snapshot, target, tech);
        if (!entry || entry->key != key) return false;
        break;
    }
    default: return false;
    }

    const auto lease = snapshot->lease;
    const auto wave = snapshot->wave;
    const auto sequence = snapshot->sequence;
    const auto actor = active->id;
    const auto revision = snapshot->revision;
    const auto binding = session.TacticalProtocol().bindingEpoch;
    auto packet = std::format("TcAct {}|{}|{}|{}|{}|{}", lease, sequence, actor, static_cast<int>(kind), target, tech);
    if (usesKey) packet += std::format("|{}", key);
    if (kind == Kind::Link) {
        for (std::size_t i = 1; i < linkMembers.size(); ++i) {
            packet += (i == 1 ? "|" : ",");
            packet += std::to_string(linkMembers[i]);
        }
    }
    packet += " \n";
    auto& connection = session.Connection();
    const auto id = connection.Id();
    if (!AcknowledgeInputReady(presentation) || connection.Id() != id
        || session.TacticalProtocol().bindingEpoch != binding || !battle.latest
        || battle.latest->lease != lease || battle.latest->wave != wave
        || battle.latest->sequence != sequence || battle.latest->revision != revision
        || battle.latest->active != actor) return false;
    battle.submitted = true;
    battle.pendingSubmission = BattleSession::SubmittedAction{lease, sequence, actor, kind, tech, target, key};
    const bool queued = SendCommand(connection, packet) == network::SendResult::Queued;
    // 发送 Hook 可能关闭连接。只有同一连接同一回合才写回入队结果。
    if (connection.Id() == id && session.TacticalProtocol().bindingEpoch == binding
        && battle.latest && battle.latest->lease == lease && battle.latest->wave == wave
        && battle.latest->sequence == sequence && battle.latest->active == actor) {
        battle.submitted = queued;
        if (queued) {
            RecordActionLatency("command-queued",lease,sequence,static_cast<int>(revision),actor,static_cast<int>(kind));
            battle.feedback.clear();
        }
        else battle.pendingSubmission.reset();
    }
    return queued;
}

void ToggleLinkConsent(session::ClientSession& session, int bit)
{
    if (bit != 1 && bit != 2) return;
    const auto* owner = LinkConsentOwner(session);
    if (!owner) return;
    const auto party = LinkPartyOf(session);
    if (party == LinkParty::Solo) return;
    const bool local = party == LinkParty::Local;
    const auto& consent = session.TacticalProtocol().linkConsent;
    const auto path = PreferencePath(session, kLinkConsentFile);
    auto masks = ReadLinkConsent(path).value_or(LinkConsentMasks{0, 0});
    auto& target = local ? masks.local : masks.mixed;
    // 点击的开关按画面显示翻转，另一位保留最新请求。换队时不沿用另一类队伍的授权。
    if (consent.target >= 0 && consent.localParty == local) target = consent.target;
    target = (target & ~bit) | ((owner->linkConsent ^ bit) & bit);
    const bool saved = WritePreference(path, [&](std::ostream& out) {
        out << static_cast<char>('0' + masks.mixed) << ' ' << static_cast<char>('0' + masks.local) << '\n';
    });
    SendLinkConsent(session, owner->linkConsent, target, local, !saved);
}

void ToggleSwapConsent(session::ClientSession& session)
{
    const auto& battle = session.Tactical();
    if (!battle.latest || !battle.latest->knightCrafts || battle.ending || !ConnectedWorld(session)) return;
    const auto* owner = FindUnit(*battle.latest, battle.latest->owner);
    if (!owner || owner->escaped || owner->mercenary) return;
    static_cast<void>(SendCommand(session.Connection(),
        std::format("TcSync {},{} \n", battle.latest->lease, owner->swapConsent ? 0 : 1)));
}

void RequestSync(session::ClientSession& session)
{
    const auto& battle = session.Tactical();
    if (!battle.latest || !ConnectedWorld(session) || session.TacticalProtocol().capability < 2) return;
    static_cast<void>(SendCommand(session.Connection(), std::format("TcSync {} \n", battle.latest->lease)));
}

bool SelectTacticalBagPage(session::ClientSession& presentation, int page)
{
    const auto control = ResolveControl(presentation);
    if (!control.commandSession || !control.synchronized || !OptionMenuAvailable(presentation, Kind::Item)
        || presentation.Tactical().controls->optionMenu != Kind::Item) return false;
    auto& session = *control.commandSession;
    auto& battle = session.Tactical();
    auto& business = session.UiFrame().native.business;
    if (!battle.latest || battle.pendingBagPage) return false;
    if (battle.latest->active != battle.latest->owner) return false;
    const int pages = battle.latest->bagPages.value_or(business.bagPageCount);
    if (page < 0 || page >= pages || battle.latest->bagPage == page) return false;
    const auto lease = battle.latest->lease;
    const auto wave = battle.latest->wave;
    const auto sequence = battle.latest->sequence;
    const auto actor = battle.latest->active;
    const auto binding = session.TacticalProtocol().bindingEpoch;
    auto& connection = session.Connection();
    const auto id = connection.Id();
    if (connection.SelectBagPage(page) != network::SendResult::Queued || connection.Id() != id
        || session.TacticalProtocol().bindingEpoch != binding || !battle.latest || battle.latest->lease != lease
        || battle.latest->wave != wave || battle.latest->sequence != sequence || battle.latest->active != actor) return false;
    battle.pendingBagPage = page;
    business.bagCurrentPage = page;
    // 同一连接先收原背包页，再接收当前页的道具选项。
    RequestSync(session);
    return true;
}

bool UnifiedAilmentsActive(session::ClientSession& session)
{
    const auto& state=session.TacticalProtocol();
    const auto& battle=session.Tactical();
    return state.capability>=kUnifiedAilmentCapability && state.statusResistances.enabled &&
        (!battle.latest || battle.latest->unifiedAilments);
}

void InvalidateStatusResistances(session::ClientSession& session)
{
    auto& state=session.TacticalProtocol();
    if(state.capability<kUnifiedAilmentCapability)return;
    auto& resistances=state.statusResistances;
    // 同一角色的属性变更只作废在途请求。保留最近确认的显示值，整组回执校验通过后再替换。
    // 换角由 ResetProtocol 清除所有快照；宠物槽换身份由场景层单独清除。
    resistances.pending=false;
    resistances.dirty=true;
}

bool RequestRoster(session::ClientSession& session)
{
    auto& state = session.TacticalProtocol();
    if (!state.rosterAvailable || !TacticalRoleReady(session) || session.Tactical().Active() ||
        state.rosterLoading || state.rosterSaving) return false;
    state.roster.reset();
    state.rosterLoading = true;
    state.rosterRequestedAt = platform::ReadTickCount64();
    const auto binding = state.bindingEpoch;
    if (SendCommand(session.Connection(), "TcRoster Q \n") == network::SendResult::Queued)
        return binding == state.bindingEpoch;
    if (binding == state.bindingEpoch) state.rosterLoading = false;
    return false;
}

bool RequestFieldTactics(session::ClientSession& session)
{
    auto& state = session.TacticalProtocol();
    const auto now = platform::ReadTickCount64();
    if (!TacticalRoleReady(session) || session.Tactical().Active() ||
        (state.fieldTacticsPending && now - state.fieldTacticsRequestedAt < 2500)) return false;
    state.fieldTacticsPending = true;
    state.fieldTacticsRequestedAt = now;
    state.fieldTacticsParts = {};
    const auto binding = state.bindingEpoch;
    if (SendCommand(session.Connection(), "TcTactics Q \n") == network::SendResult::Queued)
        return binding == state.bindingEpoch;
    if (binding == state.bindingEpoch) state.fieldTacticsPending = false;
    return false;
}

bool LearnLink(session::ClientSession& session, int memberId, int slot)
{
    auto& state = session.TacticalProtocol();
    if (!state.rosterAvailable || !state.roster || !TacticalRoleReady(session) || session.Tactical().Active()
        || state.rosterLoading || state.rosterSaving || state.roster->dirty || !state.roster->trainingView
        || state.capability < kSixSeatRulesCapability || slot < -1 || slot > 4) return false;
    const auto& members = state.roster->members;
    const auto member = std::ranges::find(members, memberId, &RosterMember::id);
    if (member == members.end() || !member->mine) return false;
    int learned = member->linkLearned, rank = member->linkRank;
    if (slot >= 0) {
        const auto pet = std::ranges::find(member->pets, slot, &RosterPet::slot);
        if (pet == member->pets.end()) return false;
        learned = pet->linkLearned;
        rank = pet->linkRank;
    }
    const int next = learned == 0 ? 2 : learned + 1;
    if (learned < 0 || next > LinkRankLimit(rank)) return false;
    const auto packet = std::format("TcRosterSet {}|L|{}|{}|{} \n", state.roster->token, memberId, slot, next);
    state.trainingMember = memberId;
    state.rosterSaving = true;
    state.rosterRequestedAt = platform::ReadTickCount64();
    const auto binding = state.bindingEpoch;
    if (SendCommand(session.Connection(), packet) == network::SendResult::Queued)
        return binding == state.bindingEpoch;
    if (binding == state.bindingEpoch) {
        state.rosterSaving = false;
        state.trainingMember = -1;
    }
    return false;
}

bool SaveRoster(session::ClientSession& session)
{
    auto& state = session.TacticalProtocol();
    if (!state.rosterAvailable || !state.roster || !TacticalRoleReady(session) || session.Tactical().Active() ||
        state.rosterLoading || state.rosterSaving) return false;
    std::string packet = std::format("TcRosterSet {}", state.roster->token);
    int seats = 0;
    for (const auto& member : state.roster->members) {
        if (member.quota < 0 || member.quota > member.capacity || (!member.active && member.quota)) return false;
        seats += member.active ? 1 + member.quota : 0;
        std::string order;
        if (member.mine) for (int rank = 1; rank <= 5; ++rank) {
            const auto pet = std::ranges::find(member.pets, rank, &RosterPet::rank);
            if (pet == member.pets.end()) break;
            order.push_back(static_cast<char>('0' + pet->slot));
        }
        packet += std::format("|{},{},{},{}", member.id, member.active ? 1 : 0, member.quota, order.empty() ? "-" : order);
    }
    if (seats < 1 || seats > 6) return false;
    packet += " \n";
    state.rosterSaving = true;
    state.rosterRequestedAt = platform::ReadTickCount64();
    const auto binding = state.bindingEpoch;
    if (SendCommand(session.Connection(), packet) == network::SendResult::Queued)
        return binding == state.bindingEpoch;
    if (binding == state.bindingEpoch) state.rosterSaving = false;
    return false;
}

bool SetPetReserve(session::ClientSession& session, int slot, std::uint64_t key, bool selected)
{
    if (!TacticalRoleReady(session) || session.Tactical().Active() || slot < 0 || slot >= 5 || !key) return false;
    auto& state = session.TacticalProtocol();
    auto& stats = state.statusResistances;
    const auto& option = stats.petReserve[static_cast<std::size_t>(slot)];
    if (stats.pendingReserveSlot >= 0 || option.key != key || option.selected == selected) return false;
    // 先作废旧查询再发出变更。只重查状态，不补发可能已经成功的指令。
    const auto packet = std::format("TcReserve {} {} {} \n", slot, key, selected ? 1 : 0);
    auto& connection = session.Connection();
    const auto id = connection.Id();
    const auto binding = state.bindingEpoch;
    stats.pendingReserveSlot = slot;
    InvalidateStatusResistances(session);
    const bool queued = SendCommand(connection, packet) == network::SendResult::Queued;
    if (connection.Id() != id || state.bindingEpoch != binding) return false;
    if (!queued) stats.pendingReserveSlot = -1;
    return queued;
}

bool RequestStatusResistances(session::ClientSession& session)
{
    auto& state=session.TacticalProtocol();
    if(state.capability<kUnifiedAilmentCapability || !ReadyWorld(session))return false;
    auto& resistance=state.statusResistances;
    const auto now=platform::ReadTickCount64();
    // 合并装备及宠物的连续通知。空闲时不轮询，已显示的属性页仍保留低频校准。
    const auto interval = resistance.pending ? 5000U : resistance.dirty ? 100U : 2000U;
    if (resistance.request != 0 && now - resistance.requestedAt < interval) return false;
    const auto next=resistance.request==std::numeric_limits<std::uint64_t>::max() ? 1 : resistance.request+1;
    auto& connection=session.Connection();
    const auto id=connection.Id();
    const auto binding=state.bindingEpoch;
    const auto packet="TcRes "+std::to_string(next)+" \n";
    if(SendCommand(connection,packet)!=network::SendResult::Queued || connection.Id()!=id || state.bindingEpoch!=binding)return false;
    resistance.request=next;
    resistance.requestedAt=now;
    resistance.pending=true;
    resistance.dirty=false;
    return true;
}

void UpdateProtocol(session::ClientSession& session)
{
    auto& connection = session.Connection();
    if (!connection.TacticalEndpoint()) {
        // Close 已清网络状态，宿主在同一帧关闭窗口后再释放界面对象。
        session.TacticalProtocol().parts = {};
        session.TacticalProtocol().deferredOpening = {};
        auto& battle = session.Tactical();
        if (battle.controls || battle.view) { audio::StopFileSounds(session); ResetBattlePresentation(battle); }
        return;
    }
    auto& state = session.TacticalProtocol();
    const auto sceneType = session.WorldScene().sceneType;
    // 普通战斗从世界状态9进入10，已登记的仍是当前角色。其余场景解除角色绑定。
    if (!connection.IoEnabled() || session.Disconnected() || (sceneType != 9 && sceneType != 10)) {
        ResetProtocol(session);
        ResetControls(session);
        audio::StopFileSounds(session);
        ResetBattlePresentation(session.Tactical());
        return;
    }
    auto& deferred = state.deferredOpening;
    if (deferred.lease && (deferred.connection != connection.Id() || sceneType != 9)) deferred = {};
    AcknowledgeExit(session);
    if (!ReadyWorld(session)) return;
    const auto id = connection.Id();
    const auto binding = state.bindingEpoch;
    if (deferred.lease && !session.Tactical().latest && !state.acknowledgeExit) {
        const auto now = platform::ReadTickCount64();
        if (!deferred.requestedAt || now - deferred.requestedAt >= 2000) {
            // 原 TcSync 只对当前角色仍在该场时回全量快照。普通增量缺地形不能单独接管。
            deferred.requestedAt = now;
            static_cast<void>(SendCommand(connection, std::format("TcSync {} \n", deferred.lease)));
            if (connection.Id() != id || state.bindingEpoch != binding) return;
        }
    }
    // 本项目服务端只要求先绑定版本 1，随后取已支持版本的最大值。保持 FIFO，
    // 先保留旧端全部声明和独立探测的顺序，再通告六席规则版本。
    for (const int version : {1, kProfessionCraftCapability4, kMercenaryCapability, kKnightCapability}) {
        if (state.capability >= version) continue;
        if (!ReadyWorld(session) ||
            SendCommand(connection, std::format("TcCap {} \n", version)) != network::SendResult::Queued ||
            connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = version;
    }
    // 地图 NPC 选择和佣兵窗口独立探测，战棋规则版本维持原有协商。
    if (!state.npcDialogueProbeSent) {
        if (SendCommand(connection, "TcCap 53 \n") != network::SendResult::Queued
            || SendCommand(connection, "TcCap 55 \n") != network::SendResult::Queued
            || SendCommand(connection, "TcCap 56 \n") != network::SendResult::Queued
            || SendCommand(connection, "TcCap 57 \n") != network::SendResult::Queued
            || SendCommand(connection, "TcCap 58 \n") != network::SendResult::Queued
            || SendCommand(connection, "TcCap 59 \n") != network::SendResult::Queued
            || SendCommand(connection, "TcCap 60 \n") != network::SendResult::Queued
            || SendCommand(connection, "TcCap 54 \n") != network::SendResult::Queued
            || SendCommand(connection, "TcCap merc-native-panel \n") != network::SendResult::Queued
            || connection.Id() != id || state.bindingEpoch != binding) return;
        state.npcDialogueProbeSent = true;
    }
    if (state.capability < kSixSeatRulesCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kSixSeatRulesCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kSixSeatRulesCapability;
    }
    if (state.capability < kStatusRulesCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kStatusRulesCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kStatusRulesCapability;
    }
    if (state.capability < kBossSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kBossSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kBossSceneCapability;
    }
    if (state.capability < kStorySceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kStorySceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kStorySceneCapability;
    }
    if (state.capability < kCurseSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kCurseSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kCurseSceneCapability;
    }
    if (state.capability < kIceWindSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kIceWindSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kIceWindSceneCapability;
    }
    if (state.capability < kSixTowerCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kSixTowerCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kSixTowerCapability;
    }
    if (state.capability < kDragonSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kDragonSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kDragonSceneCapability;
    }
    if (state.capability < kMedalSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kMedalSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kMedalSceneCapability;
    }
    if (state.capability < kAmberSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kAmberSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kAmberSceneCapability;
    }
    if (state.capability < kSingerSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kSingerSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kSingerSceneCapability;
    }
    if (state.capability < kDawnSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kDawnSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kDawnSceneCapability;
    }
    if (state.capability < kBaptismSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kBaptismSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kBaptismSceneCapability;
    }
    if (state.capability < kHillsideSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kHillsideSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kHillsideSceneCapability;
    }
    if (state.capability < kVillageSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kVillageSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kVillageSceneCapability;
    }
    if (state.capability < kSenroSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kSenroSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kSenroSceneCapability;
    }
    if (state.capability < kWonderSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kWonderSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kWonderSceneCapability;
    }
    if (state.capability < kSinsSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kSinsSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kSinsSceneCapability;
    }
    if (state.capability < kBondsSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kBondsSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kBondsSceneCapability;
    }
    if (state.capability < kTrigramsSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kTrigramsSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kTrigramsSceneCapability;
    }
    if (state.capability < kVortexSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kVortexSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kVortexSceneCapability;
    }
    if (state.capability < kAlchemySceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kAlchemySceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kAlchemySceneCapability;
    }
    if (state.capability < kUndercurrentSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kUndercurrentSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kUndercurrentSceneCapability;
    }
    if (state.capability < kKecunSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kKecunSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kKecunSceneCapability;
    }
    if (state.capability < kKangouSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kKangouSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kKangouSceneCapability;
    }
    if (state.capability < kPrincessSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kPrincessSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kPrincessSceneCapability;
    }
    if (state.capability < kFlowerSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kFlowerSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kFlowerSceneCapability;
    }
    if (state.capability < kColeusSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kColeusSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kColeusSceneCapability;
    }
    if (state.capability < kMoleSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kMoleSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kMoleSceneCapability;
    }
    if (state.capability < kStarleafSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kStarleafSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kStarleafSceneCapability;
    }
    if (state.capability < kMoonstoneSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kMoonstoneSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kMoonstoneSceneCapability;
    }
    if (state.capability < kSkyIsleSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kSkyIsleSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kSkyIsleSceneCapability;
    }
    if (state.capability < kSnowLadySceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kSnowLadySceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kSnowLadySceneCapability;
    }
    if (state.capability < kFairyTaleSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kFairyTaleSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kFairyTaleSceneCapability;
    }
    if (state.capability < kDangerGameSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kDangerGameSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kDangerGameSceneCapability;
    }
    if (state.capability < kSkyCitySceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kSkyCitySceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kSkyCitySceneCapability;
    }
    if (state.capability < kArgosSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kArgosSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kArgosSceneCapability;
    }
    if (state.capability < kLightDarkSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kLightDarkSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kLightDarkSceneCapability;
    }
    if (state.capability < kClassicSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kClassicSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kClassicSceneCapability;
    }
    if (state.capability < kDojoSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kDojoSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kDojoSceneCapability;
    }
    if (state.capability < kExpeditionSceneCapability) {
        if (!ReadyWorld(session) || SendCommand(connection, std::format("TcCap {} \n", kExpeditionSceneCapability))
                != network::SendResult::Queued || connection.Id() != id || state.bindingEpoch != binding) return;
        state.capability = kExpeditionSceneCapability;
    }
    // 每个分页在接收并校验完整快照后独立执行，不等轮到本人或切到前台。
    RestoreLinkConsent(session);
    if (connection.Id() != id || state.bindingEpoch != binding) return;
    if ((state.rosterLoading || state.rosterSaving) && platform::ReadTickCount64() - state.rosterRequestedAt > 8000) {
        state.rosterLoading = state.rosterSaving = false;
        state.trainingMember = -1;
        state.roster.reset(); // 结果未知时只允许重新读取，绝不自动重发变更。
        world::AppendChatMessage_44B050(session, L"编队请求超时，请刷新后核对。", 4, 3);
    }
    const auto& stats = state.statusResistances;
    if ((!session.Tactical().Active() || stats.petBondRefreshPending) && (!stats.request || stats.dirty || stats.pending))
        (void)RequestStatusResistances(session);
    if (connection.Id() != id || state.bindingEpoch != binding) return;
    if (ReadyWorld(session) && !state.arcane.initialSyncSent && arcane::Request(session, false))
        state.arcane.initialSyncSent = true;
    arcane::ObserveTimeout(session);
}

void ResetProtocol(session::ClientSession& session) noexcept
{
    auto& state = session.TacticalProtocol();
    auto& battle = session.Tactical();
    session.SetBattleAutomation(session::BattleAutomation::Stopped);
    auto binding = state.bindingEpoch;
    if (state.capability != 0 || battle.latest || battle.ending) {
        binding = binding == std::numeric_limits<std::uint64_t>::max() ? 1 : binding + 1;
    }
    // 同连接换角也不重用上一角色的请求号，迟到的私有属性不能配上新角色的首个请求。
    const auto lastRequest = state.statusResistances.request;
    state = {};
    state.bindingEpoch = binding;
    state.statusResistances.request = lastRequest;
    state.statusResistances.dirty = lastRequest != 0;
    battle.latest.reset();
    battle.inputReady.reset();
    battle.pendingBagPage.reset();
    battle.frames.clear();
    battle.receivedAtMs = 0;
    battle.closedLease = 0;
    battle.feedback.clear();
    battle.announced = false;
    battle.submitted = false;
    battle.pendingSubmission.reset();
    battle.ending = false;
}
} // namespace cg::tactical

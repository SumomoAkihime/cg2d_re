// UTF-8；每招独立加载。这里只定义演出，不参与指令、目标或命中判定。
#include "cg/tactical/CraftPresentation.hpp"
#include "cg/core/m_log.hpp"
#include "cg/text/Encoding.hpp"

#include <yaml-cpp/yaml.h>
#include <array>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <stdexcept>
#include <utility>

namespace cg::tactical::craft {
namespace {
using Json = YAML::Node;
constexpr std::array files{L"chant-break.json", L"gale-slash.json", L"arrow-rain.json", L"blade-storm.json"};

void Require(bool condition)
{
    if (!condition) throw std::runtime_error("invalid craft presentation field");
}

int Integer(const Json& node, int low, int high)
{
    Require(node.IsScalar());
    const auto value = node.as<std::int64_t>();
    Require(value >= low && value <= high);
    return static_cast<int>(value);
}

float Number(const Json& node, float low, float high)
{
    Require(node.IsScalar());
    const auto value = node.as<float>();
    Require(std::isfinite(value) && value >= low && value <= high);
    return value;
}

std::uint32_t Color(const Json& node)
{
    Require(node.IsScalar());
    const auto& value = node.Scalar();
    Require(value.size() == 8);
    std::uint32_t result = 0;
    const auto end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, result, 16);
    Require(parsed.ec == std::errc{} && parsed.ptr == end && (result >> 24) != 0);
    return result;
}

template<class T>
T Choice(const Json& node, std::initializer_list<std::pair<std::string_view, T>> options)
{
    Require(node.IsScalar());
    for (const auto& [name, value] : options) if (node.Scalar() == name) return value;
    throw std::runtime_error("unknown craft presentation value");
}

Anchor ReadAnchor(const Json& node)
{
    return Choice<Anchor>(node, {{"origin", Anchor::Origin}, {"actor", Anchor::Actor},
        {"target", Anchor::Target}, {"group", Anchor::Group},
        {"second", Anchor::Second}, {"allies", Anchor::Allies}, {"triggers", Anchor::Triggers}});
}

Trigger ReadTrigger(const Json& node)
{
    return Choice<Trigger>(node, {{"always", Trigger::Always}, {"hit", Trigger::Hit},
        {"interrupt", Trigger::Interrupt}, {"secondHit", Trigger::SecondHit}});
}

void ReadTracks(Recipe& recipe, const Json& data)
{
    const auto& motion = data["motion"];
    Require(motion.IsSequence() && motion.size() >= 2 && motion.size() <= 48);
    for (const auto& key : motion) {
        Require(key.IsMap() && key.size() == 5);
        const int at = Integer(key["at"], 0, recipe.duration);
        Require(recipe.motion.empty() ? at == 0 : at > recipe.motion.back().at);
        const auto pose = Choice<Pose>(key["pose"], {{"idle", Pose::Idle}, {"ready", Pose::Ready},
            {"rush", Pose::Rush}, {"strike", Pose::Strike}, {"shoot", Pose::Shoot},
            {"cast", Pose::Cast}, {"guard", Pose::Guard}});
        const Motion entry{at, Number(key["forward"], -0.25f, 1.5f), Number(key["side"], -2, 2),
            Number(key["lift"], 0, 80), pose};
        if (at == 0 || at == recipe.duration)
            Require(entry.forward == 0 && entry.side == 0 && entry.lift == 0);
        recipe.motion.push_back(entry);
    }
    Require(recipe.motion.back().at == recipe.duration && recipe.motion.back().pose == Pose::Idle);

    const auto& shots = data["shots"];
    Require(shots.IsSequence() && shots.size() >= 2 && shots.size() <= 32);
    for (const auto& key : shots) {
        Require(key.IsMap() && key.size() == 4);
        const int at = Integer(key["at"], 0, recipe.duration);
        Require(recipe.shots.empty() ? at == 0 : at > recipe.shots.back().at);
        const auto anchor = key["anchor"].Scalar() == "flight" ? Anchor::Flight : ReadAnchor(key["anchor"]);
        Require(anchor != Anchor::Second || recipe.secondImpact > 0);
        Require(anchor != Anchor::Triggers);
        recipe.shots.push_back({at, anchor, Number(key["zoom"], 0.65f, 1.2f),
            Number(key["shake"], 0, 6)});
    }
    Require(recipe.shots.back().at == recipe.duration && recipe.shots.back().shake == 0);
}

void ReadCues(Recipe& recipe, const Json& data)
{
    const auto& cues = data["cues"];
    Require(cues.IsSequence() && cues.size() > 0 && cues.size() <= 32);
    int remaining = 160;
    for (const auto& key : cues) {
        Require(key.IsMap() && key.size() == 9);
        const auto shape = Choice<Shape>(key["shape"], {{"charge", Shape::Charge}, {"slash", Shape::Slash},
            {"trail", Shape::Trail}, {"shatter", Shape::Shatter}, {"volley", Shape::Volley},
            {"ripple", Shape::Ripple}, {"burst", Shape::Burst}, {"veil", Shape::Veil},
            {"banner", Shape::Banner}, {"crest", Shape::Crest}, {"wind", Shape::Wind},
            {"pin", Shape::Pin}, {"march", Shape::March}, {"shield", Shape::Shield},
            {"armor", Shape::Armor}, {"fissure", Shape::Fissure}, {"palm", Shape::Palm},
            {"smoke", Shape::Smoke}, {"knife", Shape::Knife}, {"prayer", Shape::Prayer},
            {"sigil", Shape::Sigil}, {"bind", Shape::Bind}, {"lance", Shape::Lance},
            {"fistWave", Shape::FistWave}, {"relief", Shape::Relief}, {"sever", Shape::Sever},
            {"siphon", Shape::Siphon}, {"feather", Shape::Feather}, {"leaf", Shape::Leaf},
            {"orb", Shape::Orb}, {"halo", Shape::Halo}, {"prism", Shape::Prism},
            {"pillar", Shape::Pillar}, {"mantle", Shape::Mantle}, {"dissolve", Shape::Dissolve},
            {"scatter", Shape::Scatter}, {"lens", Shape::Lens}, {"exposure", Shape::Exposure},
            {"warningEdge", Shape::WarningEdge}, {"twinShield", Shape::TwinShield}});
        const auto anchor = ReadAnchor(key["anchor"]);
        const auto trigger = ReadTrigger(key["trigger"]);
        const int begin = Integer(key["begin"], 0, recipe.duration - 1);
        const int end = Integer(key["end"], begin + 1, recipe.duration);
        Require(recipe.cues.empty() || begin >= recipe.cues.back().begin);
        Require(trigger == Trigger::Always || begin >= recipe.impact);
        Require(anchor != Anchor::Second || recipe.secondImpact > 0);
        Require(trigger != Trigger::SecondHit || (anchor == Anchor::Second && begin >= recipe.secondImpact));
        Require((shape != Shape::Wind && shape != Shape::Crest) || anchor == Anchor::Allies);
        Require(anchor != Anchor::Triggers || begin >= recipe.impact);
        Require((shape != Shape::Pin && shape != Shape::Armor && shape != Shape::Fissure
            && shape != Shape::Bind && shape != Shape::Sever) || anchor == Anchor::Triggers);
        Require((shape != Shape::March && shape != Shape::Shield && shape != Shape::Prayer
            && shape != Shape::Siphon && shape != Shape::Feather && shape != Shape::Leaf) || anchor == Anchor::Allies);
        Require(shape != Shape::Shatter || trigger == Trigger::Interrupt);
        Require((shape != Shape::Volley && shape != Shape::Knife && shape != Shape::Orb
            && shape != Shape::Leaf && shape != Shape::Relief && shape != Shape::Feather
            && shape != Shape::FistWave) || (begin < recipe.impact && recipe.impact < end));
        Require(shape != Shape::FistWave || (recipe.id == kPiercingFistTech && recipe.secondImpact > 0));
        Require(shape != Shape::Relief || anchor == Anchor::Group);
        Require(shape != Shape::Siphon || (begin >= recipe.impact && end == kSoulDrainAt));
        Require(shape != Shape::Prism || (recipe.id == kResonanceTech && anchor == Anchor::Actor));
        Require(shape != Shape::Pillar || (recipe.id == kResonanceTech && anchor == Anchor::Group
            && begin < recipe.impact && recipe.impact < end));
        Require(shape != Shape::Mantle || (recipe.id == kDualFormTech && anchor == Anchor::Actor)
            || (recipe.id == kReturnOriginTech && anchor == Anchor::Allies && begin >= recipe.impact));
        Require(shape != Shape::Dissolve || (recipe.id == kReturnOriginTech && anchor == Anchor::Origin));
        Require(shape != Shape::Scatter || (recipe.id == kReturnOriginTech && anchor == Anchor::Allies
            && begin < recipe.impact && end == recipe.impact));
        Require(shape != Shape::Lens || (recipe.id == kInsightTech && anchor == Anchor::Target
            && begin < recipe.impact && recipe.impact < end));
        Require(shape != Shape::Exposure || (recipe.id == kInsightTech && anchor == Anchor::Triggers));
        Require(shape != Shape::WarningEdge || (recipe.id == kEarlyWarningTech && anchor == Anchor::Origin));
        Require(shape != Shape::TwinShield || (recipe.id == kEarlyWarningTech && anchor == Anchor::Allies
            && begin >= recipe.impact));
        const int maximum = shape == Shape::Veil ? 1 : shape == Shape::Slash || shape == Shape::Ripple ? 3
            : shape == Shape::Trail ? 8 : 24;
        const int count = Integer(key["count"], 1, maximum);
        remaining -= count;
        Require(remaining >= 0);
        recipe.cues.push_back({shape, anchor, trigger, begin, end, count,
            Number(key["size"], 1, 240), Number(key["angle"], -360, 360), Color(key["color"])});
    }

    const auto& sounds = data["sounds"];
    Require(sounds.IsSequence() && sounds.size() <= 16);
    for (const auto& key : sounds) {
        Require(key.IsMap() && key.size() == 4);
        const auto trigger = ReadTrigger(key["trigger"]);
        const int at = Integer(key["at"], 0, recipe.duration - 1);
        Require(recipe.sounds.empty() || at > recipe.sounds.back().at);
        Require(trigger == Trigger::Always || at >= recipe.impact);
        Require(trigger != Trigger::SecondHit || (recipe.secondImpact > 0 && at >= recipe.secondImpact));
        recipe.sounds.push_back({at, Integer(key["id"], 1, 9999), ReadAnchor(key["anchor"]), trigger});
    }
}

Recipe Load(int id, const wchar_t* file)
{
    try {
        const auto path = std::filesystem::path(L"effects/crafts") / file;
        Require(std::filesystem::is_regular_file(path) && std::filesystem::file_size(path) <= 32768);
        std::ifstream input(path, std::ios::binary);
        Require(input.good());
        const auto data = YAML::Load(input); // yaml-cpp 按 UTF-8 读取 JSON。
        const bool twoImpacts = id == 5 || id == kPiercingFistTech;
        Require(data.IsMap() && data.size() == (twoImpacts ? 11u : 10u) && Integer(data["schema"], 1, 1) == 1);
        Recipe recipe;
        recipe.id = Integer(data["id"], id, id);
        recipe.label = text::FromUtf8Wide(data["label"].as<std::string>());
        Require(!recipe.label.empty() && recipe.label.size() <= 8 && recipe.label.find_first_of(L"\r\n\t$") == recipe.label.npos);
        recipe.duration = Integer(data["duration"], 300, 5000);
        recipe.impact = Integer(data["impact"], 1, recipe.duration - 1);
        if (twoImpacts) recipe.secondImpact = Integer(data["secondImpact"], recipe.impact + 1, recipe.duration - 1);
        const auto& title = data["title"];
        Require(title.IsSequence() && title.size() == 2);
        recipe.titleBegin = Integer(title[0], 0, recipe.duration - 1);
        recipe.titleEnd = Integer(title[1], recipe.titleBegin + 1, recipe.duration);
        ReadTracks(recipe, data);
        ReadCues(recipe, data);
        for (const auto& shot : recipe.shots) {
            if (shot.anchor != Anchor::Flight) continue;
            bool airborne = false;
            for (const auto& cue : recipe.cues)
                airborne |= (cue.shape == Shape::Volley || cue.shape == Shape::Knife || cue.shape == Shape::Orb)
                    && shot.at >= cue.begin && shot.at <= recipe.impact;
            Require(airborne);
        }
        return recipe;
    } catch (const std::exception&) {
        m_log_iw(L"[tactical-craft] %ls 缺失或无效，演练停用该项，实战使用简化动作。\n", file);
        return {};
    }
}

Recipe Fallback(int tech, int duration, int impact, int second = 0)
{
    Recipe recipe;
    recipe.label = JobCraftName(tech);
    recipe.titleEnd = 320;
    recipe.duration = duration;
    recipe.impact = impact;
    recipe.secondImpact = second;
    const bool ally = tech == kRallyOrderTech || tech == kMarchOrderTech || tech == kOathGuardTech
        || tech == kSmokeVeilTech || tech == kQuickPrayerTech || tech == kLanceWallTech
        || tech == kHomeHymnTech || tech == kLeafWardTech || tech == kDualFormTech
        || tech == kReturnOriginTech || tech == kEarlyWarningTech || tech == kSacredSwapTech;
    const auto pose = tech == kArrowRainTech || tech == kPinArrowTech || tech == kFatalKnifeTech ? Pose::Shoot
        : tech == kQuickPrayerTech || tech == kShadowBindTech || tech == kHomeHymnTech
            || tech == kLeafWardTech || tech == kNeutralOrbTech || tech == kResonanceTech
            || tech == kDualFormTech || tech == kReturnOriginTech ? Pose::Cast
        : tech == kOathGuardTech || tech == kLanceWallTech ? Pose::Guard : ally ? Pose::Ready : Pose::Strike;
    recipe.motion = {{0, 0, 0, 0, Pose::Ready}, {impact - 180, 0, 0, 0, pose},
        {impact + 80, 0, 0, 0, Pose::Ready}};
    if (second && tech != kPiercingFistTech) recipe.motion.push_back({second - 90, 0, 0, 0, Pose::Strike});
    recipe.motion.push_back({duration, 0, 0, 0, Pose::Idle});
    recipe.shots = {{0, Anchor::Origin, 1, 0}, {impact, Anchor::Group, 0.9f, 0},
        {duration, Anchor::Group, 0.9f, 0}};
    if (tech == kRallyOrderTech)
        recipe.cues.push_back({Shape::Crest, Anchor::Allies, Trigger::Always, impact, duration, 1, 20, 0, 0xfffed67au});
    else if (ally || tech == kShadowBindTech || tech == kInsightTech)
        recipe.cues.push_back({Shape::Ripple, ally ? Anchor::Allies : Anchor::Triggers,
            Trigger::Always, impact, duration, 1, 28, 0, ally ? 0xc2ffeb93u : 0xcfa485ffu});
    else {
        recipe.cues.push_back({Shape::Ripple, Anchor::Group, Trigger::Hit, impact, duration, 1, 25, 0, 0xc0ffffffu});
        if (second) recipe.cues.push_back({Shape::Ripple, Anchor::Second, Trigger::SecondHit,
            second, duration, 1, 25, 0, 0xc0ffffffu});
    }
    return recipe;
}

// 资源 ID 直接使用职业技号，避免依赖演练选项顺序。丢失单项只降级该项。
struct JobFile { int tech, impact, duration; const wchar_t* file; };
constexpr std::array jobFiles {
    JobFile{kPinArrowTech, 620, 980, L"pin-arrow.json"},
    JobFile{kMarchOrderTech, 390, 860, L"march-order.json"},
    JobFile{kOathGuardTech, 450, 960, L"oath-guard.json"},
    JobFile{kArmorBreakTech, 590, 1080, L"armor-break.json"},
    JobFile{kMountainCleaverTech, 1150, 1820, L"mountain-cleaver.json"},
    JobFile{kMountainPalmTech, 400, 900, L"mountain-palm.json"},
    JobFile{kSmokeVeilTech, 490, 1060, L"smoke-veil.json"},
    JobFile{kFatalKnifeTech, 470, 880, L"fatal-knife.json"},
    JobFile{kQuickPrayerTech, 480, 980, L"quick-prayer.json"},
    JobFile{kShadowBindTech, 610, 1160, L"shadow-bind.json"},
    JobFile{kLanceWallTech, 780, 1530, L"lance-wall.json"},
    JobFile{kPiercingFistTech, 680, 1270, L"piercing-fist.json"},
    JobFile{kPincerStrikeTech, 430, 930, L"pincer-strike.json"},
    JobFile{kReliefBladeTech, 710, 1340, L"relief-blade.json"},
    JobFile{kBloodOathTech, 620, 1170, L"blood-oath.json"},
    JobFile{kSoulReturnTech, 730, 1500, L"soul-return.json"},
    JobFile{kHomeHymnTech, 1360, 2210, L"home-hymn.json"},
    JobFile{kLeafWardTech, 930, 1750, L"leaf-ward.json"},
    JobFile{kNeutralOrbTech, 520, 1010, L"neutral-orb.json"},
    JobFile{kResonanceTech, 1420, 2260, L"resonance.json"},
    JobFile{kDualFormTech, 540, 1100, L"dual-form.json"},
    JobFile{kReturnOriginTech, 760, 1430, L"return-origin.json"},
    JobFile{kInsightTech, 450, 940, L"insight.json"},
    JobFile{kEarlyWarningTech, 520, 1100, L"early-warning.json"},
    JobFile{kSacredSwapTech, 450, 960, L"sacred-swap.json"},
    JobFile{kRadiantVerdictTech, 730, 1500, L"radiant-verdict.json"}
};

const Recipe& RegisteredJob(int tech)
{
    static const auto catalog = [] {
        std::array<Recipe, jobFiles.size()> result {};
        for (const auto& entry : jobFiles) {
            const int second = entry.tech == kPiercingFistTech ? kFistSecondAt : 0;
            auto recipe = Load(entry.tech, entry.file);
            if (recipe.id) {
                if (recipe.label == JobCraftName(entry.tech) && recipe.impact == entry.impact
                    && recipe.duration == entry.duration && recipe.secondImpact == second) {
                    result[entry.tech - kPinArrowTech] = std::move(recipe);
                    continue;
                }
                m_log_iw(L"[tactical-craft] %ls 与职业技时点不符，使用简化动作。\n", entry.file);
            }
            result[entry.tech - kPinArrowTech] = Fallback(entry.tech, entry.duration, entry.impact, second);
        }
        return result;
    }();
    return catalog[tech - kPinArrowTech];
}
} // namespace

const Recipe* Find(int id)
{
    if (id < 1 || id > static_cast<int>(files.size())) return nullptr;
    static const auto catalog = [] {
        std::array<Recipe, files.size()> result{};
        for (std::size_t i = 0; i < files.size(); ++i) result[i] = Load(static_cast<int>(i) + 1, files[i]);
        return result;
    }();
    const auto& recipe = catalog[static_cast<std::size_t>(id - 1)];
    return recipe.id == id ? &recipe : nullptr;
}

const Recipe& FindJob(int tech, bool followup)
{
    if (IsNewCraft(tech)) {
        // 复用战技粒子和真实命中轨道。没有接触也保留落点，辅助与异常只画回执中的单位。
        static const auto careers = [] {
            std::array<Recipe, kNewCrafts.size()> result{};
            for (std::size_t i = 0; i < result.size(); ++i) {
                const int id = kFirstNewCraft + static_cast<int>(i);
                const auto& profile = kNewCrafts[i];
                const bool magic = NewCraftMagic(id);
                const bool cloud = id == 97107 || id == 97116 || id == 97126 || id == 97133 || id == 97134;
                const bool missile = id == 97103 || id == 97109 || id == 97114 || id == 97117 || id == 97121 ||
                    id == 97123 || id == 97124 || id == 97128 || id == 97136 || id == 97137 || id == 97140 || id == 97142;
                const bool quake = profile.landing || id == 97117 || id == 97119 || id == 97130 || id == 97141;
                const bool row = profile.pattern == CraftPattern::Row;
                const int impact = profile.landing ? 220 : missile ? 590 : magic ? 560 : 420;
                const int end = id == 97113 ? 1370 : impact + (quake ? 570 : 480);
                auto& recipe = result[i];
                recipe = Fallback(id, end, impact);
                if (id == kPurifyTech) {
                    // 净化回执统一播放清光，只保留施术动作和起手音，避免重复表现。
                    recipe.motion[1].pose = Pose::Cast;
                    recipe.cues.clear();
                    recipe.sounds.push_back({impact / 3, 210, Anchor::Origin, Trigger::Always});
                    continue;
                }
                recipe.motion[1].pose = magic || cloud || id == 97108 ? Pose::Cast : missile ? Pose::Shoot : Pose::Strike;
                const auto hue = id == 97106 || id == 97117 ? 0xffff8655u : id == 97107 || id == 97138 ? 0xffc69affu
                    : cloud ? 0xff9ee6b4u : magic ? 0xff83dfffu : quake ? 0xffefb667u : row ? 0xffffe4a1u : 0xff9beee4u;
                recipe.cues.clear();
                if (magic || missile) {
                    recipe.cues.push_back({magic ? Shape::Orb : Shape::Knife,
                        profile.aim == CraftAim::Ground || profile.aim == CraftAim::Ally ? Anchor::Target : Anchor::Group,
                        Trigger::Always, 180, impact, 1, magic ? 13.0f : 29.0f, 0, hue});
                }
                if (quake || cloud || magic || profile.aim == CraftAim::Self || id == 97108)
                    recipe.cues.push_back({cloud ? Shape::Smoke : Shape::Ripple, Anchor::Target, Trigger::Always,
                        impact, end, 6, profile.span == 5 ? 69.0f : 44.0f, 0, hue});
                if (id != 97102)
                    recipe.cues.push_back({quake ? Shape::Fissure : row && !missile ? Shape::Slash : Shape::Burst,
                        Anchor::Group, Trigger::Hit, impact, impact + 310, 5, 27, 0, hue});
                if (id == 97113)
                    recipe.cues.push_back({Shape::Siphon, Anchor::Allies, Trigger::Always, impact, kSoulDrainAt, 5, 22, 0, 0xffdc688bu});
                recipe.cues.push_back({Shape::Crest, Anchor::Allies, Trigger::Always,
                    id == 97113 ? kSoulDrainAt : impact, end, 1, 17, 0, 0xff9deac4u});
                recipe.cues.push_back({Shape::Pin, Anchor::Triggers, Trigger::Always, impact, end, 1, 20, 0, 0xffc99aefu});
                recipe.sounds.push_back({impact / 3, missile ? 254 : 210, Anchor::Origin, Trigger::Always});
                if (id != 97102) recipe.sounds.push_back({impact, magic || quake ? 143 : 133, Anchor::Target, Trigger::Hit});
            }
            return result;
        }();
        return careers[static_cast<std::size_t>(tech - kFirstNewCraft)];
    }
    if (tech >= kPinArrowTech && tech <= kRadiantVerdictTech) return RegisteredJob(tech);
    // 实战表与教官演练编号隔离。资源缺失时仍保留逐段时间、真实受体与结束点。
    static const auto duet = Load(5, L"gale-duet.json");
    static const auto rally = Load(6, L"rally-order.json");
    static const auto fallback = std::array{Fallback(kGaleSlashTech, 1250, 510),
        Fallback(kGaleSlashTech, 1250, 510, 730), Fallback(kBladeStormTech, 3300, 2300),
        Fallback(kArrowRainTech, 1970, 1210), Fallback(kRallyOrderTech, 1480, 720)};
    const auto index = tech == kRallyOrderTech ? 4u : tech == kArrowRainTech ? 3u
        : tech == kBladeStormTech ? 2u : followup ? 1u : 0u;
    const auto* recipe = index == 4 ? &rally : index == 1 ? &duet : Find(index == 2 ? 4 : index == 3 ? 3 : 2);
    return recipe && recipe->id ? *recipe : fallback[index];
}

std::wstring_view Label(int id)
{
    if (const auto* recipe = Find(id)) return recipe->label;
    return {};
}
} // namespace cg::tactical::craft

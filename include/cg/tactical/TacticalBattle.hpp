#pragma once

#include "cg/tactical/TacticalNewCrafts.hpp"

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cg::session { class ClientSession; }

namespace cg::tactical {

inline constexpr int kBoardWidth = 17;
inline constexpr int kBoardCells = kBoardWidth * kBoardWidth;
inline constexpr int kBattleSlots = 20;
inline constexpr int kDetectEnemyCommand = 29;
inline constexpr int kDetectEnemyTech = 10701;
inline constexpr int kDeathCommand = 73;
inline constexpr int kSummonCommand = 81;
inline constexpr int kEarthquakeCommand = 82;
inline constexpr int kWattackCommand = 2501;
inline constexpr int kMadmaxCommand = 2506;
inline constexpr int kMagicMissileCommand = 2509;
inline constexpr int kUltimateAttackCommand = 34;
inline constexpr int kDanceCommand = 66;
inline constexpr bool IsPausedDanceTech(int tech) { return tech >= 9810 && tech <= 9814; }
inline constexpr bool IsAttributeDance(int command) { return command >= 67 && command <= 72; }
inline constexpr bool AttributeDanceAlly(int command) { return (command & 1) != 0; }
inline constexpr int AttributeDanceCommand(int tech)
{
    return tech >= 9900 && tech <= 10414 && tech % 100 <= 14 ? tech / 100 - 32 : -1;
}
inline constexpr bool IsDanceTech(int tech) { return (tech >= 9800 && tech <= 9814) || tech == 9830; }
inline constexpr int kSelfDestructCommand = 78;
inline constexpr int kSelfDestructTech = 8200;
inline constexpr int kSacrificeCommand = 79;
inline constexpr int kSacrificeTech = 8300;
inline constexpr int kMonWindCommand = 2601;
inline constexpr int kAcidCommand = 2600;
inline constexpr int kEquipBreakCommand = 75;
inline constexpr int kGoldAttackCommand = 76;
inline constexpr int kEnergyDrainCommand = 77;
inline constexpr int kCopyCommand = 2505;
inline constexpr bool IsResourceAttack(int command)
{
    return command == kGoldAttackCommand || command == kEnergyDrainCommand;
}
inline constexpr bool IsCopyTech(int tech) { return tech >= 26300 && tech <= 26309; }
inline constexpr bool IsResourceAttackTech(int tech)
{
    return (tech >= 8400 && tech <= 8409) || (tech >= 8700 && tech <= 8709);
}
inline constexpr int kBarrierCommand = 2602;
inline constexpr int kKarmaCycleCommand = 4002;
inline constexpr int kTauntCommand = 4001;
inline constexpr int kStealCommand = 64;

// 职业战技使用独立的战棋技号，不借用角色的原生主技能、子技术槽或演练编号。
inline constexpr int kGaleSlashTech = 97001;
inline constexpr int kBladeStormTech = 97002;
inline constexpr int kArrowRainTech = 97003;
inline constexpr int kRallyOrderTech = 97004;
inline constexpr int kPinArrowTech = 97005;
inline constexpr int kMarchOrderTech = 97006;
inline constexpr int kOathGuardTech = 97007;
inline constexpr int kArmorBreakTech = 97008;
inline constexpr int kMountainCleaverTech = 97009;
inline constexpr int kMountainPalmTech = 97010;
inline constexpr int kSmokeVeilTech = 97011;
inline constexpr int kFatalKnifeTech = 97012;
inline constexpr int kQuickPrayerTech = 97013;
inline constexpr int kShadowBindTech = 97014;
inline constexpr int kLanceWallTech = 97015;
inline constexpr int kPiercingFistTech = 97016;
inline constexpr int kPincerStrikeTech = 97017;
inline constexpr int kReliefBladeTech = 97018;
inline constexpr int kBloodOathTech = 97019;
inline constexpr int kSoulReturnTech = 97020;
inline constexpr int kHomeHymnTech = 97021;
inline constexpr int kLeafWardTech = 97022;
inline constexpr int kNeutralOrbTech = 97023;
inline constexpr int kResonanceTech = 97024;
inline constexpr int kResonanceSchoolCount = 7;
inline constexpr int kDualFormTech = 97025;
inline constexpr int kReturnOriginTech = 97026;
inline constexpr int kInsightTech = 97027;
inline constexpr int kEarlyWarningTech = 97028;
inline constexpr int kSacredSwapTech = 97029;
inline constexpr int kRadiantVerdictTech = 97030;
inline constexpr bool IsJobCraftTech(int tech) { return (tech >= kGaleSlashTech && tech <= kRadiantVerdictTech) || IsNewCraft(tech); }
inline constexpr bool IsSecondJobCraftTech(int tech) { return tech >= kPinArrowTech && tech <= kShadowBindTech; }
inline constexpr bool IsThirdJobCraftTech(int tech) { return tech >= kLanceWallTech && tech <= kNeutralOrbTech; }
inline constexpr bool IsFourthJobCraftTech(int tech) { return tech >= kResonanceTech && tech <= kEarlyWarningTech; }
inline constexpr int JobCraftCommand(int tech) { return IsNewCraft(tech) ? 9800 + (tech - kFirstNewCraft) : 9701 + (tech - kGaleSlashTech); }
inline constexpr bool IsSelfCenteredCraft(int tech)
{
    if (IsNewCraft(tech)) return NewCraft(tech).aim == CraftAim::Self;
    return tech == kMarchOrderTech || tech == kSmokeVeilTech || tech == kLanceWallTech
        || tech == kDualFormTech || tech == kReturnOriginTech;
}
inline constexpr std::wstring_view JobCraftName(int tech)
{
    if (IsNewCraft(tech)) return NewCraft(tech).name;
    switch (tech) {
    case kGaleSlashTech: return L"疾风斩";
    case kBladeStormTech: return L"剑刃风暴";
    case kArrowRainTech: return L"箭雨";
    case kRallyOrderTech: return L"集结号令";
    case kPinArrowTech: return L"钉足箭";
    case kMarchOrderTech: return L"急行令";
    case kOathGuardTech: return L"誓约守护";
    case kArmorBreakTech: return L"凿甲";
    case kMountainCleaverTech: return L"断岳";
    case kMountainPalmTech: return L"推山掌";
    case kSmokeVeilTech: return L"烟遁";
    case kFatalKnifeTech: return L"追命飞刀";
    case kQuickPrayerTech: return L"急祷";
    case kShadowBindTech: return L"缚影咒";
    case kLanceWallTech: return L"不落枪阵";
    case kPiercingFistTech: return L"隔山劲";
    case kPincerStrikeTech: return L"夹影袭";
    case kReliefBladeTech: return L"解围刃";
    case kBloodOathTech: return L"血誓斩";
    case kSoulReturnTech: return L"归魂刃";
    case kHomeHymnTech: return L"归途圣歌";
    case kLeafWardTech: return L"一叶结界";
    case kNeutralOrbTech: return L"无相弹";
    case kResonanceTech: return L"七曜共鸣";
    case kDualFormTech: return L"两仪化身";
    case kReturnOriginTech: return L"返璞归真";
    case kInsightTech: return L"洞察破绽";
    case kEarlyWarningTech: return L"抢先示警";
    case kSacredSwapTech: return L"圣援换位";
    case kRadiantVerdictTech: return L"辉光裁决";
    default: return {};
    }
}

// wire 中的动作编号与服务端 TacticalAction::Kind 对应。
inline constexpr int kNativeMenuCapability = 31;
inline constexpr int kEnemyAiCapability = 32;
inline constexpr int kCpResourcesCapability = 33;
inline constexpr int kAtBonusCapability = 34;
inline constexpr int kWaveCapability = 35;
inline constexpr int kUnitFootprintCapability = 36;
inline constexpr int kCentralControlCapability = 37;
inline constexpr int kArcaneCapability = 38;
inline constexpr int kFullArcaneCapability = 39;
inline constexpr int kMultiStatusCapability = 40;
inline constexpr int kUnifiedAilmentCapability = 41;
inline constexpr int kPresentationClockCapability = 42;
inline constexpr int kExtendedAttributesCapability = 43;
inline constexpr int kArcaneEquipmentCapability = 44;
inline constexpr int kBossWarningCapability = 45;
inline constexpr int kArcaneWearCapability = 46; // 仅声明支持耐久小包，战斗规则版本独立。
inline constexpr int kDistancePanelCapability = 47; // 人物及五只随宠的移动、普攻射程。
inline constexpr int kProfessionCraftCapability = 48;
inline constexpr int kProfessionCraftCapability2 = 49;
inline constexpr int kProfessionCraftCapability3 = 50;
inline constexpr int kProfessionCraftCapability4 = 51;
inline constexpr int kMercenaryCapability = 52;
inline constexpr int kKnightCapability = 53;
// 54～60 是独立功能探测，不表示已支持新战斗协议。
inline constexpr int kSixSeatRulesCapability = 61;
inline constexpr int kStatusRulesCapability = 62;
inline constexpr int kBossSceneCapability = 63;
inline constexpr int kStorySceneCapability = 64;
inline constexpr int kCurseSceneCapability = 65;
inline constexpr int kIceWindSceneCapability = 66;
inline constexpr int kSixTowerCapability = 67;
inline constexpr int kExpeditionSceneCapability = 101;
inline constexpr bool IsDungeonExpedition(int scene) {
    switch (scene) {
    case 301:
    case 10201:
    case 10301:
    case 20001:
    case 20101:
    case 20201:
    case 20301:
    case 20401:
    case 30301:
    case 30302:
    case 30401:
    case 40401:
    case 92501:
    case 94601:
    case 94602:
    case 95001:
    case 103501:
    case 103502:
    case 106201:
    case 106801:
    case 112201:
    case 112202:
    case 112203:
    case 115401:
    case 117601:
    case 250401:
    case 300701:
    case 3231101:
    case 3231201:
    case 3231301:
    case 3231401:
    case 3231501:
        return true;
    default: return false;
    }
}
inline constexpr bool IsExpeditionScene(int scene) {
    switch (scene) {
#include "TacticalLeagueScenes.inc"
#include "TacticalEncoreScenes.inc"
#include "TacticalOutpostScenes.inc"
#include "TacticalRoamingScenes.inc"
#include "TacticalFrontierScenes.inc"
#include "TacticalJourneyScenes.inc"
#include "TacticalHeritageScenes.inc"
        return true;
    default: return false;
    }
}
inline constexpr int kDojoSceneCapability = 100;
inline constexpr bool IsDojoScene(int scene) {
    return scene>=920101 && scene<=930001 && scene%100==1;
}
inline constexpr int kClassicSceneCapability = 99;
inline constexpr bool IsClassicScene(int scene) {
    return scene == 1101801 || scene == 1650301 || scene == 1550501 || scene == 1650801 ||
        scene == 2300101 || scene == 3400501 || scene == 3400502 || scene == 3400503;
}
inline constexpr int kLightDarkSceneCapability = 98;
inline constexpr bool IsLightDarkScene(int scene) {
    return scene == 2722101 || scene == 2734401 || scene == 2735301 || scene == 2735101 ||
        scene == 2736101 || scene == 2736601 || scene == 2738001 || scene == 2724101 ||
        scene == 2720601 || scene == 2724901 || scene == 2725601;
}
inline constexpr int kArgosSceneCapability = 97;
inline constexpr bool IsArgosScene(int scene) {
    return scene == 2502601 || scene == 2502001 || scene == 2502002 || scene == 2502901 ||
        scene == 2502902 || scene == 2502401 || scene == 2504001 || scene == 2504901 ||
        scene == 2505201 || scene == 2501301 || scene == 2505501 || scene == 2505801 ||
        scene == 2506701 || scene == 2507101 || scene == 2507301 || scene == 2507501 ||
        scene == 2507701 || scene == 2500301 || scene == 2508001 || scene == 2512301 ||
        scene == 2513401 || scene == 2513601 || scene == 2513801 || scene == 2514001 ||
        scene == 2514201 || scene == 2514401 || scene == 2514601 || scene == 2514801 ||
        scene == 2515001 || scene == 2515201 || scene == 2515401 || scene == 2515601 ||
        scene == 2516201 || scene == 2516601 || scene == 2517201 || scene == 2517801 ||
        scene == 2519001 || scene == 2519801 || scene == 2520901 || scene == 2521301 ||
        scene == 2521901 || scene == 2523401 || scene == 2523901;
}
inline constexpr int kSkyCitySceneCapability = 96;
inline constexpr bool IsSkyCityScene(int scene) {
    return scene == 2751801 || scene == 2752801 || scene == 2753101 || scene == 2753601 ||
        scene == 2754101 || scene == 2755001 || scene == 2755301 || scene == 2761701 ||
        scene == 2760301 || scene == 2762501 || scene == 2763701 || scene == 2764301 ||
        scene == 2764901 || scene == 2765501 || scene == 2765801 || scene == 2767701 ||
        scene == 2766801 || scene == 2766901 || scene == 2770101 || scene == 2771401 ||
        scene == 2772401 || scene == 2773701 || scene == 2775601 || scene == 2776001 ||
        scene == 2777501;
}
inline constexpr int kDangerGameSceneCapability = 95;
inline constexpr bool IsDangerGameScene(int scene) {
    return scene == 100001 || scene == 5500301 || scene == 4360001 || scene == 420103 ||
        scene == 5500701 || scene == 5501801 || scene == 5502001 || scene == 5502002 ||
        scene == 5503101 || scene == 5500801 || scene == 5504101 || scene == 5504401 ||
        scene == 5504601 || scene == 5504301 || scene == 5505201 || scene == 5505401 ||
        scene == 5505601 || scene == 5505801 || scene == 5506201 || scene == 5506901 ||
        scene == 5502401 || scene == 5510401 || scene == 5510801 || scene == 5511201 ||
        scene == 5511801 || scene == 5512201 || scene == 5512701 || scene == 5514701 ||
        scene == 5515601 || scene == 5515901 || scene == 5502402 || scene == 5509601 ||
        scene == 5516501 || scene == 5516701 || scene == 5517601 || scene == 5517901;
}
inline constexpr int kFairyTaleSceneCapability = 94;
inline constexpr bool IsFairyTaleScene(int scene) {
    return scene == 2311201 || scene == 2311301 || scene == 2311701 || scene == 2311501 ||
        scene == 2312001 || scene == 2312301 || scene == 2312601 || scene == 2312901 ||
        scene == 2313101 || scene == 2313301 || scene == 2313302 || scene == 2314901 ||
        scene == 2315001 || scene == 2316401 || scene == 2316001 || scene == 2317101 ||
        scene == 2317601 || scene == 2317801 || scene == 2318101 || scene == 2320001 ||
        scene == 2320201 || scene == 2321301 || scene == 2314601 || scene == 2314301 ||
        scene == 114801 || scene == 2321401 || scene == 2321601 || scene == 2321701;
}
inline constexpr int kSnowLadySceneCapability = 93;
inline constexpr bool IsSnowLadyScene(int scene) {
    return scene == 2304401 || scene == 2305301 || scene == 3600301 || scene == 3600201 ||
        scene == 3600101 || scene == 2306101 || scene == 2306201 || scene == 2306301 ||
        scene == 2306401 || scene == 2306501 || scene == 2306601 || scene == 2306702 ||
        scene == 2306701 || scene == 2306801 || scene == 2307801 || scene == 2307901 ||
        scene == 2308201 || scene == 2308501 || scene == 2308801 || scene == 2309101 ||
        scene == 2309401 || scene == 2309901 || scene == 2309902;
}
inline constexpr int kSkyIsleSceneCapability = 92;
inline constexpr bool IsSkyIsleScene(int scene) {
    return scene == 1700101 || scene == 1701701 || scene == 1701301 || scene == 1702701 ||
        scene == 1702001 || scene == 1702101 || scene == 1702301 || scene == 1702401 ||
        scene == 1700102 || scene == 1704201 || scene == 1704301 || scene == 1703601 ||
        scene == 1705001 || scene == 1705301 || scene == 1706901 || scene == 1705801;
}
inline constexpr int kMoonstoneSceneCapability = 91;
inline constexpr bool IsMoonstoneScene(int scene) {
    return scene == 4315201 || scene == 1429701 || scene == 1430301 || scene == 1430501 ||
        scene == 1430901 || scene == 1431301 || scene == 1431701 || scene == 1432401 ||
        scene == 1432901;
}
inline constexpr int kStarleafSceneCapability = 90;
inline constexpr bool IsStarleafScene(int scene) {
    return scene == 1721901 || scene == 1722301 || scene == 1722601 || scene == 1722701 ||
        scene == 1722801 || scene == 1722901 || scene == 1723001 || scene == 1723101 ||
        scene == 1723201 || scene == 1724001 || scene == 1721401 || scene == 1721402 ||
        scene == 1723901;
}
inline constexpr int kMoleSceneCapability = 89;
inline constexpr bool IsMoleScene(int scene) {
    return scene == 2530301 || scene == 2530801 || scene == 2531001 || scene == 2531301 ||
        scene == 2531401 || scene == 2531701 || scene == 2532101 || scene == 2533001;
}
inline constexpr int kColeusSceneCapability = 88;
inline constexpr bool IsColeusScene(int scene) {
    return scene == 3001201 || scene == 3001202 || scene == 3224601 || scene == 3221201 ||
        scene == 3222601 || scene == 3222801 || scene == 3223001 || scene == 3221501 ||
        scene == 3223201;
}
inline constexpr int kFlowerSceneCapability = 87;
inline constexpr bool IsFlowerScene(int scene) {
    return scene == 3213701 || scene == 3213801 || scene == 3219501 || scene == 3219301;
}
inline constexpr int kPrincessSceneCapability = 86;
inline constexpr bool IsPrincessScene(int scene) {
    return scene == 3199501 || scene == 3180001 || scene == 3180401;
}
inline constexpr int kKangouSceneCapability = 85;
inline constexpr bool IsKangouScene(int scene) {
    return scene == 5221501 || scene == 5221601 || scene == 420102 || scene == 5221901 ||
        scene == 5221902 || scene == 5222101 || scene == 5222501 || scene == 5223201;
}
inline constexpr int kKecunSceneCapability = 84;
inline constexpr bool IsKecunScene(int scene) {
    return scene == 5239901 || scene == 5240201 || scene == 5240202 || scene == 5240203 ||
        scene == 5240204 || scene == 5239501;
}
inline constexpr int kUndercurrentSceneCapability = 83;
inline constexpr bool IsUndercurrentScene(int scene) {
    return scene == 10001 || scene == 118401 || scene == 5221301;
}
inline constexpr int kAlchemySceneCapability = 82;
inline constexpr bool IsAlchemyScene(int scene) {
    return scene == 5215301 || scene == 5215701 || scene == 5216201 || scene == 5216101 ||
        scene == 5216601 || scene == 5216701;
}
inline constexpr int kVortexSceneCapability = 81;
inline constexpr bool IsVortexScene(int scene) {
    return scene == 5223601 || scene == 5223701 || scene == 5224101 || scene == 5224401 ||
        scene == 5224601 || scene == 5224901 || scene == 5225101 || scene == 5225401 ||
        scene == 5225601 || scene == 5225801 || scene == 5226001 || scene == 5226201 ||
        scene == 5226701 || scene == 5226601 || scene == 5226501 || scene == 5226401 ||
        scene == 5226801 || scene == 5227501 || scene == 5227401 || scene == 5227301 ||
        scene == 5227201 || scene == 5227601;
}
inline constexpr int kTrigramsSceneCapability = 80;
inline constexpr bool IsTrigramsScene(int scene) {
    return scene == 5228201 || scene == 5228401 || scene == 5228701 || scene == 1302201 ||
        scene == 1351501 || scene == 5229201 || scene == 5229701 || scene == 5230001 ||
        scene == 5243601;
}
inline constexpr int kBondsSceneCapability = 79;
inline constexpr bool IsBondsScene(int scene) {
    return scene == 5211801 || scene == 5212001 || scene == 5212201 || scene == 5212501 ||
        scene == 4310001 || scene == 5212901 || scene == 5213001 || scene == 5213101 ||
        scene == 5213102 || scene == 5213601 || scene == 5213602 || scene == 5214001 ||
        scene == 5214101 || scene == 5214201 || scene == 5214301 || scene == 5214801 ||
        scene == 5215001 || scene == 5215002 || scene == 5215003 || scene == 5215004 ||
        scene == 5215005;
}
inline constexpr int kSinsSceneCapability = 78;
inline constexpr bool IsSinsScene(int scene) {
    return scene == 5208001 || scene == 5208101 || scene == 5208401 || scene == 5208501 ||
        scene == 5208901 || scene == 5209101 || scene == 5209201 || scene == 5209401 ||
        scene == 5209501 || scene == 5209601 || scene == 5210001 || scene == 5210201 ||
        scene == 5210801 || scene == 5210802 || scene == 5211201;
}
inline constexpr int kWonderSceneCapability = 77;
inline constexpr bool IsWonderScene(int scene) {
    return scene == 40001 || scene == 1553901 || scene == 1558701 || scene == 1559001 ||
        scene == 1558901 || scene == 3000101 || scene == 3202501 || scene == 3204601 ||
        scene == 3203401 || scene == 3204701 || scene == 3205501 || scene == 3206001 ||
        scene == 3206401;
}
inline constexpr int kSenroSceneCapability = 76;
inline constexpr bool IsSenroScene(int scene) {
    return scene == 1103601 || scene == 1556901 || scene == 1559701 || scene == 1559801 ||
        scene == 1559901 || scene == 1554401 || scene == 1103202 || scene == 1103201;
}
inline constexpr int kVillageSceneCapability = 75;
inline constexpr bool IsVillageScene(int scene) {
    return scene == 5216901 || scene == 5217401 || scene == 5218201 || scene == 5219201 ||
        scene == 5219401 || scene == 5219701 || scene == 5220401;
}
inline constexpr int kHillsideSceneCapability = 74;
inline constexpr bool IsHillsideScene(int scene) {
    return scene == 420101 || scene == 5200301 || scene == 5200901 || scene == 5201601 ||
        scene == 5203101 || scene == 5203401 || scene == 5203701 || scene == 5204001 ||
        scene == 5204201 || scene == 5204601 || scene == 5204701;
}
inline constexpr int kBaptismSceneCapability = 73;
inline constexpr bool IsBaptismScene(int scene) {
    return scene == 5205201 || scene == 5205301 || scene == 5205901 || scene == 5206301 ||
        scene == 5206302 || scene == 5206303 || scene == 5206304 || scene == 5206601 ||
        scene == 5206701 || scene == 5206801 || scene == 5206901 || scene == 5207101 ||
        scene == 5207501 || scene == 5207601 || scene == 5207701;
}
inline constexpr int kDawnSceneCapability = 72;
inline constexpr bool IsDawnScene(int scene) {
    return scene == 5231501 || scene == 5233001 || scene == 5233301 || scene == 5233401 ||
        scene == 5233501 || scene == 5233701 || scene == 5233801 || scene == 5233901 ||
        scene == 5234001 || scene == 5234301 || scene == 5234601 || scene == 5234801 ||
        scene == 5234802 || scene == 5234803 || scene == 5234804;
}
inline constexpr int kSingerSceneCapability = 71;
inline constexpr bool IsSingerScene(int scene) {
    return scene == 5998201 || scene == 5998202 || scene == 5998203 || scene == 5998204 ||
        scene == 5975201 || scene == 5998801 || scene == 5998501 || scene == 5998401 ||
        scene == 5998802 || scene == 5999201 || scene == 5975901 || scene == 5975902 ||
        scene == 5976101;
}
inline constexpr int kAmberSceneCapability = 70;
inline constexpr bool IsAmberScene(int scene) {
    return scene == 5956001 || scene == 5951001 || scene == 5970701 || scene == 5950201 ||
        scene == 5971601 || scene == 5971401 || scene == 5971602 || scene == 5971603 ||
        scene == 5973701 || scene == 5974301 || scene == 5974401 || scene == 5974302 ||
        scene == 5974101;
}
inline constexpr int kMedalSceneCapability = 69;
inline constexpr bool IsMedalScene(int scene) {
    return scene == 3324901 || scene == 3700201 || scene == 3700401 || scene == 3500101 ||
        scene == 3500401 || scene == 3500501 || scene == 3500601 || scene == 3500801 ||
        scene == 3311801 || scene == 3401901 || scene == 3402401 || scene == 3402201 ||
        scene == 4603901 || scene == 4604001 || scene == 4604101 || scene == 4604201 ||
        scene == 4604301 || scene == 4319301 || scene == 4603101 || scene == 4603201 ||
        scene == 4604701 || scene == 4398201 || scene == 4377201 || scene == 4397401 ||
        scene == 4703201 || scene == 4606501 || scene == 4605801 || scene == 4606001 ||
        scene == 3360001 || scene == 3360101 || scene == 3360201 || scene == 3360301 ||
        scene == 3360501 || scene == 3360601 || scene == 3360701 || scene == 3360801 ||
        scene == 3360802;
}
inline constexpr int kDragonSceneCapability = 68;
inline constexpr bool IsDragonScene(int scene) {
    return scene == 4601001 || scene == 4601002 || scene == 4701701 || scene == 4601801 ||
        scene == 4802501 || scene == 4701901 || scene == 4702101 || scene == 4702301 ||
        scene == 4702501 || scene == 4381001 || scene == 4702901 || scene == 4801201 ||
        scene == 4383001 || scene == 5110001 || scene == 5110201;
}
inline constexpr std::size_t kAilmentResistanceCount = 8;
inline constexpr std::size_t kInstantDeathResistance = kAilmentResistanceCount;
inline constexpr std::size_t kAttributeDownResistance = kAilmentResistanceCount + 1;
inline constexpr std::size_t kStatusResistanceCount = kAilmentResistanceCount + 2;
using AilmentResistances = std::array<int, kStatusResistanceCount>;
inline constexpr std::array<std::wstring_view,kStatusResistanceCount> kAilmentNames{
    L"中毒",L"昏睡",L"石化",L"混乱",L"冻结",L"气绝",L"封技",L"封魔",L"即死",L"属性降低"
};
struct CombatAttributes { int magicAttack=0, magicDefense=0; };
struct CombatDistances { int movement=0, range=1; };
inline constexpr std::size_t kMaxUnitStatuses = 32;
inline constexpr int kCpResourceLimit = 200;
inline constexpr int kCpItemMode = 2;
enum class Kind { Wait, Move, Attack, Skill, Interrupt, Defend, Escape, Item = 7, Pet = 8, Transform = 9, Link = 10 };
enum class Phase { Instant, Cast, Release, Fizzle };
enum class EscapeResult { Failed, Escaped, Feigned };
enum class ItemKind { Recovery, Bomb, Seal };
enum class Aim { Enemy, Ally, Ground, Automatic };
enum class Recipients { Enemy, Ally, Self, All, Battlefield };
enum class Preparation { None, Physical, Magic };
enum class Shape { Single, Circle, Line, Fan, All };

struct Area {
    Shape shape = Shape::Single;
    int diameter = 0;
    int width = 0;
    int length = 0;
    int radius = 0;
    bool unitTarget = false;
    bool fromTemplate = false;
    bool gridLength = false;
    bool centeredRow = false;
    std::optional<std::array<std::vector<std::pair<int, int>>, 8>> offsetsByDirection;
    bool extended = false;
};

inline bool CircleContainsOffset(int diameter, int dx, int dy, bool extended = false)
{
    const int span = extended ? diameter : diameter - 1;
    return diameter > 0 && 4 * (dx * dx + dy * dy) <= span * span;
}

struct Timing {
    std::uint64_t at = 0;
    std::uint64_t order = 0;
    std::optional<std::uint64_t> releaseAt;
    std::uint64_t releaseOrder = 0;
    bool atEstimated = false;
};

enum class SkillMenu { Crafts, Magic };
enum class MagicSchool { Unknown = -1, Earth, Water, Fire, Wind, Time, Space, Mirage };
inline constexpr int kMagicSchoolCount = static_cast<int>(MagicSchool::Mirage) + 1;
inline constexpr int kAllMagicSchools = kMagicSchoolCount;
inline constexpr int kMagicFilterCount = kMagicSchoolCount + 1;

inline constexpr bool IsKnifeVolleyTech(int tech) { return tech >= 170 && tech <= 184; }
inline constexpr bool IsBowVolleyTech(int tech) { return (tech >= 9500 && tech <= 9514) || tech == 9551; }
inline constexpr int MinimumVolleyTargets(int tech, int shots, int available)
{
    const int distinct = shots < available ? shots : available;
    // 乱射的副目标可能重复。首箭打主目标，有副目标时下一箭一定另外选敌。
    return IsBowVolleyTech(tech) && distinct > 2 ? 2 : distinct;
}
inline constexpr bool IsMobileVolleyTech(int tech) {
    return IsKnifeVolleyTech(tech) || (tech >= 400 && tech <= 414) || tech == 432
        || tech == 450 || tech == 451 || IsBowVolleyTech(tech);
}

struct Skill {
    int tech = 0;
    std::wstring name;
    int command = -1;
    int level = 0;
    int effectCommand = -1;
    int range = 0;
    int radius = 0;
    int cast = 0;
    int recovery = 0;
    int push = 0;
    int mp = 0;
    int cp = 0;
    int cpOwner = -1;
    bool mpKnown = false;
    bool cpKnown = false;
    bool free = false;
    bool move = false;
    int moveBonus = 0;
    bool unlimitedRange = false;
    Aim aim = Aim::Enemy;
    Recipients recipients = Recipients::Enemy;
    Preparation prepare = Preparation::None;
    Area area;
    int skillSlot = -1;
    int subSlot = -1;
    // 可选增量字段：旧服务端保留原列表，不根据费用猜武器/职业资格。
    bool menuMetadata = false;
    bool magic = false;
    bool usesCp = false;
    bool eligible = true;
    MagicSchool school = MagicSchool::Unknown;
    bool melee = false;
    bool shotsEstimated = false;
    int shotsMin = 0, shotsMax = 0; // 服务端确认的气功弹或飞刀乱舞，含主目标。
    int statusIdentity = -1, statusChance = 0, statusTurns = 0;
    int hitSchool = -1; // 未提供、无属性 0 或单系 1..7。
    bool comboAim = false; // 扇区只约束附加目标。
};

struct TacticsSkill {
    int tech = 0;
    int command = -1;
    int level = 0;
    std::wstring name;
};

struct Stance {
    int command = -1;
    int target = -1;
    int guardReach = 1;
};

struct StatusEffect {
    int kind = 0;
    int value = 0;
    int turns = 0;
    int sourceTech = 0;
    int sourceUnit = -1;
};

struct EnemyIntel {
    int level=0, attack=0, defense=0, agility=0, movement=0;
};

struct Unit {
    int nameColor = -1;
    int id = -1; // 原战斗显示位。移动和击退只改变 cell。
    int owner = -1; // 可提交指令的真人显示位。
    int master = -1; // 佣兵宠物实际所属的佣兵显示位。
    int cell = -1;
    int size = 1;
    int actions = 1;
    int facing = -1;
    std::wstring name;
    std::optional<int> race;
    int graphic = 0;
    int hp = 0, maxHp = 0;
    int mp = 0, maxMp = 0;
    int cp = 0, maxCp = 0;
    std::optional<int> level;
    bool hasInterrupt = false;
    int range = 0;
    bool enemy = false;
    bool mercenary = false; // 临时佣兵；保持独立于宠物的协议身份。
    bool pushImmune = false;
    bool defending = false;
    bool escaped = false;
    bool swapConsent = false, swapTarget = false;
    bool copied = false;
    std::optional<Stance> stance;
    unsigned protection = 0;
    unsigned ailments = 0;
    std::vector<StatusEffect> arcaneEffects;
    std::vector<StatusEffect> effects;
    std::vector<StatusEffect> statusExtras; // 独立状态字段的显示投影，不参与技能判定。
    bool unifiedStatus = false;
    int attributeDance = 0;
    int reversal = 0;
    int taunt = 0, tauntSource = -1;
    bool revivable = false;
    Timing timing;
    std::vector<Skill> skills;
    std::vector<TacticsSkill> tacticsSkills; // 仅供编辑，不参与战斗指令资格与预览。
    bool transformed = false;
    int transformMode = -1;
    std::optional<AilmentResistances> statusResistances;
    bool instantDeathResistanceKnown=false;
    bool attributeDownResistanceKnown=false;
    std::optional<CombatAttributes> combatAttributes;
    std::optional<EnemyIntel> intel;
    int darkness=0;
    int cleanseCount = 0, poisonTick = 0, darkValue = -30, skipTurns = 0;
    std::array<int, 5> statusWards{}; // 硬控、混乱、遗忘、封技、封魔
    bool statusBoss = false, mechanicWard = false;
    int oathGuard = -1; // 被保护者持有骑士的战斗槽，不占原生护卫姿态。
    bool marchReady = false; // 本轮能被急行令提前；实际范围由预览模板决定。
    int lanceCharges = 0; // 非零表示枪阵，所有受护者共享骑士的剩余次数。
    int dualForm = 0, formTurns = 0; // 两仪化身：1 攻、2 守，按自身行动计时。
    int mercenarySlot = -1, mercenaryJob = -1; // 主人的名册位与职业系，旧服不提供时保持手动。
    std::uint64_t mercenaryTacticsId = 0; // 仅主人可见的持久实例身份；缺省不能保存策略。
    std::uint64_t tacticalIncarnation = 0; // 当前战斗入场代次；缺省不能复用单位目标。
    int insightTurns = 0, affinityMask = 0; // 洞察公开的优势系，低位起依次为地水火风，全平为 15。
    bool melee = false;
    int petTrait = 0; // 仅服务端确认的出战宠原型，缺省无天性。
    int petShield = 0; // 服务端确认的天性护盾，主人及队友也可能获得。
    int petSlot = -1; // 仅操作者可见，按实际主人区分的随身原槽。
    std::string petTag; // 仅用于本角色的私有按键与策略，不展示、不导出。
    int linkLearned = -1, linkRank = 0, linkState = 1, linkConsent = 0;
    std::array<std::uint64_t, 4> linkAt{};
    bool boomerang = false; // 普攻按整条横线选敌。
    int petCapacity = 0; // 本人或佣兵的调教上限，不能据此推断本轮的增派权限。
    std::optional<std::array<int, 7>> elementRates; // 地水火风时空幻，当前实际受伤百分比。
    int attackSchool = 0, enchantTurns = 0;
    bool showRates = false; // 仅服务端确认的友方、洞察或专场可展开全部倍率。
    bool knife = false; // 普攻沿纵列最多穿透一名敌人。
    bool projectileBlocked = false; // 服务端当前不把该单位纳入投掷或移动射击的候选池。
    int wallState = 0; // 铜墙铁壁，1 未分担，2 已分担，3 主人与操作者不同。
    // -1 为未下发物种特性，0 为禁足等真实零移动。与原有宠物天性分别生效。
    int speciesMove = -1, speciesShape = 0, speciesTravel = 0;
    bool speciesProjectile = false, speciesPassive = false;
};

std::bitset<kBoardCells> Footprint(int cell, int size);
int FootprintDistance(int first, int firstSize, int second, int secondSize);
bool CanPlaceFootprint(int x, int y, int size, const std::bitset<kBoardCells>& occupied);

inline std::bitset<kBoardCells> Footprint(const Unit& unit) { return Footprint(unit.cell, unit.size); }

inline bool EligibleRecipient(const Unit& unit, bool revive)
{
    return !unit.escaped && (revive ? unit.hp == 0 && unit.revivable : unit.hp > 0);
}

inline bool IsBattleCharacter(const Unit& unit) { return !unit.enemy && (unit.owner == unit.id || unit.mercenary); }
inline int PetMaster(const Unit& pet) { return pet.master >= 0 ? pet.master : pet.owner; }

inline bool ValidPetTag(std::string_view tag) noexcept
{
    // 第一位是实际主人档案，余下为 UUID 原始字节的十六进制编码。
    return tag.size() >= 3 && tag.size() <= 127 && tag.size() % 2 == 1 &&
        tag.front() >= '0' && tag.front() <= '4' &&
        tag.find_first_not_of("0123456789abcdef", 1) == std::string_view::npos;
}
inline bool CopyCharacter(const Unit& unit) { return IsBattleCharacter(unit); }

inline bool TargetsFallenAlly(const Skill& skill) { return skill.command == 50 || skill.tech == kHomeHymnTech; }

inline int BloodOathCost(const Unit& actor)
{
    const auto cost = static_cast<int>(static_cast<std::int64_t>(actor.maxHp) * 8 / 100);
    return cost > 0 ? cost : 1;
}

inline constexpr int kGuardCommand = 40;

inline bool SelectableSkillRecipient(int command, const Unit& actor, const Unit& recipient)
{
    if (command >= 9800 && command < 9800 + static_cast<int>(kNewCrafts.size())) {
        const auto aim = NewCraft(kFirstNewCraft + command - 9800).aim;
        if (aim == CraftAim::Self) return actor.id == recipient.id;
        if (aim == CraftAim::Pet) return !recipient.enemy && !IsBattleCharacter(recipient) && PetMaster(recipient) == actor.id;
    }
    if (command == JobCraftCommand(kMarchOrderTech) || command == JobCraftCommand(kSmokeVeilTech)
        || command == JobCraftCommand(kLanceWallTech) || command == JobCraftCommand(kDualFormTech)
        || command == JobCraftCommand(kReturnOriginTech))
        return actor.id == recipient.id;
    if (command == JobCraftCommand(kSacredSwapTech)) return actor.id != recipient.id && recipient.swapTarget;
    return ((command != kGuardCommand && command != JobCraftCommand(kOathGuardTech)) || actor.id != recipient.id)
        && (command != kCopyCommand || CopyCharacter(recipient));
}

struct Effect {
    int unit = -1;
    int target = -1;
    int cell = -1;
    int origin = -1;
    int direction = -1;
    int tech = 0;
    int command = -1;
    int level = 0;
    int effectCommand = -1;
    int radius = 0;
    Aim aim = Aim::Enemy;
    Recipients recipients = Recipients::Enemy;
    Preparation prepare = Preparation::None;
    Area area;
    std::optional<int> barrierSide;
    std::bitset<kBoardCells> warningCells; // 只使用服务器明示的落区；示警回执保留出手时的范围。
};

struct BossWarning {
    enum class Kind { Duel, Barrage };
    Kind kind;
    int inner, outer;
};

struct Cast : Effect {
    std::uint64_t releaseAt = 0, releaseOrder = 0;
    std::uint64_t nextAt = 0, nextOrder = 0;
    std::optional<BossWarning> bossWarning;
};

struct Push {
    int unit = -1;
    int from = -1;
    int to = -1;
};

enum class Reaction { None, Reflect, Absorb, Nullify };

struct Contact {
    int unit = -1;
    bool hit = false;
    int source = -1;
    int intended = -1;
    int guard = -1;
    bool counter = false;
    Reaction reaction = Reaction::None;
    int ailment = -1;
    bool linked = false;
    bool returning = false;
    bool physicalProtection = false;
    bool rebirthGuard = false;
    bool acidGuard = false;
    int acidWear = 0;
    int equipBreak = 0;
    int reviveCell = -1;
    int craftStep = 0; // 职业战技的直接段从 1 起算，反击与普通接触保持 0。
    int hpAfter = -1; // 职业战技含反击均有实际受体的段后 HP；其余接触保留 -1。
    bool barrierBlocked = false; // 只标记这一段的屏障阻挡，不能据此推断同一受体的其他段。
    bool oathGuard = false; // 普通攻击等也可能触发誓约代挡，受体以本次接触为准。
};

struct BounceOut {
    int unit = -1;
    int source = -1;
};

struct ItemAction {
    ItemKind type = ItemKind::Recovery;
    int mode = 0;
    bool captured = false;
    int diameter = 1;
};

struct PetAction {
    int unit = -1;
    bool removed = false;
    bool added = false;
};

struct AssassinAction {
    int tech = 0;
    int targetCell = -1;
    int facing = -1;
    int rear = -1;
    int landing = -1;
};

using DanceMove = Push;

struct DanceResult {
    int effect = 0;
    int focus = -1;
    std::vector<DanceMove> moves;
    std::vector<int> departed;
};

struct StatusRecovery {
    int before = 0;
    int after = 0;
    int grade = 0;
};

struct CpRecovery {
    int unit;
    int before;
    int after;
};

struct StealResult {
    int result = 0;
    bool physical = false;
};

struct StatusNotice { int unit, kind, amount; };

struct Action : Effect {
    Kind kind = Kind::Wait;
    Phase phase = Phase::Instant;
    std::vector<int> path;
    std::vector<Contact> contacts;
    std::vector<BounceOut> bounceOut;
    std::vector<int> recalledPets;
    std::vector<int> summoned;
    std::optional<EscapeResult> escape;
    std::optional<ItemAction> item;
    std::optional<PetAction> pet;
    std::optional<Push> push;
    std::vector<Push> pushes;
    std::optional<AssassinAction> assassin;
    std::optional<StatusRecovery> statusRecovery;
    std::vector<StatusNotice> statusNotices;
    std::vector<CpRecovery> cpRecoveries;
    std::optional<DanceResult> dance;
    std::optional<StealResult> steal;
    int interrupted = -1;
    std::vector<int> interruptedUnits;
    bool sealedMagic = false;
    std::bitset<kBattleSlots> barrierBlocks;
    int transformMode = -1;
    std::vector<int> craftAllies; // 服务端确认获得职业增益的实际槽位。
    std::vector<int> craftTriggers; // 实际触发附效的槽位，可能是敌方，也可能是友方。
    int craftHpCost = 0;
    int craftDrain = 0;
    std::vector<int> leafBreaks; // 本次行动真正消耗一叶结界的单位，包括普通攻击等非战技行动。
    int craftForm = 0, craftElement = 0;
    std::vector<int> linkMembers;
    int rollPct = 0;       // 回力标整次出手共用的倍率。
    int retargetFrom = -1; // 释放前死亡的原目标，失效时无新目标。
    std::array<int, kBattleSlots> overkill{}; // 只供致死飘字与回顾使用，不参与生命同步。
    int knifePct = 0;
};

inline bool IsEnemyEscape(const Action& action)
{
    return action.kind == Kind::Escape && action.unit >= kBattleSlots / 2 && action.unit < kBattleSlots;
}

inline bool IsEquipBreakPrimary(const Action& action, const Contact& contact)
{
    return action.kind == Kind::Skill && action.command == kEquipBreakCommand
        && action.tech >= 8500 && action.tech <= 8509
        && (action.phase == Phase::Instant || action.phase == Phase::Release)
        && !contact.counter && contact.source == action.unit && contact.unit == action.target
        && contact.guard < 0 && contact.reaction == Reaction::None
        && (contact.intended < 0 || contact.intended == action.target);
}

struct Prediction {
    Timing timing;
    int tech = 0;
    int range = 0;
    int push = 0;
    int cp = 0;
    int mp = 0;
    int cpOwner = -1;
    bool cpKnown = false;
    bool mpKnown = false;
    bool free = false;
    bool unlimitedRange = false;
    bool available = false;
    Aim aim = Aim::Enemy;
    Recipients recipients = Recipients::Enemy;
    Area area;
};

struct Preview {
    Prediction wait, move, attack, interrupt;
    std::optional<Prediction> defend;
    std::optional<Prediction> escape;
    std::vector<Prediction> skills;
};

struct Ground {
    int mapType = 0;
    int mapId = 0;
    int originX = 0;
    int originY = 0;
    int arena = 0; // 0 原景，1 加宽走廊，2 侧路厅
    int theme = 0;
    bool passAllies = false;
    int bossScene = 0;
};

struct ItemOption {
    int slot = -1;
    std::uint64_t key = 0;
    ItemKind type = ItemKind::Recovery;
    int range = 0;
    int diameter = 1;
    Timing timing;
    std::wstring name;
    int graphic = 0;
    int count = 0;
};

struct PetSlotInfo {
    std::wstring name;
    std::wstring_view relation; // 只引用六档本地文字。
    int loyalty = -1;
    int graphic = 0;
    std::wstring reason;
};

struct PetOption {
    int slot = -1;
    std::uint64_t key = 0;
    int cell = -1;
    Timing timing;
    std::wstring name;
    int graphic = 0;
    int out = -1; // -1 为增派，非负值为选中的离场宠物显示位。
    std::vector<int> giveTo;
};

struct ElementField {
    int mode = 0;
    int strength = 0;
    std::uint64_t until = 0;

    bool operator==(const ElementField&) const = default;
};

struct Barrier {
    int tech = 0;
    std::uint64_t until = 0;
};

enum class AtBonusKind { None, Hp, Mp, Cp, Critical };

inline std::wstring_view AtBonusLabel(AtBonusKind kind)
{
    switch (kind) {
    case AtBonusKind::Hp: return L"HP";
    case AtBonusKind::Mp: return L"MP";
    case AtBonusKind::Cp: return L"CP";
    case AtBonusKind::Critical: return L"必杀";
    case AtBonusKind::None: return {};
    }
    return {};
}

struct AtBonusAward {
    std::uint64_t serial;
    int unit;
    AtBonusKind kind;
    int before, after;

    bool operator==(const AtBonusAward&) const = default;
};

struct AtBonusTrack {
    std::uint64_t cursor = 0;
    bool boss = false;
    int current = -1;
    std::array<AtBonusKind, 12> slots {};
    std::optional<AtBonusAward> award;
};

struct Snapshot {
    std::uint64_t lease = 0, sequence = 0, revision = 0, now = 0;
    std::uint64_t wave = 1;
    std::array<char, 32> serverInstance {}; // 旧服务端不提供此字段。
    int leader = -1;
    int owner = -1, active = -1;
    int movement = 0, timeout = 0, remaining = 0;
    bool inputPending = false;
    bool opening = false;
    bool leftBattle = false;
    std::optional<Ground> ground;
    std::optional<ElementField> elementField;
    std::array<std::optional<Barrier>, 2> barriers;
    std::bitset<kBoardCells> blocked;
    std::bitset<kBoardCells> lowObstacles; // 仅含服务器明确标出的低障，不能落脚。
    std::vector<Unit> units;
    std::vector<Cast> casts;
    std::optional<Preview> preview;
    std::optional<int> bagPage;
    std::optional<int> bagPages;
    std::optional<std::vector<ItemOption>> items;
    std::optional<std::vector<PetOption>> pets;
    std::optional<std::array<std::optional<PetSlotInfo>, 5>> petSlots;
    int petTraining = -1, petNext = 0; // 私有行动菜单。-1 表示服务器未提供调教信息。
    std::optional<Action> action;
    std::optional<AtBonusTrack> atBonus;
    bool playAtAward = false; // 只在连续收到的新领奖演出帧标记。
    std::uint64_t presentationSoundEpoch = 0; // 本地接收时的前台代次，不序列化；切页／初始同步不补播旧音效。
    bool unifiedAilments = false;
    bool craftShowcase = false; // 旧服及普通遭遇未声明时不开放演练。
    bool professionCrafts = false; // 同场全员支持且服务端明示后开放实战。
    bool professionCrafts2 = false;
    bool professionCrafts3 = false;
    bool professionCrafts4 = false;
    bool mercenaryActors = false;
    bool petRoster = false; // 服务器按本场全队能力确认六席规则。
    bool multiPet = false;
    int rosterPeople = 0; // 开场锁定的人物席，退出后不可改成宠物席。
    std::vector<int> seatHolds; // 每个预约独占一席，同一人物可重复。
    bool knightCrafts = false;
    bool sixSeatRules = false;
    bool statusV2 = false;
    bool newCrafts = false;
    bool linkEnabled = false;
    std::array<int, kBattleSlots> resonancePreview{}; // 本轮可选主目标的预测系别，0 表示不可选。
    int openingSteps = 0;
    bool strikePass = false;
    std::vector<int> traitChoices;
    bool traitPaths=false;
    std::vector<int> traitMoves,traitAttacks;
    std::vector<int> traitMoveSteps,traitAttackSteps,traitAttackOrigins;
    std::vector<int> traitEvents;  // 此次修订实际触发的天性原型。
    std::int64_t wallShared = 0; // 同一动作已成功分担的合计。
};

inline constexpr bool IsPurifySpell(int tech) { return tech == 96078 || tech == 96079; }

inline bool CanCleanse(const Unit& unit)
{
    return EligibleRecipient(unit, false) && unit.cleanseCount > 0;
}

inline bool JobCraftEnabled(const Snapshot& state, int tech)
{
    if (IsNewCraft(tech)) return state.sixSeatRules && state.newCrafts && (tech != kPurifyTech || state.statusV2);
    return IsJobCraftTech(tech) && state.professionCrafts
        && (tech < kPinArrowTech || state.professionCrafts2)
        && (tech < kLanceWallTech || state.professionCrafts3)
        && (tech < kResonanceTech || state.professionCrafts4)
        && (tech < kSacredSwapTech || state.knightCrafts);
}

inline std::uint64_t AtBonusCursor(const Snapshot& snapshot)
{
    return snapshot.atBonus ? snapshot.atBonus->cursor : 0;
}

inline const AtBonusAward* LatestAtBonusAward(const Snapshot& snapshot)
{
    if (!snapshot.atBonus || !snapshot.atBonus->award || snapshot.atBonus->cursor == 0) return nullptr;
    const auto& award = *snapshot.atBonus->award;
    return award.serial == snapshot.atBonus->cursor - 1 ? &award : nullptr;
}

inline const PetOption* FindPetAction(const Snapshot& snapshot, int out, int tech)
{
    if (!snapshot.pets) return nullptr;
    for (const auto& pet : *snapshot.pets) {
        if (pet.out != out || pet.slot != (tech >= 256 ? 255 : tech)) continue;
        if (tech < 256) return &pet;
        for (const auto id : pet.giveTo) if (tech == 256 + id) return &pet;
    }
    return nullptr;
}

// 战中换宠不改地图的默认出战槽。仅旧协议且单宠可收回时，才可借原出战标记关联。
inline const Unit* FindOwnedBattlePet(const Snapshot& snapshot, int master, int slot, bool legacyActive)
{
    if (slot < 0 || slot >= 5) return nullptr;
    const Unit* legacy = nullptr;
    for (const auto& unit : snapshot.units) {
        if (unit.enemy || unit.escaped || IsBattleCharacter(unit) || unit.owner != snapshot.owner ||
            PetMaster(unit) != master) continue;
        if (unit.petSlot == slot) return &unit;
        if (!snapshot.petRoster && unit.petSlot < 0 && legacyActive) {
            if (legacy) return nullptr;
            legacy = &unit;
        }
    }
    if (legacy && master == snapshot.active && snapshot.pets)
        for (const auto& option : *snapshot.pets) if (option.slot == 255) return legacy;
    return nullptr;
}

inline const Unit* FindUnit(const Snapshot& snapshot, int id)
{
    for (const auto& unit : snapshot.units) {
        if (unit.id == id) return &unit;
    }
    return nullptr;
}

// 点名者走出红区仍保持锁定；只有到释放时才由服务端判定是否化解。
inline const Unit* BossWarningTarget(const Snapshot& shown, const Cast& cast)
{
    if (!cast.bossWarning || cast.target < 0) return nullptr;
    const auto* caster = FindUnit(shown, cast.unit);
    const auto* target = FindUnit(shown, cast.target);
    if (!caster || !caster->enemy || !EligibleRecipient(*caster, false) || caster->cell != cast.origin
        || !target || target->enemy || !EligibleRecipient(*target, false)
        || target->cell < 0 || target->cell >= kBoardCells) return nullptr;
    return target;
}

struct ControlsState;
struct ViewState;

// 单个连接的战棋状态。latest 用于交互校验，frames 供画面按顺序播放。
struct BattleSession {
    BattleSession();
    ~BattleSession();

    struct SubmittedAction {
        std::uint64_t lease;
        std::uint64_t sequence;
        int actor;
        Kind kind;
        int tech, target;
        std::uint64_t key;
        bool operator==(const SubmittedAction&) const = default;
    };

    struct ConfirmedAction {
        SubmittedAction command;
        std::uint64_t identity;
        std::uint64_t targetIdentity = 0;
    };

    struct ReadyInput {
        std::uint64_t lease, sequence, wave, revision;
        int actor;
        bool operator==(const ReadyInput&) const = default;
    };

    std::optional<Snapshot> latest;
    std::deque<Snapshot> frames;
    std::optional<ReadyInput> inputReady;
    std::uint64_t receivedAtMs = 0;
    std::uint64_t closedLease = 0;
    std::optional<int> pendingBagPage;
    int playerSkillScroll = 0;
    int petSkillScroll = 0;
    std::array<int, 2> magicSchool{kAllMagicSchools, kAllMagicSchools};
    std::array<std::array<int, kMagicSchoolCount>, 2> magicSkillScroll{};
    std::wstring feedback;
    std::uint64_t traitNoticeLease = 0, traitNoticeRevision = 0, traitNoticeUntil = 0;
    std::wstring traitNotice;
    // 当前波最近的触发记录。一次轮询可能跨过多个敌方行动。
    struct TraitRecord { std::uint64_t revision; std::vector<int> events; };
    std::deque<TraitRecord> traitHistory;
    bool announced = false;
    bool submitted = false;
    std::optional<SubmittedAction> pendingSubmission; // 只在实际发送会话跟踪请求与拒绝回复。
    std::array<std::optional<ConfirmedAction>, kBattleSlots> confirmedActions;
    bool ending = false;
    std::unique_ptr<ControlsState> controls;
    std::unique_ptr<ViewState> view;

    [[nodiscard]] bool Active() const noexcept { return latest.has_value() || ending; }
};

// 协议结束和场景切换后释放当前会话的战棋界面状态。
void ResetBattlePresentation(BattleSession& battle) noexcept;

// 由战斗显示页提交，集中操作时经当前行动者会话发送。
// 目标按动作类型传战斗显示位或棋盘格。
// 前序演出和真实操作界面就绪后，由行动者连接启动服务端输入时钟。
bool AcknowledgeInputReady(session::ClientSession& presentation);
bool SubmitAction(session::ClientSession& presentation, Kind kind, int target = -1, int tech = 0,
    std::uint64_t key = 0, const std::vector<int>& linkMembers = {});
bool SelectTacticalBagPage(session::ClientSession& presentation, int page);
void RequestSync(session::ClientSession& session);
void ToggleSwapConsent(session::ClientSession& session);
void ToggleLinkConsent(session::ClientSession& session, int bit);
inline int LinkRankLimit(int rank) { return rank >= 5 ? 4 : rank >= 3 ? 3 : rank >= 1 ? 2 : 0; }

} // namespace cg::tactical

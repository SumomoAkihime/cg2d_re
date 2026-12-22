#include "battle_skill_attack.hpp"
#include "base.hpp"
#include "battle_base.hpp"
#include "battle_effect.hpp"
#include "battle_message.hpp"

#include "battle_scene.hpp"
#include "battle_skill.hpp"
#include "cg/Yobi/YobiRuntime.hpp"
#include "cg/session/ClientSession.hpp"
#include "../world/BattleState.hpp"

#include <array>
#include <bit>
#include <cstdint>

namespace cg::yobi {

namespace detail {

// 426FC0的两组五项原表；由404D90保留S32索引门禁。
static constexpr std::array<std::int32_t, 5> kBattleSkillImages54D710 { // 原常量参考：0x0054D710。
    0x1B293, 0x1B294, 0x1B295, 0x1B296, 0x1B297,
};

static constexpr std::array<std::int32_t, 5> kBattleSkillImages54D724 { // 原常量参考：0x0054D724。
    0x1B29D, 0x1B29E, 0x1B29F, 0x1B2A0, 0x1B2A1,
};

// 原[424620,426F9C)：完整九参攻击目标生产；D01仅次级图号入口置0一次。
// 共享尾/字段与分支见doc/cg2d_battle_attack_targets_spec.md，保留原条件与追加次序。
void TakeBattleMSkillAttackTargets_424620(
    YobiAction* const scene, std::int32_t skill, std::int32_t level,
    const std::int32_t levelIndex, const std::int32_t fpUsed,
    std::int32_t* const sourcePosition, std::int32_t* const initialPosition,
    std::int32_t* const targetPosition, std::int32_t* const redirectedPosition)
{
    constexpr std::array<std::int32_t, 5> kAttackImages54D6D0 {
        0x1B210, 0x1B211, 0x1B212, 0x1B213, 0x1B214
    };
    constexpr std::array<std::int32_t, 5> kAttackImages54D5F4 {
        0x1B1DB, 0x1B1DC, 0x1B1DD, 0x1B1DE, 0x1B1DF
    };
    constexpr std::array<std::int32_t, 5> kAttackImages54D608 {
        0x1B1E0, 0x1B1E1, 0x1B1E2, 0x1B1E3, 0x1B1E4
    };
    constexpr std::array<std::int32_t, 5> kAttackImages54D694 {
        0x1B21A, 0x1B21B, 0x1B21C, 0x1B21D, 0x1B21E
    };
    constexpr std::array<std::int32_t, 5> kAttackImages54D6BC {
        0x1B206, 0x1B20C, 0x1B20D, 0x1B20E, 0x1B20F
    };
    std::int32_t sourceToken;
    std::int32_t firstSource;
    YobiAction* firstCaster;
    std::int32_t targetToken;
    std::int32_t firstTarget;
    std::int32_t* currentTarget;
    std::int32_t clearedMainFlags;
    std::int32_t secondaryPosition;
    std::int32_t redirectToken;
    std::int32_t mainRedirect;
    std::int32_t secondaryToken;
    std::int32_t secondaryConverted;
    std::int32_t secondaryRedirectToken;
    std::int32_t secondaryRedirect;
    std::int32_t movingSource;
    std::int32_t mainAuxIndex;
    std::int32_t mainScanIndex94;
    std::int32_t* mainScan94;
    std::int32_t* initialReactionPosition;
    std::int32_t skill2017SecondaryToken;
    std::int32_t skill2017RedirectToken;
    std::int32_t skill2017Redirect;
    std::int32_t mainScanIndex105;
    std::int32_t* mainScan105;
    std::int32_t mainScanIndexDefault;
    std::int32_t* mainScanDefault;
    std::int32_t skill72SecondaryToken;
    std::int32_t skill72RedirectToken;
    std::int32_t skill72Redirect;
    std::int32_t currentMainFlags;
    std::int32_t criticalPosition;
    std::int32_t secondaryNextTarget;
    std::int32_t originalTargetForSecondary;
    std::int32_t secondaryAuxIndex;
    std::int32_t secondaryScanIndex;
    std::int32_t* secondaryScan;
    std::int32_t secondaryCriticalPosition;
    std::int32_t currentSecondaryFlags;
    std::int32_t mainNextTarget;
    YobiAction* mainCompletedActor;
    std::int32_t mainCompletedTarget;
    std::int32_t skill72CriticalPosition;
    std::int32_t skill72NextTarget;
    std::uint8_t secondaryFlagByte1;
    std::int32_t* initialPositionForSkill72;
    std::int32_t initialSkill72Value;
    std::int32_t skill2017Flags; // 426A7B/426B8B完整W32，426BD2不窄化。
    std::int32_t skill2017Position;
    std::int32_t skill2017CriticalPosition;
    std::int32_t skill2017NextTarget;
    std::int32_t nextSourceToken;
    std::int32_t nextSource;
    std::int32_t* initialPositionAtTail;
    YobiAction* nextInitialActor;
    std::int32_t nextTargetToken;
    std::int32_t nextTarget;
    std::int32_t initialAtTail;
    YobiAction* tailInitialActor;
    BattleEntryEffectRecord effect2017Secondary;
    BattleEntryEffectRecord effect260Main;
    BattleEntryEffectRecord effect2017Redirect;
    BattleEntryEffectRecord effect72Redirect;
    BattleEntryEffectRecord effect72Main;
    BattleEntryEffectRecord effectHighTechnique;
    BattleEntryEffectRecord effect260Secondary;
    BattleEntryEffectRecord effectPrimary;
    BattleEntryEffectRecord effect2017Main;
    BattleEntryEffectRecord effect72Secondary;
    YobiAction* failureScene;
    std::int32_t primaryValue;
    std::int32_t primaryGraphic;
    std::int32_t deferredInitialDeath;
    std::int32_t secondaryGraphic = 0; // D01：cg2g 42496A 已明确在入口清零 var_50，后续轮次复用。
    std::int32_t mainFlag8;
    std::int32_t mainSecondGraphic;
    std::int32_t secondarySecondGraphic;
    std::int32_t nextTargetOrDeathFlag;
    std::int32_t roundCount;
    std::int32_t positionOrFlag;
    std::int32_t skill81Value = 0; // 仅skill==81读取；进入目标循环前已解析同一技能的值。
    std::int32_t mainFirstImages[2];
    std::int32_t secondaryFirstImages[2];
    std::int32_t secondaryValues[2];
    std::int32_t secondarySecondImages[2];
    std::int32_t mainValues[2];
    std::int32_t mainSecondImages[2];
    std::int32_t secondaryFlags;
    std::int32_t lastSecondaryPosition;
    std::int32_t mainFlags;
    // 424931..424999：两次独立索引/坐标采样，S32均值与源位置分别承接。
    std::int32_t coordinateIndex15;
    std::int32_t coordinateIndex5;
    std::int32_t coordinate15;
    std::int32_t coordinate5;
    std::int32_t coordinateSum;
    std::int32_t coordinateSource;

    primaryGraphic = 0;
    roundCount = 0;
    deferredInitialDeath = 0;
    mainSecondGraphic = 0;
    secondarySecondGraphic = 0;
    mainFirstImages[0] = 0;
    mainFirstImages[1] = 0;
    secondaryFirstImages[0] = 0;
    secondaryFirstImages[1] = 0;
    mainSecondImages[0] = 0;
    mainSecondImages[1] = 0;
    secondarySecondImages[0] = 0;
    secondarySecondImages[1] = 0;
    mainValues[0] = 0;
    mainValues[1] = 0;
    secondaryValues[0] = 0;
    secondaryValues[1] = 0;
    sourceToken = TakeBattleMInteger_438F70(scene);
    firstSource = GetBattlePosition_4237E0(sourceToken);
    *initialPosition = firstSource;
    positionOrFlag = firstSource;
    (*sourcePosition) = firstSource;
    if (firstSource == 255)
        return;
    firstCaster = scene->ownerSession->WorldScene().battle.allEntries[firstSource];
    if (!firstCaster) {
// 原函数：0x0043B6C0。
FinishFirstTargetFailure:
        FinishBattleEvent_43B6C0(scene);
        return;
    }
    firstCaster->payload.battleActor->castLevel1040 = level;
    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_FaceFormation);
    if (static_cast<std::uint32_t>(skill) < 2
        || skill == BattleSkill_Parameter_AllOrNothing
        || skill == BattleSkill_Forcecut
        || skill == BattleSkill_Steal
        || skill == BattleSkill_StatusAttackPoison
        || skill == BattleSkill_StatusAttackSleep
        || skill == BattleSkill_StatusAttackStone
        || skill == BattleSkill_StatusAttackInebriety
        || skill == BattleSkill_StatusAttackConfusion
        || skill == BattleSkill_StatusAttackForget
        || skill == BattleSkill_StatusAttackPoison2096
        || skill == BattleSkill_StatusAttackSleep2097
        || skill == BattleSkill_StatusAttackStone2098
        || skill == BattleSkill_StatusAttackInebriety2099
        || skill == BattleSkill_StatusAttackConfusion2100
        || skill == BattleSkill_StatusAttackForget2101
        || skill == BattleSkill_BloodAttack
        || skill == BattleSkill_EnergyDrain
        || skill == BattleSkill_EquipBreakAttack
        || skill == BattleSkill_GoldAttack
        || skill == BattleSkill_Assassin
        || skill == BattleSkill_PanicAttack
        || skill == BattleSkill_GuardBreak
        || skill == BattleSkill_ShortStrike
        || skill == BattleSkill_Taunt
        || skill == BattleSkill_MercyStrike
        || skill == BattleSkill_SwallowSlash) {
        goto AppendInitialGenericCast;
    }
    if (skill == BattleSkill_ShadowHand) {
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySkillActivationEffect);
        scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->image102C = kAttackImages54D6D0[GetBattleValueBand_43BF00(levelIndex + 1)];
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlayConfiguredEffect42);
        goto ReadFirstTarget;
    }
    if (skill == BattleSkill_Recklessness) {
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*initialPosition], BattleAction_PlaySkillActivationEffect);
        scene->ownerSession->WorldScene().battle.allEntries[*initialPosition]->payload.battleActor->image102C = kAttackImages54D5F4[GetBattleValueBand_43BF00(levelIndex + 1)];
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*initialPosition], BattleAction_PlayConfiguredEffect42);
        goto ReadFirstTarget;
    }
    if (skill < BattleSkill_DelayAttack257 || skill >= 4004) {
        if (skill == BattleSkill_Ranbu) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*initialPosition], BattleAction_PlayBombLevelEffect);
            scene->ownerSession->WorldScene().battle.allEntries[*initialPosition]->payload.battleActor->flash1004 = 1;
            goto ReadFirstTarget;
        }
        if (skill != 113)
            goto ReadFirstTarget;
// 原函数：0x004392A0。
AppendInitialGenericCast:
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*initialPosition], BattleAction_PlaySkillActivationEffect);
        goto ReadFirstTarget;
    }
    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*initialPosition], BattleAction_PlaySkillActivationEffect);
    if (skill != BattleSkill_DelayAttack257) {
        if (skill == BattleSkill_DelayAttack258) {
            coordinateIndex15 = cg::world::gBattlePointIndices5536FC[15];
            coordinateIndex5 = cg::world::gBattlePointIndices5536FC[5];
            coordinate15 = scene->ownerSession->WorldScene().battle.graphicPoints[coordinateIndex15][2];
            coordinate5 = scene->ownerSession->WorldScene().battle.graphicPoints[coordinateIndex5][2];
            coordinateSum = coordinate15 + coordinate5;
            coordinateSource = *sourcePosition;
            scene->ownerSession->WorldScene().battle.allEntries[coordinateSource]->payload.battleActor
                ->moveTargetXFE8 = coordinateSum / 2;
            coordinateIndex15 = cg::world::gBattlePointIndices5536FC[15];
            coordinateIndex5 = cg::world::gBattlePointIndices5536FC[5];
            coordinate15 = scene->ownerSession->WorldScene().battle.graphicPoints[coordinateIndex15][3];
            coordinate5 = scene->ownerSession->WorldScene().battle.graphicPoints[coordinateIndex5][3];
            coordinateSum = coordinate15 + coordinate5;
            coordinateSource = *sourcePosition;
            scene->ownerSession->WorldScene().battle.allEntries[coordinateSource]->payload.battleActor
                ->moveTargetYFEC = coordinateSum / 2;
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlayBeginRunFacingMoveTarget);
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_MoveToTargetPosition);
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlayEndRunAndRestoreFacing);
            goto ReadFirstTarget;
        }
        if (skill != BattleSkill_FirstAttack || levelIndex < 9)
            goto ReadFirstTarget;
    }
    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*initialPosition], BattleAction_EnableFlash);
ReadFirstTarget:
    targetToken = TakeBattleMInteger_438F70(scene);
    firstTarget = GetBattlePosition_4237E0(targetToken);
    currentTarget = targetPosition;
    (*targetPosition) = firstTarget;
    if (!scene->ownerSession->WorldScene().battle.allEntries[firstTarget])
        goto FinishFirstTargetFailure;
    scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->castSkill103C = skill;
    scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->castSkillLevel1044 = levelIndex;
    scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->fpUsed1008 = fpUsed;
    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_ConsumeFp);
    mainFlags = TakeBattleMInteger_438F70(scene);
    primaryValue = TakeBattleMInteger_438F70(scene);
    if (skill == BattleSkill_BloodAttack)
        skill81Value = TakeBattleMInteger_438F70(scene);
    if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_HasAuxiliaryGraphics)) != 0)
        TakeBattleMAuxGraphics_43BF30(scene, BattleMAuxGraphicsReadMode_ReadObjectFields, &primaryGraphic, &mainSecondGraphic, mainFirstImages, mainSecondImages, mainValues);
    if (skill == BattleSkill_GuardBreak || skill == BattleSkill_ShortStrike) {
        clearedMainFlags = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(mainFlags) & ~BattleResultFlag_Guard);
        mainFlags = clearedMainFlags;
    }
    secondaryPosition = -1;
    secondaryFlags = 0;
    for (lastSecondaryPosition = -1; ; lastSecondaryPosition = -1) {
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_WaitTargetReady);
        if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Counter)) != 0 || (mainFlags & static_cast<std::int32_t>(BattleResultFlag_CrossCounter)) != 0) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_ApproachEffectTarget);
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlayAttackClashEffect);
            goto SelectSkill260MoveTail;
        }
        if (skill == BattleSkill_Assassin)
            goto SelectSkill260MoveTail;
        if (skill == BattleSkill_Wattack) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_MoveBesideEffectTarget);
// 原函数：0x004392A0。
AppendSkill260Move206:
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_FaceEffectTarget);
            goto AppendPrimaryEffect;
        }
        if (roundCount > 0) {
            movingSource = (*sourcePosition);
            if ((*sourcePosition) == positionOrFlag) {
                if (skill == BattleSkill_FirstAttack) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[movingSource], BattleAction_RushWithTrail);
                    goto AppendPrimaryEffect;
                }
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[movingSource], BattleAction_ApproachEffectTarget);
SelectSkill260MoveTail:
                if (skill != BattleSkill_Wattack)
                    goto AppendPrimaryEffect;
                goto AppendSkill260Move206;
            }
        }
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlayBeginRunFacingEffectTarget);
        if (skill == BattleSkill_FirstAttack)
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_RushWithTrail);
        else
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_MoveTowardTargetOrFormation);
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlayEndRunAndRestoreFacing);
        if (skill == BattleSkill_Taunt) {
            scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->image102C = kAttackImages54D608[GetBattleValueBand_43BF00(levelIndex + 1)];
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlayConfiguredEffect42);
        } else {
            if (skill != BattleSkill_MercyStrike)
                goto SelectSkill260MoveTail;
            scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->image102C = kAttackImages54D694[GetBattleValueBand_43BF00(levelIndex + 1)];
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlayConfiguredEffect42);
        }
// 原函数：0x004392A0。
AppendPrimaryEffect:
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_SavePosition);
        effectPrimary.position3 = primaryValue;
        effectPrimary.position4 = primaryGraphic;
        effectPrimary.flags = static_cast<std::uint32_t>(mainFlags);
        effectPrimary.position = (*currentTarget);
        AppendBattleEffect_439400(scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], effectPrimary);
        positionOrFlag = mainFlags & static_cast<std::int32_t>(BattleResultFlag_Bodyguard);
        if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Bodyguard)) != 0) {
            redirectToken = TakeBattleMInteger_438F70(scene);
            mainRedirect = GetBattlePosition_4237E0(redirectToken);
            *redirectedPosition = mainRedirect;
            AppendBattleRedirect_4242B0(scene, (*sourcePosition), (*currentTarget), mainFlags, primaryValue, mainRedirect);
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*currentTarget)], BattleAction_ReturnToFormation);
            (*currentTarget) = *redirectedPosition;
        }
        switch (skill) {
            case BattleSkill_Wattack:
                if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Success)) != 0) {
                    secondaryToken = TakeBattleMInteger_438F70(scene);
                    secondaryConverted = GetBattlePosition_4237E0(secondaryToken);
                    secondaryPosition = secondaryConverted;
                    lastSecondaryPosition = secondaryConverted;
                    if (secondaryConverted != 255) {
                        failureScene = scene;
                        if (!scene->ownerSession->WorldScene().battle.allEntries[secondaryConverted])
                            goto FinishMidRoundFailure;
                        secondaryFlags = TakeBattleMInteger_438F70(scene);
                        level = TakeBattleMInteger_438F70(scene);
                        if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_HasAuxiliaryGraphics)) != 0)
                            TakeBattleMAuxGraphics_43BF30(scene, BattleMAuxGraphicsReadMode_ReadObjectFields, &secondaryGraphic, &secondarySecondGraphic, secondaryFirstImages, secondarySecondImages, secondaryValues);
                        if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Bodyguard)) != 0) {
                            secondaryRedirectToken = TakeBattleMInteger_438F70(scene);
                            secondaryRedirect = GetBattlePosition_4237E0(secondaryRedirectToken);
                            AppendBattleRedirect_4242B0(scene, (*sourcePosition), secondaryPosition, secondaryFlags, level, secondaryRedirect);
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_ReturnToFormation);
                            effect260Main.position3 = primaryValue;
                            effect260Main.position4 = primaryGraphic;
                            effect260Main.flags = static_cast<std::uint32_t>(mainFlags);
                            secondaryPosition = secondaryRedirect;
                            effect260Main.position = (*targetPosition);
                            lastSecondaryPosition = secondaryRedirect;
                            AppendBattleEffect_439400(scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], effect260Main);
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceEffectAndCast);
                            currentTarget = targetPosition;
                        }
                    }
                }
                goto AppendTechniqueEffects;
            case BattleSkill_PanicAttack:
                scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->attackDebuffType1050 = TakeBattleMInteger_438F70(scene);
                scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->soundId1018 = 260;
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySound1018);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_CastWithTargetMarkers);
                mainAuxIndex = 0;
                mainScanIndex94 = 0;
                mainScan94 = mainFirstImages;
                while (*mainScan94 <= 0) {
                    ++mainScanIndex94;
                    ++mainScan94;
                    if (mainScanIndex94 >= 2)
                        goto AppendMainAuxiliaryEffects;
                }
                mainAuxIndex = mainScanIndex94;
                goto AppendMainAuxiliaryEffects;
            case BattleSkill_GuardBreak:
            case BattleSkill_ShortStrike:
                initialReactionPosition = initialPosition;
                scene->ownerSession->WorldScene().battle.allEntries[*initialPosition]->payload.battleActor->reactionImage1010 = 22341;
                goto AppendInitialReaction;
            case BattleSkill_EnergyDrain:
                initialReactionPosition = initialPosition;
                scene->ownerSession->WorldScene().battle.allEntries[*initialPosition]->payload.battleActor->reactionImage1010 = 22343;
                goto AppendInitialReaction;
            case BattleSkill_GoldAttack:
                initialReactionPosition = initialPosition;
                scene->ownerSession->WorldScene().battle.allEntries[*initialPosition]->payload.battleActor->reactionImage1010 = 22342;
// 原函数：0x004392A0。
AppendInitialReaction:
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*initialReactionPosition], BattleAction_ShowReactionIcon);
AppendTechniqueEffects:
                if (levelIndex >= 9) {
                    switch (skill) {
                        case BattleSkill_DelayAttack257:
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceEffectAndCast);
                            AppendBattleEffectList_4393A0(scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleTiledEffect_Fire, 0, 15);
                            goto AppendTechniqueMainEffect;
                        case BattleSkill_StatusAttackPoisonStrike:
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceEffectAndCast);
                            AppendBattleEffectList_4393A0(scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleTiledEffect_Earth, 0, 15);
                            goto AppendTechniqueMainEffect;
                        case BattleSkill_Wattack:
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceEffectAndCast);
                            AppendBattleEffectList_4393A0(scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleTiledEffect_Water, 0, 15);
                            goto AppendTechniqueMainEffect;
                        case BattleSkill_FirstAttack:
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceEffectAndCast);
                            AppendBattleEffectList_4393A0(scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleTiledEffect_Wind, 0, 15);
// 原函数：0x004392A0。
AppendTechniqueMainEffect:
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_CreateTiledEffect);
                            effectHighTechnique.position3 = primaryValue;
                            effectHighTechnique.position4 = primaryGraphic;
                            effectHighTechnique.flags = static_cast<std::uint32_t>(mainFlags);
                            effectHighTechnique.position = (*currentTarget);
                            AppendBattleEffect_439400(scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], effectHighTechnique);
                            break;
                        default:
                            break;
                    }
                }
                mainAuxIndex = 0;
                mainScanIndexDefault = 0;
                mainScanDefault = mainFirstImages;
                while (*mainScanDefault <= 0) {
                    ++mainScanIndexDefault;
                    ++mainScanDefault;
                    if (mainScanIndexDefault >= 2)
                        goto AppendMainAuxiliaryEffects;
                }
                mainAuxIndex = mainScanIndexDefault;
// 原函数：0x0043BC10。
AppendMainAuxiliaryEffects:
                AppendBattleAuxEffects_43BC10(scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], (*currentTarget), mainFlags, primaryGraphic, mainSecondGraphic, mainFirstImages[mainAuxIndex]);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PerformMeleeAttack);
                break;
            case BattleSkill_Steal:
            case 113:
                secondaryPosition = 0;
                lastSecondaryPosition = 0;
                secondaryFlags = 0;
                level = 0;
                if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Normal)) != 0) {
                    skill72SecondaryToken = TakeBattleMInteger_438F70(scene);
                    secondaryPosition = GetBattlePosition_4237E0(skill72SecondaryToken);
                    lastSecondaryPosition = secondaryPosition;
                    secondaryFlags = TakeBattleMInteger_438F70(scene);
                    level = TakeBattleMInteger_438F70(scene);
                    if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_HasAuxiliaryGraphics)) != 0)
                        TakeBattleMAuxGraphics_43BF30(scene, BattleMAuxGraphicsReadMode_ReadObjectFields, &secondaryGraphic, &secondarySecondGraphic, secondaryFirstImages, secondarySecondImages, secondaryValues);
                    if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Bodyguard)) != 0) {
                        skill72RedirectToken = TakeBattleMInteger_438F70(scene);
                        skill72Redirect = GetBattlePosition_4237E0(skill72RedirectToken);
                        secondaryPosition = AppendBattleRedirect_4242B0(scene, (*sourcePosition), secondaryPosition, secondaryFlags, level, skill72Redirect);
                        lastSecondaryPosition = secondaryPosition;
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceEffectAndCast);
                        effect72Redirect.position3 = primaryValue;
                        effect72Redirect.position4 = primaryGraphic;
                        effect72Redirect.flags = static_cast<std::uint32_t>(mainFlags);
                        effect72Redirect.position = (*targetPosition);
                        AppendBattleEffect_439400(scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], effect72Redirect);
                    }
                }
                if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Normal)) != 0) {
                    if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Bodyguard)) == 0)
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceLinkedCast);
                    scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->targetPosition100C = (*targetPosition);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_FaceTargetFormationPoint);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_EnableFlash);
                    scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->soundId1018 = 110;
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySound1018);
                    if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Bodyguard)) != 0)
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceLinkedCast);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceEffectAndCast);
                    effect72Secondary.position3 = level;
                    effect72Secondary.position4 = secondaryGraphic;
                    effect72Secondary.position = secondaryPosition;
                    effect72Secondary.flags = static_cast<std::uint32_t>(secondaryFlags);
                    AppendBattleEffect_439400(scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], effect72Secondary);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_RushAndResolveHitWithin16Ticks);
                    effect72Main.position3 = primaryValue;
                    effect72Main.position4 = primaryGraphic;
                    effect72Main.flags = static_cast<std::uint32_t>(mainFlags);
                    effect72Main.position = (*targetPosition);
                    AppendBattleEffect_439400(scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], effect72Main);
                    if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_BounceOut)) == 0 && (secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) == 0) {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_FaceTargetFormationPoint);
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySound1018);
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_MoveForward16Ticks);
                    }
                } else {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_TurnLeftThenRight);
                    scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->targetPosition100C = (*targetPosition);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_FaceTargetFormationPoint);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_EnableFlash);
                    scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->soundId1018 = 110;
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySound1018);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceLinkedCast);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_MoveForward16Ticks);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_FaceTargetFormationPoint);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySound1018);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_MoveForward16Ticks);
                }
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_DisableFlash);
                currentTarget = targetPosition;
                break;
            case BattleSkill_ShadowHand:
                secondaryPosition = 0;
                lastSecondaryPosition = 0;
                secondaryFlags = 0;
                level = 0;
                if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Normal)) != 0) {
                    skill2017SecondaryToken = TakeBattleMInteger_438F70(scene);
                    secondaryPosition = GetBattlePosition_4237E0(skill2017SecondaryToken);
                    lastSecondaryPosition = secondaryPosition;
                    secondaryFlags = TakeBattleMInteger_438F70(scene);
                    level = TakeBattleMInteger_438F70(scene);
                    if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_HasAuxiliaryGraphics)) != 0)
                        TakeBattleMAuxGraphics_43BF30(scene, BattleMAuxGraphicsReadMode_ReadObjectFields, &secondaryGraphic, &secondarySecondGraphic, secondaryFirstImages, secondarySecondImages, secondaryValues);
                    if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Bodyguard)) != 0) {
                        skill2017RedirectToken = TakeBattleMInteger_438F70(scene);
                        skill2017Redirect = GetBattlePosition_4237E0(skill2017RedirectToken);
                        secondaryPosition = AppendBattleRedirect_4242B0(scene, (*sourcePosition), secondaryPosition, secondaryFlags, level, skill2017Redirect);
                        lastSecondaryPosition = secondaryPosition;
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceEffectAndCast);
                        effect2017Redirect.position3 = primaryValue;
                        effect2017Redirect.position4 = primaryGraphic;
                        effect2017Redirect.flags = static_cast<std::uint32_t>(mainFlags);
                        effect2017Redirect.position = (*currentTarget);
                        AppendBattleEffect_439400(scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], effect2017Redirect);
                    }
                    scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->targetPosition100C = (*currentTarget);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_FaceTargetFormationPoint);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_EnableFlash);
                    scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->soundId1018 = 110;
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySound1018);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceLinkedCast);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceEffectAndCast);
                    effect2017Secondary.position3 = level;
                    effect2017Secondary.position4 = secondaryGraphic;
                    effect2017Secondary.position = secondaryPosition;
                    effect2017Secondary.flags = static_cast<std::uint32_t>(secondaryFlags);
                    AppendBattleEffect_439400(scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], effect2017Secondary);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_RushAndResolveHitWithin16Ticks);
                    effect2017Main.position3 = primaryValue;
                    effect2017Main.position4 = primaryGraphic;
                    effect2017Main.flags = static_cast<std::uint32_t>(mainFlags);
                    effect2017Main.position = (*currentTarget);
                    AppendBattleEffect_439400(scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], effect2017Main);
                    if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_BounceOut)) == 0 && (secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) == 0) {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_FaceTargetFormationPoint);
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySound1018);
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_MoveForward16Ticks);
                    }
                } else {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_TurnLeftThenRight);
                    scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->targetPosition100C = (*currentTarget);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_FaceTargetFormationPoint);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_EnableFlash);
                    scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->soundId1018 = 110;
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySound1018);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceLinkedCast);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_MoveForward16Ticks);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_FaceTargetFormationPoint);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySound1018);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_MoveForward16Ticks);
                }
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_DisableFlash);
                break;
            case BattleSkill_Assassin:
                scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->soundId1018 = 62;
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySound1018);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_EnableBackendDrawFlags);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_Wait30Ticks);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_SetObjectFlag2AndPlay);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_Wait30Ticks);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_OffsetFromEffectTarget);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_ClearObjectFlag2AndPlay);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_Wait30Ticks);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_DisableBackendDrawFlags);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_Wait30Ticks);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_EnableFlash);
                scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->soundId101C = 210;
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySound101C);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_RushAndZeroTargetHp);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_DisableFlash);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_SetIdlePose);
                scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->soundId1020 = 133;
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySound1020);
                scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->reactionImage1010 = 22403;
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_ShowReactionIcon);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_HideEffectTarget);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_Wait60Ticks);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_ShowEffectTarget);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceLinkedCast);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceEffectAndCast);
                break;
            case BattleSkill_Ranbu:
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_SetAnimationRate25);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlayAttackAnimationSequence);
                mainAuxIndex = 0;
                mainScanIndex105 = 0;
                mainScan105 = mainFirstImages;
                while (*mainScan105 <= 0) {
                    ++mainScanIndex105;
                    ++mainScan105;
                    if (mainScanIndex105 >= 2)
                        goto AppendMainAuxiliaryEffects;
                }
                mainAuxIndex = mainScanIndex105;
                goto AppendMainAuxiliaryEffects;
            default:
                goto AppendTechniqueEffects;
        }
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*currentTarget)], BattleAction_Idle);
        if (skill == BattleSkill_ShortStrike) {
            scene->ownerSession->WorldScene().battle.allEntries[(*currentTarget)]->payload.battleActor->image102C = kAttackImages54D6BC[GetBattleValueBand_43BF00(levelIndex + 1)];
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*currentTarget)], BattleAction_PlayConfiguredEffect42);
        }
        currentMainFlags = mainFlags;
        mainFlag8 = mainFlags & static_cast<std::int32_t>(BattleResultFlag_Avoidance);
        if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Avoidance)) == 0 && (mainFlags & static_cast<std::int32_t>(BattleResultFlag_FlashDodge)) == 0) {
            if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_BounceOut)) != 0) {
                if ((mainFlags & static_cast<std::int32_t>(BattleResultMask_NormalOrCritical)) == 0)
                    goto AppendSkill2008ReactionTail;
                if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_BounceOutAfterKnockout);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*targetPosition)], BattleAction_PlayPhysicalReflectEffect);
                } else {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*targetPosition)], BattleAction_BounceOutAfterKnockout);
                    if (positionOrFlag) {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*targetPosition)], BattleAction_AdvanceLinkedCast);
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*targetPosition)], BattleAction_AdvanceEffectAndCast);
                    }
                }
                if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                    criticalPosition = (*sourcePosition);
                    if (scene->ownerSession->WorldScene().battle.currentPosition == (*sourcePosition)) {
// 原函数：0x004392A0。
AppendLocalCriticalCast:
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[criticalPosition], BattleAction_RequestBattleExit);
                        currentTarget = targetPosition;
                        goto ReloadPrimaryFlags;
                    }
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[criticalPosition], BattleAction_DismissPlayerPet);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_RemoveFromBattle);
                } else {
                    criticalPosition = (*targetPosition);
                    if (scene->ownerSession->WorldScene().battle.currentPosition == (*targetPosition))
                        goto AppendLocalCriticalCast;
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[criticalPosition], BattleAction_DismissPlayerPet);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*targetPosition)], BattleAction_RemoveFromBattle);
                }
                currentTarget = targetPosition;
                goto ReloadPrimaryFlags;
            }
            if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_RebirthGuard)) != 0 || !primaryValue && skill != BattleSkill_Forcecut || (mainFlags & static_cast<std::int32_t>(BattleResultMask_NormalOrCritical)) == 0)
                goto AppendSkill2008ReactionTail;
            if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_NullifyPhysical)) != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*currentTarget)], BattleAction_PlayPhysicalNullifyEffect);
                goto ReloadPrimaryFlags;
            }
            if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_AbsorbPhysical)) != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*currentTarget)], BattleAction_PlayPhysicalAbsorbEffect);
                goto ReloadPrimaryFlags;
            }
            if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], (mainFlags & static_cast<std::int32_t>(BattleResultFlag_Critical)) != 0 ? BattleAction_ReactToCriticalHit : BattleAction_ReactToHit);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*currentTarget)], BattleAction_PlayPhysicalReflectEffect);
                goto ReloadPrimaryFlags;
            }
            if (skill != BattleSkill_Wattack) {
                if (skill != BattleSkill_Steal && skill != BattleSkill_ShadowHand && skill != 113) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*currentTarget)], (mainFlags & static_cast<std::int32_t>(BattleResultFlag_Critical)) != 0 ? BattleAction_ReactToCriticalHit : BattleAction_ReactToHit);
ReloadPrimaryFlags:
                    currentMainFlags = mainFlags;
                }
AppendSkill2008ReactionTail:
                if (skill == BattleSkill_Taunt && (currentMainFlags & static_cast<std::int32_t>(BattleResultFlag_Death)) == 0 && (currentMainFlags & static_cast<std::int32_t>(BattleResultFlag_Success)) == 0)
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*currentTarget)], BattleAction_OscillateFacing);
                goto FindMainNextTarget;
            }
            if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Success)) == 0 || secondaryPosition == 255) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*currentTarget)], (mainFlags & static_cast<std::int32_t>(BattleResultFlag_Critical)) != 0 ? BattleAction_ReactToCriticalHit : BattleAction_ReactToHit);
            } else {
                secondaryNextTarget = FindBattleMTarget_43B9B0(scene, secondaryPosition, 0);
                originalTargetForSecondary = (*currentTarget);
                nextTargetOrDeathFlag = secondaryNextTarget;
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[originalTargetForSecondary], BattleAction_ReactToHitAndStrikeLinkedTarget);
                effect260Secondary.position3 = level;
                effect260Secondary.position4 = secondaryGraphic;
                effect260Secondary.position = secondaryPosition;
                    effect260Secondary.flags = static_cast<std::uint32_t>(secondaryFlags);
                AppendBattleEffect_439400(scene->ownerSession->WorldScene().battle.allEntries[(*currentTarget)], effect260Secondary);
                secondaryAuxIndex = 0;
                secondaryScanIndex = 0;
                secondaryScan = secondaryFirstImages;
                while (*secondaryScan <= 0) {
                    ++secondaryScanIndex;
                    ++secondaryScan;
                    if (secondaryScanIndex >= 2)
                        goto AppendSecondaryAuxiliaryEffects;
                }
                secondaryAuxIndex = secondaryScanIndex;
// 原函数：0x0043BC10。
AppendSecondaryAuxiliaryEffects:
                AppendBattleAuxEffects_43BC10(scene->ownerSession->WorldScene().battle.allEntries[(*currentTarget)], secondaryPosition, secondaryFlags, secondaryGraphic, secondarySecondGraphic, secondaryFirstImages[secondaryAuxIndex]);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_Idle);
                if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_BounceOut)) != 0) {
                    if ((secondaryFlags & static_cast<std::int32_t>(BattleResultMask_NormalOrCritical)) != 0) {
                        if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*targetPosition)], BattleAction_FaceEffectTarget);
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*targetPosition)], BattleAction_BounceOutAfterKnockout);
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_PlayPhysicalReflectEffect);
                        } else {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_BounceOutAfterKnockout);
                            if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Bodyguard)) != 0) {
                                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_AdvanceLinkedCast);
                                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_AdvanceEffectAndCast);
                            }
                        }
                        if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                            secondaryCriticalPosition = (*targetPosition);
                            if (scene->ownerSession->WorldScene().battle.currentPosition == (*targetPosition)) {
                                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryCriticalPosition], BattleAction_RequestBattleExit);
                            } else {
                                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryCriticalPosition], BattleAction_DismissPlayerPet);
                                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*targetPosition)], BattleAction_RemoveFromBattle);
                            }
                        } else if (scene->ownerSession->WorldScene().battle.currentPosition == secondaryPosition) {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_RequestBattleExit);
                        } else {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_DismissPlayerPet);
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_RemoveFromBattle);
                        }
                    }
                } else if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_NullifyPhysical)) == 0) {
                    if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_AbsorbPhysical)) != 0) {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_PlayPhysicalAbsorbEffect);
                    } else if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_PlayPhysicalReflectEffect);
                    } else if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Avoidance)) == 0 && (secondaryFlags & static_cast<std::int32_t>(BattleResultMask_FlashDodgeOrRebirthGuard)) == 0) {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], (secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Critical)) != 0 ? BattleAction_ReactToCriticalHit : BattleAction_ReactToHit);
                    }
                } else {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_PlayPhysicalNullifyEffect);
                }
                currentSecondaryFlags = secondaryFlags;
                if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Bodyguard)) != 0) {
                    AppendBattleSkillTail_424500(scene, secondaryPosition, secondaryFlags, level, nextTargetOrDeathFlag);
                    currentSecondaryFlags = secondaryFlags;
                }
                if (level || (currentSecondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Avoidance)) != 0 || (currentSecondaryFlags & static_cast<std::int32_t>(BattleResultFlag_FlashDodge)) != 0) {
                    if ((currentSecondaryFlags & static_cast<std::int32_t>(BattleResultFlag_RebirthGuard)) == 0) {
                        if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Bodyguard)) != 0 && nextTargetOrDeathFlag >= 0) {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_ApproachEffectTarget);
                            AppendBattleEffect_439400(scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], {nextTargetOrDeathFlag, 0U, 0, 0});
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_AdvanceEffectAndCast);
                        } else {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_ReturnToFormation);
                        }
                        currentSecondaryFlags = secondaryFlags; // 426050/426069实际重读完整W32。
                    }
                    if ((currentSecondaryFlags & static_cast<std::int32_t>(BattleResultFlag_FlashDodge)) != 0) {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_DisableFlash);
                        currentSecondaryFlags = secondaryFlags; // 426050/426069实际重读完整W32。
                    }
                }
                if ((currentSecondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Death)) != 0) {
                    if ((currentSecondaryFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                        if (secondaryPosition != *initialPosition)
                            goto DeferSecondaryInitialDeath;
                    } else if (secondaryPosition == *initialPosition) {
DeferSecondaryInitialDeath:
                        deferredInitialDeath = 1;
                        goto FindMainNextTarget;
                    }
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_HandleDeath);
                }
            }
        }
FindMainNextTarget:
        mainNextTarget = FindBattleMTarget_43B9B0(scene, (*targetPosition), 0);
        if (positionOrFlag)
            AppendBattleSkillTail_424500(scene, (*targetPosition), mainFlags, primaryValue, mainNextTarget);
        if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_RebirthGuard)) == 0 && (primaryValue || skill == BattleSkill_Forcecut || mainFlag8
            || (mainFlags & static_cast<std::int32_t>(BattleResultFlag_FlashDodge)) != 0) && (mainFlags & static_cast<std::int32_t>(BattleResultMask_PhysicalAbsorbOrNullify)) == 0) {
            if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                if ((*targetPosition) == *initialPosition && (*sourcePosition) != mainNextTarget)
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_ReturnToFormation);
                if (skill == BattleSkill_DelayAttack257) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*initialPosition], BattleAction_DisableFlash);
                    goto HandleMainDeath;
                }
                if (skill == BattleSkill_FirstAttack) {
                    mainCompletedActor = scene->ownerSession->WorldScene().battle.allEntries[*initialPosition];
                    if (mainCompletedActor->payload.battleActor->castSkillLevel1044 >= 9)
                        goto AppendMainCompleted76;
                }
            } else {
                mainCompletedTarget = (*targetPosition);
                if ((*targetPosition) != *initialPosition && skill != BattleSkill_Steal && skill != BattleSkill_ShadowHand && skill != BattleSkill_Assassin && skill != 113) {
                    if (mainNextTarget < 0)
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[mainCompletedTarget], BattleAction_ReturnToFormation);
                    else
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[mainCompletedTarget], BattleAction_ReturnToSavedPosition);
                }
                if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_FlashDodge)) != 0) {
                    mainCompletedActor = scene->ownerSession->WorldScene().battle.allEntries[(*targetPosition)];
// 原函数：0x004392A0。
AppendMainCompleted76:
                    AppendBattleCast_4392A0(scene, mainCompletedActor, BattleAction_DisableFlash);
                }
            }
        }
HandleMainDeath:
        nextTargetOrDeathFlag = mainFlags & static_cast<std::int32_t>(BattleResultFlag_Death);
        if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Death)) == 0)
            goto HandleSkill72PostReaction;
        if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
            if ((*targetPosition) == *initialPosition) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_HandleDeath);
                goto HandleSkill72PostReaction;
            }
DeferMainInitialDeath:
            deferredInitialDeath = 1;
            goto HandleSkill72PostReaction;
        }
        if ((*targetPosition) == *initialPosition)
            goto DeferMainInitialDeath;
        if (skill == BattleSkill_Assassin)
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*targetPosition)], BattleAction_MarkDead);
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*targetPosition)], BattleAction_HandleDeath);
HandleSkill72PostReaction:
        if (skill == BattleSkill_Steal || skill == 113) {
            primaryValue = mainFlags & static_cast<std::int32_t>(BattleResultFlag_Normal); // 426376：局部W32后段条件快照。
            if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Normal)) != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_Idle);
                if (!mainFlag8 && (mainFlags & static_cast<std::int32_t>(BattleResultFlag_FlashDodge)) == 0 && level && (secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_BounceOut)) == 0 && (secondaryFlags & static_cast<std::int32_t>(BattleResultMask_NormalOrCritical)) != 0) {
                    if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_NullifyPhysical)) == 0) {
                        if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_AbsorbPhysical)) != 0) {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_PlayPhysicalAbsorbEffect);
                        } else if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], (mainFlags & static_cast<std::int32_t>(BattleResultFlag_Critical)) != 0 ? BattleAction_ReactToCriticalHit : BattleAction_ReactToHit);
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_PlayPhysicalReflectEffect);
                        } else {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], (secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Critical)) != 0 ? BattleAction_ReactToCriticalHit : BattleAction_ReactToHit);
                        }
                    } else {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_PlayPhysicalNullifyEffect);
                    }
                }
            } else {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*targetPosition)], BattleAction_PlayHitAnimation);
            }
            if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Success)) != 0) {
                scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->soundId101C = 257;
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySound101C);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_ShowReactionIcon);
                scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->reactionImage1010 = 22332;
            } else {
                scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->soundId101C = 258;
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySound101C);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_ShowReactionIcon);
                scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->reactionImage1010 = 22333;
            }
            positionOrFlag = secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_BounceOut);
            if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_BounceOut)) == 0 || (secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) == 0) {
                if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Success)) != 0) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlayJoyAnimationAndResetFrames);
                } else if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Normal)) != 0) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlayAngryAnimationAndResetFrames);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlayAngryAnimationAndResetFrames);
                } else {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_SetSadAnimation);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_Wait60Ticks);
                }
            }
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceEffectAndCast);
            if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Normal)) != 0 && !mainFlag8 && (mainFlags & static_cast<std::int32_t>(BattleResultFlag_FlashDodge)) == 0) {
                if (positionOrFlag && (secondaryFlags & static_cast<std::int32_t>(BattleResultMask_NormalOrCritical)) != 0) {
                    if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_BounceOutAfterKnockout);
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_PlayPhysicalReflectEffect);
                    } else {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_BounceOutAfterKnockout);
                        if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Bodyguard)) != 0) {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_AdvanceLinkedCast);
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_AdvanceEffectAndCast);
                        }
                    }
                    if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                        skill72CriticalPosition = (*sourcePosition);
                        if (scene->ownerSession->WorldScene().battle.currentPosition == (*sourcePosition)) {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[skill72CriticalPosition], BattleAction_RequestBattleExit);
                        } else {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[skill72CriticalPosition], BattleAction_DismissPlayerPet);
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_RemoveFromBattle);
                        }
                    } else if (scene->ownerSession->WorldScene().battle.currentPosition == (*targetPosition)) {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_RequestBattleExit);
                    } else {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_DismissPlayerPet);
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_RemoveFromBattle);
                    }
                }
                skill72NextTarget = FindBattleMTarget_43B9B0(scene, secondaryPosition, 0);
                if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Bodyguard)) != 0) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*targetPosition)], BattleAction_ReturnToFormation);
                    AppendBattleSkillTail_424500(scene, secondaryPosition, secondaryFlags, level, skill72NextTarget);
                }
                if (((secondaryFlagByte1 = static_cast<std::uint8_t>(static_cast<std::uint32_t>(secondaryFlags) >> 8U), level) || (secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Avoidance)) != 0 || (secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_FlashDodge)) != 0) && (secondaryFlags & static_cast<std::int32_t>(BattleResultMask_PhysicalAbsorbOrNullify)) == 0) {
                    initialPositionForSkill72 = initialPosition;
                    if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                        if (secondaryPosition == *initialPosition)
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_ReturnToFormation);
                    } else {
                        if (secondaryPosition != *initialPosition) {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_ReturnToFormation);
                            secondaryFlagByte1 = static_cast<std::uint8_t>(static_cast<std::uint32_t>(secondaryFlags) >> 8U);
                        }
                        if ((secondaryFlagByte1 & static_cast<std::int32_t>(BattleResultByte1Flag_FlashDodge)) != 0)
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_DisableFlash);
                    }
                } else {
                    initialPositionForSkill72 = initialPosition;
                }
                if (nextTargetOrDeathFlag) {
                    initialSkill72Value = *initialPositionForSkill72;
                    if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                        if (secondaryPosition == initialSkill72Value) {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_HandleDeath);
                            goto HandleSkill2017PostReaction;
                        }
                    } else if (secondaryPosition != initialSkill72Value) {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*targetPosition)], BattleAction_HandleDeath);
                        goto HandleSkill2017PostReaction;
                    }
                    deferredInitialDeath = 1;
                }
            }
        }
HandleSkill2017PostReaction:
        if (skill == BattleSkill_ShadowHand) {
            primaryValue = mainFlags & static_cast<std::int32_t>(BattleResultFlag_Normal); // 426810：同一W32局部的2017后段快照。
            if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Normal)) != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_Idle);
                if (!mainFlag8 && (mainFlags & static_cast<std::int32_t>(BattleResultFlag_FlashDodge)) == 0 && level && (secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_BounceOut)) == 0 && (secondaryFlags & static_cast<std::int32_t>(BattleResultMask_NormalOrCritical)) != 0) {
                    if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_NullifyPhysical)) == 0) {
                        if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_AbsorbPhysical)) != 0) {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_PlayPhysicalAbsorbEffect);
                        } else if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], (mainFlags & static_cast<std::int32_t>(BattleResultFlag_Critical)) != 0 ? BattleAction_ReactToCriticalHit : BattleAction_ReactToHit);
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_PlayPhysicalReflectEffect);
                        } else {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], (secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Critical)) != 0 ? BattleAction_ReactToCriticalHit : BattleAction_ReactToHit);
                        }
                    } else {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[secondaryPosition], BattleAction_PlayPhysicalNullifyEffect);
                    }
                }
            } else {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*targetPosition)], BattleAction_PlayHitAnimation);
            }
            if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Success)) != 0) {
                scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->soundId101C = 257;
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySound101C);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_ShowReactionIcon);
                scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->reactionImage1010 = 22332;
            } else {
                scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->soundId101C = 258;
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySound101C);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_ShowReactionIcon);
                scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->reactionImage1010 = 22333;
            }
            if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_BounceOut)) == 0 || (secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) == 0) {
                if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Success)) != 0) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlayJoyAnimationAndResetFrames);
                } else if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Normal)) != 0) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlayAngryAnimationAndResetFrames);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlayAngryAnimationAndResetFrames);
                } else {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_SetSadAnimation);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_Wait60Ticks);
                }
            }
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_AdvanceEffectAndCast);
            if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_Normal)) != 0 && !mainFlag8 && (mainFlags & static_cast<std::int32_t>(BattleResultFlag_FlashDodge)) == 0) {
                skill2017Flags = secondaryFlags;
                if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_BounceOut)) != 0 && (secondaryFlags & static_cast<std::int32_t>(BattleResultMask_NormalOrCritical)) != 0) {
                    if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_BounceOutAfterKnockout);
                        skill2017Position = lastSecondaryPosition;
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[lastSecondaryPosition], BattleAction_PlayPhysicalReflectEffect);
                    } else {
                        skill2017Position = lastSecondaryPosition;
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[lastSecondaryPosition], BattleAction_BounceOutAfterKnockout);
                        if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_Bodyguard)) != 0) {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[lastSecondaryPosition], BattleAction_AdvanceLinkedCast);
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[lastSecondaryPosition], BattleAction_AdvanceEffectAndCast);
                        }
                    }
                    if ((secondaryFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                        skill2017CriticalPosition = (*sourcePosition);
                        if (scene->ownerSession->WorldScene().battle.currentPosition == (*sourcePosition)) {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[skill2017CriticalPosition], BattleAction_RequestBattleExit);
                        } else {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[skill2017CriticalPosition], BattleAction_DismissPlayerPet);
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_RemoveFromBattle);
                        }
                    } else if (scene->ownerSession->WorldScene().battle.currentPosition == (*targetPosition)) {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[skill2017Position], BattleAction_RequestBattleExit);
                    } else {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[skill2017Position], BattleAction_DismissPlayerPet);
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[skill2017Position], BattleAction_RemoveFromBattle);
                    }
                    skill2017Flags = secondaryFlags;
                }
                skill2017NextTarget = FindBattleMTarget_43B9B0(scene, lastSecondaryPosition, 0);
                if ((skill2017Flags & static_cast<std::int32_t>(BattleResultFlag_Bodyguard)) != 0) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*targetPosition)], BattleAction_ReturnToFormation);
                    AppendBattleSkillTail_424500(scene, lastSecondaryPosition, skill2017Flags, level, skill2017NextTarget);
                }
                if ((level || (skill2017Flags & static_cast<std::int32_t>(BattleResultFlag_Avoidance)) != 0 || (skill2017Flags & static_cast<std::int32_t>(BattleResultFlag_FlashDodge)) != 0) && (skill2017Flags & BattleResultMask_PhysicalAbsorbOrNullify) == 0) {
                    if ((skill2017Flags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                        if (lastSecondaryPosition == *initialPosition)
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_ReturnToFormation);
                    } else {
                        if (lastSecondaryPosition != *initialPosition)
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[lastSecondaryPosition], BattleAction_ReturnToFormation);
                        if ((skill2017Flags & static_cast<std::int32_t>(BattleResultFlag_FlashDodge)) != 0)
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[lastSecondaryPosition], BattleAction_DisableFlash);
                    }
                }
                if (nextTargetOrDeathFlag) {
                    if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) != 0) {
                        if (lastSecondaryPosition == *initialPosition) {
                            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_HandleDeath);
                            goto ReadNextAttackRound;
                        }
                    } else if (lastSecondaryPosition != *initialPosition) {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*targetPosition)], BattleAction_HandleDeath);
                        goto ReadNextAttackRound;
                    }
                    deferredInitialDeath = 1;
                }
            }
        } else if (skill == BattleSkill_BloodAttack && !mainFlag8 && (mainFlags & static_cast<std::int32_t>(BattleResultMask_FlashDodgeOrPhysicalAbsorbOrNullify)) == 0 && ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_ReflectPhysical)) == 0 || !nextTargetOrDeathFlag)) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_SetIdlePose);
            scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->soundId1018 = 271;
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_PlaySound1018);
            scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->value1030 = skill81Value;
            scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)]->payload.battleActor->numberDisplayType1034 = BattleNumber_IncreaseHp;
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[(*sourcePosition)], BattleAction_ApplyResourceChangeAndWait);
        }
ReadNextAttackRound:
        if (lastSecondaryPosition == 255)
            goto PrepareInitialTail;
        nextSourceToken = TakeBattleMInteger_438F70(scene);
        nextSource = GetBattlePosition_4237E0(nextSourceToken);
        positionOrFlag = nextSource;
        (*sourcePosition) = nextSource;
        if (nextSource == 255)
            goto PrepareInitialTail;
        if (!scene->ownerSession->WorldScene().battle.allEntries[nextSource]) {
            failureScene = scene;
// 原函数：0x0043B6C0。
FinishMidRoundFailure:
            FinishBattleEvent_43B6C0(failureScene);
PrepareInitialTail:
            initialPositionAtTail = initialPosition;
            goto FinalizeInitialActor;
        }
        if (skill == BattleSkill_DelayAttack257) {
            initialPositionAtTail = initialPosition;
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*initialPosition], BattleAction_DisableFlash);
        } else {
            initialPositionAtTail = initialPosition;
            if (skill == BattleSkill_FirstAttack) {
                nextInitialActor = scene->ownerSession->WorldScene().battle.allEntries[*initialPosition];
                if (nextInitialActor->payload.battleActor->castSkillLevel1044 >= 9)
                    AppendBattleCast_4392A0(scene, nextInitialActor, BattleAction_DisableFlash);
            }
        }
        nextTargetToken = TakeBattleMInteger_438F70(scene);
        nextTarget = GetBattlePosition_4237E0(nextTargetToken);
        (*targetPosition) = nextTarget;
        if (!scene->ownerSession->WorldScene().battle.allEntries[nextTarget])
            break;
        mainFlags = TakeBattleMInteger_438F70(scene);
        primaryValue = TakeBattleMInteger_438F70(scene);
        if ((mainFlags & static_cast<std::int32_t>(BattleResultFlag_HasAuxiliaryGraphics)) != 0)
            TakeBattleMAuxGraphics_43BF30(scene, BattleMAuxGraphicsReadMode_ReadObjectFields, &primaryGraphic, &mainSecondGraphic, mainFirstImages, mainSecondImages, mainValues);
        currentTarget = targetPosition;
        secondaryPosition = -1;
        ++roundCount;
        skill = -1;
        secondaryFlags = 0;
    }
    FinishBattleEvent_43B6C0(scene);
FinalizeInitialActor:
    initialAtTail = *initialPositionAtTail;
    if (deferredInitialDeath == 1) {
        if (initialAtTail < 20) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[initialAtTail], BattleAction_ReturnToFormation);
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*initialPositionAtTail], BattleAction_HandleDeath);
        }
    } else {
        if (initialAtTail < 20) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[initialAtTail], BattleAction_PlayBeginRunFacingEffectTarget);
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*initialPositionAtTail], BattleAction_ReturnToFormation);
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*initialPositionAtTail], BattleAction_PlayEndRunAndRestoreFacing);
        }
        if (skill == BattleSkill_DelayAttack257) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*initialPositionAtTail], BattleAction_DisableFlash);
        } else if (skill == BattleSkill_FirstAttack) {
            tailInitialActor = scene->ownerSession->WorldScene().battle.allEntries[*initialPositionAtTail];
            if (tailInitialActor->payload.battleActor->castSkillLevel1044 >= 9)
                AppendBattleCast_4392A0(scene, tailInitialActor, BattleAction_DisableFlash);
        }
    }
}

// 原函数：0x00426FC0。
void TakeBattleMSkillTargets_426FC0(
    YobiAction* const scene, const std::int32_t skill, const std::int32_t level,
    const std::int32_t technique, const std::int32_t fpUsed, const std::int32_t attackMode,
    std::int32_t* const sourcePosition, std::int32_t* const initialPosition,
    std::int32_t* const targetPosition, std::int32_t* const redirectedPosition)
{
    const std::int32_t source = GetBattlePosition_4237E0(TakeBattleMInteger_438F70(scene));
    *initialPosition = source;
    *sourcePosition = source;
    YobiAction* const first = scene->ownerSession->WorldScene().battle.allEntries[source];
    if (first == nullptr) {
        FinishBattleEvent_43B6C0(scene);
        return;
    }
    first->payload.battleActor->castSkill103C = skill;
    scene->ownerSession->WorldScene().battle.allEntries[*sourcePosition]->payload.battleActor->castLevel1040 = level;
    scene->ownerSession->WorldScene().battle.allEntries[*sourcePosition]->payload.battleActor->castSkillLevel1044 = technique;
    scene->ownerSession->WorldScene().battle.allEntries[*sourcePosition]->payload.battleActor->fpUsed1008 = fpUsed;
    scene->ownerSession->WorldScene().battle.allEntries[*sourcePosition]->payload.battleActor->attackModeFF4 = attackMode;
    const std::int32_t initialImage = SelectIntValue_404D90(kBattleSkillImages54D710.data(), 5, technique);
    scene->ownerSession->WorldScene().battle.allEntries[*sourcePosition]->payload.battleActor->image102C = initialImage;
    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*sourcePosition], BattleAction_WaitTargetReady);
    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*sourcePosition], BattleAction_ConsumeFp);
    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*sourcePosition], BattleAction_PlaySkillActivationEffect);
    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*sourcePosition], BattleAction_SetIdlePose);
    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*sourcePosition], BattleAction_ApplyAreaAttackOnFrameEvent);
    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*sourcePosition], BattleAction_Wait30Ticks);
    for (;;) {
        const std::int32_t target = GetBattlePosition_4237E0(TakeBattleMInteger_438F70(scene));
        const bool targetFinished = target == 255;
        *targetPosition = target;
        if (targetFinished) {
            AppendBattleEffectList_4393A0(scene->ownerSession->WorldScene().battle.allEntries[*sourcePosition], -1, 0, 0);
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*sourcePosition], BattleAction_AdvanceEffectAndCast);
            return;
        }
        if (scene->ownerSession->WorldScene().battle.allEntries[target] == nullptr) {
            FinishBattleEvent_43B6C0(scene);
            return;
        }
        const std::uint32_t flags = static_cast<std::uint32_t>(TakeBattleMInteger_438F70(scene));
        const std::int32_t value = TakeBattleMInteger_438F70(scene);
        std::int32_t firstImage = 0;
        std::int32_t secondImage = 0;
        std::array<std::int32_t, 2> firstImages {};
        std::array<std::int32_t, 2> secondImages {};
        std::array<std::int32_t, 2> values {};
        if ((flags & BattleResultFlag_HasAuxiliaryGraphics) != 0) {
            TakeBattleMAuxGraphics_43BF30(
                scene, BattleMAuxGraphicsReadMode_ReadObjectFields, &firstImage, &secondImage, firstImages.data(), secondImages.data(), values.data());
        }
        const std::int32_t effectTarget = *targetPosition;
        const std::int32_t effectSource = *sourcePosition;
        YobiAction* const effectActor = scene->ownerSession->WorldScene().battle.allEntries[effectSource];
        AppendBattleEffect_439400(effectActor, {effectTarget, flags, value, firstImage});
        // 原4271B7逐槽扫描：取最后一个零；两项均非零时仍用槽0。
        std::int32_t selected = 0;
        for (std::int32_t index = 0; index < 2; ++index) {
            if (values[index] == 0) {
                selected = index;
            }
        }
        const std::int32_t selectedImage = firstImages[selected];
        const std::int32_t auxiliarySecondImage = secondImage;
        const std::int32_t auxiliaryFirstImage = firstImage;
        const std::int32_t auxiliaryTarget = *targetPosition;
        const std::int32_t auxiliarySource = *sourcePosition;
        YobiAction* const auxiliaryActor = scene->ownerSession->WorldScene().battle.allEntries[auxiliarySource];
        AppendBattleAuxEffects_43BC10(auxiliaryActor, auxiliaryTarget, flags,
            auxiliaryFirstImage, auxiliarySecondImage, selectedImage);
        const std::int32_t* const images = *targetPosition < 10
            ? kBattleSkillImages54D724.data() : kBattleSkillImages54D710.data();
        const std::int32_t image = SelectIntValue_404D90(images, 5, technique);
        scene->ownerSession->WorldScene().battle.allEntries[*sourcePosition]->payload.battleActor->image102C = image;
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*targetPosition], BattleAction_WaitTargetReady);
        if ((flags & BattleResultFlag_Bodyguard) != 0) {
            const std::int32_t redirect = GetBattlePosition_4237E0(TakeBattleMInteger_438F70(scene));
            *redirectedPosition = redirect;
            const std::int32_t redirectTarget = *targetPosition;
            const std::int32_t redirectSource = *sourcePosition;
            static_cast<void>(AppendBattleRedirect_4242B0(
                scene, redirectSource, redirectTarget, flags, value, redirect));
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*targetPosition], BattleAction_ReturnToFormation);
            *targetPosition = *redirectedPosition;
        }
        if ((flags & (BattleResultFlag_Avoidance | BattleResultFlag_FlashDodge)) != 0) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*targetPosition], BattleAction_ReturnToFormation);
        } else if ((flags & (BattleResultFlag_BounceOut | BattleResultFlag_FlyOut)) != 0) {
            if ((flags & BattleResultFlag_BounceOut) != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*targetPosition], BattleAction_BounceOutAfterKnockout);
            }
            if ((flags & BattleResultFlag_FlyOut) != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*targetPosition], BattleAction_FlyOutAfterKnockout);
            }
            const std::int32_t currentTarget = *targetPosition;
            if (scene->ownerSession->WorldScene().battle.currentPosition == currentTarget) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[currentTarget], BattleAction_RequestBattleExit);
            } else {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[currentTarget], BattleAction_DismissPlayerPet);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*targetPosition], BattleAction_RemoveFromBattle);
            }
        } else if ((flags & BattleResultFlag_NullifyPhysical) != 0) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*targetPosition], BattleAction_StartPhysicalNullifyEffect);
        } else if ((flags & BattleResultFlag_AbsorbPhysical) != 0) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*targetPosition], BattleAction_StartPhysicalAbsorbEffect);
        } else if ((flags & BattleResultFlag_ReflectPhysical) != 0) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*targetPosition], BattleAction_StartPhysicalReflectEffect);
        } else if ((flags & BattleResultFlag_NullifyMagic) != 0) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*targetPosition], BattleAction_PlayMagicNullifyEffect);
        } else if ((flags & BattleResultFlag_AbsorbMagic) != 0) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*targetPosition], BattleAction_PlayMagicAbsorbEffect);
        } else if ((flags & BattleResultFlag_ReflectMagic) != 0) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*targetPosition], BattleAction_PlayMagicReflectEffect);
        } else if ((flags & BattleResultMask_NormalOrCritical) != 0) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*targetPosition], (flags & BattleResultFlag_Critical) != 0 ? BattleAction_ReactToCriticalHit : BattleAction_ReactToHit);
        }
        if ((flags & BattleResultFlag_Death) != 0) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[*targetPosition], BattleAction_HandleDeath);
        }
    }
}

static constexpr std::array<std::int32_t, 6> kBattleMSkill2007Images54D5F4 { // 原常量参考：0x0054D5F4。
    111067, 111068, 111069, 111070, 111071, 111072,
};

// 原435B63..43695E及42B26D..42B282；caller先分流mode0和72/113/2017至完整424620攻击生产。
[[maybe_unused]] void ProcessBattleMSkillAttackNonzeroMode(
    YobiAction* const scene, BattleScenePayload* const payload,
    const std::int32_t fpUsed, const std::int32_t mode)
{
    if (mode < BattleAttackMode_Melee || mode > BattleAttackMode_Bow) {
        ParseBattleMRide_4239D0(scene);
        ++payload->packetSubState58;
        return;
    }
    const std::int32_t parsedCasterPosition = GetBattlePosition_4237E0(TakeBattleMInteger_438F70(scene));
    scene->ownerSession->WorldScene().battle.mCasterPosition = parsedCasterPosition;
    scene->ownerSession->WorldScene().battle.mValue5ABA7C = parsedCasterPosition;
    YobiAction* const caster = scene->ownerSession->WorldScene().battle.allEntries[parsedCasterPosition];
    if (caster == nullptr) {
        FinishBattleEvent_43B6C0(scene);
        ParseBattleMRide_4239D0(scene);
        ++payload->packetSubState58;
        return;
    }
    auto* const casterPayload = caster->payload.battleActor;
    const std::int32_t casterSkill = scene->ownerSession->WorldScene().battle.mSkill;
    casterPayload->castSkill103C = casterSkill;
    // E09／435BB5：第二等级使用当前技能等级，1044仍保存技术等级索引。
    scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition]->payload.battleActor->castLevel1040 = scene->ownerSession->WorldScene().battle.mSkillLevel;
    const std::int32_t levelCasterPosition = scene->ownerSession->WorldScene().battle.mCasterPosition;
    YobiAction* const levelCaster = scene->ownerSession->WorldScene().battle.allEntries[levelCasterPosition];
    const std::int32_t casterLevel = scene->ownerSession->WorldScene().battle.mSkillLevelIndex;
    levelCaster->payload.battleActor->castSkillLevel1044 = casterLevel;
    scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition]->payload.battleActor->fpUsed1008 = fpUsed;
    scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition]->payload.battleActor->attackModeFF4 = mode;
    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_FaceFormation);
    std::int32_t skill = scene->ownerSession->WorldScene().battle.mSkill;
    if (skill == BattleSkill_ContinuationAttack || skill == BattleSkill_Parameter_DoubleEdgedBlade
        || skill == BattleSkill_Parameter_AllOrNothing || skill == BattleSkill_Forcecut || skill == BattleSkill_BloodAttack || skill == BattleSkill_EnergyDrain
        || skill == BattleSkill_EquipBreakAttack || skill == BattleSkill_GoldAttack || skill == BattleSkill_GuardBreak || skill == BattleSkill_ShortStrike
            || skill == BattleSkill_RandomShot || skill == 3019
        || skill == 4002 || skill == 3038 || skill == 110 || skill == BattleSkill_Taunt || skill == BattleSkill_MercyStrike
        || (skill >= BattleSkill_StatusAttackPoison && skill <= BattleSkill_StatusAttackForget)
            || (skill >= BattleSkill_StatusAttackPoison2096 && skill <= BattleSkill_StatusAttackForget2101)) {
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_PlaySkillActivationEffect);
        skill = scene->ownerSession->WorldScene().battle.mSkill;
    } else if (skill == BattleSkill_Ranbu) {
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_PlaySkillActivationEffect);
        scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition]->payload.battleActor->flash1004 = 1;
        skill = scene->ownerSession->WorldScene().battle.mSkill;
    } else if (skill == BattleSkill_Recklessness) {
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_PlaySkillActivationEffect);
        const std::int32_t band = GetBattleValueBand_43BF00(scene->ownerSession->WorldScene().battle.mSkillLevelIndex + 1);
        const std::int32_t imageCasterPosition = scene->ownerSession->WorldScene().battle.mCasterPosition;
        YobiAction* const imageCaster = scene->ownerSession->WorldScene().battle.allEntries[imageCasterPosition];
        auto* const imageCasterPayload = imageCaster->payload.battleActor;
        const std::int32_t image = kBattleMSkill2007Images54D5F4[band];
        imageCasterPayload->image102C = image;
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_PlayConfiguredEffect42);
        skill = scene->ownerSession->WorldScene().battle.mSkill;
    } else if (skill >= BattleSkill_DelayAttack257 && skill < 4004) {
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_PlaySkillActivationEffect);
        skill = scene->ownerSession->WorldScene().battle.mSkill;
        if (skill == BattleSkill_DelayAttack258) {
            const std::int32_t firstXIndex = cg::world::gBattlePointIndices5536FC[15];
            const std::int32_t secondXIndex = cg::world::gBattlePointIndices5536FC[5];
            const std::int32_t firstX = scene->ownerSession->WorldScene().battle.graphicPoints[firstXIndex][2];
            const std::int32_t middleXCasterPosition = scene->ownerSession->WorldScene().battle.mCasterPosition;
            const std::int32_t secondX = scene->ownerSession->WorldScene().battle.graphicPoints[secondXIndex][2];
            const std::int32_t middleXSum = firstX + secondX;
            YobiAction* const middleXCaster = scene->ownerSession->WorldScene().battle.allEntries[middleXCasterPosition];
            const std::int32_t middleX = middleXSum / 2;
            middleXCaster->payload.battleActor->moveTargetXFE8 = middleX;
            const std::int32_t firstYIndex = cg::world::gBattlePointIndices5536FC[15];
            const std::int32_t secondYIndex = cg::world::gBattlePointIndices5536FC[5];
            const std::int32_t firstY = scene->ownerSession->WorldScene().battle.graphicPoints[firstYIndex][3];
            const std::int32_t secondY = scene->ownerSession->WorldScene().battle.graphicPoints[secondYIndex][3];
            const std::int32_t middleYSum = firstY + secondY;
            const std::int32_t middleYCasterPosition = scene->ownerSession->WorldScene().battle.mCasterPosition;
            const std::int32_t middleY = middleYSum / 2;
            YobiAction* const middleYCaster = scene->ownerSession->WorldScene().battle.allEntries[middleYCasterPosition];
            middleYCaster->payload.battleActor->moveTargetYFEC = middleY;
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_PlayBeginRunFacingMoveTarget);
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_MoveToTargetPosition);
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_PlayEndRunAndRestoreFacing);
            skill = scene->ownerSession->WorldScene().battle.mSkill;
        }
    }
    if (scene->ownerSession->WorldScene().battle.mSkillLevelIndex >= 9) {
        if (skill == BattleSkill_Madmax) {
            AppendBattleEffectList_4393A0(scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleTiledEffect_Earth, 0, 15);
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_CreateTiledEffect);
        } else if (skill == BattleSkill_StatusAttackPoisonStrike) {
            AppendBattleEffectList_4393A0(scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleTiledEffect_SharedRow5, 0, 15);
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_CreateTiledEffect);
        } else if (skill == BattleSkill_DelayAttack258) {
            AppendBattleEffectList_4393A0(scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleTiledEffect_Wind, 0, 15);
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_CreateTiledEffect);
        }
    }
    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_ConsumeFp);
    if (mode == BattleAttackMode_Bow) {
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_WaitTargetReady);
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_FireBowShots);
    } else if (mode == BattleAttackMode_Boomerang) {
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_WaitTargetReady);
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_LaunchRangedAttack);
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_TrackOpponentFacing);
    } else if (mode == BattleAttackMode_ThrowingKnife) {
        const std::int32_t modeSkill = scene->ownerSession->WorldScene().battle.mSkill;
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_WaitTargetReady);
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition],
            modeSkill == 4002 || modeSkill == 3038 ? BattleAction_FireThrowingShots : BattleAction_LaunchRangedAttack);
    }
    std::int32_t selfPosition = -1;
    std::uint32_t selfFlags = 0;
    std::int32_t selfAmount = 0;
    std::int32_t selfFirstImage = 0;
    std::int32_t selfSecondImage;
    std::int32_t redirectPosition = 0; // selfFlags的0x200分支先解析，尾部恢复同一标志后才读取。
    std::array<std::int32_t, 2> selfFirstImages {};
    std::array<std::int32_t, 2> selfSecondImages {};
    std::array<std::int32_t, 2> selfValues {};
    std::int32_t firstImage = 0;
    std::int32_t secondImage = 0;
    std::array<std::int32_t, 2> firstImages {};
    std::array<std::int32_t, 2> secondImages {};
    std::array<std::int32_t, 2> values {};
    for (;;) {
        const std::int32_t parsedTargetPosition = GetBattlePosition_4237E0(TakeBattleMInteger_438F70(scene));
        const bool targetUnavailable = parsedTargetPosition == 255;
        scene->ownerSession->WorldScene().battle.mTargetPosition = parsedTargetPosition;
        if (targetUnavailable) {
            break;
        }
        if (parsedTargetPosition == scene->ownerSession->WorldScene().battle.mCasterPosition) {
            selfPosition = parsedTargetPosition;
            selfFlags = static_cast<std::uint32_t>(TakeBattleMInteger_438F70(scene));
            selfAmount = TakeBattleMInteger_438F70(scene);
            if ((selfFlags & BattleResultFlag_HasAuxiliaryGraphics) != 0) {
                TakeBattleMAuxGraphics_43BF30(scene, BattleMAuxGraphicsReadMode_ReadObjectFields, &selfFirstImage, &selfSecondImage,
                    selfFirstImages.data(), selfSecondImages.data(), selfValues.data());
            }
            if ((selfFlags & BattleResultFlag_Bodyguard) != 0) {
                redirectPosition = GetBattlePosition_4237E0(TakeBattleMInteger_438F70(scene));
            }
            continue;
        }
        if (scene->ownerSession->WorldScene().battle.allEntries[parsedTargetPosition] == nullptr) {
            FinishBattleEvent_43B6C0(scene);
            break;
        }
        scene->ownerSession->WorldScene().battle.mResultFlags = static_cast<std::uint32_t>(TakeBattleMInteger_438F70(scene));
        const std::int32_t amount = TakeBattleMInteger_438F70(scene);
        if ((scene->ownerSession->WorldScene().battle.mResultFlags & BattleResultFlag_HasAuxiliaryGraphics) != 0) {
            TakeBattleMAuxGraphics_43BF30(
                scene, BattleMAuxGraphicsReadMode_ReadObjectFields, &firstImage, &secondImage, firstImages.data(), secondImages.data(), values.data());
        }
        const std::int32_t effectFirstImage = firstImage;
        const std::uint32_t effectFlags = scene->ownerSession->WorldScene().battle.mResultFlags;
        const std::int32_t effectTargetPosition = scene->ownerSession->WorldScene().battle.mTargetPosition;
        const std::int32_t effectCasterPosition = scene->ownerSession->WorldScene().battle.mCasterPosition;
        YobiAction* const effectCaster = scene->ownerSession->WorldScene().battle.allEntries[effectCasterPosition];
        AppendBattleEffect_439400(effectCaster, {effectTargetPosition, effectFlags, amount, effectFirstImage});
        std::int32_t imageIndex = 0;
        for (std::int32_t index = 0; index < 2; ++index) {
            if (firstImages[index] > 0) {
                imageIndex = index;
                break;
            }
        }
        const std::int32_t auxImage = firstImages[imageIndex];
        const std::int32_t auxSecondImage = secondImage;
        const std::int32_t auxFirstImage = firstImage;
        const std::uint32_t auxFlags = scene->ownerSession->WorldScene().battle.mResultFlags;
        const std::int32_t auxTargetPosition = scene->ownerSession->WorldScene().battle.mTargetPosition;
        const std::int32_t auxCasterPosition = scene->ownerSession->WorldScene().battle.mCasterPosition;
        YobiAction* const auxCaster = scene->ownerSession->WorldScene().battle.allEntries[auxCasterPosition];
        AppendBattleAuxEffects_43BC10(
            auxCaster, auxTargetPosition, auxFlags, auxFirstImage, auxSecondImage, auxImage);
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_Idle);
        std::uint32_t flags = scene->ownerSession->WorldScene().battle.mResultFlags;
        if ((flags & BattleResultMask_AvoidanceOrFlashDodge) == 0) {
            if ((flags & BattleResultFlag_BounceOut) != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_BounceOutAfterKnockout);
                const std::int32_t comparisonTargetPosition = scene->ownerSession->WorldScene().battle.mTargetPosition;
                if (scene->ownerSession->WorldScene().battle.currentPosition == comparisonTargetPosition) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[comparisonTargetPosition], BattleAction_RequestBattleExit);
                } else {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[comparisonTargetPosition], BattleAction_DismissPlayerPet);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_RemoveFromBattle);
                }
                flags = scene->ownerSession->WorldScene().battle.mResultFlags;
            } else if (amount != 0 && (flags & BattleResultMask_NormalOrCritical) != 0) {
                if ((flags & BattleResultFlag_NullifyPhysical) != 0) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_PlayPhysicalNullifyEffect);
                    flags = scene->ownerSession->WorldScene().battle.mResultFlags;
                } else if ((flags & BattleResultFlag_AbsorbPhysical) != 0) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_PlayPhysicalAbsorbEffect);
                    flags = scene->ownerSession->WorldScene().battle.mResultFlags;
                } else if ((flags & BattleResultFlag_ReflectPhysical) != 0) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_PlayPhysicalReflectEffect);
                    flags = scene->ownerSession->WorldScene().battle.mResultFlags;
                } else if ((flags & BattleResultFlag_Barrier) == 0) {
                    const std::int32_t feedbackSkill = scene->ownerSession->WorldScene().battle.mSkill;
                    if ((feedbackSkill == BattleSkill_RandomShot || feedbackSkill == 3019) && (flags & BattleResultFlag_Death) == 0) {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_RecoilAndWait44Ticks);
                    } else if ((feedbackSkill == 4002 || feedbackSkill == 3038) && (flags & BattleResultFlag_Death) == 0) {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_RecoilAndWait14Or28Ticks);
                    } else {
                        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition],
                            (flags & BattleResultFlag_Critical) != 0 ? BattleAction_ReactToCriticalHit : BattleAction_ReactToHit);
                    }
                    flags = scene->ownerSession->WorldScene().battle.mResultFlags;
                }
            }
        }
        if ((amount != 0 || (flags & BattleResultMask_AvoidanceOrFlashDodge) != 0) && (flags & BattleResultMask_PhysicalReactionOrBarrier) == 0) {
            const std::int32_t feedbackSkill = scene->ownerSession->WorldScene().battle.mSkill;
            const bool specialFeedback = feedbackSkill == BattleSkill_RandomShot || feedbackSkill == 3019
                || feedbackSkill == 4002 || feedbackSkill == 3038;
            if (specialFeedback && (flags & BattleResultFlag_Death) == 0) {
                continue;
            }
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_ReturnToFormation);
            flags = scene->ownerSession->WorldScene().battle.mResultFlags;
            if (!specialFeedback && (flags & BattleResultFlag_FlashDodge) != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_DisableFlash);
                flags = scene->ownerSession->WorldScene().battle.mResultFlags;
            }
        }
        if ((flags & BattleResultFlag_Death) != 0) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_HandleDeath);
        }
    }
    if (mode == BattleAttackMode_Boomerang) {
        const std::int32_t finalSkill = scene->ownerSession->WorldScene().battle.mSkill;
        if ((finalSkill == BattleSkill_Madmax || finalSkill == BattleSkill_KarmaCycle) && selfPosition >= 0) {
            const std::int32_t selfCasterPosition = scene->ownerSession->WorldScene().battle.mCasterPosition;
            const std::int32_t restoredFirstImage = selfFirstImage;
            YobiAction* const selfCaster = scene->ownerSession->WorldScene().battle.allEntries[selfCasterPosition];
            scene->ownerSession->WorldScene().battle.mTargetPosition = selfCasterPosition;
            scene->ownerSession->WorldScene().battle.mResultFlags = selfFlags;
            firstImage = restoredFirstImage;
            AppendBattleEffect_439400(selfCaster, {-1, selfFlags, 0, 0});
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_AdvanceEffectAndCast);
            std::int32_t tailAmount;
            if ((scene->ownerSession->WorldScene().battle.mResultFlags & BattleResultFlag_Bodyguard) != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[redirectPosition], BattleAction_Idle);
                tailAmount = selfAmount;
                const std::uint32_t redirectFlags = scene->ownerSession->WorldScene().battle.mResultFlags;
                const std::int32_t redirectTargetPosition = scene->ownerSession->WorldScene().battle.mTargetPosition;
                YobiAction* const redirectActor = scene->ownerSession->WorldScene().battle.allEntries[redirectPosition];
                AppendBattleEffectList_4393A0(redirectActor, redirectTargetPosition, redirectFlags, tailAmount);
                YobiAction* const redirectFieldActor = scene->ownerSession->WorldScene().battle.allEntries[redirectPosition];
                const std::int32_t redirectFieldTargetPosition = scene->ownerSession->WorldScene().battle.mTargetPosition;
                redirectFieldActor->payload.battleActor->targetPosition100C
                    = redirectFieldTargetPosition;
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[redirectPosition], BattleAction_FaceTargetFormationPoint);
                scene->ownerSession->WorldScene().battle.allEntries[redirectPosition]->payload.battleActor->soundId1018 = 252;
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[redirectPosition], BattleAction_PlaySound1018);
                scene->ownerSession->WorldScene().battle.allEntries[redirectPosition]->payload.battleActor
                    ->reactionImage1010 = 22344;
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[redirectPosition], BattleAction_ShowReactionHitEffect);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[redirectPosition], BattleAction_Wait30Ticks);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[redirectPosition], BattleAction_EnableFlash);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[redirectPosition], BattleAction_PlayBeginRunFacingEffectTarget);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[redirectPosition], BattleAction_CloseInOnEffectTarget);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[redirectPosition], BattleAction_TurnTargetTowardSelf);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[redirectPosition], BattleAction_AdvanceLinkedCast);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[redirectPosition], BattleAction_PlayEndRunAndRestoreFacing);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[redirectPosition], BattleAction_DisableFlash);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[redirectPosition], BattleAction_SetIdlePose);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[redirectPosition], BattleAction_WaitTargetReady);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[redirectPosition], BattleAction_AdvanceLinkedCast);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[redirectPosition], BattleAction_AdvanceEffectAndCast);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[redirectPosition], BattleAction_Idle);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_Idle);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_ReactToHitWithSound);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_SetIdlePose);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_Idle);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_AdvanceEffectAndCast);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_TrackOpponentFacing);
                std::uint32_t redirectEffectFlags = scene->ownerSession->WorldScene().battle.mResultFlags;
                const std::int32_t redirectEffectImage = firstImage;
                redirectEffectFlags &= ~BattleResultFlag_Bodyguard;
                scene->ownerSession->WorldScene().battle.mResultFlags = redirectEffectFlags;
                const std::int32_t redirectEffectCasterPosition = scene->ownerSession->WorldScene().battle.mCasterPosition;
                YobiAction* const redirectEffectCaster = scene->ownerSession->WorldScene().battle.allEntries[redirectEffectCasterPosition];
                AppendBattleEffect_439400(
                    redirectEffectCaster, {redirectPosition, redirectEffectFlags, 0, redirectEffectImage});
                scene->ownerSession->WorldScene().battle.mTargetPosition = redirectPosition;
            } else {
                tailAmount = selfAmount;
            }
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_Wait21Ticks);
            const std::int32_t casterEffectImage = firstImage;
            const std::uint32_t casterEffectFlags = scene->ownerSession->WorldScene().battle.mResultFlags;
            const std::int32_t casterEffectSourcePosition = scene->ownerSession->WorldScene().battle.mCasterPosition;
            const std::int32_t casterEffectTargetPosition = scene->ownerSession->WorldScene().battle.mTargetPosition;
            YobiAction* const casterEffectTarget = scene->ownerSession->WorldScene().battle.allEntries[casterEffectTargetPosition];
            AppendBattleEffect_439400(
                casterEffectTarget, {casterEffectSourcePosition, casterEffectFlags, tailAmount, casterEffectImage});
            const std::int32_t targetEffectImage = firstImage;
            const std::uint32_t targetEffectFlags = scene->ownerSession->WorldScene().battle.mResultFlags;
            const std::int32_t targetEffectPosition = scene->ownerSession->WorldScene().battle.mTargetPosition;
            YobiAction* const targetEffectActor = scene->ownerSession->WorldScene().battle.allEntries[targetEffectPosition];
            AppendBattleEffect_439400(
                targetEffectActor, {targetEffectPosition, targetEffectFlags, tailAmount, targetEffectImage});
            // 原436719读取普通目标附图数组，并非刚保存的自身数组。
            std::int32_t imageIndex = 0;
            for (std::int32_t index = 0; index < 2; ++index) {
                if (firstImages[index] > 0) {
                    imageIndex = index;
                    break;
                }
            }
            const std::int32_t finalAuxImage = firstImages[imageIndex];
            const std::int32_t finalAuxSecondImage = secondImage;
            const std::int32_t finalAuxFirstImage = firstImage;
            const std::uint32_t finalAuxFlags = scene->ownerSession->WorldScene().battle.mResultFlags;
            const std::int32_t finalAuxTargetPosition = scene->ownerSession->WorldScene().battle.mTargetPosition;
            YobiAction* const finalAuxTarget = scene->ownerSession->WorldScene().battle.allEntries[finalAuxTargetPosition];
            AppendBattleAuxEffects_43BC10(finalAuxTarget, finalAuxTargetPosition,
                finalAuxFlags, finalAuxFirstImage, finalAuxSecondImage, finalAuxImage);
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_ApplyFollowupHit);
            AppendBattleEffectList_4393A0(scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], -1, 0, 0);
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_AdvanceEffectAndCast);
            const std::uint32_t flags = scene->ownerSession->WorldScene().battle.mResultFlags;
            if ((flags & BattleResultFlag_BounceOut) != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_BounceOutAfterKnockout);
                const std::int32_t comparisonTargetPosition = scene->ownerSession->WorldScene().battle.mTargetPosition;
                if (scene->ownerSession->WorldScene().battle.currentPosition == comparisonTargetPosition) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[comparisonTargetPosition], BattleAction_RequestBattleExit);
                } else {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[comparisonTargetPosition], BattleAction_DismissPlayerPet);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_RemoveFromBattle);
                }
            } else if ((flags & BattleResultFlag_NullifyPhysical) != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_PlayPhysicalNullifyEffect);
            } else if ((flags & BattleResultFlag_AbsorbPhysical) != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_PlayPhysicalAbsorbEffect);
            } else if ((flags & BattleResultFlag_ReflectPhysical) != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_PlayPhysicalReflectEffect);
            } else if (tailAmount != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition],
                    (flags & BattleResultFlag_Critical) != 0 ? BattleAction_ReactToCriticalHit : BattleAction_ReactToHit);
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_ReturnToFormation);
            }
            // 原4368A2门禁只读flags最低W8，其余位视图仍沿完整W32样本。
            const std::uint8_t finalFlags = *reinterpret_cast<const std::uint8_t*>(&scene->ownerSession->WorldScene().battle.mResultFlags);
            if ((finalFlags & BattleResultFlag_Death) != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_HandleDeath);
            }
        } else {
            AppendBattleEffectList_4393A0(scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], -1, 0, 0);
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_AdvanceEffectAndCast);
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_Wait21Ticks);
        }
    } else {
        AppendBattleEffectList_4393A0(scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], -1, 0, 0);
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_AdvanceEffectAndCast);
    }
    MoveBattleCastState_439380(scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition]);
    ParseBattleMRide_4239D0(scene);
    ++payload->packetSubState58;
}

// 原43699B..4369F9；3101沿426FC0生产，收尾重取initial输出而非source。
[[maybe_unused]] void ProcessBattleMSkill3101(
    YobiAction* const scene, BattleScenePayload* const payload, const std::int32_t fpUsed)
{
    const std::int32_t attackMode = TakeBattleMInteger_438F70(scene);
    const std::int32_t levelIndex = scene->ownerSession->WorldScene().battle.mSkillLevelIndex;
    const std::int32_t level = scene->ownerSession->WorldScene().battle.mSkillLevel;
    const std::int32_t skill = scene->ownerSession->WorldScene().battle.mSkill;
    TakeBattleMSkillTargets_426FC0(scene, skill, level, levelIndex, fpUsed, attackMode,
        &scene->ownerSession->WorldScene().battle.mCasterPosition, &scene->ownerSession->WorldScene().battle.mValue5ABA7C, &scene->ownerSession->WorldScene().battle.mTargetPosition, &scene->ownerSession->WorldScene().battle.mRedirectPosition);
    MoveBattleCastState_439380(scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mValue5ABA7C]);
    ParseBattleMRide_4239D0(scene);
    payload->packetSubState58 = BattleMSkillPhase_WaitForTurnReady;
}

// 原42AE7A..42B229及42B26D..42B282；caller已读mode并分流0，不提前首对象的后置空检查。
[[maybe_unused]] void ProcessBattleMSkill73NonzeroMode(
    YobiAction* const scene, BattleScenePayload* const payload, const std::int32_t mode)
{
    if (mode < BattleAttackMode_Melee || mode > BattleAttackMode_Bow) {
        ParseBattleMRide_4239D0(scene);
        ++payload->packetSubState58;
        return;
    }
    const std::int32_t position = GetBattlePosition_4237E0(TakeBattleMInteger_438F70(scene));
    const std::int32_t skill = scene->ownerSession->WorldScene().battle.mSkill;
    scene->ownerSession->WorldScene().battle.mCasterPosition = position;
    scene->ownerSession->WorldScene().battle.mValue5ABA7C = position;
    scene->ownerSession->WorldScene().battle.allEntries[position]->payload.battleActor->castSkill103C = skill;
    const std::int32_t levelCasterPosition = scene->ownerSession->WorldScene().battle.mCasterPosition;
    YobiAction* const levelCaster = scene->ownerSession->WorldScene().battle.allEntries[levelCasterPosition];
    const std::int32_t casterLevel = scene->ownerSession->WorldScene().battle.mSkillLevelIndex;
    levelCaster->payload.battleActor->castSkillLevel1044 = casterLevel;
    YobiAction* const caster = scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition];
    if (caster == nullptr) {
        FinishBattleEvent_43B6C0(scene);
        ParseBattleMRide_4239D0(scene);
        ++payload->packetSubState58;
        return;
    }
    caster->payload.battleActor->attackModeFF4 = mode;
    if (mode == BattleAttackMode_ThrowingKnife) {
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_WaitTargetReady);
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_LaunchRangedAttack);
    } else if (mode == BattleAttackMode_Boomerang) {
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_WaitTargetReady);
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_LaunchRangedAttack);
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_TrackOpponentFacing);
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_Wait21Ticks);
    } else if (mode == BattleAttackMode_Bow) {
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_WaitTargetReady);
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition], BattleAction_FireBowShots);
    }
    std::int32_t firstImage = 0;
    std::int32_t secondImage = 0;
    std::array<std::int32_t, 2> firstImages {};
    std::array<std::int32_t, 2> secondImages {};
    std::array<std::int32_t, 2> values {};
    for (;;) {
        const std::int32_t parsedTargetPosition = GetBattlePosition_4237E0(TakeBattleMInteger_438F70(scene));
        const bool targetUnavailable = parsedTargetPosition == 255;
        scene->ownerSession->WorldScene().battle.mTargetPosition = parsedTargetPosition;
        if (targetUnavailable) {
            break;
        }
        if (scene->ownerSession->WorldScene().battle.allEntries[parsedTargetPosition] == nullptr) {
            FinishBattleEvent_43B6C0(scene);
            break;
        }
        scene->ownerSession->WorldScene().battle.mResultFlags = static_cast<std::uint32_t>(TakeBattleMInteger_438F70(scene));
        const std::int32_t amount = TakeBattleMInteger_438F70(scene);
        if ((scene->ownerSession->WorldScene().battle.mResultFlags & BattleResultFlag_HasAuxiliaryGraphics) != 0) {
            TakeBattleMAuxGraphics_43BF30(
                scene, BattleMAuxGraphicsReadMode_ReadObjectFields, &firstImage, &secondImage, firstImages.data(), secondImages.data(), values.data());
        }
        const std::int32_t effectFirstImage = firstImage;
        const std::uint32_t effectFlags = scene->ownerSession->WorldScene().battle.mResultFlags;
        const std::int32_t effectTargetPosition = scene->ownerSession->WorldScene().battle.mTargetPosition;
        const std::int32_t effectCasterPosition = scene->ownerSession->WorldScene().battle.mCasterPosition;
        YobiAction* const effectCaster = scene->ownerSession->WorldScene().battle.allEntries[effectCasterPosition];
        AppendBattleEffect_439400(effectCaster, {effectTargetPosition, effectFlags, amount, effectFirstImage});
        std::int32_t imageIndex = 0;
        for (std::int32_t index = 0; index < 2; ++index) {
            if (firstImages[index] > 0) {
                imageIndex = index;
                break;
            }
        }
        const std::int32_t auxImage = firstImages[imageIndex];
        const std::int32_t auxSecondImage = secondImage;
        const std::int32_t auxFirstImage = firstImage;
        const std::uint32_t auxFlags = scene->ownerSession->WorldScene().battle.mResultFlags;
        const std::int32_t auxTargetPosition = scene->ownerSession->WorldScene().battle.mTargetPosition;
        const std::int32_t auxCasterPosition = scene->ownerSession->WorldScene().battle.mCasterPosition;
        YobiAction* const auxCaster = scene->ownerSession->WorldScene().battle.allEntries[auxCasterPosition];
        AppendBattleAuxEffects_43BC10(
            auxCaster, auxTargetPosition, auxFlags, auxFirstImage, auxSecondImage, auxImage);
        AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_Idle);
        std::uint32_t flags = scene->ownerSession->WorldScene().battle.mResultFlags;
        if ((flags & BattleResultMask_AvoidanceOrFlashDodge) == 0) {
            if ((flags & BattleResultFlag_BounceOut) != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_BounceOutAfterKnockout);
                const std::int32_t comparisonTargetPosition = scene->ownerSession->WorldScene().battle.mTargetPosition;
                if (scene->ownerSession->WorldScene().battle.currentPosition == comparisonTargetPosition) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[comparisonTargetPosition], BattleAction_RequestBattleExit);
                } else {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[comparisonTargetPosition], BattleAction_DismissPlayerPet);
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_RemoveFromBattle);
                }
                flags = scene->ownerSession->WorldScene().battle.mResultFlags;
            } else if (amount != 0 && (flags & BattleResultMask_NormalOrCritical) != 0) {
                if ((flags & BattleResultFlag_NullifyPhysical) != 0) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_PlayPhysicalNullifyEffect);
                } else if ((flags & BattleResultFlag_AbsorbPhysical) != 0) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_PlayPhysicalAbsorbEffect);
                } else if ((flags & BattleResultFlag_ReflectPhysical) != 0) {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_PlayPhysicalReflectEffect);
                } else {
                    AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition],
                        (flags & BattleResultFlag_Critical) != 0 ? BattleAction_ReactToCriticalHit : BattleAction_ReactToHit);
                }
                flags = scene->ownerSession->WorldScene().battle.mResultFlags;
            }
        }
        if ((amount != 0 || (flags & BattleResultMask_AvoidanceOrFlashDodge) != 0) && (flags & BattleResultMask_PhysicalReaction) == 0) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_ReturnToFormation);
            flags = scene->ownerSession->WorldScene().battle.mResultFlags;
            if ((flags & BattleResultFlag_FlashDodge) != 0) {
                AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_DisableFlash);
                flags = scene->ownerSession->WorldScene().battle.mResultFlags;
            }
        }
        if ((flags & BattleResultFlag_Death) != 0) {
            AppendBattleCast_4392A0(scene, scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mTargetPosition], BattleAction_HandleDeath);
        }
    }
    MoveBattleCastState_439380(scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mCasterPosition]);
    ParseBattleMRide_4239D0(scene);
    ++payload->packetSubState58;
}

// 42B253/43576F/436983共用九参生产尾；3100写1，其余两路递增。
void ProcessBattleMSkillAttackTargets(
    YobiAction* const scene, BattleScenePayload* const payload,
    const std::int32_t skill, const std::int32_t skillLevel, const std::int32_t skillLevelIndex,
    const std::int32_t fpUsed, const bool fixedState)
{
    TakeBattleMSkillAttackTargets_424620(
        scene, skill, skillLevel, skillLevelIndex, fpUsed,
        &scene->ownerSession->WorldScene().battle.mCasterPosition, &scene->ownerSession->WorldScene().battle.mValue5ABA7C,
        &scene->ownerSession->WorldScene().battle.mTargetPosition, &scene->ownerSession->WorldScene().battle.mRedirectPosition);
    MoveBattleCastState_439380(scene->ownerSession->WorldScene().battle.allEntries[scene->ownerSession->WorldScene().battle.mValue5ABA7C]);
    ParseBattleMRide_4239D0(scene);
    if (fixedState) {
        payload->packetSubState58 = BattleMSkillPhase_WaitForTurnReady;
    } else {
        ++payload->packetSubState58;
    }
}

} // namespace detail

} // namespace cg::yobi

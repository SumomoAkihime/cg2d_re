#include "LuaInternal.hpp"
#include "cg/network/CgConnection.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/session/ClientHost.hpp"
#include "cg/scene/login/LoginRequest.hpp"
#include "../platform/SessionWindow.hpp"
#include "../Yobi/battle_base.hpp"
#include "cg/world/SceneState.hpp"
#include "../world/BattleState.hpp"
#include "../world/PlayerState.hpp"
#include "../world/WorldMapState.hpp"

namespace cg::script {

// L01：固定业务槽引用；跨会话只保存稳定ID，每次取字段重查owner。
enum class DataKind { Player, Item, Pet, Skill, Technique, PetTechnique, Battle, Party };
struct DataRef {
    DataKind kind;
    int index;
    int subIndex;
    std::uint64_t sessionId; // 0仅供原回调使用，绑定当前VM所属会话。
    bool allItems;
};
static const char* const dataNames[] = {"PlayerDataVal", "InvItemData", "PetData", "SkillData", "TechData", "PetTechData", "BattleEntry", "PartyMemberData"};
static void PushData(lua_State* L, DataKind kind, int index = 0, int subIndex = 0,
    std::uint64_t sessionId = 0, bool allItems = false)
{
    auto* ref = static_cast<DataRef*>(lua_newuserdata(L, sizeof(DataRef)));
    *ref = {kind, index, subIndex, sessionId, allItems};
    luaL_setmetatable(L, dataNames[static_cast<int>(kind)]);
}
void PushPlayer(lua_State* L) { PushData(L, DataKind::Player); }
void PushBattleEntry(lua_State* L, int slot)
{
    if (slot < 0 || slot >= 20 || !GetLuaConnection(L).Owner().WorldScene().battle.entries[slot]) { lua_pushnil(L); return; }
    PushData(L, DataKind::Battle, slot);
}
static int ReadItem(lua_State* L, session::ClientSession& session, int index, std::string_view key)
{
    const auto& p = session.WorldScene().playerItems[index];
    if (key == "use") { Push(L, (p.used != 0)); return 1; }
    if (key == "name") { Push(L, p.name); return 1; }
    if (key == "memo") { Push(L, p.memo); return 1; }
    if (key == "desc") { Push(L, p.description); return 1; }
    if (key == "descLine") { Push(L, p.pages); return 1; }
    if (key == "lv") { Push(L, p.level); return 1; }
    if (key == "imageNo") { Push(L, p.imageNo); return 1; }
    if (key == "itemId") { Push(L, p.itemId); return 1; }
    if (key == "count") { Push(L, p.count); return 1; }
    if (key == "target") { Push(L, p.target); return 1; }
    if (key == "color") { Push(L, p.color); return 1; }
    if (key == "itemType") { Push(L, p.itemType); return 1; }
    if (key == "flag") { Push(L, p.flags); return 1; }
    if (key == "battleUseFlag") { Push(L, p.battleUseFlag); return 1; }
    if (key == "canUseInField") { Push(L, p.canUseInField); return 1; }
    if (key == "hasDesc") { Push(L, (p.hasDescription != 0)); return 1; }
    lua_pushnil(L); return 1;
}
static int ReadPlayer(lua_State* L, session::ClientSession& session, std::uint64_t sessionId, std::string_view key, bool allItems)
{
    if (key == "isActive") { Push(L, session::GetClientHost().CurrentSession() == &session); return 1; }
    if (key == "sessionId") {
        // 自动战斗参数的内部 ID 为 0，公开字段始终取真实宿主身份。
        for (const auto& entry : session::GetClientHost().Sessions()) {
            if (&entry.session == &session) { Push(L, entry.id); return 1; }
        }
        lua_pushnil(L); return 1;
    }
    const auto& login = session.Connection().LoginRequests();
    if (key == "account") { Push(L, login.account); return 1; }
    if (key == "charSide") { Push(L, login.selectedCharacterIndex); return 1; }
    if (key == "serverIndex") { Push(L, login.selectedServerIndex); return 1; }
    if (key == "isLogin") {
        // 9为地图、10为战斗；账号验证或旧登录回复不能代表角色仍在游戏内。
        const auto sceneType = session.WorldScene().sceneType;
        Push(L, (sceneType == 9 || sceneType == 10)
            && session.Connection().IoEnabled() && !session.Disconnected());
        return 1;
    }
    if (key == "sceneType") { Push(L, session.WorldScene().sceneType); return 1; }
    if (key == "sceneState") { Push(L, session.WorldScene().sceneState); return 1; }
    auto& p = (*session.WorldScene().player);
    if (key == "tribeType") { Push(L, p.value00); return 1; }
    if (key == "lv") { Push(L, p.level); return 1; }
    if (key == "rebirth") { Push(L, p.value08); return 1; }
    if (key == "feverTime") { Push(L, p.timerRemaining0C); return 1; }
    if (key == "enableFever") { Push(L, p.timerMode10); return 1; }
    if (key == "feverLastTick") { Push(L, p.timerTick14); return 1; }
    if (key == "hp") { Push(L, p.hp); return 1; }
    if (key == "maxHp") { Push(L, p.maxHp); return 1; }
    if (key == "fp") { Push(L, p.fp); return 1; }
    if (key == "maxFp") { Push(L, p.maxFp); return 1; }
    if (key == "exp") { Push(L, p.value58); return 1; }
    if (key == "nextExp") { Push(L, p.value68); return 1; }
    if (key == "modAttack") { Push(L, p.valuesB0[0]); return 1; }
    if (key == "modDefence") { Push(L, p.valuesB0[1]); return 1; }
    if (key == "fame") { Push(L, p.valueB8); return 1; }
    if (key == "attrs") { Push(L, p.valuesE4); return 1; }
    if (key == "injury") { Push(L, p.valueF4); return 1; }
    if (key == "penalty") { Push(L, p.valueF8); return 1; }
    if (key == "gold") { Push(L, p.valueFC); return 1; }
    if (key == "title") { Push(L, p.titleIndex100); return 1; }
    if (key == "duelPoint") { Push(L, p.value104); return 1; }
    if (key == "name") { Push(L, p.name); return 1; }
    if (key == "ownTitle") { Push(L, p.ownTitle); return 1; }
    if (key == "customTitle") { Push(L, p.text12A); return 1; }
    if (key == "familyTitle") { Push(L, p.text14B); return 1; }
    if (key == "totalSkillSlot") { Push(L, p.value16C); return 1; }
    if (key == "walkSpeed") { Push(L, p.walkSpeed); return 1; }
    if (key == "rideStepCount") { Push(L, p.value174); return 1; }
    if (key == "imageNo") { Push(L, p.imageNo); return 1; }
    if (key == "faceImage") { Push(L, p.value17C); return 1; }
    if (key == "ojbIndex") { Push(L, p.objectIndex); return 1; }
    if (key == "dir") { Push(L, p.direction); return 1; }
    if (key == "mapActionFlag") { Push(L, p.flags18A); return 1; }
    if (key == "partyMode") { Push(L, (p.flags18C & 255u)); return 1; }
    if (key == "charActionState") { Push(L, ((p.flags18C >> 16) & 255u)); return 1; }
    if (key == "actionEffectNo") { Push(L, p.value190); return 1; }
    if (key == "switchFlags") { Push(L, p.options194); return 1; }
    if (key == "battlePosition") { Push(L, p.value1A0); return 1; }
    if (key == "familyTitle2") { Push(L, p.text15BB8); return 1; }
    if (key == "crystal") { Push(L, p.value15BCC); return 1; }
    if (key == "goldLimit") { Push(L, p.values15BD0[0]); return 1; }
    if (key == "poolGoldLimit") { Push(L, p.values15BD0[1]); return 1; }
    if (key == "poolGoldLimit2") { Push(L, p.values15BD0[2]); return 1; }
    if (key == "isInjury") { Push(L, ((p.flags18C & 0x10000u) != 0)); return 1; }
    if (key == "position") { Push(L, session.WorldScene().battle.currentPosition); return 1; }
    if (key == "surprisal") { Push(L, (session.WorldScene().battle.playerFlags & 3u)); return 1; }
    if (key == "mapX") { Push(L, session.WorldScene().map.crypt->playerX); return 1; }
    if (key == "mapY") { Push(L, session.WorldScene().map.crypt->playerY); return 1; }
    if (key == "mapId") { Push(L, session.WorldScene().map.mapId); return 1; }
    if (key == "floor") { Push(L, static_cast<int>(session.WorldScene().map.floor)); return 1; }
    if (key == "vit") { Push(L, p.values78[0]); return 1; }
    if (key == "str") { Push(L, p.values78[1]); return 1; }
    if (key == "tough") { Push(L, p.values78[2]); return 1; }
    if (key == "quick") { Push(L, p.values78[3]); return 1; }
    if (key == "magic") { Push(L, p.values78[4]); return 1; }
    if (key == "stamina") { Push(L, p.values78[5]); return 1; }
    if (key == "dex") { Push(L, p.values78[6]); return 1; }
    if (key == "intelligence") { Push(L, p.values78[7]); return 1; }
    if (key == "atk") { Push(L, p.values78[8]); return 1; }
    if (key == "def") { Push(L, p.values78[9]); return 1; }
    if (key == "agi") { Push(L, p.values78[10]); return 1; }
    if (key == "magicPower") { Push(L, p.values78[11]); return 1; }
    if (key == "recovery") { Push(L, p.values78[12]); return 1; }
    if (key == "charm") { Push(L, p.values78[13]); return 1; }
    if (key == "posion") { Push(L, p.valuesBC[0]); return 1; }
    if (key == "sleep") { Push(L, p.valuesBC[1]); return 1; }
    if (key == "stone") { Push(L, p.valuesBC[2]); return 1; }
    if (key == "drunk") { Push(L, p.valuesBC[3]); return 1; }
    if (key == "confusion") { Push(L, p.valuesBC[4]); return 1; }
    if (key == "amnesia") { Push(L, p.valuesBC[5]); return 1; }
    if (key == "critical") { Push(L, p.valuesD4[0]); return 1; }
    if (key == "counter") { Push(L, p.valuesD4[1]); return 1; }
    if (key == "hitrate") { Push(L, p.valuesD4[2]); return 1; }
    if (key == "avoid") { Push(L, p.valuesD4[3]); return 1; }
    if (key == "disableAct1") { Push(L, ((session.WorldScene().battle.playerFlags & 4u) != 0)); return 1; }
    if (key == "disableAct2") { Push(L, ((session.WorldScene().battle.playerFlags & 16u) != 0)); return 1; }
    if (key == "disablePetAct1") { Push(L, ((session.WorldScene().battle.playerFlags & 8u) != 0)); return 1; }
    if (key == "disablePetAct2") { Push(L, ((session.WorldScene().battle.playerFlags & 131072u) != 0)); return 1; }
    if (key == "hasPet") { Push(L, ((session.WorldScene().battle.playerFlags & 32u) != 0)); return 1; }
    if (key == "weaponDirect") { Push(L, ((session.WorldScene().battle.playerFlags & 128u) != 0)); return 1; }
    if (key == "weaponBow") { Push(L, ((session.WorldScene().battle.playerFlags & 256u) != 0)); return 1; }
    if (key == "weaponBoomerang") { Push(L, ((session.WorldScene().battle.playerFlags & 512u) != 0)); return 1; }
    if (key == "weaponKnife") { Push(L, ((session.WorldScene().battle.playerFlags & 1024u) != 0)); return 1; }
    if (key == "petRide") { Push(L, ((session.WorldScene().battle.playerFlags & 65536u) != 0)); return 1; }
    if (key == "skillList") {
        lua_createtable(L, cg::world::kSkillSlotCount, 0);
        for (int i = 0; i < cg::world::kSkillSlotCount; ++i) {
            const auto& pair = session.WorldScene().playerSkills.pairs[i];
            if (pair.used) PushData(L, DataKind::Skill, pair.index, 0, sessionId); else lua_pushnil(L);
            lua_rawseti(L, -2, i + 1);
        }
        return 1;
    }
    if (key == "petList") {
        lua_createtable(L, 5, 0);
        for (int i = 0; i < 5; ++i) {
            if ((*session.WorldScene().petRecords)[i].used) PushData(L, DataKind::Pet, i, 0, sessionId); else lua_pushnil(L);
            lua_rawseti(L, -2, i + 1);
        }
        return 1;
    }
    if (key == "itemList" || key == "items" || key == "Items") {
        lua_createtable(L, 28, 0);
        for (int i = 0; i < 28; ++i) {
            if (allItems) {
                // UI接口返回含空槽的值快照，战斗接口返回实时userdata。
                lua_newtable(L);
                for (const char* field : {"use","name","memo","desc","descLine","color","imageNo","lv","itemId","count","itemType","canUseInField","battleUseFlag","target","flag","hasDesc"}) {
                    ReadItem(L, session, i, field); lua_setfield(L, -2, field);
                }
            } else if (session.WorldScene().playerItems[i].used) PushData(L, DataKind::Item, i, 0, sessionId); else lua_pushnil(L);
            lua_rawseti(L, -2, i + 1);
        }
        return 1;
    }
    lua_pushnil(L); return 1;
}
static int ReadPet(lua_State* L, session::ClientSession& session, std::uint64_t sessionId, int index, std::string_view key)
{
    auto& p = (*session.WorldScene().petRecords)[index];
    if (key == "use") { Push(L, (p.used != 0)); return 1; }
    if (key == "lv") { Push(L, p.value08); return 1; }
    if (key == "name") { Push(L, p.name6AC); return 1; }
    if (key == "imageNo") { Push(L, p.imageNo6A0); return 1; }
    if (key == "userPetName") { Push(L, p.name6BD); return 1; }
    if (key == "injury") { Push(L, p.values70[25]); return 1; }
    if (key == "exp") { Push(L, p.values0C[4]); return 1; }
    if (key == "nextExp") { Push(L, p.values0C[5]); return 1; }
    if (key == "petBattleState") { Push(L, (p.flags6AA & 15)); return 1; }
    if (key == "hp") { Push(L, p.values0C[0]); return 1; }
    if (key == "maxHp") { Push(L, p.values0C[1]); return 1; }
    if (key == "fp") { Push(L, p.values0C[2]); return 1; }
    if (key == "maxFp") { Push(L, p.values0C[3]); return 1; }
    // 宠物四属性（地/水/火/风）：宠物主属性包写入 values70[21..24]，与宠物详情属性条同源。
    if (key == "earth") { Push(L, p.values70[21]); return 1; }
    if (key == "water") { Push(L, p.values70[22]); return 1; }
    if (key == "fire") { Push(L, p.values70[23]); return 1; }
    if (key == "wind") { Push(L, p.values70[24]); return 1; }
    if (key == "loyalty") { Push(L, p.values70[10]); return 1; }
    if (key == "seqNo") { Push(L, p.value6D0); return 1; }
    if (key == "tribe") { Push(L, p.value04); return 1; }
    if (key == "techList") {
        lua_createtable(L, cg::world::kPetTechniqueSlotCount, 0);
        for (int i = 0; i < cg::world::kPetTechniqueSlotCount; ++i) {
            const auto& pair = p.techniquePairs650[i];
            if (pair.used) PushData(L, DataKind::PetTechnique, index, pair.index, sessionId); else lua_pushnil(L);
            lua_rawseti(L, -2, i + 1);
        }
        return 1;
    }
    lua_pushnil(L); return 1;
}
static int ReadSkill(lua_State* L, session::ClientSession& session, std::uint64_t sessionId, int index, std::string_view key)
{
    const auto& p = session.WorldScene().playerSkills.skills[index];
    if (key == "lv") { Push(L, p.level); return 1; }
    if (key == "name") { Push(L, p.name); return 1; }
    if (key == "exp") { Push(L, p.experience); return 1; }
    if (key == "nextExp") { Push(L, p.nextExperience); return 1; }
    if (key == "seqNo") { Push(L, p.sequence); return 1; }
    if (key == "maxLv") { Push(L, p.maxLevel); return 1; }
    if (key == "skillId") { Push(L, p.skillId); return 1; }
    if (key == "fpReduce") { Push(L, p.fpReduce); return 1; }
    if (key == "reqSlot") { Push(L, static_cast<std::int8_t>(p.requiredSlots19[0])); return 1; }
    if (key == "index") { Push(L, index); return 1; }
    if (key == "canUse") {
        bool used = false;
        for (const auto& pair : session.WorldScene().playerSkills.pairs) if (pair.used && pair.index == index) used = true;
        Push(L, used && (session.WorldScene().battle.skillFlags & (1u << index)) != 0); return 1;
    }
    if (key == "techList") {
        lua_createtable(L, cg::world::kTechniqueSlotCount, 0);
        for (int i = 0; i < cg::world::kTechniqueSlotCount; ++i) {
            if (p.techniques3C[i].used88) PushData(L, DataKind::Technique, index, i, sessionId); else lua_pushnil(L);
            lua_rawseti(L, -2, i + 1);
        }
        return 1;
    }
    lua_pushnil(L); return 1;
}
static int ReadTechnique(lua_State* L, session::ClientSession& session, int index, int sub, std::string_view key)
{
    const auto& p = session.WorldScene().playerSkills.skills[index].techniques3C[sub];
    if (key == "reqLv") { Push(L, p.value90); return 1; }
    if (key == "field") { Push(L, p.value80); return 1; }
    if (key == "name") { Push(L, p.name); return 1; }
    if (key == "use") { Push(L, (p.used88 != 0)); return 1; }
    if (key == "target") { Push(L, (p.value84 & 0xFFFF)); return 1; }
    if (key == "desc") { Push(L, p.description); return 1; }
    if (key == "canUse") { Push(L, (p.value8C != 0)); return 1; }
    if (key == "fp") { Push(L, p.value7C); return 1; }
    lua_pushnil(L); return 1;
}
static int ReadPetTechnique(lua_State* L, session::ClientSession& session, int index, int sub, std::string_view key)
{
    const auto& pet = (*session.WorldScene().petRecords)[index];
    const auto& p = pet.techniquesD8[sub];
    if (key == "use") { Push(L, (p.used != 0)); return 1; }
    if (key == "name") { Push(L, p.name); return 1; }
    if (key == "desc") { Push(L, p.description); return 1; }
    if (key == "fp") { Push(L, p.fp); return 1; }
    if (key == "techId") { Push(L, p.techniqueId); return 1; }
    if (key == "seqNo") { Push(L, p.sequence); return 1; }
    if (key == "field") { Push(L, p.field); return 1; }
    if (key == "target") { Push(L, p.target); return 1; }
    if (key == "canUse") { Push(L, (pet.used && (session.WorldScene().battle.petSkillFlags & (1u << sub)) != 0)); return 1; }
    if (key == "index") { Push(L, (pet.used ? sub : -1)); return 1; }
    lua_pushnil(L); return 1;
}
static int ReadBattle(lua_State* L, session::ClientSession& session, int index, std::string_view key)
{
    auto* p = session.WorldScene().battle.entries[index];
    if (!p) { lua_pushnil(L); return 1; }
    if (key == "battlePos") { Push(L, p->value1D4); return 1; }
    if (key == "lv") { Push(L, p->field1D0); return 1; }
    if (key == "imageNo") { Push(L, p->imageNo); return 1; }
    if (key == "name") { Push(L, p->nameC4); return 1; }
    if (key == "hp") { Push(L, p->readiness); return 1; }
    if (key == "fp") { Push(L, p->barValue1B0); return 1; }
    if (key == "maxHp") { Push(L, p->maxHp); return 1; }
    if (key == "maxFp") { Push(L, p->barMaximum1C0); return 1; }
    const auto* payload = p->payload.battleActor;
    if (!payload) { lua_pushnil(L); return 1; }
    if (key == "isPlayer") { Push(L, ((payload->flagsFDC & cg::yobi::detail::BattleActorFlag_Player) != 0)); return 1; }
    if (key == "isPet") { Push(L, ((payload->flagsFDC & cg::yobi::detail::BattleActorFlag_Pet) != 0)); return 1; }
    if (key == "isDeath") { Push(L, ((payload->flagsFDC & cg::yobi::detail::BattleActorFlag_Dead) != 0)); return 1; }
    if (key == "isTwoAction") { Push(L, ((payload->flagsFDC & cg::yobi::detail::BattleActorFlag_TwoActions) != 0)); return 1; }
    if (key == "isPoison") { Push(L, ((payload->flagsFDC & cg::yobi::detail::BattleActorFlag_Poison) != 0)); return 1; }
    if (key == "isSleep") { Push(L, ((payload->flagsFDC & cg::yobi::detail::BattleActorFlag_Sleep) != 0)); return 1; }
    if (key == "isStone") { Push(L, ((payload->flagsFDC & cg::yobi::detail::BattleActorFlag_Stone) != 0)); return 1; }
    if (key == "isDrug") { Push(L, ((payload->flagsFDC & cg::yobi::detail::BattleActorFlag_Inebriety) != 0)); return 1; }
    if (key == "isConfusion") { Push(L, ((payload->flagsFDC & cg::yobi::detail::BattleActorFlag_Confusion) != 0)); return 1; }
    if (key == "isForget") { Push(L, ((payload->flagsFDC & cg::yobi::detail::BattleActorFlag_Forget) != 0)); return 1; }
    lua_pushnil(L); return 1;
}
// 队伍成员槽位（0=队长）：对象编号/名字/等级来自 JJQj，血魔来自 TNT 写入 action 的值。
static int ReadParty(lua_State* L, session::ClientSession& session, const int slot, std::string_view key)
{
    if (slot < 0 || slot >= 5) { lua_pushnil(L); return 1; }
    auto& world = session.WorldScene();
    auto& s = world.petMapSlots[static_cast<std::size_t>(slot)];
    if (key == "slot") { Push(L, slot); return 1; }
    const bool valid = s.flags != 0;
    if (key == "valid") { Push(L, valid); return 1; }
    if (!valid) {
        if (key == "name") { Push(L, std::wstring()); return 1; }
        if (key == "lv" || key == "hp" || key == "maxHp" || key == "fp" || key == "maxFp"
            || key == "imageNo" || key == "objectIndex") { Push(L, 0); return 1; }
        if (key == "isLeader" || key == "isSelf") { Push(L, false); return 1; }
        lua_pushnil(L); return 1;
    }
    const bool isSelf = world.player != nullptr && s.objectIndex == world.player->objectIndex;
    if (key == "isLeader") { Push(L, slot == 0); return 1; }
    if (key == "isSelf") { Push(L, isSelf); return 1; }
    if (key == "objectIndex") { Push(L, static_cast<std::int32_t>(s.objectIndex)); return 1; }
    if (key == "name") { Push(L, s.name18); return 1; }
    if (key == "lv") { Push(L, s.level08); return 1; }
    if (key == "imageNo") {
        Push(L, isSelf ? world.player->imageNo : (s.action ? s.action->imageNo : 0));
        return 1;
    }
    if (isSelf && world.player) {
        if (key == "hp") { Push(L, static_cast<std::int32_t>(world.player->hp)); return 1; }
        if (key == "maxHp") { Push(L, static_cast<std::int32_t>(world.player->maxHp)); return 1; }
        if (key == "fp") { Push(L, static_cast<std::int32_t>(world.player->fp)); return 1; }
        if (key == "maxFp") { Push(L, static_cast<std::int32_t>(world.player->maxFp)); return 1; }
    }
    if (s.action == nullptr) {
        if (key == "hp" || key == "maxHp" || key == "fp" || key == "maxFp") { Push(L, 0); return 1; }
        lua_pushnil(L); return 1;
    }
    if (key == "hp") { Push(L, s.action->readiness); return 1; }
    if (key == "maxHp") { Push(L, s.action->maxHp); return 1; }
    if (key == "fp") { Push(L, s.action->barValue1B0); return 1; }
    if (key == "maxFp") { Push(L, s.action->barMaximum1C0); return 1; }
    lua_pushnil(L); return 1;
}
static bool CanReadPlayer(session::ClientSession& session)
{
    const auto& world = session.WorldScene();
    return !session.Lua().shuttingDown && world.player && world.petRecords && world.map.crypt;
}
static int PlayerActiveSession(lua_State* L)
{
    const auto* ref = static_cast<DataRef*>(luaL_checkudata(L, 1, dataNames[static_cast<int>(DataKind::Player)]));
    auto id = ref->sessionId;
    if (id == 0) {
        // 自动战斗参数绑定调用 VM 的连接，不以当前前台会话替代。
        const auto& owner = GetLuaConnection(L).Owner();
        for (const auto& entry : session::GetClientHost().Sessions()) {
            if (&entry.session == &owner) { id = entry.id; break; }
        }
    }
    lua_pushboolean(L, platform::RequestSessionActivation(id));
    return 1;
}
static int DataIndex(lua_State* L)
{
    const auto kind = static_cast<DataKind>(lua_tointeger(L, lua_upvalueindex(1)));
    const auto* ref = static_cast<DataRef*>(luaL_checkudata(L, 1, dataNames[static_cast<int>(kind)]));
    const char* name = lua_tostring(L, 2);
    if (!name) { lua_pushnil(L); return 1; }
    // 方法不依赖玩家数据就绪；已关闭对象仍可调用并得到false。
    if (kind == DataKind::Player && std::string_view(name) == "ActiveSession") {
        lua_pushcfunction(L, SafeLuaCall<PlayerActiveSession>); return 1;
    }
    auto* owner = ref->sessionId == 0 ? &GetLuaConnection(L).Owner()
        : session::GetClientHost().FindSession(ref->sessionId);
    if (!owner || !CanReadPlayer(*owner)) { lua_pushnil(L); return 1; }
    switch (kind) {
    case DataKind::Player: return ReadPlayer(L, *owner, ref->sessionId, name, ref->allItems);
    case DataKind::Item: return ReadItem(L, *owner, ref->index, name);
    case DataKind::Pet: return ReadPet(L, *owner, ref->sessionId, ref->index, name);
    case DataKind::Skill: return ReadSkill(L, *owner, ref->sessionId, ref->index, name);
    case DataKind::Technique: return ReadTechnique(L, *owner, ref->index, ref->subIndex, name);
    case DataKind::PetTechnique: return ReadPetTechnique(L, *owner, ref->index, ref->subIndex, name);
    case DataKind::Battle: return ReadBattle(L, *owner, ref->index, name);
    case DataKind::Party: return ReadParty(L, *owner, ref->index, name);
    }
    lua_pushnil(L); return 1;
}
static int PlayerGetByIndex(lua_State* L)
{
    const lua_Number index = luaL_checknumber(L, 1);
    auto& host = session::GetClientHost();
    if (!(index >= 1 && index <= static_cast<lua_Number>(host.SessionCount()))) {
        lua_pushnil(L); return 1;
    }
    const auto ordinal = static_cast<std::size_t>(index);
    if (static_cast<lua_Number>(ordinal) != index) { lua_pushnil(L); return 1; }
    std::size_t current = 0;
    for (auto& entry : host.Sessions()) {
        if (++current != ordinal) continue;
        if (CanReadPlayer(entry.session)) PushData(L, DataKind::Player, 0, 0, entry.id, true);
        else lua_pushnil(L);
        return 1;
    }
    lua_pushnil(L); return 1;
}
static int PlayerGetBySessionId(lua_State* L)
{
    const lua_Number id = luaL_checknumber(L, 1);
    for (auto& entry : session::GetClientHost().Sessions()) {
        if (static_cast<lua_Number>(entry.id) != id) continue;
        if (CanReadPlayer(entry.session)) PushData(L, DataKind::Player, 0, 0, entry.id, true);
        else lua_pushnil(L);
        return 1;
    }
    lua_pushnil(L); return 1;
}
static int PlayerGetByAccount(lua_State* L)
{
    std::size_t length = 0;
    const char* bytes = luaL_checklstring(L, 1, &length);
    const auto account = text::FromGbkWide(std::string_view(bytes, length));
    if (!account.empty()) {
        for (auto& entry : session::GetClientHost().Sessions()) {
            if (CanReadPlayer(entry.session) && entry.session.Connection().LoginRequests().account == account) {
                PushData(L, DataKind::Player, 0, 0, entry.id, true);
                return 1;
            }
        }
    }
    lua_pushnil(L); return 1;
}
static int PlayerIndex(lua_State* L)
{
    const char* key = lua_tostring(L, 2);
    if (key && std::string_view(key) == "SessionCount") {
        Push(L, session::GetClientHost().SessionCount()); return 1;
    }
    lua_pushnil(L); return 1;
}
// 全局 PartyMember[slot]：有效槽返回 PartyMemberData，空槽或无队伍返回 false。
static int PartyMemberIndex(lua_State* L)
{
    const auto slot = lua_tonumber(L, 2);
    if (!lua_isnumber(L, 2) || !(slot >= 0 && slot < 5) || slot != static_cast<int>(slot)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    auto& owner = GetLuaConnection(L).Owner();
    if (!CanReadPlayer(owner)
        || owner.WorldScene().petMapSlots[static_cast<std::size_t>(slot)].flags == 0) {
        lua_pushboolean(L, 0);
        return 1;
    }
    PushData(L, DataKind::Party, static_cast<int>(slot), 0, 0);
    return 1;
}
static int DataToString(lua_State* L)
{
    const int kind = static_cast<int>(lua_tointeger(L, lua_upvalueindex(1)));
    luaL_checkudata(L, 1, dataNames[kind]);
    lua_pushfstring(L, "%s_%p", dataNames[kind], lua_touserdata(L, 1));
    return 1;
}
void RegisterLuaData(lua_State* L)
{
    for (int i = 0; i < 8; ++i) {
        luaL_newmetatable(L, dataNames[i]);
        lua_pushinteger(L, i); lua_pushcclosure(L, SafeLuaCall<DataIndex>, 1); lua_setfield(L, -2, "__index");
        lua_pushinteger(L, i); lua_pushcclosure(L, DataToString, 1); lua_setfield(L, -2, "__tostring");
        lua_pop(L, 1);
    }
    lua_newtable(L);
    lua_pushcfunction(L, SafeLuaCall<PlayerGetByAccount>); lua_setfield(L, -2, "GetByAccount");
    lua_pushcfunction(L, SafeLuaCall<PlayerGetByIndex>); lua_setfield(L, -2, "GetByIndex");
    lua_pushcfunction(L, SafeLuaCall<PlayerGetBySessionId>); lua_setfield(L, -2, "GetBySessionId");
    lua_newtable(L);
    lua_pushcfunction(L, SafeLuaCall<PlayerIndex>); lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2); lua_setglobal(L, "Player");
    lua_newtable(L);
    lua_newtable(L);
    lua_pushcfunction(L, SafeLuaCall<PartyMemberIndex>); lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
    lua_setglobal(L, "PartyMember");
}
} // namespace cg::script

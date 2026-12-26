#include "cg/tactical/ArcaneEquipment.hpp"
#include "cg/tactical/TacticalProtocol.hpp"
#include "cg/session/ClientSession.hpp"
#include "cg/network/CgConnection.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/text/Encoding.hpp"
#include "cg/ui/WindowRuntime.hpp"
#include "cg/world/SceneState.hpp"
#include "../world/ChatHistory.hpp"
#include <yaml-cpp/yaml.h>
#include <algorithm>
#include <cstddef>
#include <charconv>
#include <limits>
#include <set>
#include <stdexcept>

namespace cg::arcane {
namespace {
void require(bool condition) { if(!condition)throw std::invalid_argument("星盘快照无效"); }
int number(const YAML::Node& node,int min,int max) {require(node.IsScalar());const auto n=node.as<int>();require(n>=min&&n<=max);return n;}
std::string text(const YAML::Node& node,std::size_t max) {require(node.IsScalar());auto value=node.as<std::string>();require(value.size()<=max);return value;}
std::uint64_t decimal(const YAML::Node& node) {
    const auto value=text(node,20);std::uint64_t result=0;
    const auto parsed=std::from_chars(value.data(),value.data()+value.size(),result);
    require(parsed.ec==std::errc{}&&parsed.ptr==value.data()+value.size());return result;
}
std::array<int,7> vector(const YAML::Node& node,int min=0,int max=100000) {
    require(node.IsSequence()&&node.size()==7);std::array<int,7> result{};
    for(std::size_t i=0;i<7;++i)result[i]=number(node[i],min,max);return result;
}
Crystal definition(const YAML::Node& node) {
    require(node.IsMap());Crystal value;
    value.itemTemplate=number(node["template"],0,2147483646);
    value.name=cg::text::FromUtf8Wide(text(node["name"],128));value.school=number(node["school"],-1,6);
    value.points=vector(node["points"]);
    if(node["description"])value.description=cg::text::FromUtf8Wide(text(node["description"],1024));
    if(node["minimumGrade"])value.minimumGrade=number(node["minimumGrade"],1,3);
    if(node["itemLevel"])value.itemLevel=number(node["itemLevel"],1,5);
    if(node["exclusiveGroup"])value.exclusiveGroup=number(node["exclusiveGroup"],0,2147483647);
    if(node["cost"])value.cost=vector(node["cost"]);
    if(node["craftable"])value.craftable=node["craftable"].as<bool>();
    if(node["enabled"])value.enabled=node["enabled"].as<bool>();
    return value;
}
Crystal crystal(const YAML::Node& node,const std::vector<Crystal>& definitions,int durabilityRules) {
    Crystal value;
    if(node["name"])value=definition(node);
    else {
        const auto itemTemplate=number(node["template"],0,2147483646);
        const auto found=std::find_if(definitions.begin(),definitions.end(),
            [&](const auto& item){return item.itemTemplate==itemTemplate;});
        require(found!=definitions.end());value=*found;value.cost={};
    }
    value.id=text(node["id"],32);require(value.id.size()==32&&value.id.find_first_not_of("0123456789abcdef")==value.id.npos);
    value.slot=number(node["slot"],-1,107);
    value.lease=decimal(node["lease"]);require(value.slot==-1||value.lease!=0);
    if(durabilityRules) {
        value.maxDurability=number(node["maxDurability"],200,200);
        value.durability=number(node["durability"],0,value.maxDurability);
        value.repairCost=vector(node["repairCost"]);
        // 完整与简版实例都以服务端当前可用性为准；旧目录不强制携带该字段。
        value.enabled=node["enabled"].as<bool>();
    }
    return value;
}
Modifiers modifiers(const YAML::Node& node) {
    require(node.IsMap());Modifiers value;
    const auto percent=node["percent"];require(percent.IsSequence()&&percent.size()==6);
    for(std::size_t i=0;i<6;++i)value.percent[i]=number(percent[i],-5000,5000);
    value.magicResistance=number(node["magicResistance"],-10000,10000);
    value.movement=number(node["movement"],-42,42);
    if(node["hit"])value.hit=number(node["hit"],-10000,10000);
    if(node["critical"])value.critical=number(node["critical"],-10000,10000);
    if(node["evasion"])value.evasion=number(node["evasion"],-10000,10000);
    if(const auto values=node["statusResistances"]) {
        require(values.IsSequence() && (values.size()>=8 && values.size()<=value.statusResistances.size()));
        for(std::size_t index=0;index<values.size();++index)
            value.statusResistances[index]=number(values[index],0,100);
    }
    return value;
}
bool send(session::ClientSession& session,std::string_view command,const std::string& payload,bool preview=false,std::string_view confirmCommand="ArApply") {
    auto& state=session.TacticalProtocol().arcane;
    if(state.revisionRead!=State::RevisionRead::none && (command!="ArSync" || payload!="1"))return false;
    const auto packet=std::string(command)+" "+payload+" \n";
    if(session.Connection().SendPacket(packet.data(),static_cast<std::uint32_t>(packet.size()))!=network::SendResult::Queued) {
        state.feedback=L"请求未发送，请检查连接。";
        world::AppendChatMessage_44B050(session,state.feedback,4,3);return false;
    }
    if(state.revisionRead!=State::RevisionRead::none)state.revisionRead=State::RevisionRead::requested;
    state.busy=true;state.waitingPreview=preview;state.request=payload;state.confirmPayload.clear();state.confirmCommand=confirmCommand;
    state.requestedAt=platform::ReadTickCount64();state.feedback.clear();return true;
}
}
std::wstring ErrorText(std::string_view code) {
    if(code.empty())return {};
    if(code=="NOT_CONFIGURED")return L"服务器尚未启用奥术星盘。";
    if(code=="STORAGE_UNCONFIRMED")return L"存储结果正在自动确认，请稍候。";
    if(code=="INVENTORY_UNCONFIRMED")return L"背包状态暂未确认，正在自动同步。";
    if(code=="IN_BATTLE")return L"战斗中不能装卸魔晶。";
    if(code=="BUSY"||code=="NOT_READY")return L"星盘尚未就绪，请稍后重试。";
    if(code=="REVISION_CONFLICT"||code=="ITEM_STALE")return L"装配或背包已变化，请重新选择。";
    if(code=="CHANGE_5")return L"请先确认职业资格和星盘状态。";
    if(code=="STARTER_SPACE")return L"背包空位不足，请为初始魔晶留出空间。";
    if(code=="CHANGE_7")return L"该孔尚未开放。";
    if(code=="CHANGE_9")return L"魔晶不符合孔位的属性或职业限制。";
    if(code=="VARIANT_LOCKED")return L"请先完成对应任务并领取原版魔晶，再装备这枚变体。";
    if(code=="CHANGE_11")return L"星盘已有同类互斥魔晶。";
    if(code=="CHANGE_15")return L"晶孔等级不足，请先升级所选晶孔。";
    if(code=="ASSETS_BUSY")return L"请先结束交易、摆摊或观战，再使用工房。";
    if(code=="MATERIAL_SHORTAGE")return L"对应属性的水晶碎片不足。";
    if(code=="MAX_GRADE")return L"该晶孔已达到 Lv3。";
    if(code=="CHANGE_16")return L"职业阶段不足，无法装备该等级魔晶。";
    if(code=="CHANGE_17")return L"魔晶已破损，请先到工房修复。";
    if(code=="CHANGE_18")return L"该魔晶已暂停使用。";
    if(code=="REPAIR_FULL")return L"魔晶耐久已满，无需修复。";
    if(code=="NPC_REQUIRED")return L"请重新与星盘技师交谈。";
    if(code=="JOB_GRADE_REQUIRED")return L"职业阶段不足，王宫可升Lv2，大师可升Lv3。";
    if(code=="PREVIOUS_SOCKET_REQUIRED")return L"请先开放同一条链上的前置晶孔。";
    if(code=="SOCKET_ALREADY_OPEN")return L"该晶孔已开放。";
    if(code=="CRYSTAL_LIMIT")return L"魔晶持有量已达上限，请先整理魔晶。";
    if(code=="CHANGE_12")return L"背包已满，请先空出一格。";
    return L"本次操作未被接受，请稍后重试。";
}
std::vector<RepairTarget> RepairItems(const Snapshot& snapshot) {
    std::vector<RepairTarget> result;
    if(snapshot.durabilityRules!=1)return result;
    const auto damaged=[](const Crystal& item){return item.enabled && item.durability<item.maxDurability;};
    for(int index=0;index<7;++index) {
        const auto& item=snapshot.sockets[index].crystal;
        if(item && damaged(*item))result.push_back({&*item,index});
    }
    const auto equipped=result.size();
    for(const auto& item:snapshot.bag)if(item.slot>=8 && damaged(item))result.push_back({&item,-1});
    std::sort(result.begin()+static_cast<std::ptrdiff_t>(equipped),result.end(),
        [](const auto& a,const auto& b){return a.item->slot<b.item->slot;});
    return result;
}
namespace {
std::string RepairPayload(const Snapshot& snapshot,const Crystal& item) {
    return std::to_string(snapshot.session)+'|'+std::to_string(snapshot.catalog)+'|'+std::to_string(snapshot.revision)+'|'+
        item.id+'|'+std::to_string(item.durability);
}
bool RepairMatches(const Snapshot& snapshot,std::string_view identity,std::string_view request) {
    if(!snapshot.preview || snapshot.preview->kind!="repair")return false;
    const auto& preview=*snapshot.preview;
    for(const auto& row:RepairItems(snapshot)) {
        if(row.item->id==identity && row.socket==preview.socket && row.item->itemTemplate==preview.target &&
            row.item->repairCost==preview.cost && RepairPayload(snapshot,*row.item)==request)return true;
    }
    return false;
}
bool WorkshopPreviewMatches(const State& state,const Snapshot& snapshot,std::string_view request) {
    if(!state.workshop||state.workshopPreviewRequested||!snapshot.workshopAvailable||
        !snapshot.initialized||snapshot.pending||!snapshot.preview||!snapshot.error.empty())return false;
    const auto& preview=*snapshot.preview;
    if(state.tab==4) {
        return state.confirmCommand=="ArRepair"&&RepairMatches(snapshot,state.selectedCrystal,request);
    }
    if(state.tab==2) {
        if(state.confirmCommand!="ArBuy"||preview.kind!="buy"||preview.target!=state.selectedTemplate)return false;
        return std::any_of(snapshot.exchange.begin(),snapshot.exchange.end(),[&](const auto& item) {
            return item.itemTemplate==preview.target&&item.matchesCraftFilter(state.school)&&
                item.minimumGrade==preview.grade&&item.cost==preview.cost;
        });
    }
    if(state.tab!=3||state.socket<0||state.socket>=7||preview.socket!=state.socket||
        preview.target!=state.socket)return false;
    const auto& socket=snapshot.sockets[state.socket];
    if(snapshot.openMask&(1<<state.socket)) {
        return state.confirmCommand=="ArUpgrade"&&preview.kind=="upgrade"&&preview.grade==socket.grade+1&&
            preview.grade<=snapshot.maxSocketGrade&&preview.cost==socket.upgradeCost;
    }
    return state.socket>0&&state.confirmCommand=="ArUnlock"&&preview.kind=="open"&&
        preview.grade==socket.grade&&preview.cost==socket.openCost;
}
}
bool AcceptState(session::ClientSession& session,std::string_view bytes) {
    try {
        require(bytes.size()<=512*1024);
        const auto root=YAML::Load(std::string(bytes));require(root.IsMap()&&number(root["version"],1,1)==1);
        auto& state=session.TacticalProtocol().arcane;
        Snapshot value;value.session=decimal(root["session"]);require(value.session!=0);
        std::array<int,7> earned{};
        value.catalog=static_cast<std::uint32_t>(number(root["catalog"],0,2147483647));value.revision=decimal(root["revision"]);
        value.initialized=root["initialized"].as<bool>();value.pending=root["pending"].as<bool>();value.battle=root["battle"].as<bool>();
        value.openMask=number(root["openMask"],0,127);value.profile=text(root["profile"],32);value.error=text(root["error"],80);
        value.required=vector(root["required"],-1,6);
        if(const auto mp=root["mpCapacity"]) {
            require(value.initialized && mp.IsMap());
            MpCapacity view;
            view.native=mp["native"].as<bool>();
            view.base=number(mp["base"],0,21000);
            view.maximum=number(mp["maximum"],0,(std::numeric_limits<int>::max)());
            view.parts=vector(mp["parts"],0,3000);
            view.gains=vector(mp["gains"],0,21000);
            int total=0;
            for(std::size_t i=0;i<view.parts.size();++i) {
                require(!view.parts[i] || (value.openMask&(1<<i)));
                require(!view.native || !view.gains[i]);
                total+=view.parts[i];
            }
            require(total==view.base && (view.native ? total==0 : view.parts[0]>0));
            value.mpCapacity=view;
        }
        if(root["activationRules"]) {
            value.activationRules=number(root["activationRules"],1,1);
            value.starterCount=number(root["starterCount"],0,100);
        }
        if(root["equipmentRules"])value.equipmentRules=number(root["equipmentRules"],0,1);
        if(root["variantUnlocks"])value.variantUnlocks=number(root["variantUnlocks"],0,3);
        if(root["durabilityRules"])value.durabilityRules=number(root["durabilityRules"],0,1);
        const bool definitions=!root["definitions"] || root["definitions"].as<bool>();
        if(!definitions) {
            require(state.snapshot && state.snapshot->definitionsCached && state.snapshot->session==value.session &&
                state.snapshot->catalog==value.catalog);
            value.exchange=state.snapshot->exchange;value.spells=state.snapshot->spells;
        }
        value.definitionsCached=true;
        if(root["professionRules"]) {
            value.professionRules=number(root["professionRules"],1,1)==1;
            value.maxItemLevel=number(root["maxItemLevel"],0,5);
            value.maxSocketGrade=number(root["maxSocketGrade"],0,3);
        }
        if(root["workshopAvailable"])value.workshopAvailable=root["workshopAvailable"].as<bool>();
        const bool openWorkshop=root["workshopOpen"]&&root["workshopOpen"].as<bool>();
        require(!openWorkshop||value.workshopAvailable);
        if(root["crystalRules"])value.crystalRules=number(root["crystalRules"],1,2);
        if(value.crystalRules>=2){
            value.materials=vector(root["materials"],0,1000100000);
            if(const auto balance=root["fragmentBalance"]) {
                value.fragmentBalance=vector(balance,0,999999999);
                for(std::size_t i=0;i<value.materials.size();++i)
                    require((*value.fragmentBalance)[i]<=value.materials[i]);
            }
            if(const auto amount=root["fragmentEarned"])earned=vector(amount,0,999999999);
            value.modifiers=modifiers(root["modifiers"]);
            if(definitions) {
                const auto exchange=root["exchange"];require(exchange.IsSequence()&&exchange.size()<=256);
                std::set<int> templates;
                for(const auto& node:exchange){auto entry=definition(node);require(templates.insert(entry.itemTemplate).second);value.exchange.push_back(std::move(entry));}
            }
        }
        const auto chains=root["chains"];require(chains.IsSequence()&&chains.size()<=6);
        std::set<int> linked;
        for(const auto& chain:chains){require(chain.IsSequence()&&chain.size()<=6);std::vector<int> line;
            for(const auto& node:chain){const auto socket=number(node,1,6);require(linked.insert(socket).second);line.push_back(socket);}value.chains.push_back(std::move(line));}
        if(value.activationRules) {
            if(value.initialized) {
                require(value.profile=="personal" && (value.openMask&1)!=0);
                if(value.chains.empty()) {
                    for(const int school:value.required)require(school==-1);
                } else require(linked.size()==6);
                for(const auto& line:value.chains)require(!line.empty());
            } else require(value.chains.empty() && value.openMask==0 && value.profile.empty());
        }
        const auto sockets=root["sockets"];require(sockets.IsSequence()&&sockets.size()==7);
        std::set<std::string> identities;
        for(std::size_t i=0;i<7;++i){value.sockets[i].status=number(sockets[i]["status"],0,5);
            if(value.crystalRules>=2){value.sockets[i].grade=number(sockets[i]["grade"],1,3);value.sockets[i].upgradeCost=vector(sockets[i]["upgradeCost"]);}
            if(sockets[i]["openCost"])value.sockets[i].openCost=vector(sockets[i]["openCost"]);
            if(!sockets[i]["item"].IsNull()){auto item=crystal(sockets[i]["item"],value.exchange,value.durabilityRules);require(item.slot==-1&&identities.insert(item.id).second);value.sockets[i].crystal=std::move(item);}}
        const auto bag=root["bag"];require(bag.IsSequence()&&bag.size()<=256);
        for(const auto& node:bag){auto item=crystal(node,value.exchange,value.durabilityRules);require(identities.insert(item.id).second);value.bag.push_back(std::move(item));}
        std::set<int> techs;
        if(definitions) {
            const auto spells=root["spells"];require(spells.IsSequence()&&spells.size()<=256);
            for(const auto& node:spells){Spell spell;spell.tech=number(node["tech"],0,2147483646);require(techs.insert(spell.tech).second);
                spell.name=cg::text::FromUtf8Wide(text(node["name"],128));spell.school=number(node["school"],0,6);spell.required=vector(node["required"]);
                if(node["mp"])spell.mp=number(node["mp"],0,(std::numeric_limits<int>::max)());
                if(node["cast"])spell.cast=number(node["cast"],0,(std::numeric_limits<int>::max)());
                if(node["diameter"])spell.diameter=number(node["diameter"],0,(std::numeric_limits<int>::max)());
                if(node["area"])spell.area=cg::text::FromUtf8Wide(text(node["area"],128));
                if(node["effect"])spell.effect=cg::text::FromUtf8Wide(text(node["effect"],1024));
                spell.available=node["available"].as<bool>();value.spells.push_back(std::move(spell));}
        }else for(const auto& spell:value.spells)techs.insert(spell.tech);
        if(const auto available=root["availableSpells"]) {
            require(available.IsSequence()&&available.size()<=256);
            std::set<int> unlocked;
            for(const auto& node:available) {
                const auto tech=number(node,0,2147483646);
                require(techs.contains(tech)&&unlocked.insert(tech).second);
            }
            for(auto& spell:value.spells)spell.available=unlocked.contains(spell.tech);
        }else require(definitions);
        std::string previewRequest;
        if(!root["preview"].IsNull()) {
            previewRequest=text(root["preview"]["request"],512);
            Preview preview;
            const auto node=root["preview"];
            if(node["kind"])preview.kind=text(node["kind"],16);
            const bool repair=preview.kind=="repair" && value.durabilityRules==1;
            require(preview.kind=="equip"||preview.kind=="buy"||preview.kind=="upgrade"||preview.kind=="open"||repair);
            preview.socket=number(node["socket"],repair?-1:0,6);
            if(preview.kind!="equip"){
                preview.target=number(node["target"],0,2147483646);preview.grade=number(node["grade"],1,3);preview.cost=vector(node["cost"]);
                if(preview.kind=="upgrade"||preview.kind=="open")require(preview.target==preview.socket);
                if(repair)require(preview.grade==1);
            }
            if(node["modifiers"])preview.modifiers=modifiers(node["modifiers"]);
            const auto list=[&](const YAML::Node& node,std::vector<int>& out){require(node.IsSequence()&&node.size()<=128);
                for(const auto& item:node){const auto tech=number(item,0,2147483646);require(techs.contains(tech));out.push_back(tech);}};
            list(root["preview"]["unlocks"],preview.unlocks);list(root["preview"]["loses"],preview.loses);value.preview=std::move(preview);
        }
        using RevisionRead=State::RevisionRead;
        const bool sameSession=state.snapshot && state.snapshot->session==value.session;
        const bool failed=!value.preview && (value.error=="STORAGE_UNCONFIRMED" || value.error=="REVISION_CONFLICT");
        // 行走磨损在落库前可能已显示更高的修订。只认明确失败，以及随后同会话
        // ArSync 1：可信账本直接返回完整定义；否则先完整 pending，再回读库结果（可省略目录）。
        const bool readReply=sameSession && state.busy && !openWorkshop && !value.preview && value.error.empty();
        const bool fullReply=readReply && state.revisionRead==RevisionRead::requested && definitions;
        const bool reading=fullReply && value.pending;
        const bool recovered=readReply && !value.pending && (fullReply || state.revisionRead==RevisionRead::pending);
        if(reading)state.revisionRead=RevisionRead::pending;
        if(sameSession && value.revision<state.snapshot->revision && !failed && !recovered)return false;
        const bool justActivated=sameSession && state.activationRequested && value.activationRules &&
            value.initialized && !value.pending && value.error.empty();
        if(!sameSession || !value.pending || !value.error.empty())state.activationRequested=false;
        // 仅提示服务端确认的本次入账，不将修复扣料、重读或普通背包变化推断为战利品。
        // 尚未开启星盘也能领到碎片；pending 可能属于随后另一笔已排队的奖励。
        if(sameSession)value.lastAwardRevision=state.snapshot->lastAwardRevision;
        const bool announce=value.error.empty() && value.revision>value.lastAwardRevision &&
            std::any_of(earned.begin(),earned.end(),[](int amount){return amount>0;});
        if(announce)value.lastAwardRevision=value.revision;
        if(!sameSession || recovered)state.revisionRead=RevisionRead::none;
        if(failed || (state.revisionRead!=RevisionRead::none && !reading))state.revisionRead=RevisionRead::needed;
        const bool workshopReply=value.preview&&value.preview->kind!="equip";
        if(workshopReply&&(!state.waitingPreview||previewRequest!=state.request))return false;
        const bool confirmed=state.waitingPreview&&!state.request.empty()&&previewRequest==state.request&&value.preview&&
            sameSession&&state.snapshot->revision==value.revision&&state.snapshot->catalog==value.catalog&&
            (workshopReply?WorkshopPreviewMatches(state,value,previewRequest):
                state.confirmCommand=="ArApply"&&value.preview->socket==state.socket)&&value.error.empty()&&!value.pending;
        // 选中项有变化时仍接收资源状态，但丢弃旧报价，不能让它重新点亮按钮。
        if(workshopReply&&!confirmed)value.preview.reset();
        const bool replacedSelection=state.waitingPreview&&state.workshopPreviewRequested;
        // 提交时已清空旧报价。工房结算推进账本版本后，为当前选择重新询价一次。
        // 若先收到 pending 状态，保留请求到结算完成；只有再次点击才会提交操作。
        const bool refreshWorkshop=state.workshop&&sameSession&&!openWorkshop&&!workshopReply&&!value.preview&&
            value.error.empty()&&(value.revision>state.snapshot->revision||justActivated||
                !state.confirmPayload.empty()||state.waitingPreview||(readReply&&state.forceFullSync));
        if(refreshWorkshop)state.workshopPreviewRequested=true;
        state.confirmPayload=confirmed?state.request:"";
        state.busy=value.pending;state.waitingPreview=false;
        if(value.pending)state.requestedAt=platform::ReadTickCount64(); // 连续入账可能由服务端主动推送。
        state.feedback=replacedSelection?std::wstring{}:ErrorText(value.error);
        const bool repeatedError=state.snapshot&&state.snapshot->session==value.session&&state.snapshot->error==value.error;
        if(!value.pending&&!state.feedback.empty()&&!repeatedError)
            world::AppendChatMessage_44B050(session,state.feedback,4,3);
        state.inventoryDirty=false;state.forceFullSync=false;
        constexpr std::string_view syncErrors[]{"STORAGE_UNCONFIRMED","INVENTORY_UNCONFIRMED","REVISION_CONFLICT",
            "ITEM_STALE","BUSY","NOT_READY"};
        if(state.revisionRead==RevisionRead::needed ||
            std::find(std::begin(syncErrors),std::end(syncErrors),value.error)!=std::end(syncErrors)) {
            state.forceFullSync=true;state.nextSyncAt=platform::ReadTickCount64()+(repeatedError?5000:1000);
        }
        // 工房业务失败保留提示，继续允许选择和升级。
        constexpr std::string_view interactiveErrors[]{"MATERIAL_SHORTAGE","MAX_GRADE","CRYSTAL_LIMIT","ASSETS_BUSY",
            "CHANGE_5","CHANGE_7","CHANGE_9","CHANGE_11","CHANGE_12","CHANGE_15","CHANGE_16",
            "CHANGE_17","CHANGE_18","VARIANT_LOCKED","REPAIR_FULL",
            "STARTER_SPACE","NPC_REQUIRED","JOB_GRADE_REQUIRED","PREVIOUS_SOCKET_REQUIRED","SOCKET_ALREADY_OPEN"};
        if(std::find(std::begin(interactiveErrors),std::end(interactiveErrors),value.error)!=std::end(interactiveErrors))value.error.clear();
        if(state.snapshot && state.snapshot->session==value.session && state.snapshot->revision!=value.revision)
            tactical::InvalidateStatusResistances(session);
        if(state.snapshot && (state.snapshot->session!=value.session || state.snapshot->revision!=value.revision ||
            state.snapshot->catalog!=value.catalog || value.pending || !value.error.empty()))state.drag.reset();
        if(!state.snapshot || state.snapshot->session!=value.session)state.selectedCrystal.clear();
        state.snapshot=std::move(value);
        if(state.tab==4) {
            const auto damaged=RepairItems(*state.snapshot);
            if(std::none_of(damaged.begin(),damaged.end(),[&](const auto& row){return row.item->id==state.selectedCrystal;}))
                state.selectedCrystal.clear();
        } else if(std::none_of(state.snapshot->bag.begin(),state.snapshot->bag.end(),
            [&](const auto& item){return item.id==state.selectedCrystal;}))state.selectedCrystal.clear();
        if(std::none_of(state.snapshot->exchange.begin(),state.snapshot->exchange.end(),
            [&](const auto& item){return item.itemTemplate==state.selectedTemplate&&item.matchesCraftFilter(state.school);}))state.selectedTemplate=-1;
        if(announce) {
            constexpr wchar_t schools[]=L"地水火风时空幻";
            std::wstring message;
            for(std::size_t i=0;i<earned.size();++i)if(earned[i]>0) {
                message+=message.empty()?L"星盘碎片：":L"　";
                message+=schools[i];
                message+=L" +"+std::to_wstring(earned[i]);
            }
            if(!message.empty())world::AppendChatMessage_44B050(session,message,4,3);
        }
        if(justActivated) {
            if(state.workshop)state.socket=state.snapshot->chains.empty()?0:state.snapshot->chains.front().front();
            world::AppendChatMessage_44B050(session,L"星盘已激活。可从装备栏打开星盘，拖入魔晶。",4,3);
        }
        if(openWorkshop)ui::WindowArcane_Open(session,true);
        return true;
    }catch(const std::exception&){
        auto& state=session.TacticalProtocol().arcane;
        state.busy=false;state.waitingPreview=false;state.confirmPayload.clear();
        state.activationRequested=false;state.forceFullSync=true;state.nextSyncAt=platform::ReadTickCount64()+1000;
        return false;
    }
}
bool CanOperate(session::ClientSession& session) {
    return tactical::TacticalRoleReady(session)&&session.TacticalProtocol().capability>=tactical::kArcaneCapability&&
        !session.Tactical().Active()&&!session.Tactical().view;
}
void MarkInventoryDirty(session::ClientSession& session) {
    auto& state=session.TacticalProtocol().arcane;
    if(state.workshop&&(state.waitingPreview||!state.confirmPayload.empty())) {
        state.workshopPreviewRequested=true;
        state.confirmPayload.clear();
        if(state.snapshot)state.snapshot->preview.reset();
    }
    state.drag.reset();
    state.inventoryDirty=true;state.inventoryChangedAt=platform::ReadTickCount64();
}
void AcceptWear(session::ClientSession& session,std::string_view bytes) {
    auto& state=session.TacticalProtocol().arcane;
    if(!state.snapshot || !state.snapshot->initialized || state.snapshot->durabilityRules!=1 || state.revisionRead!=State::RevisionRead::none)return;
    auto& snapshot=*state.snapshot;
    try {
        const auto root=YAML::Load(std::string(bytes));
        require(root.IsMap());
        if(decimal(root["session"])!=snapshot.session)return;
        const auto revision=decimal(root["revision"]);
        if(revision<snapshot.revision)return;
        const auto items=root["items"];
        require(items.IsSequence() && items.size()<=snapshot.sockets.size());
        // 磨损可以合并跳号，但必须覆盖同一套已装实例。全部校核后再整体替换，
        // 破损、修复或换装涉及派生值，由 ArState 一次性同步魔法和属性。
        auto sockets=snapshot.sockets;
        bool changed=false;
        std::set<std::string> identities;
        for(const auto& row:items) {
            const auto id=text(row["id"],32);
            require(identities.insert(id).second);
            const auto found=std::find_if(sockets.begin(),sockets.end(),[&](const auto& socket){
                return socket.crystal && socket.crystal->id==id;
            });
            require(found!=sockets.end());
            auto& item=*found->crystal;
            const int remaining=number(row["durability"],0,item.durability);
            require(remaining>0 || item.durability==0);
            changed=changed || remaining<item.durability;
            item.durability=remaining;item.repairCost=vector(row["repairCost"]);
        }
        for(const auto& socket:sockets)if(socket.crystal)require(identities.contains(socket.crystal->id));
        // 同一笔未送交数据库的磨损可继续合并；同修订仅接纳实际下降，重复通知不取消报价。
        if(revision==snapshot.revision && !changed)return;
        snapshot.sockets=std::move(sockets);snapshot.revision=revision;
        snapshot.preview.reset();state.confirmPayload.clear();
        if(state.workshop)state.workshopPreviewRequested=true;
    } catch(const std::exception&) {
        // 仅读取当前状态，不重发未知结果的制作、修复或装卸请求。
        MarkInventoryDirty(session);
    }
}
const Crystal* InventoryCrystal(session::ClientSession& session,int sourceSlot) {
    const auto& state=session.TacticalProtocol().arcane;
    if(!state.snapshot || !state.snapshot->initialized || state.snapshot->durabilityRules!=1 ||
        state.inventoryDirty || state.forceFullSync || state.snapshot->pending || !state.snapshot->error.empty() ||
        sourceSlot<8 || sourceSlot>=28)return nullptr;
    const auto& visible=session.WorldScene().playerItems[sourceSlot];
    const int page=session.UiFrame().native.business.bagCurrentPage;
    if(!visible.used || visible.itemType!=240 || page<0 || page>=5)return nullptr;
    const int slot=sourceSlot+page*20;
    for(const auto& item:state.snapshot->bag)if(item.slot==slot)
        return item.itemTemplate==visible.itemId?&item:nullptr;
    // 没有绑定实例的普通新魔晶只借用模板。待领中的同名实例尚未确认槽位时不猜测耐久。
    if(state.busy)return nullptr;
    for(const auto& item:state.snapshot->bag)if(item.slot<0 && item.itemTemplate==visible.itemId)return nullptr;
    for(const auto& item:state.snapshot->exchange)if(item.itemTemplate==visible.itemId)return &item;
    return nullptr;
}
std::wstring DurabilityText(const Crystal& item) {
    std::wstring result=L"耐久 "+std::to_wstring(item.durability)+L"/"+std::to_wstring(item.maxDurability);
    if(!item.enabled)result+=L"　暂停使用";
    else if(!item.durability)result+=L"　破损 · 请修复";
    else if(item.id.empty())result+=L"　未绑定";
    return result;
}
void ObserveTimeout(session::ClientSession& session) {
    auto& state=session.TacticalProtocol().arcane;
    const auto now=platform::ReadTickCount64();
    if(state.busy&&now-state.requestedAt>=15000) {
        state.busy=false;state.waitingPreview=false;state.confirmPayload.clear();
        state.activationRequested=false;state.forceFullSync=true;state.nextSyncAt=now;
    }
    if(!state.busy&&state.initialSyncSent&&now>=state.nextSyncAt&&
        (state.forceFullSync||(state.inventoryDirty&&now-state.inventoryChangedAt>=100&&state.snapshot&&
            (state.snapshot->initialized||state.snapshot->activationRules))))
        (void)Request(session,false);
}
bool Request(session::ClientSession& session,bool open) {
    if(!CanOperate(session))return false;
    auto& state=session.TacticalProtocol().arcane;
    // 手动打开面板不能不断推迟已安排的只读恢复。
    if(state.busy || (open && state.revisionRead!=State::RevisionRead::none))return false;
    // ArSync 的目录版本由服务器比对，命中时只发当前角色的动态数据。
    // 强制回读、首开或目录失效仍使用完整报文，工坊的报价与确认路径独立。
    const bool cached = !state.forceFullSync && state.revisionRead == State::RevisionRead::none
        && state.snapshot && state.snapshot->equipmentRules >= 1 && state.snapshot->definitionsCached
        && !state.snapshot->pending && state.snapshot->error.empty();
    if (open && cached && !state.inventoryDirty && !state.snapshot->battle && platform::ReadTickCount64() < state.nextSyncAt)
        return true;
    const auto payload = cached ? "2|" + std::to_string(state.snapshot->catalog) : "1";
    const bool queued = send(session, open && !cached ? "ArOpen" : "ArSync", payload);
    state.nextSyncAt=platform::ReadTickCount64()+1000;
    return queued;
}
bool Activate(session::ClientSession& session) {
    auto& state=session.TacticalProtocol().arcane;
    if(!CanOperate(session)||state.busy||!state.workshop||!state.snapshot)return false;
    const auto& snapshot=*state.snapshot;
    if(!snapshot.activationRules||snapshot.initialized||!snapshot.workshopAvailable||!snapshot.error.empty())return false;
    state.activationRequested=send(session,"ArActivate",std::to_string(snapshot.session)+'|'+std::to_string(snapshot.catalog)+'|'+
        std::to_string(snapshot.revision));
    return state.activationRequested;
}
bool Change(session::ClientSession& session,bool remove) {
    auto& state=session.TacticalProtocol().arcane;
    if(!CanOperate(session)||!state.snapshot)return false;
    const auto& snapshot=*state.snapshot;
    if(snapshot.equipmentRules>=1&&remove&&state.socket>=0&&state.socket<7)
        return Unequip(session,state.socket);
    if(state.busy||!snapshot.initialized||!snapshot.error.empty())return false;
    if(state.socket<0||state.socket>=7)return false;
    const Crystal* item=nullptr;
    if(!remove){const auto found=std::find_if(snapshot.bag.begin(),snapshot.bag.end(),[&](const auto& crystal){return crystal.id==state.selectedCrystal;});
        if(found==snapshot.bag.end()||found->slot<8)return false;item=&*found;
        const auto reason=EquipRestriction(snapshot,*item,state.socket);
        if(!reason.empty()){state.feedback=reason;return false;}
    }
    const auto payload=std::to_string(snapshot.session)+'|'+std::to_string(snapshot.catalog)+'|'+std::to_string(snapshot.revision)+'|'+
        std::to_string(state.socket)+'|'+std::to_string(item?item->slot:-1)+'|'+(item?item->id:"-")+'|'+std::to_string(item?item->lease:0);
    return send(session,"ArApply",payload);
}
std::wstring EquipRestriction(const Snapshot& snapshot,const Crystal& item,int socket) {
    return equipmentReason(snapshot,item,socket);
}

namespace {
bool explain(session::ClientSession& session,const std::wstring& message) {
    session.TacticalProtocol().arcane.feedback=message;
    world::AppendChatMessage_44B050(session,message,4,3);
    return false;
}
bool submitEquipment(session::ClientSession& session,int source,int socket) {
    auto& state=session.TacticalProtocol().arcane;
    const auto payload=equipPayload(source,socket);
    if(payload.empty() || !send(session,"ArEquip",payload))return false;
    state.socket=socket;
    state.detailScroll=0;
    state.selectedCrystal.clear();
    state.drag.reset();
    return true;
}
}

bool QuickEquip(session::ClientSession& session,int visible) {
    auto& state=session.TacticalProtocol().arcane;
    if(!CanOperate(session))return false;
    if(const auto reason=equipmentBlocked(state); !reason.empty()) {
        if(!state.snapshot && !state.busy && !state.workshop)(void)Request(session,false);
        return explain(session,reason);
    }
    const auto* current=InventoryCrystal(session,visible);
    const int slot=physicalBagSlot(visible,session.UiFrame().native.business.bagCurrentPage);
    if(!current || slot<8)return explain(session,L"无法确认这枚魔晶，请同步背包后重试。");
    auto item=*current;
    item.slot=slot;
    const int socket=emptySocket(*state.snapshot,item,state.socket);
    if(socket<0)return explain(session,noEmptySocket(*state.snapshot,item));
    return submitEquipment(session,slot,socket);
}

bool Unequip(session::ClientSession& session,int socket) {
    auto& state=session.TacticalProtocol().arcane;
    if(!CanOperate(session) || socket<0 || socket>=7)return false;
    if(const auto reason=equipmentBlocked(state); !reason.empty())return explain(session,reason);
    if(!state.snapshot->sockets[socket].crystal)return false;
    return submitEquipment(session,-1,socket);
}

std::wstring DropReason(session::ClientSession& session,int socket,int visible) {
    const auto& state=session.TacticalProtocol().arcane;
    if(const auto reason=equipmentBlocked(state); !reason.empty())return reason;
    const auto* current=InventoryCrystal(session,visible);
    if(!state.drag || !current || !sameBagSource(*state.drag,visible,
        session.UiFrame().native.business.bagCurrentPage,*current))
        return L"背包页或魔晶已变化，请重新拖入。";
    auto item=*current;
    item.slot=state.drag->inventorySlot;
    return equipmentReason(*state.snapshot,item,socket);
}
void RememberCrystalDrag(session::ClientSession& session, int sourceSlot) {
    auto& state = session.TacticalProtocol().arcane;
    state.drag.reset();
    if (!CanOperate(session) || !state.snapshot || sourceSlot < 8 || sourceSlot >= 28) return;
    const int page = session.UiFrame().native.business.bagCurrentPage;
    const int inventorySlot = sourceSlot + page * 20;
    if (page < 0 || page >= 5 || inventorySlot >= 108) return;
    const auto& visible = session.WorldScene().playerItems[sourceSlot];
    if (!visible.used || visible.itemType != 240) return;
    if(state.snapshot->equipmentRules>=1) {
        const auto* item=InventoryCrystal(session,sourceSlot);
        if(item && equipmentBlocked(state).empty())
            state.drag=CrystalDrag{sourceSlot,page,visible.itemId,inventorySlot,item->lease,item->id};
        return;
    }
    if(state.busy)return;
    const auto& bag = state.snapshot->bag;
    const auto item = std::find_if(bag.begin(), bag.end(), [&](const auto& crystal) {
        return crystal.slot == inventorySlot && crystal.itemTemplate == visible.itemId && crystal.name == visible.name;
    });
    if (item == bag.end()) return;
    state.drag = CrystalDrag{sourceSlot, page, item->itemTemplate, inventorySlot, item->lease, item->id};
}
bool DropCrystal(session::ClientSession& session,int socket,int sourceSlot) {
    auto& state=session.TacticalProtocol().arcane;
    if(!CanOperate(session)||state.workshop||!state.snapshot||socket<0||socket>=7)return false;
    if(state.snapshot->equipmentRules>=1) {
        const auto reason=DropReason(session,socket,sourceSlot);
        state.drag.reset();
        if(!reason.empty())return explain(session,reason);
        return submitEquipment(session,physicalBagSlot(sourceSlot,session.UiFrame().native.business.bagCurrentPage),socket);
    }
    const auto drag=state.drag;
    state.drag.reset();
    if(state.busy)return false;
    if(!drag||drag->slot!=sourceSlot||sourceSlot<8||sourceSlot>=28||
        drag->page!=session.UiFrame().native.business.bagCurrentPage) {
        state.feedback=L"请从当前背包页拖入魔晶。";return false;
    }
    const auto& visible=session.WorldScene().playerItems[sourceSlot];
    const auto& bag=state.snapshot->bag;
    const auto item=std::find_if(bag.begin(),bag.end(),[&](const auto& crystal){
        return crystal.id==drag->identity&&crystal.slot==drag->inventorySlot&&crystal.lease==drag->lease;
    });
    if(item==bag.end()||!visible.used||visible.itemType!=240||visible.itemId!=drag->itemTemplate||visible.name!=item->name) {
        state.feedback=L"拖动物品已变化，请重新拖入。";return false;
    }
    const auto reason=EquipRestriction(*state.snapshot,*item,socket);
    if(!reason.empty()){state.feedback=reason;return false;}
    state.socket=socket;state.selectedCrystal=item->id;state.tab=1;state.detailScroll=0;
    return Change(session,false);
}
bool PreviewBuy(session::ClientSession& session) {
    auto& state=session.TacticalProtocol().arcane;
    if(!CanOperate(session)||state.busy||!state.snapshot||state.snapshot->crystalRules<2||!state.snapshot->initialized||
        !state.snapshot->error.empty()||!state.workshop||!state.snapshot->workshopAvailable||state.selectedTemplate<0)return false;
    const auto& snapshot=*state.snapshot;
    if(std::none_of(snapshot.exchange.begin(),snapshot.exchange.end(),[&](const auto& item){
        return item.itemTemplate==state.selectedTemplate&&item.matchesCraftFilter(state.school);
    }))return false;
    const auto payload=std::to_string(snapshot.session)+'|'+std::to_string(snapshot.catalog)+'|'+std::to_string(snapshot.revision)+'|'+
        std::to_string(state.selectedTemplate)+"|0";
    return send(session,"ArBuyPreview",payload,true,"ArBuy");
}
bool PreviewRepair(session::ClientSession& session) {
    auto& state=session.TacticalProtocol().arcane;
    if(!CanOperate(session)||state.busy||!state.snapshot||!state.snapshot->initialized||!state.workshop||state.tab!=4||
        !state.snapshot->workshopAvailable||!state.snapshot->error.empty()||state.inventoryDirty)return false;
    const auto& snapshot=*state.snapshot;
    for(const auto& row:RepairItems(snapshot))if(row.item->id==state.selectedCrystal)
        return send(session,"ArRepairPreview",RepairPayload(snapshot,*row.item),true,"ArRepair");
    return false;
}
bool PreviewUpgrade(session::ClientSession& session) {
    auto& state=session.TacticalProtocol().arcane;
    if(!CanOperate(session)||state.busy||!state.snapshot||state.snapshot->crystalRules<2||!state.snapshot->initialized||
        !state.snapshot->error.empty()||!state.workshop||!state.snapshot->workshopAvailable||state.socket<0||state.socket>=7)return false;
    const auto& snapshot=*state.snapshot;
    const auto payload=std::to_string(snapshot.session)+'|'+std::to_string(snapshot.catalog)+'|'+std::to_string(snapshot.revision)+'|'+
        std::to_string(state.socket)+'|'+std::to_string(snapshot.sockets[state.socket].grade);
    return send(session,"ArUpgradePreview",payload,true,"ArUpgrade");
}
bool PreviewUnlock(session::ClientSession& session) {
    auto& state=session.TacticalProtocol().arcane;
    if(!CanOperate(session)||state.busy||!state.snapshot||!state.snapshot->initialized||
        !state.snapshot->error.empty()||!state.workshop||!state.snapshot->workshopAvailable||state.socket<=0||state.socket>=7)return false;
    const auto& snapshot=*state.snapshot;
    const auto payload=std::to_string(snapshot.session)+'|'+std::to_string(snapshot.catalog)+'|'+std::to_string(snapshot.revision)+'|'+
        std::to_string(state.socket)+'|'+std::to_string(snapshot.sockets[state.socket].grade);
    return send(session,"ArUnlockPreview",payload,true,"ArUnlock");
}
std::wstring ModifiersText(const Modifiers& value) {
    constexpr const wchar_t* names[]{L"HP",L"MP",L"攻击",L"防御",L"敏捷",L"魔攻"};
    std::wstring result;
    const auto append=[&](const wchar_t* name,int amount,bool percent){
        if(!amount)return;
        if(!result.empty())result+=L"  ";
        result+=name;result+=amount>0?L" +":L" ";result+=std::to_wstring(amount);if(percent)result+=L"%";
    };
    for(std::size_t i=0;i<6;++i)append(names[i],value.percent[i],true);
    append(L"魔防",value.magicResistance,false);append(L"移动",value.movement,false);
    append(L"命中",value.hit,false);append(L"闪躲",value.evasion,false);append(L"必杀",value.critical,false);
    constexpr const wchar_t* resistanceNames[]{L"抗毒",L"抗睡眠",L"抗石化",L"抗混乱",L"抗冻结",L"抗气绝",L"抗封技",L"抗封魔",L"抗即死",L"抗弱化"};
    for(std::size_t index=0;index<value.statusResistances.size();++index)
        append(resistanceNames[index],value.statusResistances[index],false);
    return result.empty()?L"无额外面板属性":result;
}
bool CanConfirmWorkshop(const State& state) {
    return !state.busy&&!state.inventoryDirty&&!state.forceFullSync&&state.revisionRead==State::RevisionRead::none&&
        state.snapshot&&!state.confirmPayload.empty()&&state.confirmPayload==state.request&&
        WorkshopPreviewMatches(state,*state.snapshot,state.confirmPayload);
}
bool ConfirmChange(session::ClientSession& session) {
    auto& state=session.TacticalProtocol().arcane;
    if(!CanOperate(session)||!CanConfirmWorkshop(state))return false;
    const auto payload=state.confirmPayload;const auto command=state.confirmCommand;return send(session,command,payload);
}
} // namespace cg::arcane

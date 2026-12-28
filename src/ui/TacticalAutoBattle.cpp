#include "cg/tactical/TacticalAutoBattle.hpp"
#include "cg/tactical/TacticalPreferences.hpp"
#include "cg/tactical/PetTraits.hpp"

#include "cg/platform/KeyState.hpp"
#include "cg/platform/LegacyMouse.hpp"
#include "cg/platform/LegacyCursor.hpp"
#include "cg/platform/Startup.hpp"
#include "cg/platform/LegacyWindow.hpp"
#include "cg/platform/MainLoop.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/Font.hpp"
#include "cg/render/PngImage.hpp"
#include "cg/render/TextPendingQueue.hpp"
#include "cg/session/ClientHost.hpp"
#include "cg/session/ClientSession.hpp"

#include <windows.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <utility>

namespace cg::tactical {

std::filesystem::path PreferencePath(session::ClientSession& source, const wchar_t* fileName)
{
    using Path = std::filesystem::path;
    const auto& path = source.UiFrame().native.savedSettingsPath;
    if (path.empty()) return {};
    // 布局以相对 data 目录开头。当前进程的工作目录固定，按布局缓存绝对路径。
    static std::map<std::wstring,Path> resolved;
    if (const auto old=resolved.find(path);old!=resolved.end()) return old->second / fileName;
    const auto dir = Path(path).parent_path().parent_path();
    if (dir.empty()) return {};
    std::error_code ec;
    const auto absolute=std::filesystem::absolute(dir,ec);
    if (ec) return {};
    return resolved.emplace(path,absolute).first->second / fileName;
}

bool WritePreference(const std::filesystem::path& path, const std::function<void(std::ostream&)>& write)
{
    if (path.empty()) return false;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(),ec);
    if (ec) return false;
    auto temp = path;
    temp += L"." + std::to_wstring(::GetCurrentProcessId()) + L".tmp";
    std::ofstream out(temp, std::ios::trunc);
    if (!out) return false;
    write(out);
    out.close();
    if (out && ::MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    std::filesystem::remove(temp,ec);
    return false;
}

namespace {
using Client = session::ClientSession;
using Path = std::filesystem::path;
constexpr int kDelay = 600;
constexpr int kAutoChase = 9; // 0～8 是玩家指定的格数，自动只受合法路径限制。
constexpr int kWidth = 366, kHeight = 372;
constexpr ControlBounds kTab{92, 52, 172, 72};
constexpr ControlBounds kStop{173, 52, 268, 72};
constexpr const wchar_t* kStyles[]{L"节约练级",L"近战接敌",L"远程压制",L"范围清怪",L"治疗支援"};
constexpr const wchar_t* kTargets[]{L"最近",L"集火",L"残血"};
struct Rule {
    bool enabled = true, defend = false;
    int style = 0, target = 1, mp = 20, chase = kAutoChase, hits = 3, heal = 45;
    int tech = -1, slot = -1, sub = -1;
};
struct Protection {
    bool boss = true, level = false, fallen = true, repeat = true;
    int floor = 20;
};
// 每次明确启用时给本机各角色写入同一批次，避免多开时拼接不同队伍的旧设置。
struct SavedStart {
    std::int64_t batch = 0;
    int pages = 0;
    bool controller = false;
    std::string leader = "-";
    std::vector<std::string> units;
};
struct Profile {
    Protection guard;
    SavedStart start;
    std::optional<ControlIdentity> checked; // 只在此登录首次接管时读启用意愿，同场切页不重启。
    std::map<std::string,Rule> rules;
    int x = 92, y = 76;
    bool valid = true, closing = false;
};
std::map<Path,Profile> profiles;

Path Settings(Client& source)
{
    return PreferencePath(source,L"TacticalAutoBattle.txt");
}

// 配置只保存可打印的 ASCII（UTF-8 子集），不写登录信息或瞬时战斗位。
Profile Load(const Path& path)
{
    Profile p;
    std::ifstream in(path);
    if (!in) {
        std::error_code ec;
        p.valid = !std::filesystem::exists(path, ec) && !ec;
        return p;
    }
    auto& g = p.guard;
    std::string tag;
    int count = 0;
    if (!(in >> tag >> p.x >> p.y >> g.boss >> g.level >> g.fallen >> g.repeat >> g.floor >> count)
        || count < 0 || count > 512 || g.floor < 5 || g.floor > 50)
        return {.valid=false};
    if (tag == "CG_TACTICAL_AUTO_1") {
        // 旧版无启动记录，升级后仍保持手动；下次主动启用时才默认记住。
        g.repeat = true;
    } else if (tag == "CG_TACTICAL_AUTO_2") {
        auto& saved = p.start;
        int units = 0;
        if (!(in >> saved.batch >> saved.pages >> saved.controller >> saved.leader >> units)
            || saved.batch < 0 || saved.pages < 0 || saved.pages > kBattleSlots / 2
            || units < 0 || units > kBattleSlots / 2
            || saved.leader.size()>1024
            || (saved.batch == 0 && (saved.pages || saved.controller || saved.leader!="-" || units))
            || (saved.batch && (!saved.pages || !units || saved.leader=="-" || (saved.controller && !g.repeat))))
            return {.valid=false};
        for (int i=0; i<units; ++i) {
            std::string key;
            if (!(in >> key) || key.size()>1024) return {.valid=false};
            saved.units.push_back(std::move(key));
        }
    } else return {.valid=false};
    for (int i=0; i<count; ++i) {
        Rule r;
        std::string key;
        if (!(in >> key >> r.enabled >> r.defend >> r.style >> r.target >> r.mp >> r.chase
            >> r.hits >> r.heal >> r.tech >> r.slot >> r.sub) || key.size()>1024
            || r.style<0 || r.style>4 || r.target<0 || r.target>2 || r.mp<0 || r.mp>80
            || r.chase<0 || r.chase>kAutoChase || r.hits<1 || r.hits>10 || r.heal<10 || r.heal>95
            || !p.rules.emplace(key,r).second) return {.valid=false};
    }
    if ((in >> tag) || !in.eof() || in.bad()) return {.valid=false};
    for (const auto& key:p.start.units)
        if (!p.rules.contains(key)) return {.valid=false};
    return p;
}
Profile& Config(const Path& path)
{
    auto [it, fresh] = profiles.try_emplace(path);
    if (fresh) it->second = Load(path);
    return it->second;
}
bool Save(const Path& path)
{
    auto& p = Config(path);
    if (!p.valid || path.empty() || p.rules.size()>512) return false;
    const auto& g = p.guard;
    const bool written = WritePreference(path, [&](std::ostream& out) {
        out << "CG_TACTICAL_AUTO_2 " << p.x << ' ' << p.y << ' ' << g.boss << ' ' << g.level
            << ' ' << g.fallen << ' ' << g.repeat << ' ' << g.floor << ' ' << p.rules.size() << '\n';
        const auto& saved = p.start;
        out << saved.batch << ' ' << saved.pages << ' ' << saved.controller << ' ' << saved.leader
            << ' ' << saved.units.size() << '\n';
        for (const auto& key:saved.units) out << key << '\n';
        for (const auto& [key,r] : p.rules)
            out << key << ' ' << r.enabled << ' ' << r.defend << ' ' << r.style << ' ' << r.target << ' '
                << r.mp << ' ' << r.chase << ' ' << r.hits << ' ' << r.heal << ' ' << r.tech << ' '
                << r.slot << ' ' << r.sub << '\n';
    });
    if (written) p.closing=false;
    return written;
}

struct Member {
    ControlIdentity id;
    Path path;
    bool operator==(const Member&) const = default;
};
struct Entry {
    int owner, actor;
    std::string key;
    std::wstring label;
    Rule* rule;
    const Unit* unit;
    bool statusV2;
};
std::string LegacyUnitKey(const Snapshot& state,const Unit& actor)
{
    if (actor.id==actor.owner) return "hero";
    std::string key = actor.mercenary ? "hire" : actor.master>=0 ? "companion" : "pet";
    const auto append = [&](const Unit& u) {
        key += "_" + std::to_string(u.graphic) + "_";
        for (wchar_t ch : u.name) key += std::format("{:04x}",static_cast<unsigned>(ch));
    };
    if (actor.master>=0) {
        const auto* master = FindUnit(state,actor.master);
        if (!master) return {};
        append(*master);
    }
    append(actor);
    return key;
}

std::string UnitKey(const Snapshot& state,const Unit& actor)
{
    if (state.multiPet && !actor.enemy && !IsBattleCharacter(actor)) {
        // 缺少可靠标识时仅手动操作，避免按名字或临时战位命中另一只宠物。
        return actor.petTag.empty() ? std::string{} : "pet_id_" + actor.petTag;
    }
    return LegacyUnitKey(state, actor);
}
std::vector<Member> Members(Client& display, const ControlContext& context)
{
    std::vector<Member> list;
    const auto current=GetControlIdentity(display);
    if (!current || !context.isController) return list;
    for (auto& page : session::GetClientHost().Sessions()) {
        if (!page.initialized || (!context.centralized && &page.session!=&display)) continue;
        const auto id=GetControlIdentity(page.session);
        if (!id || id->lease!=current->lease || id->serverInstance!=current->serverInstance
            || id->owner/(kBattleSlots/2)!=current->owner/(kBattleSlots/2)) continue;
        const auto path=Settings(page.session);
        if (path.empty() || std::ranges::any_of(list,[&](const Member& m) {
                return m.id.owner==id->owner || m.path==path;
            })) return {};
        list.push_back({*id,path});
    }
    std::ranges::sort(list,{},[](const Member& m){return m.id.sessionId;});
    return list;
}
std::vector<Entry> BuildAutoBattleRoster(const std::vector<Member>& members)
{
    std::vector<Entry> rows;
    for (const auto& m:members) {
        auto* page=session::GetClientHost().FindSession(m.id.sessionId);
        if (!page || GetControlIdentity(*page)!=m.id) return {};
        const auto& s=*page->Tactical().latest;
        auto& config=Config(m.path);
        for (const auto& unit:s.units) {
            if (unit.enemy || unit.escaped || unit.owner!=s.owner) continue;
            const auto key=UnitKey(s,unit);
            if (key.empty()) continue;
            auto [it,fresh]=config.rules.try_emplace(key);
            if (fresh) {
                it->second.enabled=!unit.mercenary && unit.master<0;
                if (s.multiPet && unit.petSlot >= 0) {
                    // 旧配置首次按原宠名与图号迁入。后续只按私有身份读取，改名、换槽不会换策略。
                    const auto legacy = config.rules.find(LegacyUnitKey(s, unit));
                    if (legacy != config.rules.end() && legacy != it) it->second = legacy->second;
                }
            }
            const auto label=unit.id==s.owner ? L"人物" : unit.mercenary ? L"佣兵" : unit.master>=0 ? L"佣宠" : L"宠物";
            auto title = std::wstring(label);
            if (s.multiPet && unit.petSlot >= 0) {
                if (const auto* master = FindUnit(s, PetMaster(unit)); master && master->mercenary)
                    title = master->name + L"·" + title;
                title += std::to_wstring(unit.petSlot + 1);
            }
            rows.push_back({s.owner,unit.id,key,title+L"·"+unit.name,&it->second,&unit,s.statusV2});
        }
    }
    return rows;
}

// 角色分页不变时，佣兵仍可遣返、随宠仍可更换。跨场不以临时战斗槽位识别随从。
using Formation = std::vector<std::pair<int,std::string>>;
Formation FormationOf(const std::vector<Entry>& rows)
{
    Formation result;
    result.reserve(rows.size());
    for (const auto& row:rows) result.emplace_back(row.owner,row.key);
    std::ranges::sort(result);
    return result;
}

struct Turn {
    ControlIdentity id;
    std::uint64_t wave, sequence;
    int actor;
    bool operator==(const Turn&) const = default;
};
struct Plan {
    ActionChoice choice;
    int target=-1;
    std::wstring reason;
    std::vector<int> path;
    std::bitset<kBoardCells> affected;
};
struct Pending {
    Turn turn;
    std::uint64_t revision, due;
    Plan plan;
};
// 主线程唯一调度器。绝不跨帧持有会话、单位、控件或快照指针。
struct Runtime {
    std::vector<Member> members;
    Formation formation;
    std::vector<std::pair<std::uint64_t,std::string>> allowed;
    std::optional<Pending> pending;
    std::optional<Turn> sent;
    std::vector<std::uint64_t> finished; // 各分页分别收到正常 TcEnd 才允许跨场。
    std::optional<ControlIdentity> display;
    std::uint64_t epoch=0, focusWave=0, waitingSince=0;
    int leader=-1, focus=-1, dx=0, dy=0;
    int selectedOwner=-1, selectedActor=-1;
    bool enabled=false, paused=false, next=false, sending=false;
    bool open=false, protections=false, overview=false, dragging=false;
    std::wstring reason=L"选择角色与打法，再开启自动战斗";
} run;

void Pause(const wchar_t* reason)
{
    run.pending.reset();
    run.enabled=false;
    run.paused=true;
    run.next=false;
    run.reason=reason;
}
// 即使本角色上次是受控分页，接管或编辑后也不能再加入旧批次。
void ForgetStart(const Path& path)
{
    auto& p=Config(path);
    if (!p.start.batch && !p.closing) return;
    p.start={};
    p.closing=true;
    if (!Save(path)) run.reason=L"关闭未保存，重登可能恢复，请重试保存配置";
}
void TakeOver(Client& page,const wchar_t* reason)
{
    Pause(reason);
    ForgetStart(Settings(page));
}
bool Included(const ControlIdentity& id)
{
    return std::ranges::any_of(run.members,[&](const Member& m){return m.id==id;});
}
bool Permitted(const ControlIdentity& source,const std::string& key)
{
    return std::ranges::find(run.allowed,std::pair{source.sessionId,key})!=run.allowed.end();
}
bool IsHeal(int command) { return command==45 || command==60; }
bool SafeSkill(const Skill& s,int style,bool statusV2)
{
    if (style==0 || s.usesCp || s.cpKnown || s.cp>0 || s.cpOwner>=0 || TargetsFallenAlly(s)
        || s.aim==Aim::Automatic || IsJobCraftTech(s.tech) || IsResourceAttack(s.command)
        || IsResourceAttackTech(s.tech) || s.tech==kSelfDestructTech || s.tech==kSacrificeTech
        || s.command==kSelfDestructCommand || s.command==kSacrificeCommand || s.command==kStealCommand
        || s.command==kSummonCommand || s.command==kUltimateAttackCommand || IsCopyTech(s.tech)
        || IsDanceTech(s.tech)) return false;
    if (style==4) return s.recipients==Recipients::Ally && (IsHeal(s.command)
        || (statusV2 && IsPurifySpell(s.tech) && (s.aim==Aim::Ally || s.aim==Aim::Ground)));
    if (s.recipients!=Recipients::Enemy || (s.aim!=Aim::Enemy && s.aim!=Aim::Ground)) return false;
    const bool area=s.area.shape!=Shape::Single || s.radius>0 || s.aim==Aim::Ground;
    return area==(style==3);
}
bool Bound(const Rule& r,const Skill& s)
{
    return r.tech==s.tech && r.slot==s.skillSlot && r.sub==s.subSlot;
}
int Percent(const Unit& u)
{
    return u.maxHp>0 ? static_cast<int>(100LL*u.hp/u.maxHp) : 100;
}
bool RecoveryPending(const Snapshot& state,const Unit& unit,bool cleanse)
{
    for (const auto& cast:state.casts) {
        const auto* caster=FindUnit(state,cast.unit);
        if (!caster || caster->enemy || !(cleanse ? IsPurifySpell(cast.tech) : IsHeal(cast.command))) continue;
        if (cast.target==unit.id || cast.area.shape==Shape::All) return true;
        if (cast.cell>=0 && (TacticalAreaCells(cast.area,caster->cell,cast.cell,kBoardWidth,
            cast.direction,cast.radius)&Footprint(unit)).any()) return true;
    }
    return false;
}

bool AffordableSkill(const Snapshot& state,const Unit& unit,const Rule& rule,const Skill& skill)
{
    if (!state.preview || !skill.eligible) return false;
    const auto& list=state.preview->skills;
    const auto f=std::ranges::find(list,skill.tech,&Prediction::tech);
    if (f==list.end() || !f->available || f->cpKnown || f->cp>0 || f->cpOwner>=0
        || f->recipients!=skill.recipients || f->aim!=skill.aim) return false;
    return f->free || (f->mpKnown && f->mp>=0 && unit.mp>=f->mp
        && 100LL*(unit.mp-f->mp)>=static_cast<long long>(rule.mp)*unit.maxMp);
}
int Steps(const Highlight& h,const Unit& actor,int destination)
{
    if (destination==actor.cell) return 0;
    if (h.path.empty() || h.path.front()!=actor.cell || h.path.back()!=destination) return kBoardCells;
    return static_cast<int>(h.path.size())-1;
}
int Congestion(const Snapshot& state,const Unit& actor,int at)
{
    if (at==actor.cell) return 0;
    int blocked=0;
    for (int d:{1,-1,kBoardWidth,-kBoardWidth}) {
        const int cell=at+d;
        if (cell<0 || cell>=kBoardCells || (d==1 && cell%kBoardWidth==0)
            || (d==-1 && at%kBoardWidth==0) || state.blocked.test(cell)) ++blocked;
    }
    for (const auto& other:state.units)
        if (other.id!=actor.id && !other.enemy && EligibleRecipient(other,false)
            && FootprintDistance(at,actor.size,other.cell,other.size)<=1) ++blocked;
    return blocked;
}
std::optional<Plan> Decide(Client& display,const Snapshot& state,const Unit& actor,const Rule& rule,bool rescue)
{
    std::bitset<kBoardCells> danger;
    for (const auto& cast:state.casts) {
        const auto* caster=FindUnit(state,cast.unit);
        if (caster && caster->enemy) danger|=cast.warningCells;
    }
    const auto safe=[&](int at) {
        return at>=0 && at<kBoardCells && (at==actor.cell || !(danger&Footprint(at,actor.size)).any());
    };
    std::optional<Plan> best;
    std::array<int,7> score{};
    const auto nearest=[&](int cell) {
        int d=kBoardCells;
        for (const auto& u:state.units) if (u.enemy && EligibleRecipient(u,false))
            d=std::min(d,FootprintDistance(cell,actor.size,u.cell,u.size));
        return d;
    };
    if (!state.traitChoices.empty()) {
        if (rescue) return std::nullopt;
        const auto kind=PetTraitCommand(actor.petTrait);
        const auto* owner=FindUnit(state,actor.owner);
        VisitActionTargets(display,{kind},[&](int target,const Highlight& h) {
            if (!ValidPetTraitChoice(state,actor,kind,target)) return;
            std::array<int,7> rank{};
            std::wstring reason;
            if (kind==Kind::Attack) {
                const auto* enemy=FindUnit(state,target);
                if (!enemy || !enemy->enemy || !EligibleRecipient(*enemy,false)) return;
                rank={rule.target==1 && target==run.focus,rule.target==2 ? -Percent(*enemy) : 0,
                    -FootprintDistance(actor.cell,actor.size,enemy->cell,enemy->size),-target};
                reason=actor.name+L"·追加攻击 → "+enemy->name;
            } else {
                if (!safe(target)) return;
                const bool shield=actor.petTrait==241 && owner &&
                    FootprintDistance(target,actor.size,owner->cell,owner->size)==1;
                rank={shield,-Congestion(state,actor,target),actor.melee ? -nearest(target) : nearest(target),-target};
                reason=std::format(L"{}·追加移动 → 格({},{})",actor.name,target%kBoardWidth,target/kBoardWidth);
            }
            if (best && rank<=score) return;
            score=rank;
            best=Plan{{kind},target,std::move(reason),h.path,h.affected};
        });
        if (!best && ActionAvailable(display,{Kind::Defend}))
            best=Plan{{Kind::Defend},-1,actor.name+L"·放弃本次追加行动"};
        return best;
    }
    const int limit=rule.chase==kAutoChase ? kBoardCells-1 : rule.chase;
    const auto tryAction=[&](const Skill* skill) {
        const bool heal=skill && rule.style==4, area=skill && rule.style==3;
        const bool cleanse=heal && state.statusV2 && IsPurifySpell(skill->tech);
        if (cleanse && rescue) return; // 低血量自救只能依靠实际回复。
        const ActionChoice choice=skill ? ActionChoice{Kind::Skill,skill->tech} : ActionChoice{Kind::Attack};
        VisitActionTargets(display,choice,[&](int target,const Highlight& h) {
            int origin=h.originCell,steps=Steps(h,actor,origin);
            if (!skill && state.traitPaths && !state.traitAttackSteps.empty()) {
                const auto it=std::ranges::find(state.traitAttacks,target);
                if (it==state.traitAttacks.end()) return;
                const auto i=static_cast<std::size_t>(it-state.traitAttacks.begin());
                steps=state.traitAttackSteps[i];
                origin=state.traitAttackOrigins[i];
            }
            if (steps>limit || !safe(origin)) return;
            int count=0, hp=101, focus=0, distance=kBoardCells, removable=0;
            bool self=false;
            for (const auto& u:state.units) {
                if (u.enemy==heal || !EligibleRecipient(u,false)) continue;
                if (!skill ? u.id!=target : (h.affected&Footprint(u)).none()) continue;
                if (heal) {
                    if (cleanse) {
                        if (!CanCleanse(u)) continue;
                    } else if (u.maxHp<=0 || u.hp>=u.maxHp || (Percent(u)>rule.heal && !(rescue && u.id==actor.id))) continue;
                    if (RecoveryPending(state,u,cleanse)) continue;
                    if (cleanse) removable+=u.cleanseCount;
                }
                ++count;
                self |= u.id==actor.id;
                hp=std::min(hp,Percent(u));
                distance=std::min(distance,FootprintDistance(actor.cell,actor.size,u.cell,u.size));
                if (u.id==run.focus) focus=1;
            }
            if (count<(area?rule.hits:1) || (rescue && !self)) return;
            const std::array<int,7> rank{
                cleanse ? count : heal ? -hp : area ? count : rule.style==2 ? -steps : 0,
                cleanse ? removable : heal ? count : rule.target==1 ? focus : 0,
                cleanse || (!heal && rule.target==2) ? -hp : 0,
                -steps, -Congestion(state,actor,origin), -distance, -target};
            if (best && rank<=score) return;
            score=rank;
            const auto* unit=h.ground ? nullptr : FindUnit(state,target);
            const auto name=unit ? unit->name : std::format(L"格({},{})",target%kBoardWidth,target/kBoardWidth);
            best=Plan{choice,target,std::format(L"{}·{} → {}  {}步{}",actor.name,
                skill?skill->name:std::wstring(L"普攻"),name,steps,
                area || heal ? std::format(L" / {}名",count):L""),h.path,h.affected};
        });
    };
    if (rule.tech>=0 && (!rescue || rule.style==4)) {
        const auto skill=std::ranges::find(actor.skills,rule.tech,&Skill::tech);
        if (skill!=actor.skills.end() && Bound(rule,*skill) && SafeSkill(*skill,rule.style,state.statusV2)
            && AffordableSkill(state,actor,rule,*skill)) tryAction(&*skill);
    }
    if (best || rescue) return best;
    if (!rule.defend || rule.tech<0) tryAction(nullptr);
    if (best) return best;
    // 节约练级的近战也要能接近原地不动的敌人。仍以能直接出手的动作优先。
    const bool approach=rule.style==1 || (rule.style==0 && actor.melee);
    if (!rule.defend && approach && rule.chase) {
        const int before=nearest(actor.cell);
        VisitActionTargets(display,{Kind::Move},[&](int cell,const Highlight& h) {
            int steps=Steps(h,actor,cell);
            if (state.traitPaths) {
                const auto it=std::ranges::find(state.traitMoves,cell);
                if (it==state.traitMoves.end()) return;
                // 旧服只有可选落点，无法核对手动步数上限。
                if (state.traitMoveSteps.empty()) {
                    if (rule.chase!=kAutoChase) return;
                    steps=-1;
                } else steps=state.traitMoveSteps[static_cast<std::size_t>(it-state.traitMoves.begin())];
            }
            const int distance=nearest(cell);
            if (steps>limit || !safe(cell) || distance>=before) return;
            const std::array<int,7> rank{-distance,-Congestion(state,actor,cell),-steps,-cell};
            if (best && rank<=score) return;
            score=rank;
            best=Plan{{Kind::Move},cell,steps<0 ? actor.name+L"·接敌，本次只移动" :
                std::format(L"{}·接敌 {} 步，本次只移动",actor.name,steps),h.path,h.affected};
        });
    }
    if (!best && ActionAvailable(display,{Kind::Defend}))
        best=Plan{{Kind::Defend},-1,actor.name+L"·防御，未找到合适攻击"};
    return best;
}

const wchar_t* Protect(const Snapshot& state,const Protection& guard)
{
    if (guard.boss && !state.atBonus) return L"无法确认首领标记";
    if (guard.boss && state.atBonus && state.atBonus->boss) return L"首领战，请手动接管";
    for (const auto& u:state.units) {
        if (!u.enemy && guard.fallen && u.hp<=0) return L"我方倒地，请手动接管";
        if (!guard.level || !u.enemy || !EligibleRecipient(u,false)) continue;
        if (!u.intel || u.intel->level<=0) return L"等级未知，一级怪保护已暂停";
        if (u.intel->level==1) return L"发现一级怪，已暂停全队";
    }
    return nullptr;
}

bool Front(Client& page)
{
    return session::GetClientHost().CurrentSession()==&page && page.Tactical().latest && !page.Tactical().ending;
}
bool MatchNext(const std::vector<Member>& members)
{
    if (members.size()!=run.members.size()) return false;
    for (std::size_t i=0;i<members.size();++i) {
        const auto& old=run.members[i].id;
        const auto& now=members[i].id;
        if (old.sessionId!=now.sessionId || old.connectionId!=now.connectionId
            || old.bindingEpoch!=now.bindingEpoch || old.serverInstance!=now.serverInstance
            || members[i].path!=run.members[i].path || old.owner!=now.owner || old.lease==now.lease) return false;
    }
    return FormationOf(BuildAutoBattleRoster(members))==run.formation;
}
void Start(Client& page,const std::vector<Member>& members,const std::vector<Entry>& rows,bool restoring);

bool SameLogin(const ControlIdentity& a,const ControlIdentity& b)
{
    return a.sessionId==b.sessionId && a.connectionId==b.connectionId && a.bindingEpoch==b.bindingEpoch;
}

void Bind(Client& page,const ControlIdentity& id,const ControlContext& control)
{
    if (run.display==id && run.epoch==control.modeEpoch) return;
    if (!run.enabled && !run.next) {
        run.paused=false;
        run.reason=L"选择角色与打法，再开启自动战斗";
    }
    const auto& state=*page.Tactical().latest;
    const auto members=Members(page,control);
    const bool sameController=run.display && SameLogin(*run.display,id) && run.epoch==control.modeEpoch;
    auto& profile=Config(Settings(page));
    const auto& last=profile.checked;
    // 同一次登录沿用原有正常结算与阵容检查。只在新登录首次入场尝试读盘恢复。
    const bool restore=profile.start.controller && (!last || (!SameLogin(*last,id)
        && (last->serverInstance!=id.serverInstance || last->lease!=id.lease)));
    const auto expected=restore ? static_cast<std::size_t>(profile.start.pages) :
        run.next && sameController ? run.members.size() : 0u;
    // 多页可能分帧收到开场。等待原成员到齐，不能只用先到的主控页启动。
    if (members.size()<expected) {
        const auto now=platform::ReadTickCount64();
        if (!run.waitingSince) run.waitingSince=now;
        if (now-run.waitingSince<1500) return;
    }
    const bool resume=run.next && sameController && run.finished.size()==run.members.size()
        && MatchNext(members) && state.leader==run.leader;
    run.waitingSince=0;
    run.finished.clear();
    if (run.enabled || run.next) Pause(L"主控或参战成员变化，请重新确认");
    profile.checked=id;
    run.display=id;
    run.epoch=control.modeEpoch;
    run.selectedOwner=id.owner;
    run.selectedActor=id.owner;
    run.focus=-1;
    run.dragging=false;
    run.open=false;
    run.overview=control.centralized;
    run.protections=false;
    run.pending.reset();
    if (resume || restore) Start(page,members,BuildAutoBattleRoster(members),true);
}
bool AutoActor(Client& page)
{
    const auto* actor=CommandUnit(page);
    auto* source=CommandSession(page);
    if (!actor || !source) return false;
    const auto id=GetControlIdentity(*source);
    return id && Included(*id) && Permitted(*id,UnitKey(*source->Tactical().latest,*actor));
}

} // namespace

void AutoBattleSwitched() noexcept
{
    if (run.enabled || run.next) Pause(L"切换分页或主控，已暂停");
    // 后台页可能尚未经过 Bind。切到已经开打的分页不能算作刚登录开场。
    for (auto& entry:session::GetClientHost().Sessions()) {
        if (!entry.initialized || !entry.session.Tactical().latest) continue;
        const auto id=GetControlIdentity(entry.session);
        const auto path=Settings(entry.session);
        if (id && !path.empty()) Config(path).checked=id;
    }
    run.waitingSince=0;
    run.dragging=false;
}
void AutoBattleRejected(Client& source) noexcept
{
    if (!run.enabled) return;
    const auto id=GetControlIdentity(source);
    if (id && Included(*id)) Pause(L"指令未获确认，等待手动处理");
}
void AutoBattleEnded(Client& page,bool normal) noexcept
{
    if (!run.display || (!run.enabled && !run.next) || !page.Tactical().latest) return;
    const auto& state=*page.Tactical().latest;
    if (state.lease!=run.display->lease || state.serverInstance!=run.display->serverInstance) return;
    const auto member=std::ranges::find_if(run.members,[&](const Member& m){
        return session::GetClientHost().FindSession(m.id.sessionId)==&page;
    });
    if (member==run.members.end()) return;
    if (!normal) { Pause(L"角色离场，已暂停");return; }
    if (std::ranges::find(run.finished,member->id.sessionId)==run.finished.end())
        run.finished.push_back(member->id.sessionId);
    run.pending.reset();
    if (member->id!=*run.display) return;
    run.enabled=false;
    run.next=Config(member->path).guard.repeat;
}
bool TakeOverAutoBattleWithGamepad(Client& page)
{
    if (!Front(page) || !run.enabled || run.display!=GetControlIdentity(page)) return false;
    TakeOver(page,L"手柄已接管全队");
    run.open=false;
    return true;
}
void AutoBattleManual(Client& page,bool external)
{
    if (run.sending || !Front(page)) return;
    // 手动选招时收起设置窗，避免盖住战技、魔法或物品窗口。
    if (!external && run.display==GetControlIdentity(page)) run.open=false;
    if (!run.enabled) return;
    if (external || AutoActor(page)) TakeOver(page,external ? L"外部指令接管" : L"已手动接管");
}

void UpdateAutoBattle(Client& page,bool typing)
{
    if (!Front(page)) return;
    const auto id=GetControlIdentity(page);
    const auto control=ResolveControl(page);
    if (!id || !control.isController) {
        if (run.enabled) Pause(L"主控已变更");
        return;
    }
    Bind(page,*id,control);
    const auto& view=*page.Tactical().latest;
    if (run.display!=id) return;
    if (run.focusWave!=view.wave) {
        run.focus=-1;
        run.focusWave=view.wave;
    }
    if (view.action && view.action->unit==view.owner && (view.action->kind==Kind::Attack
        || view.action->kind==Kind::Skill)) {
        const auto* target=FindUnit(view,view.action->target);
        if (target && target->enemy) run.focus=target->id;
    }
    if (!run.enabled) return;
    auto& controls=*page.Tactical().controls;
    if (!run.finished.empty()) {
        // 队员的结束包可能比主控早到一帧。旧场不再下令。
        if (view.active>=0 && CommandSession(page)) Pause(L"队员已离场，等待人工确认");
        return;
    }
    if (run.leader!=view.leader || !Included(*id) || Members(page,control)!=run.members) {
        Pause(L"参战分页或队长变化"); return;
    }
    const auto& guard=Config(Settings(page)).guard;
    if (const auto* why=Protect(view,guard)) {Pause(why);return;}
    if (std::ranges::any_of(view.units,[](const Unit& u){
            return !u.enemy && u.owner==u.id && (u.escaped || (u.hp<=0 && u.id==run.leader))
                && std::ranges::any_of(run.members,[&](const Member& m){return m.id.owner==u.id;});
        })) {Pause(L"本机角色倒地或离场");return;}
    if (!typing && (platform::ReadSessionKeyState(page,VK_ESCAPE)&4u)) {
        TakeOver(page,L"已手动接管");return;
    }
    auto* source=CommandSession(page);
    if (!source || !control.synchronized || typing || !InputClockRunning(source->Tactical())) {
        run.pending.reset();return;
    }
    const auto& state=*source->Tactical().latest;
    const auto* unit=CommandUnit(page);
    const auto identity=GetControlIdentity(*source);
    if (!unit || !identity || !Included(*identity)) {Pause(L"行动者身份变化");return;}
    if (const auto* why=Protect(state,guard)) {Pause(why);return;}
    const auto key=UnitKey(state,*unit);
    if (!Permitted(*identity,key)) {
        run.pending.reset();
        run.reason=unit->name+L"·等待手动操作";
        return;
    }
    if (std::ranges::count_if(state.units,[&](const Unit& u){
            return !u.enemy && !u.escaped && u.owner==identity->owner && UnitKey(state,u)==key;
        })!=1) {Pause(L"行动单位无法唯一识别");return;}
    // 天性触发时控件会主动进入选格/选敌，这不是手动接管。
    const bool extraSelection=!state.traitChoices.empty() && controls.selection
        && controls.selection->kind==PetTraitCommand(unit->petTrait);
    if (controls.skills || controls.optionMenu || (controls.selection && !extraSelection)
        || controls.menuKeyboardFocus || controls.gamepadQuickAim) {
        TakeOver(page,L"手动选招");return;
    }
    if ((page.UiFrame().mouse.state && (platform::ReadSessionMouseEdgeButtons(page)&(platform::LegacyMouseEdge_LDown|platform::LegacyMouseEdge_RDown)))
        || (platform::ReadSessionKeyState(page,VK_RETURN)&4u)
        || (platform::ReadSessionKeyState(page,VK_CONTROL)&2u)
        || (platform::ReadSessionKeyState(page,VK_F5)&4u)
        || std::ranges::any_of(std::array{VK_LEFT,VK_RIGHT,VK_UP,VK_DOWN,VK_PRIOR,VK_NEXT},
            [&](int k){return (platform::ReadSessionKeyState(page,k)&4u)!=0;})) {
        TakeOver(page,L"已手动接管"); return;
    }
    const Turn turn{*identity,state.wave,state.sequence,unit->id};
    if (run.sent==turn) {Pause(L"本次已发令，等待确认");return;}
    const auto now=platform::ReadTickCount64();
    if (CommandRemainingMs(source->Tactical())<300) {Pause(L"剩余时间不足");return;}
    const auto& rules=Config(Settings(*source)).rules;
    const auto found=rules.find(key);
    if (found==rules.end() || !found->second.enabled) {Pause(L"请确认行动者设置");return;}
    const auto& rule=found->second;
    const bool rescue=unit->maxHp>0 && Percent(*unit)<guard.floor;
    if (!run.pending || run.pending->turn!=turn || run.pending->revision!=state.revision) {
        const auto plan=Decide(page,state,*unit,rule,rescue);
        if (!plan) {Pause(rescue?L"自身血量过低，无法自救":L"无可用动作，请手动选择");return;}
        run.pending=Pending{turn,state.revision,now+kDelay,*plan};
        run.reason=plan->reason;
        return;
    }
    if (now<run.pending->due) return;
    const auto choice=run.pending->plan.choice;
    const int target=run.pending->plan.target;
    // 同修订号也可能收到角色离场或输入状态变化。提交前重新检查费用、路径和目标。
    const auto fresh=Decide(page,state,*unit,rule,rescue);
    if (!fresh || fresh->target!=target || fresh->choice.kind!=choice.kind || fresh->choice.tech!=choice.tech
        || fresh->path!=run.pending->plan.path || fresh->affected!=run.pending->plan.affected
        || fresh->reason!=run.pending->plan.reason || CommandRemainingMs(source->Tactical())<300) {
        Pause(L"预览发生变化，请重新确认");return;
    }
    run.pending.reset();
    run.sent=turn;
    run.sending=true;
    const bool ok=SubmitControlAction(page,choice,target);
    run.sending=false;
    if (!ok) Pause(L"指令未提交，请手动接管");
}

namespace {
enum class Button {
    None, Overview, Owner, GroupToggle, Stop, Close, Drag, Previous, Next, Actor, Guard, Check, Style, Skill, Focus, Fallback,
    MP, Chase, Limit, Boss, Level, Fallen, Repeat, Floor, All, Only, Save, Start
};
struct Hit { Button button=Button::None; int value=0; };
ControlBounds PanelRect(Profile& p)
{
    p.x=std::clamp(p.x,0,std::max(0,platform::gWindowWidth-kWidth));
    p.y=std::clamp(p.y,74,std::max(74,platform::gWindowHeight-kHeight));
    return {p.x,p.y,p.x+kWidth,p.y+kHeight};
}
// 文字队列模式 5 在第 230 层。同层图元逆序绘制，面板、边框、填色和图标分别排在其下。
constexpr std::uint8_t kBackdrop=226, kBorder=227, kFill=228, kIcon=229;
void Text(int x,int y,int width,std::wstring_view text,int color=0)
{
    const std::array<std::int32_t,4> clip{x,y,x+width,y+16};
    render::DrawText2_456670(static_cast<std::int16_t>(x),static_cast<std::int16_t>(y),5,12,
        static_cast<std::int8_t>(color),text,0,&clip);
}
void Fill(int x,int y,int w,int h,std::uint32_t color,std::uint8_t layer=kFill)
{
    render::DrawRectangle(static_cast<std::int16_t>(x),static_cast<std::int16_t>(y),
        static_cast<std::int16_t>(w),static_cast<std::int16_t>(h),layer,color);
}
bool Image(const wchar_t* file,int x,int y,int w,int h,std::uint8_t layer=kIcon)
{
    return render::DrawPngImage(file,nullptr,x,y,w,h,0xFFFFFFFFu,layer)>=0;
}
const wchar_t* CheckImage(bool checked)
{
    return checked?L"effects/arcane-ui/auto/641501.png":L"effects/arcane-ui/auto/641502.png";
}
std::vector<const Skill*> Options(const Entry& row)
{
    std::vector<const Skill*> list{nullptr};
    for (const auto& s:row.unit->skills)
        if (SafeSkill(s,row.rule->style,row.statusV2)) list.push_back(&s);
    return list;
}
void SelectSkill(Rule& r,const Skill* s)
{
    r.tech=s?s->tech:-1;
    r.slot=s?s->skillSlot:-1;
    r.sub=s?s->subSlot:-1;
}
int Cycle(int value,int direction,int low,int high,int step=1)
{
    const int next=value+direction*step;
    return next>high?low:next<low?high:next;
}
bool Persist(const std::vector<Member>& members)
{
    bool ok=!members.empty();
    for (const auto& m:members) if (!Save(m.path)) ok=false;
    return ok;
}
std::string LeaderKey(const Snapshot& state,int owner)
{
    if (state.leader==owner) return "self";
    const auto* leader=FindUnit(state,state.leader);
    if (!leader) return {};
    std::string key="leader_";
    for (wchar_t ch:leader->name) key+=std::format("{:04x}",static_cast<unsigned>(ch));
    return key;
}

std::vector<std::string> RosterKeys(const std::vector<Entry>& rows,int owner)
{
    std::vector<std::string> keys;
    for (const auto& row:rows) if (row.owner==owner) keys.push_back(row.key);
    std::ranges::sort(keys);
    return keys;
}

bool RememberStart(const Snapshot& state,const std::vector<Member>& members,const std::vector<Entry>& rows,bool repeat)
{
    // 批次仅用来识别同一次本机保存。先写队员，主控最后写，部分成功不能组成新授权。
    const auto batch=std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    const auto saveMember=[&](const Member& m) {
        auto& p=Config(m.path);
        SavedStart saved;
        if (repeat) {
            saved={batch,static_cast<int>(members.size()),m.id.owner==state.owner,
                LeaderKey(state,m.id.owner),RosterKeys(rows,m.id.owner)};
            if (saved.leader.empty() || saved.units.empty()) return false;
        }
        auto previous=std::exchange(p.start,std::move(saved));
        if (Save(m.path)) return true;
        p.start=std::move(previous);
        return false;
    };
    for (const auto& m:members)
        if (m.id.owner!=state.owner && !saveMember(m)) return false;
    const auto controller=std::ranges::find_if(members,[&](const Member& m){return m.id.owner==state.owner;});
    return controller!=members.end() && saveMember(*controller);
}

void Start(Client& page,const std::vector<Member>& members,const std::vector<Entry>& rows,bool restoring)
{
    const auto control=ResolveControl(page);
    if (members.empty() || !control.isController || !run.display || run.display!=GetControlIdentity(page)
        || members!=Members(page,control)) {Pause(L"等待各分页完成角色同步");return;}
    const auto& state=*page.Tactical().latest;
    const auto& profile=Config(Settings(page));
    run.allowed.clear();
    for (const auto& m:members) {
        const auto& config=Config(m.path);
        if (!config.valid) {Pause(L"配置读取失败，未覆盖原文件");return;}
        if (restoring) {
            const auto& saved=config.start;
            if (!profile.start.controller || !saved.batch || saved.batch!=profile.start.batch
                || saved.pages!=static_cast<int>(members.size()) || saved.controller!=(m.id==*run.display)
                || saved.leader!=LeaderKey(state,m.id.owner) || saved.units!=RosterKeys(rows,m.id.owner)) {
                Pause(L"主控、队长或阵容已变化，请重新开启");return;
            }
        }
        for (const auto& row:rows) {
            if (row.owner!=m.id.owner || !row.rule->enabled) continue;
            if (std::ranges::count_if(rows,[&](const Entry& other){
                    return row.owner==other.owner && row.key==other.key;
                })!=1) {Pause(L"同名同图单位无法区分，请取消勾选");return;}
            run.allowed.emplace_back(m.id.sessionId,row.key);
        }
    }
    if (run.allowed.empty()) {Pause(L"请至少勾选一个行动角色");return;}
    if (const auto* why=Protect(state,profile.guard)) {Pause(why);return;}
    if (profile.guard.repeat && !FindUnit(state,state.leader)) {
        Pause(L"缺少队长信息，请勾选仅本场自动");return;
    }
    if (!restoring && !RememberStart(state,members,rows,profile.guard.repeat)) {
        Pause(L"配置保存失败，未启用");return;
    }
    // 返回主菜单后键盘高亮可以保留。玩家明确点击启用时，不能把旧焦点当成新选招。
    if (auto* controls=page.Tactical().controls.get(); !restoring && controls && !controls->selection
        && !controls->skills && !controls->optionMenu) controls->menuKeyboardFocus=false;
    run.members=members;
    run.formation=FormationOf(rows);
    run.finished.clear();
    run.leader=state.leader;
    run.enabled=true;
    run.next=run.paused=false;
    run.pending.reset();
    run.reason=restoring ? L"已恢复自动战斗，等待行动" : L"已启用，等待行动";
}

int GroupOf(const Entry& e)
{
    return e.actor==e.owner ? 0 : e.unit->mercenary || e.unit->master>=0 ? 2 : 1;
}

// 绘制与点击使用同一组矩形。所有操作在遍历结束后执行，不保留跨帧的条目引用。
Hit Panel(Client& page,Profile& p,const std::vector<Member>& members,const std::vector<Entry>& rows,
    int mx,int my,bool draw,bool pressed)
{
    const auto rect=PanelRect(p);
    const int x=rect.left,y=rect.top;
    Hit hit;
    const auto item=[&](int left,int top,int w,int h,Button b,int value=0) {
        const bool hover=ControlBounds{x+left,y+top,x+left+w,y+top+h}.Contains(mx,my);
        if (hover) hit={b,value};
        return hover;
    };
    const auto button=[&](int left,int top,int width,std::wstring_view text,Button b,int value=0,bool on=false) {
        const bool hover=item(left,top,width,21,b,value);
        if (!draw) return;
        Fill(x+left,y+top,width,21,0xFFB99960u,kBorder);
        Fill(x+left+1,y+top+1,width-2,19,hover?0xFF976B35u:on?0xFF3E7352u:0xFF504432u);
        Text(x+left+std::max(3,(width-render::TextMeasure(text,12))/2),y+top+3,width-5,text,on?4:0);
    };
    const auto check=[&](int l,int t,int w,const wchar_t* name,bool value,Button b){
        const bool over=item(l,t,w,21,b);
        if (!draw) return;
        if (!Image(CheckImage(value),x+l,y+t,20,20)) Text(x+l,y+t+3,20,value?L"☑":L"□");
        Text(x+l+21,y+t+3,w-21,name,over?4:0);
    };
    const auto number=[&](int l,int t,const wchar_t* title,int value,Button b,const wchar_t* suffix) {
        if (draw) {
            Text(x+l,y+t+3,56,title,4);
            Text(x+l+78,y+t+3,43,b==Button::Chase && value==kAutoChase ?
                std::wstring(L"自动") : std::format(L"{}{}",value,suffix));
        }
        button(l+51,t,22,L"−",b,-1);
        button(l+119,t,22,L"+",b,1);
    };
    item(9,3,308,24,Button::Drag);
    const bool close=item(322,6,17,17,Button::Close);
    if (draw) {
        if (!Image(L"effects/arcane-ui/auto/panel.png",x,y,kWidth,kHeight,kBackdrop)) {
            Fill(x+4,y+3,340,362,0xFF393125u,kBackdrop);
            Fill(x+5,y+4,338,21,0xFFECD9B1u,kBorder);
        }
        Text(x+122,y+7,170,L"战棋自动战斗",0x8C);
        const auto file=!close?L"effects/arcane-ui/auto/close.png":pressed?
            L"effects/arcane-ui/auto/close-p.png":L"effects/arcane-ui/auto/close-h.png";
        if (!Image(file,x+322,y+6,17,17)) Text(x+312,y+6,30,L"收起",0x8C);
    }
    const auto member=std::ranges::find_if(members,[](const Member& m){return m.id.owner==run.selectedOwner;});
    const auto* owner=FindUnit(*page.Tactical().latest,run.selectedOwner);
    button(18,34,25,L"◀",Button::Previous);
    button(144,34,25,L"▶",Button::Next);
    button(174,34,59,run.overview?L"打法":L"队伍",Button::Overview,0,run.overview);
    if (draw) Text(x+48,y+37,95,member==members.end() || !owner ? L"等待角色同步":
        std::format(L"{}/{}  {}",member-members.begin()+1,members.size(),owner->name),4);
    button(240,34,89,L"全队保护",Button::Guard,0,run.protections);
    std::vector<const Entry*> actors;
    for (const auto& row:rows) if (row.owner==run.selectedOwner) actors.push_back(&row);
    auto selected=std::ranges::find_if(actors,[](const Entry* a){return a->actor==run.selectedActor;});
    if (selected==actors.end() && !actors.empty()) {
        selected=actors.begin();
        run.selectedActor=(*selected)->actor;
    }
    const Entry* row=selected==actors.end()?nullptr:*selected;
    const int at=row?static_cast<int>(selected-actors.begin()):0;
    if (run.overview) {
        if (draw) {
            Text(x+24,y+65,115,L"本机参战角色",4);
            Text(x+151,y+65,55,L"人物",4);
            Text(x+210,y+65,55,L"随宠",4);
            Text(x+266,y+65,66,L"佣兵/宠",4);
        }
        int top=85;
        for (const auto& m:members) {
            const auto* hero=FindUnit(*page.Tactical().latest,m.id.owner);
            if (!hero || top>197) continue;
            button(18,top,120,hero->name,Button::Owner,m.id.owner,m.id.owner==run.selectedOwner);
            for (int group=0;group<3;++group) {
                int count=0, enabled=0;
                for (const auto& entry:rows) if (entry.owner==m.id.owner && GroupOf(entry)==group) {
                    ++count;
                    if (entry.rule->enabled) ++enabled;
                }
                const int left=143+60*group;
                if (!count) { if (draw) Text(x+left+14,y+top+3,30,L"—"); continue; }
                button(left,top,54,count==1?std::wstring(enabled?L"自动":L"手动"):
                    std::format(L"{}/{}",enabled,count),Button::GroupToggle,m.id.owner*3+group,enabled!=0);
            }
            top+=27;
        }
        if (draw) Text(x+20,y+226,304,members.empty()?L"等待角色同步或角色目录就绪":L"点角色名设置打法，点右侧分组切换托管。");
    } else {
        button(18,61,25,L"◀",Button::Actor,-1);
        button(48,61,155,row?row->label:L"无可操作单位",Button::Actor,0,!run.protections);
        button(208,61,25,L"▶",Button::Actor,1);
        if (row) check(242,61,86,L"允许自动",row->rule->enabled,Button::Check);
        if (run.protections) {
            const auto& g=p.guard;
            check(18,94,149,L"首领战暂停",g.boss,Button::Boss);
            check(175,94,156,L"我方倒地暂停",g.fallen,Button::Fallen);
            check(18,121,304,L"一级怪保护（等级未知也暂停）",g.level,Button::Level);
            check(18,148,149,L"仅本场自动",!g.repeat,Button::Repeat);
            number(177,148,L"自保线",g.floor,Button::Floor,L"%");
            if (draw) {
                Text(x+21,y+180,301,L"低于自保线且无法自救时全队暂停。");
                Text(x+21,y+201,301,L"换页、掉线、换主控或指令被拒绝时暂停。");
                Text(x+21,y+222,301,L"默认记住开启状态，按 Esc 接管并关闭。",4);
            }
        } else if (row) {
            const auto& r=*row->rule;
            if (draw) {
                Text(x+20,y+97,46,L"打法",4);
                Text(x+20,y+124,46,L"技能",4);
            }
            button(65,94,119,kStyles[r.style],Button::Style,1);
            button(191,94,138,std::wstring(L"目标 · ")+kTargets[r.target],Button::Focus);
            const auto options=Options(*row);
            const auto bound=std::ranges::find_if(options,[&](const Skill* s){return s && Bound(r,*s);});
            const std::wstring skillName=bound!=options.end()?(*bound)->name:
                r.tech>=0?L"原技能不可用":r.style==0?L"普通攻击":options.size()==1?L"暂无可用技能":L"仅普攻（点选技能）";
            button(65,121,25,L"◀",Button::Skill,-1);
            button(95,121,204,skillName,Button::Skill,1);
            button(304,121,25,L"▶",Button::Skill,1);
            number(18,149,L"留 MP",r.mp,Button::MP,L"%");
            number(177,149,L"追击",r.chase,Button::Chase,L"格");
            button(18,176,141,r.defend?L"备选 · 防御":L"备选 · 普攻",Button::Fallback);
            if (r.style==3) number(177,176,L"命中",r.hits,Button::Limit,L"名");
            else if (r.style==4 && row->statusV2 && IsPurifySpell(r.tech)) {
                if (draw) Text(x+182,y+180,146,L"有异常即净化",4);
            } else if (r.style==4) number(177,176,L"治疗线",r.heal,Button::Limit,L"%");
            else if (draw) Text(x+182,y+180,146,L"射程内优先不动",4);
            if (draw) {
                Text(x+21,y+207,302,std::format(L"本机 {} 页 · 已勾选 {} 个单位 · {}",
                    members.size(),std::ranges::count_if(rows,[](const Entry& e){return e.rule->enabled;}),
                    p.guard.repeat?L"记住自动":L"仅本场"),4);
                Text(x+21,y+227,302,L"左右切角色和随从，点击打法、目标可切换。");
            }
        }
    }
    if (draw) {
        Fill(x+18,y+249,311,45,0xFF241F19u);
        Text(x+24,y+254,300,run.enabled?L"自动中 · Esc 接管":run.paused?L"已暂停 · 确认后重新开启":L"手动操作",4);
        Text(x+24,y+274,300,run.reason);
    }
    button(18,301,92,L"勾选全队",Button::All);
    button(116,301,107,L"仅勾本角色",Button::Only);
    button(229,301,100,L"保存配置",Button::Save);
    button(18,330,104,L"全队接管",Button::Stop);
    if (draw) Text(x+131,y+334,125,L"按勾选范围启用");
    const bool over=item(267,331,60,19,Button::Start);
    if (draw) {
        const auto file=run.enabled || (over && pressed)?L"effects/arcane-ui/auto/640188.png":
            over?L"effects/arcane-ui/auto/640187.png":L"effects/arcane-ui/auto/640186.png";
        if (!Image(file,x+267,y+332,60,17)) Text(x+267,y+333,61,L"自动战斗",4);
    }
    if (hit.button==Button::Actor && !actors.empty())
        hit.value=actors[Cycle(at,hit.value,0,static_cast<int>(actors.size())-1)]->actor;
    return hit;
}

void Click(Client& page,Profile& profile,const std::vector<Member>& members,const std::vector<Entry>& rows,Hit hit)
{
    if (hit.button==Button::Close) {run.open=false;return;}
    if (hit.button==Button::Stop) {TakeOver(page,L"已手动接管全队");return;}
    if (hit.button==Button::None) return;
    if (hit.button==Button::Guard) {run.overview=false;run.protections=!run.protections;return;}
    if (hit.button==Button::Overview) {run.overview=!run.overview;run.protections=false;return;}
    if (hit.button==Button::Owner) {
        run.selectedOwner=run.selectedActor=hit.value;
        run.overview=run.protections=false;
        return;
    }
    if (members.empty()) {Pause(L"未取得角色目录或成员身份");return;}
    if (hit.button==Button::Start) {
        if (run.enabled) TakeOver(page,L"已手动接管全队");
        else Start(page,members,rows,false);
        return;
    }
    if (hit.button==Button::Previous || hit.button==Button::Next) {
        auto it=std::ranges::find_if(members,[](const Member& m){return m.id.owner==run.selectedOwner;});
        const int index=it==members.end()?0:static_cast<int>(it-members.begin());
        run.selectedOwner=members[Cycle(index,hit.button==Button::Next?1:-1,0,static_cast<int>(members.size())-1)].id.owner;
        run.selectedActor=run.selectedOwner;
        run.protections=false;
        return;
    }
    if (hit.button==Button::Actor) {
        run.selectedActor=hit.value;
        run.protections=false;
        return;
    }
    if (hit.button==Button::Save) {
        if (!Persist(members)) Pause(L"保存失败，检查角色目录或配置版本");
        else if (!run.enabled) run.reason=L"已按角色保存设置";
        return;
    }
    if (run.enabled || profile.start.batch || profile.closing) TakeOver(page,L"配置已变更，请重新开启");
    // 各分页可能曾经分别组队。只撤销这次实际编辑的其它角色的旧记录。
    const int edited=hit.button==Button::GroupToggle ? hit.value/3 : run.selectedOwner;
    const bool protection=hit.button==Button::Boss || hit.button==Button::Level || hit.button==Button::Fallen
        || hit.button==Button::Repeat || hit.button==Button::Floor;
    for (const auto& m:members) {
        if (&Config(m.path)==&profile || protection) continue;
        if (hit.button==Button::All || hit.button==Button::Only || m.id.owner==edited) ForgetStart(m.path);
    }
    auto& g=profile.guard;
    switch (hit.button) {
    case Button::GroupToggle: {
        const auto matches=[&](const Entry& e) {return e.owner==hit.value/3 && GroupOf(e)==hit.value%3;};
        const bool enable=std::ranges::any_of(rows,[&](const Entry& e){return matches(e) && !e.rule->enabled;});
        for (const auto& entry:rows) if (matches(entry)) entry.rule->enabled=enable;
        return;
    }
    case Button::All:
    case Button::Only:
        for (const auto& entry:rows) entry.rule->enabled=hit.button==Button::All || entry.owner==run.selectedOwner;
        return;
    case Button::Boss:g.boss=!g.boss;return;
    case Button::Level:g.level=!g.level;return;
    case Button::Fallen:g.fallen=!g.fallen;return;
    case Button::Repeat:g.repeat=!g.repeat;return;
    case Button::Floor:g.floor=Cycle(g.floor,hit.value,5,50,5);return;
    default:break;
    }
    const auto it=std::ranges::find_if(rows,[](const Entry& e){
        return e.owner==run.selectedOwner && e.actor==run.selectedActor;
    });
    if (it==rows.end()) return;
    auto& r=*it->rule;
    switch (hit.button) {
    case Button::Check:r.enabled=!r.enabled;break;
    case Button::Style:
        r.style=Cycle(r.style,1,0,4);
        SelectSkill(r,nullptr);
        break;
    case Button::Skill: {
        const auto list=Options(*it);
        const auto pos=std::ranges::find_if(list,[&](const Skill* s){return s && Bound(r,*s);});
        const int i=pos==list.end()?0:static_cast<int>(pos-list.begin());
        SelectSkill(r,list[Cycle(i,hit.value,0,static_cast<int>(list.size())-1)]);
        break;
    }
    case Button::Focus:r.target=Cycle(r.target,1,0,2);break;
    case Button::Fallback:r.defend=!r.defend;break;
    case Button::MP:r.mp=Cycle(r.mp,hit.value,0,80,5);break;
    case Button::Chase:r.chase=Cycle(r.chase,hit.value,0,kAutoChase);break;
    case Button::Limit:
        if (r.style==3) r.hits=Cycle(r.hits,hit.value,1,10);
        if (r.style==4) r.heal=Cycle(r.heal,hit.value,10,95,5);
        break;
    default:break;
    }
}
} // namespace

bool AutoBattleOverlaps(Client& page,const ControlBounds& rect)
{
    if (!Front(page)) return false;
    const bool mini=kTab.Overlaps(rect) || kStop.Overlaps(rect)
        || (!run.open && (run.enabled || run.paused) && ControlBounds{kTab.left,kTab.bottom,
            kTab.left+314,kTab.bottom+19}.Overlaps(rect));
    if (!mini && (!run.open || !PanelRect(Config(Settings(page))).Overlaps(rect))) return false;
    return ResolveControl(page).isController && (mini || run.display==GetControlIdentity(page));
}
bool AutoBattlePointer(Client& page,bool blocked)
{
    if (!Front(page) || !platform::IsSessionInputTarget(page) || !platform::IsClientWindowForeground()) return false;
    const auto* mouse=page.UiFrame().mouse.state.get();
    if (!mouse) return false;
    const auto id=GetControlIdentity(page);
    const auto context=ResolveControl(page);
    if (!id || !context.isController) return false;
    Bind(page,*id,context);
    if (run.display!=id) return false;
    const int x=mouse->mouseX.Peek(),y=mouse->mouseY.Peek();
    const bool down=(platform::ReadSessionMouseEdgeButtons(page)&platform::LegacyMouseEdge_LDown)!=0;
    const bool held=(platform::ReadSessionMouseHeldButtons(page)&platform::LegacyMouseButton_Left)!=0;
    if (run.dragging) {
        auto& p=Config(Settings(page));
        p.x=x-run.dx;p.y=y-run.dy;
        PanelRect(p);
        run.dragging=held;
        return true;
    }
    if (!down || blocked || !platform::IsPointerInGameClient()) return false;
    if (kTab.Contains(x,y)) {run.open=!run.open;return true;}
    if (kStop.Contains(x,y)) {
        if (run.enabled) TakeOver(page,L"已手动接管全队");
        else run.open=true;
        return true;
    }
    if (!run.open) {
        if (!(run.enabled || run.paused) || !ControlBounds{kTab.left,kTab.bottom,
            kTab.left+314,kTab.bottom+19}.Contains(x,y)) return false;
        run.open=true;
        return true;
    }
    auto& p=Config(Settings(page));
    if (!PanelRect(p).Contains(x,y)) return false;
    const auto members=Members(page,context);
    const auto rows=BuildAutoBattleRoster(members);
    const Hit hit=Panel(page,p,members,rows,x,y,false,true);
    if (hit.button==Button::Drag) {
        run.dx=x-p.x;run.dy=y-p.y;run.dragging=true;
    } else Click(page,p,members,rows,hit);
    return true;
}
void DrawAutoBattle(Client& page)
{
    if (!Front(page)) return;
    const auto context=ResolveControl(page);
    if (!context.isController || !run.display || run.display!=GetControlIdentity(page)) return;
    if (!Image(L"effects/arcane-ui/auto/641503.png",kTab.left,kTab.top,80,20)) {
        Fill(kTab.left,kTab.top,80,20,0xFF634D2Fu);
        Text(kTab.left+8,kTab.top+3,70,L"自动战斗");
    }
    Fill(kStop.left,kStop.top,95,20,run.enabled?0xFF306344u:run.paused?0xFF8A492Fu:0xFF413727u);
    Text(kStop.left+5,kStop.top+3,86,run.enabled?L"自动 · 接管":run.paused?L"暂停 · 查看":L"手动 · 设置",4);
    if (!run.open) {
        if (run.enabled || run.paused) {
            Fill(kTab.left,kTab.bottom,314,19,0xDF30281Fu);
            Text(kTab.left+4,kTab.bottom+2,306,run.reason);
        }
        return;
    }
    const auto* mouse=page.UiFrame().mouse.state.get();
    const auto members=Members(page,context);
    const auto rows=BuildAutoBattleRoster(members);
    const bool held=mouse && (platform::ReadSessionMouseHeldButtons(page)&platform::LegacyMouseButton_Left)!=0;
    Panel(page,Config(Settings(page)),members,rows,mouse?mouse->mouseX.Peek():-1,mouse?mouse->mouseY.Peek():-1,true,held);
}

} // namespace cg::tactical

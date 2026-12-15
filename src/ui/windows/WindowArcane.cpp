#include "../WindowRuntimeInternal.hpp"
#include "../WindowComponents.hpp"
#include "cg/tactical/Arcane.hpp"
#include "cg/render/Font.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/PngImage.hpp"
#include <yaml-cpp/yaml.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>

namespace cg::ui::detail {
namespace {
constexpr ElementId Close=1,Equip=3,Remove=4,Confirm=5,Previous=6,Next=7;
constexpr ElementId BagTab=8,SpellTab=9,ExchangeTab=10,School=11,Modifiers=13,Detail=14,WorkshopTab=15,Scroll=16,RepairTab=17;
constexpr ElementId GuideTab=18,ChainSurface=19,SocketFirst=20,FragmentFirst=30,RowFirst=40;
constexpr int MaximumRows=26;
constexpr const wchar_t* Schools[]{L"地",L"水",L"火",L"风",L"时",L"空",L"幻"};
using Points=std::array<std::array<int,2>,7>;
constexpr Points DefaultPoints{{{208,280},{208,159},{313,220},{313,340},{208,401},{103,340},{103,220}}};
struct Layouts {std::map<std::string,Points> profiles;Points defaults=DefaultPoints;};
const Layouts& layouts() {
    static const auto result=[] {
        Layouts value;
        try {
            std::ifstream input("effects/arcane-ui/layout.json",std::ios::binary);
            if(!input)return value;
            const std::string bytes((std::istreambuf_iterator<char>(input)),{});
            if(bytes.size()>65536)return value;
            const auto root=YAML::Load(bytes);
            const auto parse=[](const YAML::Node& node) {
                Points points{};
                for(int i=0;i<7;++i) {
                    const auto pair=node[std::to_string(i)];
                    if(!pair.IsSequence()||pair.size()!=2)throw std::invalid_argument("星盘孔位布局无效");
                    const int x=pair[0].as<int>(),y=pair[1].as<int>();
                    if(x<50||x>365||y<140||y>410)throw std::invalid_argument("星盘孔位超出内容区域");
                    points[i]={x,y};
                }
                return points;
            };
            value.defaults=parse(root["default_socket_centers"]);
            const auto profiles=root["profiles"];
            if(profiles.IsMap()&&profiles.size()<=64)for(const auto& profile:profiles)
                value.profiles.emplace(profile.first.as<std::string>(),parse(profile.second["socket_centers"]));
        }catch(const std::exception&){} // 仅布局回退，实际连接由服务端提供。
        return value;
    }();
    return result;
}
struct Layout {
    int width,height,leftWidth,right,rightWidth,cx,cy,radius,rows;
    int listTop=126,rowHeight=28;
    int pager() const {return listTop+rows*rowHeight+8;}
    int detail() const {return pager()+36;}
    int buttons() const {return height-78;}
    int spellTabWidth() const {return rightWidth>=245?62:40;}
    int fragmentWidth() const {return (leftWidth-4)/4;}
    int fragmentX(int school) const {return 22+school%4*fragmentWidth()+(school>=4?fragmentWidth()/2:0);}
    int fragmentY(int school) const {return height-66+school/4*24;}
};
Layout layout(int width,int height,bool workshop) {
    const int left=(width-60)/2;
    if(!workshop) {
        // 个人页两个栏头共用一条基线；每行留出原尺寸属性图标和虚线。
        constexpr int top=60, pitch=20;
        return {width,height,left,left+46,width-left-78,24+left/2,
            height/2-16,left/2-24,std::min(MaximumRows,(height-top-16)/pitch),top,pitch};
    }
    return {width,height,left,left+46,width-left-72,24+left/2,
        height>=580?278:height>=500?238:214,height>=580?133:height>=500?100:86,
        height>=580?7:height>=500?5:3};
}
Points positions(const arcane::State& state,const Layout& box) {
    const auto& config=layouts();
    const auto found=config.profiles.find(state.snapshot?state.snapshot->profile:"");
    const auto& original=found==config.profiles.end()?config.defaults:found->second;
    Points points{};
    for(int i=0;i<7;++i)points[i]={box.cx+(original[i][0]-208)*box.radius/121,
        box.cy+(original[i][1]-280)*box.radius/121};
    // 老角色已开孔排在各链前段后，逻辑孔号不一定仍沿圆周连续。按实际链序排布，
    // 绘制、点击及拖放共用此映射，避免连线穿过中枢或彼此交叉。
    if(state.snapshot && state.snapshot->activationRules && state.snapshot->initialized && !state.snapshot->chains.empty()) {
        const auto ring=points;
        int next=state.snapshot->chains.front().front()-1;
        for(const auto& chain:state.snapshot->chains)
            for(const int slot:chain)points[slot]=ring[1+next++%6];
    }
    return points;
}
constexpr int bodyFont() {return 12;} // 原物品栏、人物和宠物状态使用的宋体。
constexpr int lineHeight() {return 16;}
void rect(int x,int y,int w,int h,std::uint32_t color,std::uint8_t layer=222) {
    render::DrawRectangle(static_cast<std::int16_t>(x),static_cast<std::int16_t>(y),
        static_cast<std::int16_t>(w),static_cast<std::int16_t>(h),layer,color);
}
void text(int x,int y,std::wstring_view value,bool enabled=true,int right=0,int font=-1,int color=0) {
    if(font<0)font=bodyFont();
    const std::array<std::int32_t,4> clip{x,y,right,y+32};
    render::DrawText2_456670(static_cast<std::int16_t>(x),static_cast<std::int16_t>(y),3,
        static_cast<std::int8_t>(font),static_cast<std::int8_t>(enabled?color:7),value,0,right>x?&clip:nullptr);
}
void centered(int x,int y,int width,std::wstring_view value,bool enabled=true) {
    text(x+std::max(0,(width-render::TextMeasure(value,bodyFont()))/2),y,value,enabled,x+width);
}
// 取自人物状态页的实线、点线和原版窗口拆分包的竖向分割线，均按原像素裁切。
void rule(int x,int y,int width,bool dotted=false) {
    const int top=dotted?0:2;
    const render::PngRectangle source{0,top,width,top+1};
    render::DrawPngImage(L"effects/arcane-ui/astrolabe-rules.png",&source,x,y,width,1,
        dotted?0x997F7459u:0xFFE8DCB2u,222);
}
void pageArrow(WindowInstance& window,ElementId id,bool enabled) {
    const auto* element=window.FindElementById(id);
    if(!element||!element->visible)return;
    const int frame=!enabled?0:element->mouseState==WindowMouseState_Press?1:
        element->mouseState==WindowMouseState_Hover?2:0;
    render::GraphicDescriptor16 descriptor{};
    descriptor.mixFlags=render::GraphicMixFlag_OriginalPalette;
    descriptor.color=enabled?0xFFFFFFFFu:0xFF888880u;
    render::DrawGraphic3_520970(window.x+element->x,window.y+element->y,223,
        (id==Previous?243030:243033)+frame,0,1,0,&descriptor);
}
void sprite(int column,int row,int x,int y,int size,std::uint32_t color=0xFFFFFFFFu,std::uint8_t layer=223) {
    const render::PngRectangle source{column*64,row*64,column*64+64,row*64+64};
    render::DrawPngImage(L"effects/arcane-ui/astrolabe-parts-v2.png",&source,x,y,size,size,color,layer);
}
void channel(int x1,int y1,int x2,int y2,bool active,bool focus) {
    const int distance=static_cast<int>(std::lround(std::hypot(x2-x1,y2-y1)));
    if(!distance)return;
    const render::PngRectangle source{0,192,64,200};
    render::PngImageStyle style;
    style.angle=std::atan2(y2-y1,x2-x1)*180.0/3.14159265358979323846;
    // 保留原纹理的细边，在星空底纹上叠加一条明芯。未接通段用冷色区分。
    const auto stroke=[&](int width,std::uint32_t tint) {
        render::DrawPngImage(L"effects/arcane-ui/astrolabe-parts-v2.png",&source,
            (x1+x2-distance)/2,(y1+y2-width)/2,distance,width,tint,222,nullptr,&style);
    };
    stroke(focus?14:10,active?0xFFFFDC94u:0xFFBCD7FFu);
    style.blend=render::PngImageBlend::Additive;
    stroke(focus?8:4,focus?(active?0xFFFFF5C0u:0xFFC2E9FFu):(active?0xCEFFD687u:0x909CD8FFu));
    if(focus)stroke(4,0xE0FFFFFFu);
}
void button(WindowInstance& window,ElementId id,std::wstring_view label,bool enabled,bool selected=false) {
    const auto* element=window.FindElementById(id);
    if(!element||!element->visible)return;
    const bool hover=element->mouseState!=WindowMouseState_None;
    const int x=window.x+element->x,y=window.y+element->y;
    const render::PngRectangle source{64,192,192,220};
    render::DrawPngImage(L"effects/arcane-ui/astrolabe-parts-v2.png",&source,x,y,element->width,element->height,
        enabled?(selected||hover?0xFFFFE4A0u:0xFFDBC89Au):0xFF6B685Bu,223);
    centered(x,y+(element->height-lineHeight()+3)/2,element->width,label,enabled);
}
std::wstring pointsText(const std::array<int,7>& points) {
    std::wstring result;
    for(int i=0;i<7;++i)if(points[i]) {
        if(!result.empty())result+=L"  ";
        result+=Schools[i];result+=std::to_wstring(points[i]);
    }
    return result.empty()?L"无":result;
}
std::wstring spellNames(const arcane::Snapshot& snapshot,const std::vector<int>& ids) {
    std::wstring value;
    for(const int id:ids) {
        const auto found=std::find_if(snapshot.spells.begin(),snapshot.spells.end(),[&](const auto& spell){return spell.tech==id;});
        if(!value.empty())value+=L"、";
        value+=found==snapshot.spells.end()?std::to_wstring(id):found->name;
    }
    return value.empty()?L"无":value;
}
std::vector<const arcane::Crystal*> offers(const arcane::State& state) {
    std::vector<const arcane::Crystal*> result;
    if(state.snapshot)for(const auto& item:state.snapshot->exchange)if(item.enabled&&item.craftable&&item.school==state.school)result.push_back(&item);
    return result;
}
std::vector<const arcane::Spell*> listedSpells(const arcane::State& state) {
    std::vector<const arcane::Spell*> result;
    if (state.snapshot) for (const auto& spell : state.snapshot->spells)
        if (state.showGuide || spell.available) result.push_back(&spell);
    return result;
}
// 中枢每条链只计一次。遇到闭孔即断路，失效魔晶本身不贡献点数。
std::array<int,7> chainTotal(const arcane::Snapshot& snapshot,int index) {
    std::array<int,7> total{};
    const auto add=[&](int slot) {
        const auto& socket=snapshot.sockets[slot];
        if(socket.status!=2||!socket.crystal||!socket.crystal->enabled||!socket.crystal->durability)return;
        for(int i=0;i<7;++i)total[i]+=socket.crystal->points[i];
    };
    if(snapshot.openMask&1) {
        add(0);
        for(const int slot:snapshot.chains[index]) {
            if(!(snapshot.openMask&(1<<slot)))break;
            add(slot);
        }
    }
    return total;
}
int closestChain(const arcane::Snapshot& snapshot,const arcane::Spell& spell) {
    int best=-1,least=0;
    for(int index=0;index<static_cast<int>(snapshot.chains.size());++index) {
        const auto total=chainTotal(snapshot,index);
        int missing=0;
        for(int i=0;i<7;++i)missing+=std::max(0,spell.required[i]-total[i]);
        if(best<0||missing<least){best=index;least=missing;}
    }
    return best;
}
int hoveredChain(const WindowInstance& window,const arcane::Snapshot& snapshot,const Points& points) {
    const auto* surface=window.FindElementById(ChainSurface);
    if(!surface||!surface->visible||surface->mouseState!=WindowMouseState_Hover)return -1;
    const int x=surface->x+surface->data.mouse->deltaX,y=surface->y+surface->data.mouse->deltaY;
    // 与晶孔点击区及外框让开，斜线按到线段的距离命中，不用外接矩形。
    for(const auto& point:points) {
        const int dx=x-point[0],dy=y-point[1];
        if((std::abs(dx)<=27&&std::abs(dy)<=27)||dx*dx+dy*dy<=30*30)return -1;
    }
    int best=-1;
    double nearest=9.0*9.0;
    for(int line=0;line<static_cast<int>(snapshot.chains.size());++line) {
        int previous=0;
        for(const int slot:snapshot.chains[line]) {
            const auto& a=points[previous];
            const auto& b=points[slot];
            previous=slot;
            const double dx=b[0]-a[0],dy=b[1]-a[1],length2=dx*dx+dy*dy;
            if(length2==0)continue;
            const double t=std::clamp(((x-a[0])*dx+(y-a[1])*dy)/length2,0.0,1.0);
            const double u=x-a[0]-t*dx,v=y-a[1]-t*dy;
            if(u*u+v*v<=nearest){nearest=u*u+v*v;best=line;}
        }
    }
    return best;
}
std::wstring spellHint(const arcane::Spell& spell) {
    auto area=spell.area;
    if(area==L"全场")area=L"全体";
    else if(area==L"地点圆"||area==L"目标圆")
        area=spell.diameter<=3?L"小圆":spell.diameter<=5?L"中圆":L"大圆";
    auto result=spell.name;
    if(!area.empty())result+=L" "+area;
    if(!spell.effect.empty())result+=L" "+spell.effect;
    if(spell.mp>=0)result+=L" "+std::to_wstring(spell.mp)+L"mp";
    if(!spell.available)result+=L" 需求"+pointsText(spell.required);
    return result;
}
std::wstring fragmentAmount(int amount,int width) {
    auto label=std::to_wstring(amount);
    if(render::TextMeasure(label,12)<=width)return label;
    if(amount<10000)return label;
    const int scale=amount>=100000000?100000000:10000;
    const auto unit=scale==100000000?L"亿":L"万";
    const auto integer=std::to_wstring(amount/scale);
    const int tenth=amount/(scale/10)%10;
    if(tenth) {
        label=integer+L"."+std::to_wstring(tenth)+unit;
        if(render::TextMeasure(label,12)<=width)return label;
    }
    return integer+unit;
}
std::wstring fragmentHint(const arcane::Snapshot& snapshot,int school) {
    if(snapshot.error=="INVENTORY_UNCONFIRMED")
        return std::wstring(Schools[school])+L"系碎片　背包数量尚未同步";
    auto result=std::wstring(Schools[school])+L"系碎片　"+std::to_wstring(snapshot.materials[school]);
    if(snapshot.fragmentBalance) {
        const int balance=(*snapshot.fragmentBalance)[school];
        result+=L"\n余额　"+std::to_wstring(balance)+L"\n背包　"+std::to_wstring(snapshot.materials[school]-balance);
    }
    return result;
}
std::size_t rowCount(const arcane::State& state) {
    if(!state.snapshot)return 0;
    if(state.tab==1)return listedSpells(state).size();
    if(state.tab==2)return offers(state).size();
    if(state.tab==3)return 7;
    if(state.tab==4)return arcane::RepairItems(*state.snapshot).size();
    return state.snapshot->bag.size();
}
const arcane::Crystal* selected(const arcane::State& state) {
    if(!state.snapshot)return nullptr;
    if(state.tab==2) {
        const auto rows=offers(state);
        const auto item=std::find_if(rows.begin(),rows.end(),[&](const auto* value){return value->itemTemplate==state.selectedTemplate;});
        return item==rows.end()?nullptr:*item;
    }
    if(state.tab==4) {
        for(const auto& row:arcane::RepairItems(*state.snapshot))if(row.item->id==state.selectedCrystal)return row.item;
        return nullptr;
    }
    const auto& bag=state.snapshot->bag;
    const auto found=std::find_if(bag.begin(),bag.end(),[&](const auto& item){return item.id==state.selectedCrystal;});
    if(state.tab==0&&found!=bag.end())return &*found;
    const auto& socket=state.snapshot->sockets[state.socket];
    return socket.crystal?&*socket.crystal:nullptr;
}
std::wstring socketName(int socket) {return socket==0?std::wstring(L"中枢"):L"晶孔 "+std::to_wstring(socket);}
std::wstring repairLocation(const arcane::RepairTarget& row) {
    if(row.socket>=0)return socketName(row.socket);
    const int index=row.item->slot-8;
    return L"背包 "+std::to_wstring(index/20+1)+L"-"+std::to_wstring(index%20+1);
}
std::wstring socketStatus(const arcane::Snapshot& snapshot,int index) {
    const auto& socket=snapshot.sockets[index];
    if((snapshot.openMask&(1<<index))==0)return L"未开放";
    if(socket.crystal&&!socket.crystal->enabled)return L"暂停使用";
    if(socket.crystal&&!socket.crystal->durability)return L"破损";
    if(socket.crystal&&socket.crystal->itemLevel>snapshot.maxItemLevel)return L"职业不足";
    if(socket.crystal&&socket.crystal->minimumGrade>socket.grade)return L"孔等级不足";
    if(socket.crystal&&socket.status==3) {
        if(snapshot.required[index]>=0&&socket.crystal->school!=snapshot.required[index])return L"限定属性不符";
        if(socket.crystal->exclusiveGroup>0)for(int other=0;other<7;++other) {
            const auto& held=snapshot.sockets[other].crystal;
            if(other!=index&&held&&held->exclusiveGroup==socket.crystal->exclusiveGroup)return L"与「"+held->name+L"」互斥";
        }
    }
    constexpr const wchar_t* names[]{L"未开放",L"空孔",L"生效",L"装配失配",L"未连通",L"模板缺失"};
    return socket.status>=0&&socket.status<6?names[socket.status]:L"状态待确认";
}
std::vector<std::wstring> details(const arcane::State& state) {
    std::vector<std::wstring> result;
    if(!state.snapshot){result.push_back(L"正在同步星盘…");return result;}
    const auto& snapshot=*state.snapshot;
    if(state.tab==1) {
        const auto spell=std::find_if(snapshot.spells.begin(),snapshot.spells.end(),[&](const auto& item){return item.tech==state.selectedSpell;});
        if(spell==snapshot.spells.end()){result.push_back(L"选择魔法查看属性需求");return result;}
        result={spellHint(*spell)};
        return result;
    }
    if(state.tab==4) {
        const auto rows=arcane::RepairItems(snapshot);
        if(rows.empty())return {L"耐久已满的魔晶无需修复。",L"暂停使用的魔晶暂不提供修复。"};
        for(const auto& row:rows)if(row.item->id==state.selectedCrystal) {
            const auto& item=*row.item;
            const bool preview=snapshot.preview && snapshot.preview->kind=="repair" && !state.confirmPayload.empty();
            result.push_back(item.name+L"　"+repairLocation(row));
            result.push_back(arcane::DurabilityText(item));
            result.push_back(std::wstring(preview?L"本次费用  ":L"修复费用  ")+pointsText(preview?snapshot.preview->cost:item.repairCost));
            if(item.school>=0 && item.school<7)result.push_back(std::wstring(L"持有  ")+Schools[item.school]+L"碎片 "+std::to_wstring(snapshot.materials[item.school]));
            result.push_back(L"修复后耐久恢复至 "+std::to_wstring(item.maxDurability)+L"。");
            if(!snapshot.workshopAvailable)result.push_back(L"请重新与导力工房师交谈。");
            return result;
        }
        return {L"选择需要修复的魔晶。",L"背包位置按页码和格数标示。"};
    }
    if(state.tab==3) {
        const auto& socket=snapshot.sockets[state.socket];
        const bool open=(snapshot.openMask&(1<<state.socket))!=0;
        result.push_back(socketName(state.socket)+L"  Lv"+std::to_wstring(socket.grade)+L"  "+socketStatus(snapshot,state.socket));
        if(!open&&std::none_of(socket.openCost.begin(),socket.openCost.end(),[](int value){return value>0;}))
            result.push_back(L"请先开放同链前置晶孔。");
        else result.push_back(open?L"升级费用  "+pointsText(socket.upgradeCost):L"开孔费用  "+pointsText(socket.openCost));
        result.push_back(L"持有碎片  "+pointsText(snapshot.materials));
        result.push_back(L"王宫可升Lv2，大师可升Lv3。同链晶孔依次开放。");
        if(!snapshot.workshopAvailable)result.push_back(L"请重新与导力工房师交谈。");
    } else if(const auto* item=selected(state)) {
        result.push_back(item->name+L"  "+std::to_wstring(item->itemLevel)+L"级魔晶");
        result.push_back(item->description);
        result.push_back(L"属性值  "+pointsText(item->points));
        result.push_back(L"需要Lv"+std::to_wstring(item->minimumGrade)+L"晶孔，职业可装备至"+std::to_wstring(snapshot.maxItemLevel)+L"级。");
        if(state.tab==2)result.push_back(L"制作费用  "+pointsText(item->cost));
        else if(const auto reason=arcane::EquipRestriction(snapshot,*item,state.socket);!reason.empty())result.push_back(reason);
    } else {
        result.push_back(socketName(state.socket)+L"  "+socketStatus(snapshot,state.socket));
        result.push_back(snapshot.required[state.socket]>=0?
            std::wstring(L"限定属性  ")+Schools[snapshot.required[state.socket]]:L"自由孔，可装配任一属性魔晶。");
        result.push_back((snapshot.openMask&(1<<state.socket))==0?
            L"请与法兰城教官旁的导力工房师交谈开孔。":L"选择魔晶查看属性，或从背包拖入孔位。");
    }
    if(snapshot.preview) {
        const auto& preview=*snapshot.preview;
        if(preview.kind=="equip") {
            result.push_back(L"装配后  "+arcane::ModifiersText(preview.modifiers));
            result.push_back(L"新增魔法  "+spellNames(snapshot,preview.unlocks));
            result.push_back(L"失去魔法  "+spellNames(snapshot,preview.loses));
        } else result.push_back(L"本次费用  "+pointsText(preview.cost));
    }
    return result;
}
void invalidatePreview(arcane::State& state) {
    state.confirmPayload.clear();state.detailScroll=0;
    if(state.snapshot)state.snapshot->preview.reset();
}
std::int32_t click(WindowInstance& window,ElementId id,std::int32_t mouse) {
    auto& session=*window.ownerSession;auto& state=session.TacticalProtocol().arcane;
    const auto box=layout(window.width,window.height,state.workshop);
    if(id==ChainSurface)return 0; // 只观察悬停，不截获晶孔点击和拖放。
    if(id>=SocketFirst&&id<SocketFirst+7&&(mouse&(MouseFlag_Dragging|MouseFlag_DragFinish))!=0) {
        const int socket=static_cast<int>(id-SocketFirst);
        session.UiFrame().hoverText=L"将魔晶装入"+socketName(socket);
        if((mouse&MouseFlag_DragFinish)!=0) {
            if(state.workshop)state.feedback=L"请在个人星盘装备魔晶。";
            else if(WindowDrag_ReadKind(session)==2)(void)arcane::DropCrystal(session,socket,WindowDrag_ReadSourceIndex(session));
            else state.feedback=L"请从人物背包拖入魔晶。";
            WindowDrag_Reset(session);state.drag.reset();
        }
        return 1;
    }
    if((mouse&MouseFlag_Hover)!=0) {
        const int wheel=WindowPeekMouseWheelDelta(session);
        if(wheel&&(id==Detail||id==Scroll||(id>=RowFirst&&id<RowFirst+MaximumRows))) {
            if(id==Detail)state.detailScroll=std::clamp(state.detailScroll+(wheel>0?-1:1),0,1024);
            else {
                const int page=std::clamp(state.bagPage+(wheel>0?-1:1),0,
                    static_cast<int>((std::max)(std::size_t{1},rowCount(state))-1)/box.rows);
                if(page!=state.bagPage && state.tab==4){invalidatePreview(state);state.selectedCrystal.clear();}
                if(page!=state.bagPage && state.tab==1)state.selectedSpell=-1;
                state.bagPage=page;
            }
            WindowConsumeMouseWheelDelta(session);
        }
        if(id>=FragmentFirst&&id<FragmentFirst+7&&state.snapshot) {
            session.UiFrame().hoverText=fragmentHint(*state.snapshot,static_cast<int>(id-FragmentFirst));
        } else if(id==SpellTab||id==GuideTab) {
            session.UiFrame().hoverText=id==SpellTab?L"查看当前魔晶组合已解锁的魔法。":L"查看全部魔法及未解锁魔法的属性需求。";
        } else if(id>=RowFirst&&id<RowFirst+MaximumRows&&state.tab==1&&state.snapshot) {
            const auto spells=listedSpells(state);
            const int index=state.bagPage*box.rows+static_cast<int>(id-RowFirst);
            if(index>=0&&index<static_cast<int>(spells.size()))
                session.UiFrame().hoverText=spellHint(*spells[index]);
        } else if(id>=RowFirst&&id<RowFirst+MaximumRows&&state.tab==4&&state.snapshot) {
            const auto rows=arcane::RepairItems(*state.snapshot);
            const int index=state.bagPage*box.rows+static_cast<int>(id-RowFirst);
            if(index>=0&&index<static_cast<int>(rows.size())) {
                const auto& row=rows[index];
                session.UiFrame().hoverText=row.item->name+L"　"+repairLocation(row)+L"\n"+
                    arcane::DurabilityText(*row.item)+L"\n修复费用  "+pointsText(row.item->repairCost);
            }
        } else if(id==Detail) {
            std::wstring all;
            for(const auto& paragraph:details(state)){if(!all.empty())all+=L"\n";all+=paragraph;}
            session.UiFrame().hoverText=std::move(all);
        } else if(id==Modifiers&&state.snapshot)session.UiFrame().hoverText=arcane::ModifiersText(state.snapshot->modifiers);
        else if(id>=SocketFirst&&id<SocketFirst+7&&state.snapshot) {
            const int index=static_cast<int>(id-SocketFirst);const auto& socket=state.snapshot->sockets[index];
            session.UiFrame().hoverText=socketName(index)+L" Lv"+std::to_wstring(socket.grade)+L" · "+socketStatus(*state.snapshot,index);
            if(socket.crystal) {
                session.UiFrame().hoverText+=L"\n"+socket.crystal->name+L"  "+socket.crystal->description;
                if(socket.crystal->enabled && socket.crystal->durability)
                    session.UiFrame().hoverText+=L"\n属性值  "+pointsText(socket.crystal->points);
                if(state.snapshot->durabilityRules)session.UiFrame().hoverText+=L"\n"+arcane::DurabilityText(*socket.crystal);
                if(socket.crystal->enabled&&!socket.crystal->craftable)session.UiFrame().hoverText+=L"　特殊魔晶 · 不可制作";
            }
            if(state.snapshot->required[index]>=0)session.UiFrame().hoverText+=L"\n限定属性 "+std::wstring(Schools[state.snapshot->required[index]]);
        }
    }
    if((mouse&MouseFlag_RDownEvent)!=0&&id>=SocketFirst&&id<SocketFirst+7&&
        !state.workshop&&state.snapshot&&WindowDrag_ReadKind(session)==0) {
        state.socket=static_cast<int>(id-SocketFirst);
        if(state.snapshot->sockets[state.socket].crystal)(void)arcane::Change(session,true);
        return 1;
    }
    if((mouse&MouseFlag_LDownEvent)==0)return 0;
    if(id==Close){state.openRequested=false;state.workshop=false;window.state|=0x8000u;return 1;}
    if(state.workshop&&state.busy)return 1;
    if(state.snapshot&&state.snapshot->activationRules&&!state.snapshot->initialized) {
        if(state.workshop&&id==Confirm)(void)arcane::Activate(session);
        return 1;
    }
    if(id==Confirm){(void)arcane::ConfirmChange(session);return 1;}
    if(id==Equip) {
        if(state.tab==2)(void)arcane::PreviewBuy(session);
        else if(state.tab==4)(void)arcane::PreviewRepair(session);
        else if(state.tab==3&&state.snapshot) {
            if((state.snapshot->openMask&(1<<state.socket))==0)(void)arcane::PreviewUnlock(session);
            else (void)arcane::PreviewUpgrade(session);
        }
        return 1;
    }
    if(id==Remove){if(state.tab==0)(void)arcane::Change(session,true);return 1;}
    if(id>=SocketFirst&&id<SocketFirst+7){
        invalidatePreview(state);state.socket=static_cast<int>(id-SocketFirst);state.selectedCrystal.clear();
        if(state.tab==4&&state.snapshot) {
            const auto rows=arcane::RepairItems(*state.snapshot);
            for(int i=0;i<static_cast<int>(rows.size());++i)if(rows[i].socket==state.socket) {
                state.selectedCrystal=rows[i].item->id;state.bagPage=i/box.rows;break;
            }
        }
    }
    else if(!state.workshop&&(id==SpellTab||id==GuideTab)) {
        if(state.showGuide!=(id==GuideTab)) {
            state.showGuide=id==GuideTab;state.bagPage=0;state.selectedSpell=-1;
        }
    }
    else if(id==BagTab||id==ExchangeTab||id==WorkshopTab||id==RepairTab) {
        if(id==RepairTab&&(!state.workshop||!state.snapshot||!state.snapshot->durabilityRules))return 1;
        invalidatePreview(state);state.tab=id==BagTab?0:id==ExchangeTab?2:id==WorkshopTab?3:4;
        state.bagPage=0;state.selectedCrystal.clear();
    } else if(id==School){invalidatePreview(state);state.school=(state.school+1)%7;state.selectedTemplate=-1;state.bagPage=0;}
    else if(id==Previous||id==Next) {
        const int page=std::clamp(state.bagPage+(id==Next?1:-1),0,
            static_cast<int>((std::max)(std::size_t{1},rowCount(state))-1)/box.rows);
        if(page!=state.bagPage && state.tab==4){invalidatePreview(state);state.selectedCrystal.clear();}
        if(page!=state.bagPage && state.tab==1)state.selectedSpell=-1;
        state.bagPage=page;
    }
    else if(id>=RowFirst&&id<RowFirst+MaximumRows&&state.snapshot) {
        const int index=state.bagPage*box.rows+static_cast<int>(id-RowFirst);
        invalidatePreview(state);
        if(state.tab==0&&index<static_cast<int>(state.snapshot->bag.size())) {
            state.selectedCrystal=state.snapshot->bag[index].id;
            (void)arcane::Change(session,false);
        }
        else if(state.tab==1){const auto rows=listedSpells(state);if(index<static_cast<int>(rows.size()))state.selectedSpell=rows[index]->tech;}
        else if(state.tab==2){const auto rows=offers(state);if(index<static_cast<int>(rows.size()))state.selectedTemplate=rows[index]->itemTemplate;}
        else if(state.tab==3&&index<7)state.socket=index;
        else if(state.tab==4) {
            const auto rows=arcane::RepairItems(*state.snapshot);
            if(index<static_cast<int>(rows.size())) {
                state.selectedCrystal=rows[index].item->id;
                if(rows[index].socket>=0)state.socket=rows[index].socket;
            }
        }
    }
    return 1;
}
void area(WindowInstance& window,ElementId id,int x,int y,int width,int height,bool visible=true) {
    auto* element=window.FindElementById(id);
    if(!element) {
        element=&WindowRuntime_AddElement(window,id);element->type=WindowElementType_MouseArea;
        element->data.mouse=static_cast<WindowMouseData*>(std::calloc(1,sizeof(WindowMouseData)));
        if(!element->data.mouse)throw std::bad_alloc{};
        element->seqNo=id==Scroll?static_cast<int>(RowFirst)+MaximumRows:static_cast<int>(id);element->mouseCallback=click;
    }
    element->x=x;element->y=y;element->width=width;element->height=height;element->visible=visible?1:0;
}
std::int32_t update(WindowInstance& window,std::int32_t) {
    auto& session=*window.ownerSession;auto& state=session.TacticalProtocol().arcane;
    arcane::ObserveTimeout(session);
    if(state.drag&&WindowDrag_ReadKind(session)!=2)state.drag.reset();
    if(!arcane::CanOperate(session)){state.openRequested=false;state.workshop=false;window.state|=0x8000u;return 1;}
    if(state.openRequested&&!state.busy&&arcane::Request(session,true))state.openRequested=false;
    const bool repairTab=state.workshop&&state.snapshot&&state.snapshot->durabilityRules==1;
    if(!state.workshop)state.tab=1;
    else if(state.tab!=2&&state.tab!=3&&!(repairTab&&state.tab==4)){state.tab=3;state.bagPage=0;}
    const auto box=layout(window.width,window.height,state.workshop);
    area(window,Close,box.width-44,6,17,17);
    window.secondaryCount=1;
    window.dragRects40[0].x=24;window.dragRects40[0].y=0;
    window.dragRects40[0].width=box.width-84;window.dragRects40[0].height=27;
    const bool awaiting=state.snapshot&&state.snapshot->activationRules&&!state.snapshot->initialized;
    const int tabWidth=repairTab?(box.rightWidth-12)/3:(box.rightWidth-6)/2;
    area(window,BagTab,0,0,0,0,false);
    area(window,SpellTab,box.right,31,box.spellTabWidth(),22,!state.workshop);
    area(window,GuideTab,box.right+box.spellTabWidth()+4,31,box.spellTabWidth(),22,!state.workshop);
    area(window,ExchangeTab,box.right,88,tabWidth,28,state.workshop);
    area(window,WorkshopTab,box.right+tabWidth+6,88,tabWidth,28,state.workshop);
    area(window,RepairTab,box.right+2*(tabWidth+6),88,tabWidth,28,repairTab);
    area(window,School,box.right,54,box.rightWidth-90,26,state.tab==2);
    area(window,Scroll,box.right,box.listTop,box.rightWidth,box.rows*box.rowHeight);
    for(int row=0;row<MaximumRows;++row)area(window,RowFirst+row,box.right,box.listTop+row*box.rowHeight,
        box.rightWidth,box.rowHeight-1,row<box.rows);
    const int pagerY=state.workshop?box.pager():33;
    area(window,Previous,box.right+box.rightWidth-38,pagerY,18,18);
    area(window,Next,box.right+box.rightWidth-18,pagerY,18,18);
    area(window,Detail,box.right,box.detail(),box.rightWidth,std::max(0,box.buttons()-box.detail()-10),state.workshop);
    area(window,Modifiers,20,32,box.leftWidth,20,!state.workshop);
    const int half=(box.rightWidth-8)/2;
    area(window,Equip,box.right,box.buttons(),half,26,state.tab>=2);
    area(window,Remove,0,0,0,0,false);
    area(window,Confirm,box.right,box.height-45,box.rightWidth,26,state.tab>=2);
    const auto points=positions(state,box);
    area(window,ChainSurface,22,55,box.leftWidth,box.fragmentY(0)-55,
        state.snapshot&&!awaiting&&!state.snapshot->chains.empty());
    for(int i=0;i<7;++i)area(window,SocketFirst+i,points[i][0]-27,points[i][1]-27,54,54);
    for(int i=0;i<7;++i)area(window,FragmentFirst+i,box.fragmentX(i),box.fragmentY(i),box.fragmentWidth(),21,
        state.snapshot&&state.snapshot->crystalRules>=2&&(state.snapshot->initialized||awaiting));
    if(awaiting) {
        for(ElementId id=Equip;id<RowFirst+MaximumRows;++id) {
            if((id==Confirm&&state.workshop)||(id>=FragmentFirst&&id<FragmentFirst+7))continue;
            if(auto* element=window.FindElementById(id))element->visible=0;
        }
    }
    state.bagPage=std::min(state.bagPage,static_cast<int>((std::max)(std::size_t{1},rowCount(state))-1)/box.rows);
    WindowRuntime_UpdateElementOrder(window);
    return 1;
}
void drawDetails(WindowInstance& window,const Layout& box,arcane::State& state) {
    std::vector<std::wstring> lines;
    for(const auto& paragraph:details(state)) {
        const auto wrapped=render::Font::split(paragraph,bodyFont(),box.rightWidth-18);
        lines.insert(lines.end(),wrapped.begin(),wrapped.end());
    }
    const int visible=std::max(1,(box.buttons()-box.detail()-18)/lineHeight());
    state.detailScroll=std::clamp(state.detailScroll,0,std::max(0,static_cast<int>(lines.size())-visible));
    rect(window.x+box.right,window.y+box.detail(),box.rightWidth,box.buttons()-box.detail()-10,0x80302A21u);
    for(int i=0;i<visible&&state.detailScroll+i<static_cast<int>(lines.size());++i)
        text(window.x+box.right+8,window.y+box.detail()+5+i*lineHeight(),lines[state.detailScroll+i],true,window.x+box.width-34);
    if(static_cast<int>(lines.size())>visible) {
        const int height=box.buttons()-box.detail()-22;
        const int thumb=std::max(12,height*visible/static_cast<int>(lines.size()));
        const int offset=(height-thumb)*state.detailScroll/(static_cast<int>(lines.size())-visible);
        rect(window.x+box.right+box.rightWidth-5,window.y+box.detail()+5,2,height,0xFF5E5439u,223);
        rect(window.x+box.right+box.rightWidth-5,window.y+box.detail()+5+offset,2,thumb,0xFFC5AE70u,224);
    }
}
std::int32_t draw(WindowInstance& window, std::int32_t) {
    auto& session = *window.ownerSession;
    auto& state = session.TacticalProtocol().arcane;
    const auto box = layout(window.width, window.height, state.workshop);
    const auto points = positions(state, box);
    const auto* snapshot = state.snapshot ? &*state.snapshot : nullptr;
    const bool ready = snapshot && snapshot->initialized && !state.busy && snapshot->error.empty();
    const wchar_t* background = box.width >= 860 ? L"effects/arcane-ui/astrolabe-wide-v2.png" :
        box.width >= 720 ? L"effects/arcane-ui/astrolabe-medium-v2.png" :
        box.width >= 620 ? L"effects/arcane-ui/astrolabe-compact-v2.png" : L"effects/arcane-ui/astrolabe-narrow-v3.png";
    if (render::DrawPngImage(background, nullptr, window.x, window.y, box.width, box.height, 0xFFFFFFFFu, 220) < 0)
        rect(window.x, window.y, box.width, box.height, 0xF0353225u, 220);
    const int left=window.x+22, right=window.x+box.right, edge=right+box.rightWidth;
    const auto spells=listedSpells(state);
    const auto exchange=offers(state);
    const auto repairs=state.tab==4&&snapshot?arcane::RepairItems(*snapshot):std::vector<arcane::RepairTarget>{};
    const int count=static_cast<int>(state.tab==1?spells.size():state.tab==2?exchange.size():
        state.tab==4?repairs.size():rowCount(state));
    text(left,window.y+9,state.workshop?L"导力工房":L"星 盘",true,right-18,1,12);
    const render::PngRectangle divider{0,4,7,box.height-46};
    render::DrawPngImage(L"effects/arcane-ui/astrolabe-rules.png",&divider,
        right-17,window.y+32,7,box.height-50,0xFFFFFFFFu,222);
    text(left,window.y+36,state.tab==4?L"魔 晶 修 复":state.workshop?L"晶 孔 维 护":L"魔 晶 配 置",true,left+94,1,120);
    if(snapshot) {
        const auto limit=state.workshop?L"晶孔上限 Lv"+std::to_wstring(snapshot->maxSocketGrade):
            L"魔晶上限 Lv"+std::to_wstring(snapshot->maxItemLevel);
        text(right-28-render::TextMeasure(limit,12),window.y+37,limit,true,right-26,12,11);
    }
    rule(left,window.y+54,right-left-27);
    const bool awaiting=snapshot&&snapshot->activationRules&&!snapshot->initialized;
    if(!state.workshop&&!awaiting) {
        const int tab=box.spellTabWidth();
        const auto drawTab=[&](ElementId id,int x,std::wstring_view title,bool active) {
            const auto* element=window.FindElementById(id);
            const bool hover=element&&element->mouseState!=WindowMouseState_None;
            text(x+(tab-render::TextMeasure(title,12))/2,window.y+36,title,true,x+tab,12,active||hover?4:100);
            if(active)rect(x+2,window.y+52,tab-4,2,0xFFE3BD74u,223);
        };
        drawTab(SpellTab,right,tab<50?L"可用":L"可用魔法",!state.showGuide);
        drawTab(GuideTab,right+tab+4,tab<50?L"图鉴":L"魔法图鉴",state.showGuide);
        if(snapshot)centered(right+2*tab+4,window.y+36,box.rightWidth-2*tab-94,std::to_wstring(count));
        rule(right,window.y+54,box.rightWidth);
    }
    const int diameter=std::min(box.leftWidth+6,(box.radius+44)*2);
    render::DrawPngImage(L"effects/arcane-ui/astrolabe-sky-v3.png", nullptr,
        window.x + box.cx - diameter / 2, window.y + box.cy - diameter / 2,
        diameter, diameter, 0xCFFFFFFFu, 221);
    int focusChain=snapshot&&!awaiting&&WindowDrag_ReadKind(session)==0
        ?hoveredChain(window,*snapshot,points):-1;
    if(focusChain>=0) {
        const auto total=chainTotal(*snapshot,focusChain);
        session.UiFrame().hoverText=L"链路 "+std::to_wstring(focusChain+1)+L"　"+
            (std::any_of(total.begin(),total.end(),[](int n){return n>0;})?pointsText(total):L"元素合计 0");
    } else if(snapshot&&!state.workshop) {
        int focus=-1;
        for(int row=0;row<box.rows;++row) {
            const auto* entry=window.FindElementById(RowFirst+row);
            const int index=state.bagPage*box.rows+row;
            if(index>=count)break;
            if(spells[index]->tech==state.selectedSpell)focus=state.selectedSpell;
            if(entry&&entry->mouseState!=WindowMouseState_None) {
                focus=spells[index]->tech;
                break;
            }
        }
        for(const auto* spell:spells)if(spell->tech==focus){focusChain=closestChain(*snapshot,*spell);break;}
    }
    if (snapshot) for (int line=0;line<static_cast<int>(snapshot->chains.size());++line) {
        int previous = 0;
        bool connected = (snapshot->openMask & 1) != 0;
        for (const int socket : snapshot->chains[line]) {
            connected = connected && (snapshot->openMask & (1 << socket)) != 0;
            channel(window.x + points[previous][0], window.y + points[previous][1],
                window.x + points[socket][0], window.y + points[socket][1], connected, line==focusChain);
            previous = socket;
        }
    }
    for (int i = 0; i < 7; ++i) {
        const int x = window.x + points[i][0], y = window.y + points[i][1];
        const auto* socket = snapshot ? &snapshot->sockets[i] : nullptr;
        const auto* item = socket && socket->crystal && (!state.workshop || state.tab==4) ? &*socket->crystal : nullptr;
        const bool open = snapshot && (snapshot->openMask & (1 << i)) != 0;
        const bool chosen=state.tab==4 ? item&&item->id==state.selectedCrystal : state.socket==i;
        int ring = chosen ? 1 : !open ? 2 : socket && socket->status == 2 ? 3 : 0;
        const auto* element = window.FindElementById(SocketFirst + i);
        if (!state.workshop && element && element->mouseState != WindowMouseState_None && state.drag && snapshot && WindowDrag_ReadKind(session) == 2) {
            const auto found = std::find_if(snapshot->exchange.begin(), snapshot->exchange.end(),
                [&](const auto& crystal) { return crystal.itemTemplate == state.drag->itemTemplate; });
            if(found!=snapshot->exchange.end()) {
                const auto* instance=arcane::InventoryCrystal(session,state.drag->slot);
                auto candidate=instance&&instance->itemTemplate==found->itemTemplate?*instance:*found;
                candidate.slot=state.drag->inventorySlot;
                const auto reason=arcane::EquipRestriction(*snapshot,candidate,i);
                ring=reason.empty()?4:5;
                if(!reason.empty())session.UiFrame().hoverText=reason;
            }
        }
        sprite(ring, 1, x - 30, y - 30, 60);
        if (item) {
            const auto color = socket->status == 2 && item->enabled && item->durability ? 0xFFFFFFFFu : 0x88606060u;
            if (render::DrawArcaneCrystalIcon(item->itemTemplate, x - 21, y - 21, 42, 224, color) < 0)
                sprite(item->school, 0, x - 21, y - 21, 42, color, 224);
            if(!item->enabled || !item->durability) {
                rect(x-15,y-8,30,16,0xDE302224u,225);
                text(x-12,y-7,item->enabled?L"破损":L"暂停",true,0,12,7);
            } else if(snapshot->durabilityRules && item->durability<item->maxDurability) {
                const int remaining=std::max(1,32*item->durability/item->maxDurability);
                rect(x-16,y+17,remaining,2,item->durability<=40?0xFFF58568u:0xFFFFCD79u,226);
                rect(x-17,y+16,34,4,0xFF392E23u,225);
            }
        } else if (!open) sprite(7, 0, x - 16, y - 16, 32, 0xFFFFFFFFu, 224);
        if (snapshot && snapshot->required[i] >= 0)
            sprite(snapshot->required[i], 0, x + 15, y - 29, 16, 0xFFFFFFFFu, 225);
        if (socket && !awaiting) {
            // 金色连线会穿过等级字样，使用原文字色板描边，保留底纹。
            const auto level=L"Lv"+std::to_wstring(socket->grade);
            const int start=x-render::TextMeasure(level,12)/2;
            for(const int offset:{-1,1}) {
                text(start+offset,y+32,level,true,0,12,127);
                text(start,y+32+offset,level,true,0,12,127);
            }
            text(start,y+32,level,open);
        }
    }
    if (snapshot && snapshot->crystalRules>=2 && (snapshot->initialized||awaiting)) {
        rule(left,window.y+box.height-74,right-left-27);
        for (int school = 0; school < 7; ++school) {
            const int x=window.x+box.fragmentX(school),y=window.y+box.fragmentY(school);
            const int available=box.fragmentWidth()-20;
            if(render::DrawArcaneFragmentIcon(school,x,y+1,16,224)<0)text(x+2,y+3,Schools[school]);
            const auto amount=snapshot->error=="INVENTORY_UNCONFIRMED"?L"—":fragmentAmount(snapshot->materials[school],available);
            text(x+18,y+3,amount,true,x+18+available);
        }
    }
    if (awaiting) {
        text(right,window.y+36,L"星 盘 激 活",true,edge,1,120);
        rule(right,window.y+54,box.rightWidth);
        const int top=window.y+box.height/2-76;
        centered(right,top,box.rightWidth,L"星盘尚未激活");
        centered(right,top+34,box.rightWidth,state.workshop?L"星盘线路由职业决定。":L"请找法兰城星盘技师免费激活。");
        centered(right,top+56,box.rightWidth,state.workshop?L"转回原职业时恢复原限定孔。":L"技师就在战棋教官身旁。");
        centered(right,top+88,box.rightWidth,L"已有碎片会保留在个人星盘中。");
        if(state.workshop) {
            centered(right,top+110,box.rightWidth,L"初始魔晶需要 "+std::to_wstring(snapshot->starterCount)+L" 个背包空位。");
            button(window,Confirm,state.busy?L"正在同步…":snapshot->workshopAvailable?L"免费激活星盘":L"请重新与技师交谈",
                !state.busy&&snapshot->workshopAvailable&&snapshot->error.empty());
        }
    }
    if (!awaiting && state.workshop) {
        button(window, ExchangeTab, L"制作魔晶", !state.busy, state.tab == 2);
        button(window, WorkshopTab, L"晶孔维护", !state.busy, state.tab == 3);
        button(window, RepairTab, L"魔晶修复", !state.busy, state.tab == 4);
        if(state.tab==4)text(right+3,window.y+62,L"选择已装或背包中的受损魔晶",true,edge);
        button(window, School, std::wstring(L"属性  ") + Schools[state.school] + L"  ›", ready);
    }
    for (int row = 0; !awaiting && snapshot && row < box.rows; ++row) {
        const int index = state.bagPage * box.rows + row;
        if (index >= count) break;
        const int y = window.y + box.listTop + row * box.rowHeight;
        std::wstring label, trailing;
        int school = -1, itemTemplate = -1;
        bool selectedRow = false;
        if (state.tab == 1) {
            label = spells[index]->name;
            school = spells[index]->school;
            const auto* areaRow=window.FindElementById(RowFirst+row);
            selectedRow=state.selectedSpell==spells[index]->tech;
            const bool hovered=areaRow&&areaRow->mouseState!=WindowMouseState_None;
            if(hovered||selectedRow)rect(right,y,box.rightWidth,box.rowHeight-1,
                hovered?0x705C502Fu:0x504F472Cu);
            if(school>=0&&school<7) {
                const render::PngRectangle icon{school*16,0,school*16+16,16};
                render::DrawPngImage(L"effects/arcane-ui/quartz-icons-original.png",&icon,
                    right+2,y+1,16,16,0xFFFFFFFFu,224);
                if(!state.showGuide)text(edge-19,y+3,Schools[school],true,edge,12,11);
            }
            if(state.showGuide)text(edge-41,y+3,spells[index]->available?L"已解锁":L"未解锁",true,edge,12,
                spells[index]->available?11:100);
            text(right+26,y+3,label,true,edge-(state.showGuide?45:25),12,selectedRow||hovered?4:0);
            rule(right,y+box.rowHeight-1,box.rightWidth,true);
            continue;
        } else if (state.tab == 4) {
            const auto& repair=repairs[index];
            const auto& item=*repair.item;
            const bool chosen=item.id==state.selectedCrystal;
            if(chosen)rect(right,y,box.rightWidth,box.rowHeight-1,0x805C502Fu);
            rule(right,y+box.rowHeight-1,box.rightWidth,true);
            render::DrawArcaneCrystalIcon(item.itemTemplate,right+4,y+2,24,224);
            const auto remaining=item.durability ? std::to_wstring(item.durability)+L"/"+std::to_wstring(item.maxDurability) : std::wstring(L"破损");
            text(right+34,y+6,item.name,true,edge-139,12,chosen?4:0);
            text(edge-135,y+6,repairLocation(repair),true,edge-61,12,11);
            text(edge-4-render::TextMeasure(remaining,12),y+6,remaining,true,edge,12,item.durability?0:7);
            continue;
        } else if (state.tab == 3) {
            const auto& socket = snapshot->sockets[index];
            label = socketName(index);
            selectedRow = index == state.socket;
            trailing = (snapshot->openMask & (1 << index)) != 0 ? L"Lv" + std::to_wstring(socket.grade) : L"未开放";
            school = snapshot->required[index];
        } else {
            const auto& item = *exchange[index];
            itemTemplate = item.itemTemplate;
            label = item.name;
            school = item.school;
            trailing = std::to_wstring(item.itemLevel) + L"级";
            selectedRow = item.itemTemplate == state.selectedTemplate;
        }
        if(selectedRow)rect(right,y,box.rightWidth,box.rowHeight-1,0x805C502Fu);
        rule(right,y+box.rowHeight-1,box.rightWidth,true);
        if (school >= 0) {
            const int x = window.x + box.right + 4;
            int result;
            if (itemTemplate >= 0) result = render::DrawArcaneCrystalIcon(itemTemplate, x, y + 2, 24, 224);
            else {
                const render::PngRectangle source{school * 128, 0, school * 128 + 128, 128};
                result = render::DrawPngImage(L"effects/arcane-ui/quartz-items-v3.png", &source,
                    x, y + 2, 24, 24, 0xFFFFFFFFu, 224);
            }
            if (result < 0) sprite(school, 0, x, y + 2, 24);
        }
        text(window.x + box.right + 34, y + 5, label, true,
            window.x + box.width - 98);
        if (!trailing.empty()) text(window.x + box.width - 92, y + 5, trailing, true, window.x + box.width - 27);
    }
    if (!awaiting && snapshot && count == 0) text(window.x + box.right + 12, window.y + box.listTop + 12,
        state.tab==4 ? L"没有需要修复的魔晶" : state.workshop ? L"当前没有可制作的魔晶" :
        state.showGuide ? L"暂无魔法资料" : snapshot->chains.empty() ? L"当前职业没有星盘链路" : L"当前组合尚未解锁魔法", true, window.x + box.width - 30);
    const int pages=std::max(1,(count+box.rows-1)/box.rows);
    const bool canPage=!state.workshop||!state.busy;
    pageArrow(window,Previous,canPage&&state.bagPage>0);
    pageArrow(window,Next,canPage&&state.bagPage+1<pages);
    if(!awaiting)centered(edge-90,window.y+(state.workshop?box.pager():33)+3,48,
        std::to_wstring(state.bagPage+1)+L"/"+std::to_wstring(pages));
    if (!awaiting && state.workshop) {
        drawDetails(window, box, state);
        bool enabled = ready && snapshot->workshopAvailable;
        if (state.tab == 2) enabled = enabled && state.selectedTemplate >= 0;
        else if (state.tab == 4) enabled = enabled && !state.inventoryDirty && selected(state);
        else if (enabled) {
            const auto& socket = snapshot->sockets[state.socket];
            enabled = (snapshot->openMask & (1 << state.socket)) == 0 ? state.socket > 0 &&
                std::any_of(socket.openCost.begin(), socket.openCost.end(), [](int amount) { return amount > 0; }) :
                socket.grade < snapshot->maxSocketGrade;
        }
        button(window, Equip, state.tab == 2 ? L"预览制作" : state.tab==4 ? L"预览修复" :
            snapshot && (snapshot->openMask & (1 << state.socket)) == 0 ? L"预览开孔" : L"预览升级", enabled);
        button(window, Confirm, state.tab==4?L"确认修复":L"确认本次操作",
            ready && snapshot->workshopAvailable && !state.confirmPayload.empty() && (state.tab!=4 || enabled));
    }
    const auto* close = window.FindElementById(Close);
    const wchar_t* closePath = close && close->mouseState == WindowMouseState_Press ? L"effects/arcane-ui/close-pressed.png" :
        close && close->mouseState == WindowMouseState_Hover ? L"effects/arcane-ui/close-hover.png" : L"effects/arcane-ui/close.png";
    render::DrawPngImage(closePath, nullptr, window.x + box.width - 44, window.y + 6, 17, 17, 0xFFFFFFFFu, 225);
    render::ClearTextQueueTail_456D50(3);
    return 1;
}
}
WindowPrototype gWindowPrototypeArcane{4,4,0,0,860,600,0x80000080u,0,nullptr,&update,&draw,&WindowRuntime_ReleaseDefault};
} // namespace cg::ui::detail
namespace cg::ui {
void WindowArcane_ArrangeWithInventory(session::ClientSession& session) {
    auto* window = detail::WindowRuntime_States(session)[WindowId_Arcane].window;
    auto* inventory = detail::WindowRuntime_States(session)[WindowId_Inventory].window;
    if (!window || !inventory || session.TacticalProtocol().arcane.workshop ||
        (window->state & 0x8000u) || (inventory->state & 0x8000u)) return;
    const int width = render::GetRendererLogicalWidth(), height = render::GetRendererLogicalHeight();
    const int available = width - 514;
    window->width = available >= 860 && height >= 624 ? 860 :
        available >= 720 && height >= 544 ? 720 : available >= 620 ? 620 : 520;
    window->height = window->width == 860 ? 600 : window->width == 720 ? 520 : 456;
    window->x = 12;
    window->y = std::max(0, (height - window->height) / 2);
    if (width >= window->width + 490) {
        inventory->x = window->width + 224;
        inventory->y = std::max(0, (height - inventory->height) / 2);
    }
}
void WindowArcane_Open(session::ClientSession& session,bool workshop) {
    if(!arcane::CanOperate(session))return;
    auto& state=session.TacticalProtocol().arcane;
    auto* window=detail::WindowRuntime_States(session)[WindowId_Arcane].window;
    if(window&&!workshop&&!state.workshop){state.workshop=false;window->state|=0x8000u;return;}
    if(!window)window=WindowRuntime_Open(session,WindowId_Arcane);
    if(!window)return;
    window->state&=~std::uint32_t{0x8000u};
    const int width=render::GetRendererLogicalWidth(),height=render::GetRendererLogicalHeight();
    window->width=width>=884&&height>=624?860:width>=744&&height>=544?720:620;
    window->height=window->width==860?600:window->width==720?520:456;
    window->x=std::max(0,(width-window->width)/2);window->y=std::max(0,(height-window->height)/2);
    window->category=workshop?2:4;
    state.workshop=workshop;state.tab=workshop?3:1;state.bagPage=0;state.detailScroll=0;
    state.showGuide=false;state.selectedSpell=-1;
    state.selectedCrystal.clear();
    state.confirmPayload.clear();
    if(state.snapshot) {
        state.snapshot->preview.reset();
        if(workshop) {
            state.socket=0;
            for(const auto& chain:state.snapshot->chains) {
                for(const int slot:chain) {
                    const auto& cost=state.snapshot->sockets[slot].openCost;
                    if((state.snapshot->openMask&(1<<slot))==0&&std::any_of(cost.begin(),cost.end(),[](int amount){return amount>0;})) {
                        state.socket=slot;break;
                    }
                }
                if(state.socket!=0)break;
            }
        }
    }
    WindowArcane_ArrangeWithInventory(session);
    state.openRequested=!workshop;
    if(!workshop&&arcane::Request(session,true))state.openRequested=false;
    detail::update(*window,-1);
}
} // namespace cg::ui

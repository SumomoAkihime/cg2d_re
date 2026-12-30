#include "../WindowRuntimeInternal.hpp"
#include "../WindowComponents.hpp"
#include "../NativeMenuSkin.hpp"
#include "../ArcaneDialSkin.hpp"
#include "../ArcaneButtonSkin.hpp"
#include "../TacticalSkillDescriptions.hpp"
#include "cg/tactical/ArcaneEquipment.hpp"
#include "cg/tactical/ArcaneVariants.hpp"
#include "cg/render/Canvas.hpp"
#include "cg/render/Font.hpp"
#include "cg/render/GraphicPendingQueue.hpp"
#include "cg/render/Palette.hpp"
#include "cg/render/PngImage.hpp"
#include <yaml-cpp/yaml.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>
#include <optional>

namespace cg::ui::detail {
namespace {
constexpr ElementId Close=1,WorkshopClose=3,Remove=4,Confirm=5,Previous=6,Next=7;
constexpr ElementId BagTab=8,SpellTab=9,ExchangeTab=10,School=11,Modifiers=13,Detail=14,WorkshopTab=15,Scroll=16,RepairTab=17;
constexpr ElementId GuideTab=18,ChainSurface=19,SocketFirst=20,GuideSchool=27,GuideStatus=28,FragmentFirst=30,RowFirst=40;
constexpr int MaximumRows=26;
constexpr int TabY=39, TabHeight=20, TabGap=4;
constexpr int WorkshopListTop=90, WorkshopButtonGap=8;
constexpr int WorkshopHeaderTop=TabY+TabHeight+6;
constexpr int WorkshopValueInset=8, RepairLocationInset=110;
constexpr int RepairDurabilityInset=54; // 200/200 加右侧留白。
constexpr int PersonalSpellListWidth=200, PersonalListGap=3;
constexpr int GuideFilterY=TabY+TabHeight+PersonalListGap;
constexpr int PagerArrowSize=18, PersonalPagerNumberWidth=36, PersonalPagerGap=4;
constexpr int SpellNameInset=26, SpellStatusInset=49, PersonalColumnInsets=78;
constexpr int CompactViewportWidth=640, CompactWindowHeight=438;
// 大窗口仍按游戏逻辑像素排版，不放大已渲染的窗口或文字。
constexpr int HdWidth=888, HdHeight=648, HdListWidth=300, HdPlateSize=464, HdPlateTop=64;
constexpr bool useHdLayout(int width,int height) {return width>=1280&&height>=960;}
constexpr int SpellIconCell=16, SpellIconSize=13; // 图集每格右、下各有 3 px 透明留白。
constexpr int PersonalSpellDetailHeight=70;
constexpr int NativeSpellDescriptionLineHeight=12;
constexpr int FragmentLabelInset=89, FragmentRowHeight=21, FragmentRowPitch=24;
constexpr int FragmentGap=4, FragmentValueInset=8, FragmentIconSpace=19;
constexpr int NativeItemCountFont=1, NativeItemCountHeight=15, NativeItemDigitWidth=8;
constexpr int CenterSocketDiameter=64, OuterSocketDiameter=53;
constexpr std::uint32_t PersonalLightFill=0xFFF0E1C4u;
constexpr std::uint32_t PersonalShadeFill=0xFFE8D5B3u;
constexpr std::uint32_t PersonalGridBorder=0xFFC0A778u;
constexpr std::uint32_t SpellListBorder=0xFF9A7E50u;
constexpr std::uint32_t SpellRowDivider=0xFFAD936Au;
constexpr std::uint32_t SpellRowHoverFill=0xFFE3C99Cu;
constexpr std::uint32_t GuideUnlockedFill=0xFFCFDDBFu;
constexpr std::uint32_t GuideUnlockedHoverFill=0xFFC3D4ADu;
constexpr std::uint32_t SpellRowSelectedFill=0xFFD1A96Du;
constexpr std::uint32_t SpellRowSelectedHoverFill=0xFFD9B680u;
constexpr std::uint32_t SpellRowSelectedFrame=254; // 背包选中格的青色调色板索引。
constexpr int NoTextShadow=nativeMenuSkin::NoTextShadow;
constexpr int PersonalTextColor=nativeMenuSkin::PanelTitleInk, PersonalRowTextColor=nativeMenuSkin::PanelBodyInk;
constexpr int PersonalMutedTextColor=NoTextShadow|124;
constexpr int PersonalUnlockedTextColor=NoTextShadow|19;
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
    int listTop=WorkshopListTop;
    int socketSize,plateSize;
    int rowHeight=23;
    bool hd() const {return width==HdWidth;}
    int font() const {return hd()?nativeMenuSkin::PanelBodyFont:nativeMenuSkin::PanelCompactFont;}
    int fontHeight() const {return hd()?16:12;}
    int tabHeight() const {return hd()?28:TabHeight;}
    int tabWidth() const {return (rightWidth-TabGap)/2;}
    int filterY() const {return hd()?TabY+tabHeight()+6:GuideFilterY;}
    int headerY() const {return hd()?filterY():WorkshopHeaderTop;}
    int nameInset() const {return hd()?40:SpellNameInset;}
    int repairLocationInset() const {return hd()?146:RepairLocationInset;}
    int fragmentLabelY() const {return height-(hd()?106:FragmentLabelInset);}
    int fragmentHeight() const {return hd()?30:FragmentRowHeight;}
    int socketVisualSize(int index) const {
        if(hd())return index==0?arcaneDialSkin::HdCoreDiameter:arcaneDialSkin::HdOuterDiameter;
        return index==0?socketSize:(socketSize*OuterSocketDiameter+CenterSocketDiameter/2)/CenterSocketDiameter;
    }
    int buttons() const {return height-tabHeight()-20;}
    int pager(bool workshop) const {return workshop?buttons()-(hd()?32:26):height-(hd()?37:30);}
    // 只微调个人星盘的箭头和页码，保留总数文字及说明区的原位置。
    int pagerControlsY(bool workshop) const {return pager(workshop)-(workshop?0:1);}
    int pageTextWidth() const {return hd()?48:PersonalPagerNumberWidth;} // 16px 字号完整显示 10/10。
    int pagerWidth() const {return 2*(PagerArrowSize+PersonalPagerGap)+pageTextWidth();}
    int pagerLeft() const {return right+(rightWidth-pagerWidth())/2;}
    int detailTop(bool workshop) const {
        if(hd())return listTop+rows*rowHeight+8;
        return workshop?listTop+rows*rowHeight+6:pager(false)-PersonalSpellDetailHeight-5;
    }
    int detailHeight(bool workshop) const {
        return pager(workshop)-5-detailTop(workshop);
    }
    int fragmentWidth() const {return (leftWidth-FragmentGap)/4;}
    int fragmentX(int school) const {
        return 22+school%4*fragmentWidth()+(school>=4?fragmentWidth()/2:0);
    }
    int fragmentY(int school) const {
        if(hd())return height-82+school/4*34;
        return height-66+school/4*FragmentRowPitch;
    }
};
int arcaneWindowWidth(int standardWidth,int viewportWidth) {
    const int leftWidth=(standardWidth-60)/2+(standardWidth>=620?20:12);
    const int minimum=leftWidth+PersonalColumnInsets+PersonalSpellListWidth;
    return std::min(minimum+70,std::max(minimum,viewportWidth-24));
}
Layout layout(int width,int height,const arcane::State& state) {
    // 个人星盘与工房的盘面、孔位和碎片格共用同一套尺寸。
    constexpr int plateLeft=22,platePadding=7;
    if(width==HdWidth) {
        constexpr int leftWidth=HdWidth-PersonalColumnInsets-HdListWidth;
        constexpr int socketSize=arcaneDialSkin::HdCoreDiameter;
        Layout box{width,height,leftWidth,leftWidth+46,HdListWidth,plateLeft+leftWidth/2,
            0,(HdPlateSize-socketSize)/2,0,0,socketSize,HdPlateSize,30};
        box.cy=(HdPlateTop+box.fragmentLabelY())/2;
        box.listTop=box.filterY()+((state.workshop||state.showGuide)?box.tabHeight()+6:0);
        // 说明区至少留出个人五行或工房八行文字，余量并入说明区。
        const int reserve=state.workshop?170:108;
        box.rows=std::clamp((box.pager(state.workshop)-reserve-box.listTop)/box.rowHeight,7,MaximumRows);
        return box;
    }
    constexpr int plateTop=55;
    const int leftWidth=width-PersonalColumnInsets-PersonalSpellListWidth;
    const int plateHeight=height-FragmentLabelInset-plateTop;
    const int plateSize=std::min({leftWidth,plateHeight-2*platePadding,height>=500?350:280})/2*2;
    const int socketSize=std::clamp((plateSize-28)/3,40,CenterSocketDiameter);
    Layout box{width,height,leftWidth,leftWidth+46,PersonalSpellListWidth,plateLeft+leftWidth/2,
        plateTop+plateHeight/2,(plateSize-socketSize)/2,0,WorkshopListTop,socketSize,plateSize};
    if(state.workshop) {
        box.rows=std::clamp(7+(height-CompactWindowHeight)/box.rowHeight,7,MaximumRows);
    } else {
        box.listTop=GuideFilterY+(state.showGuide?TabHeight+PersonalListGap:0);
        box.rows=std::min(MaximumRows,(box.detailTop(false)-PersonalListGap-box.listTop)/box.rowHeight);
    }
    return box;
}
void placeArcaneVertical(WindowInstance& window,int viewportHeight,int standardWidth) {
    window.height=window.width==HdWidth?HdHeight:standardWidth==860?582:standardWidth==720?508:CompactWindowHeight;
    window.y=std::max(0,(viewportHeight-window.height)/2);
}
Points positions(const arcane::State& state,const Layout& box) {
    const auto& config=layouts();
    const auto found=config.profiles.find(state.snapshot?state.snapshot->profile:"");
    const auto& original=found==config.profiles.end()?config.defaults:found->second;
    Points points{};
    if(original==DefaultPoints) {
        // 上下两点共用一条轴，左右四孔共用同一组偏移。
        const int dx=static_cast<int>(std::lround(box.radius*std::sqrt(3.0)/2));
        const int dy=(box.radius+1)/2;
        points={{{box.cx,box.cy},{box.cx,box.cy-box.radius},
            {box.cx+dx,box.cy-dy},{box.cx+dx,box.cy+dy},{box.cx,box.cy+box.radius},
            {box.cx-dx,box.cy+dy},{box.cx-dx,box.cy-dy}}};
    } else {
        for(int i=0;i<7;++i)points[i]={box.cx+(original[i][0]-208)*box.radius/121,
            box.cy+(original[i][1]-280)*box.radius/121};
    }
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
static_assert(PersonalSpellListWidth-SpellNameInset-SpellStatusInset>=10*12);
static_assert(HdListWidth-40-68>=10*16);
static_assert((280-FragmentGap)/4-FragmentIconSpace-FragmentValueInset>=5*NativeItemDigitWidth);
void rect(int x,int y,int w,int h,std::uint32_t color,std::uint8_t layer=222) {
    render::DrawRectangle(static_cast<std::int16_t>(x),static_cast<std::int16_t>(y),
        static_cast<std::int16_t>(w),static_cast<std::int16_t>(h),layer,color);
}
void rowOutline(int x,int y,int width,int height,std::uint8_t paletteIndex) {
    const auto color=0xFF000000u|render::gPaletteAutoMap[paletteIndex];
    rect(x+1,y,width-2,1,color,223);
    rect(x+1,y+height-1,width-2,1,color,223);
    rect(x,y+1,1,height-2,color,223);
    rect(x+width-1,y+1,1,height-2,color,223);
}
void drawListRow(const WindowInstance& window,const Layout& box,int row,bool selected,bool unlocked=false) {
    const auto* areaRow=window.FindElementById(RowFirst+row);
    const bool hovered=areaRow&&areaRow->mouseState!=WindowMouseState_None;
    const int x=window.x+box.right,y=window.y+box.listTop+row*box.rowHeight;
    const auto idle=unlocked?GuideUnlockedFill:(row%2?PersonalShadeFill:0xFFEBD9B9u);
    const auto hoverFill=unlocked?GuideUnlockedHoverFill:SpellRowHoverFill;
    const auto fill=selected?(hovered?SpellRowSelectedHoverFill:SpellRowSelectedFill):
        hovered?hoverFill:idle;
    // 列表均复用背包的调色板，先入队的 1 px 描边覆盖同层底色。
    if(selected||hovered) {
        const auto frame=selected?SpellRowSelectedFrame:window.ownerSession->UiFrame().hoverFramePaletteIndex;
        rowOutline(x+1,y+1,box.rightWidth-2,box.rowHeight-2,static_cast<std::uint8_t>(frame));
    }
    if(row>0)rect(x+1,y,box.rightWidth-2,1,SpellRowDivider,223);
    rect(x+1,y+1,box.rightWidth-2,box.rowHeight-1,fill,223);
    if(selected) {
        rect(x+2,y+3,1,box.rowHeight-6,0xFF32776Fu,224);
        rect(x+3,y+3,1,box.rowHeight-6,0xFFB9D3B8u,224);
    }
}
void text(int x,int y,std::wstring_view value,bool enabled=true,std::optional<int> right=std::nullopt,int font=-1,int color=0) {
    if(font<0)font=nativeMenuSkin::PanelCompactFont;
    const int viewportWidth=render::GetRendererLogicalWidth();
    const std::array<std::int32_t,4> clip{std::max(0,x),std::max(0,y),
        std::min(viewportWidth,right.value_or(viewportWidth)),std::min(y+32,render::GetRendererLogicalHeight())};
    if(clip[0]>=clip[2]||clip[1]>=clip[3])return;
    render::DrawText2_456670(static_cast<std::int16_t>(x),static_cast<std::int16_t>(y),3,
        static_cast<std::int8_t>(font),static_cast<std::int8_t>(enabled?color:7),value,0,&clip);
}
void centered(int font,int x,int y,int width,std::wstring_view value,bool enabled=true,int color=0) {
    text(x+std::max(0,(width-render::TextMeasure(value,font))/2),y,value,enabled,x+width,font,color);
}
// 取自人物状态页的实线、点线和原版窗口拆分包的竖向分割线，均按原像素裁切。
void rule(int x,int y,int width,bool dotted=false,std::uint32_t color=0xFFE8DCB2u) {
    const int top=dotted?0:2;
    for(int offset=0;offset<width;offset+=432) {
        const int span=std::min(width-offset,432);
        const render::PngRectangle source{0,top,span,top+1};
        render::DrawPngImage(L"effects/arcane-ui/astrolabe-rules.png",&source,x+offset,y,span,1,
            dotted?0x997F7459u:color,222);
    }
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
    constexpr render::PngImageStyle smooth{};
    render::DrawPngImage(L"effects/arcane-ui/astrolabe-parts-v2.png",&source,x,y,size,size,color,layer,nullptr,&smooth);
}
void schoolIcon(const Layout& box,int school,int x,int y,std::uint32_t color,bool workshop=false) {
    if(box.hd()) {
        constexpr int size=24;
        const render::PngRectangle cell{school*size,0,(school+1)*size,size};
        if(render::DrawPngImage(L"effects/arcane-ui/quartz-items-hd.png",&cell,
            x+8,y+(box.rowHeight-size)/2,size,size,color,224)>=0)return;
    }
    const int sx=school*SpellIconCell;
    const render::PngRectangle icon{sx,0,sx+SpellIconSize,SpellIconSize};
    render::DrawPngImage(L"effects/arcane-ui/quartz-icons-original.png",&icon,
        x+(workshop?7:4),y+(box.rowHeight-SpellIconSize+(workshop?0:1))/2,SpellIconSize,SpellIconSize,color,224);
}
constexpr std::uint32_t ChannelLockedBlue=0xFF527EADu;
constexpr std::uint32_t ChannelOpenBlue=0xFF255D91u;
constexpr std::uint32_t ChannelFocusBlue=0xFF187DC8u;
constexpr std::uint32_t ChannelSocketHighlight=0xFF75C1EFu;

struct ChannelSegment {float x,y,dx,dy,first,last;};

std::optional<ChannelSegment> channelSegment(const Points& points,const Layout& box,int from,int to)
{
    const float x=static_cast<float>(points[from][0]),y=static_cast<float>(points[from][1]);
    const float dx=points[to][0]-x,dy=points[to][1]-y;
    const float length=std::hypot(dx,dy);
    const float start=box.socketVisualSize(from)*0.5f-2.0f;
    const float stop=length-box.socketVisualSize(to)*0.5f+2.0f;
    if(stop<=start||length==0)return std::nullopt;
    return ChannelSegment{x,y,dx/length,dy/length,start,stop};
}

void appendChannel(std::vector<render::CanvasShape>& shapes,const Points& points,const Layout& box,
    int from,int to,bool connected,bool focused)
{
    const auto segment=channelSegment(points,box,from,to);
    if(!segment)return;
    const auto [x,y,dx,dy,start,stop]=*segment;
    const float visible=stop-start;

    render::CanvasShape stroke;
    stroke.type=render::CanvasShapeType::Line;
    stroke.thickness=focused?3:2;
    stroke.color=focused?ChannelFocusBlue:connected?ChannelOpenBlue:ChannelLockedBlue;
    const auto append=[&](float first,float last) {
        stroke.x1=x+dx*first;
        stroke.y1=y+dy*first;
        stroke.x2=x+dx*last;
        stroke.y2=y+dy*last;
        shapes.push_back(stroke);
    };
    if(connected) {
        append(start,stop);
        return;
    }
    // 只在孔框之间排虚线，缩小窗口时也保留可见的断点。
    constexpr float gap=3.0f,targetDash=5.0f;
    const int dashCount=std::max(1,static_cast<int>((visible+gap)/(targetDash+gap)));
    const float dashLength=(visible-(dashCount-1)*gap)/dashCount;
    for(int dash=0;dash<dashCount;++dash) {
        const float first=start+dash*(dashLength+gap);
        append(first,first+dashLength);
    }
}
void button(WindowInstance& window,ElementId id,std::wstring_view label,bool enabled,bool selected=false,
            std::wstring_view filterValue={}) {
    const auto* element=window.FindElementById(id);
    if(!element||!element->visible)return;
    const bool hover=element->mouseState==WindowMouseState_Hover;
    const bool pressed=element->mouseState==WindowMouseState_Press;
    const int x=window.x+element->x,y=window.y+element->y;
    if(filterValue.empty())
        arcaneButtonSkin::DrawTextButton(x,y,element->width,element->height,label,hover,selected,pressed,enabled);
    else
        arcaneButtonSkin::DrawFilterButton(x,y,element->width,element->height,label,filterValue,hover,pressed,enabled);
}
void schoolFilterButton(WindowInstance& window,ElementId id,int school,bool enabled=true) {
    button(window,id,L"属性",enabled,false,school<0?L"全部":Schools[school]);
}
std::int8_t nextSchoolFilter(int school,int step) {
    constexpr int count=static_cast<int>(std::size(Schools))+1;
    return static_cast<std::int8_t>((school+1+step+count)%count-1);
}
bool canFilterCrafts(const arcane::State& state) {
    return state.workshop&&state.tab==2&&(!state.busy||state.waitingPreview)&&
        state.snapshot&&state.snapshot->initialized&&state.snapshot->error.empty();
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
    if(state.snapshot)for(const auto& item:state.snapshot->exchange)
        if(item.matchesCraftFilter(state.school))result.push_back(&item);
    return result;
}
using UnlockStatus=arcane::SpellGuideFilter::Status;
constexpr const wchar_t* GuideStatusNames[]{L"全部",L"已解锁",L"未解锁"};
bool spellVisible(const arcane::State& state,const arcane::Spell& spell) {
    if(!state.showGuide)return spell.available;
    const auto& filter=state.guideFilter;
    if(filter.school>=0&&spell.school!=filter.school)return false;
    return filter.status==UnlockStatus::All||spell.available==(filter.status==UnlockStatus::Unlocked);
}
std::vector<const arcane::Spell*> listedSpells(const arcane::State& state) {
    std::vector<const arcane::Spell*> result;
    if (state.snapshot) for (const auto& spell : state.snapshot->spells)
        if (spellVisible(state,spell)) result.push_back(&spell);
    return result;
}
void resetSpellPage(arcane::State& state) {
    state.bagPage=0;
    state.selectedSpell=-1;
    state.detailScroll=0;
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
int hoveredChain(const WindowInstance& window,const arcane::Snapshot& snapshot,const Points& points,const Layout& box) {
    const auto* surface=window.FindElementById(ChainSurface);
    if(!surface||!surface->visible||surface->mouseState!=WindowMouseState_Hover)return -1;
    const int x=surface->x+surface->data.mouse->deltaX,y=surface->y+surface->data.mouse->deltaY;
    // 与晶孔点击区及外框让开，斜线按到线段的距离命中，不用外接矩形。
    for(std::size_t i=0;i<points.size();++i) {
        const auto& point=points[i];
        const int radius=box.socketVisualSize(static_cast<int>(i))/2, hitRadius=radius-3;
        const int dx=x-point[0],dy=y-point[1];
        if((std::abs(dx)<=hitRadius&&std::abs(dy)<=hitRadius)||dx*dx+dy*dy<=radius*radius)return -1;
    }
    int best=-1;
    double nearest=9.0*9.0;
    for(int line=0;line<static_cast<int>(snapshot.chains.size());++line) {
        int previous=0;
        for(const int slot:snapshot.chains[line]) {
            const auto segment=channelSegment(points,box,previous,slot);
            previous=slot;
            if(!segment)continue;
            const auto [sx,sy,dx,dy,start,stop]=*segment;
            const float t=std::clamp((x-sx)*dx+(y-sy)*dy,start,stop);
            const float u=x-sx-t*dx,v=y-sy-t*dy;
            if(u*u+v*v<=nearest){nearest=u*u+v*v;best=line;}
        }
    }
    return best;
}
const arcane::Crystal* catalogItem(const arcane::Snapshot& snapshot,int id) {
    const auto found=std::find_if(snapshot.exchange.begin(),snapshot.exchange.end(),
        [id](const auto& item){return item.itemTemplate==id;});
    return found==snapshot.exchange.end()?nullptr:&*found;
}
std::wstring variantDrop(const arcane::Snapshot& snapshot,const arcane::VariantSource& source) {
    auto text=std::wstring(source.quest);
    if(!source.chance)return text+L"随机掉落";
    text+=L" · ";
    text+=source.chance;
    if(source.unlockBit) {
        text+=L"\n";
        if(snapshot.variantUnlocks>=0&&(snapshot.variantUnlocks&source.unlockBit))
            text+=L"已领取原版，可掉落和装备";
        else {
            if(snapshot.variantUnlocks>=0)text+=L"未解锁 · ";
            text+=arcane::VariantRequirement(source.unlockBit);
        }
    }
    return text;
}
std::wstring variantHint(const arcane::Snapshot& snapshot,const arcane::Crystal& crystal) {
    const auto* variant=arcane::FindQuestVariant(crystal.itemTemplate);
    if(!variant||crystal.craftable||!crystal.enabled)return {};
    auto hint=std::wstring(L"变异 · ")+variantDrop(snapshot,*variant)+L"\n可重复获得";
    if(const auto* base=catalogItem(snapshot,variant->prototype))
        hint+=L"，与"+base->name+L"同系互斥";
    return hint;
}
std::wstring spellHint(const arcane::Spell& spell,const arcane::Snapshot* guide=nullptr) {
    auto area=spell.area;
    if(area==L"全场")area=L"全体";
    else if(area==L"地点圆"||area==L"目标圆")
        area=spell.diameter<=5?L"小圆":spell.diameter<=7?L"中圆":L"大圆";
    auto result=spell.name;
    if(!area.empty())result+=L" "+area;
    if(spell.mp>=0)result+=L"  "+std::to_wstring(spell.mp)+L" MP";
    const auto description=LocalTacticalSkillDescription(spell.tech,spell.name);
    if(!description.empty()){result+=L"\n";result.append(description);}
    else if(!spell.effect.empty())result+=L"\n"+spell.effect;
    if(!spell.available)result+=L"\n需求 "+pointsText(spell.required);
    if(!guide||guide->catalog<11)return result;
    // 图鉴只显示当前下发目录中仍满足点数、可用且不互斥的示例，不改写服务端解锁状态。
    for(const auto& source:arcane::QuestVariants) {
        const bool single=(source.itemTemplate==20213302&&spell.tech==96009)||
                          (source.itemTemplate==20213303&&spell.tech==96024);
        if(!single&&source.spell!=spell.tech&&source.alternateSpell!=spell.tech)continue;
        const auto* variant=catalogItem(*guide,source.itemTemplate);
        if(!variant||!variant->enabled||variant->craftable)continue;
        auto points=variant->points;
        auto recipe=variant->name;
        int previousGroup=0;
        const auto append=[&](int id){
            const auto* item=catalogItem(*guide,id);
            if(!item||!item->enabled||(item->exclusiveGroup>0&&
                (item->exclusiveGroup==previousGroup||item->exclusiveGroup==variant->exclusiveGroup)))return false;
            for(std::size_t i=0;i<points.size();++i)points[i]+=item->points[i];
            previousGroup=item->exclusiveGroup;
            recipe+=L" + "+item->name;
            return true;
        };
        if(!single&&(!append(source.companion)||(source.second&&!append(source.second))))continue;
        bool qualifies=true;
        for(std::size_t i=0;i<points.size();++i)if(points[i]<spell.required[i])qualifies=false;
        if(!qualifies)continue;
        result+=L"\n同链示例  "+recipe+L"\n"+variant->name+L" · "+variantDrop(*guide,source);
    }
    return result;
}
std::wstring fragmentAmount(int amount,int width,int font) {
    auto label=std::to_wstring(amount);
    if(render::TextMeasure(label,font)<=width)return label;
    if(amount<10000)return label;
    const int scale=amount>=100000000?100000000:10000;
    const auto unit=scale==100000000?L"亿":L"万";
    const auto integer=std::to_wstring(amount/scale);
    const int tenth=amount/(scale/10)%10;
    if(tenth) {
        label=integer+L"."+std::to_wstring(tenth)+unit;
        if(render::TextMeasure(label,font)<=width)return label;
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
    if(state.tab==1)return std::count_if(state.snapshot->spells.begin(),state.snapshot->spells.end(),
        [&](const auto& spell){return spellVisible(state,spell);});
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
std::wstring socketMpText(const arcane::Snapshot& snapshot,int index) {
    if(!snapshot.mpCapacity)return {};
    const auto& mp=*snapshot.mpCapacity;
    if(mp.native)return L"沿用职业原有 MP 计算，晶孔不增加 MP。";
    const auto slot=static_cast<std::size_t>(index);
    std::wstring label=index==0?L"中枢":L"外孔";
    for(const auto& chain:snapshot.chains) {
        const auto found=std::find(chain.begin(),chain.end(),index);
        if(found!=chain.end()){label=L"链上第"+std::to_wstring(found-chain.begin()+1)+L"孔";break;}
    }
    label+=L"  基础 MP +"+std::to_wstring(mp.parts[slot]);
    const bool open=(snapshot.openMask&(1<<index))!=0;
    if(mp.gains[slot]>0 && (!open || snapshot.sockets[slot].grade<snapshot.maxSocketGrade)) {
        label+=open?L"  升级 +":L"  开孔 +";
        label+=std::to_wstring(mp.gains[slot]);
    }
    return label;
}
std::wstring socketName(int socket) {return socket==0?std::wstring(L"中枢"):L"晶孔 "+std::to_wstring(socket);}
std::wstring_view workshopAction(const arcane::State& state) {
    if(state.tab==2)return L"制作";
    if(state.tab==4)return L"修复";
    return state.snapshot&&(state.snapshot->openMask&(1<<state.socket))?L"升级":L"开孔";
}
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
    if(socket.crystal&&arcane::VariantLocked(socket.crystal->itemTemplate,snapshot.variantUnlocks))return L"原版未领取";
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
std::wstring workshopPoints(std::wstring label,const std::array<int,7>& points,int width,int font) {
    // 属性名和数量作为一组换行，避免把单项的数字拆到下一行。
    std::wstring line=std::move(label),result;
    bool hasAmount=false;
    for(std::size_t i=0;i<points.size();++i) {
        if(!points[i])continue;
        const auto amount=Schools[i]+std::to_wstring(points[i]);
        if(width>0&&render::TextMeasure(line+L"  "+amount,font)>width) {
            result+=line+L"\n";
            line.clear();
        }
        if(!line.empty())line+=L"  ";
        line+=amount;
        hasAmount=true;
    }
    if(!hasAmount)line+=L"  无";
    return result+line;
}
std::vector<std::wstring> details(const arcane::State& state,int lineWidth=0,int font=12) {
    std::vector<std::wstring> result;
    if(!state.snapshot){result.push_back(L"正在同步星盘…");return result;}
    const auto& snapshot=*state.snapshot;
    if(state.tab==1) {
        const auto spell=std::find_if(snapshot.spells.begin(),snapshot.spells.end(),[&](const auto& item){
            return item.tech==state.selectedSpell&&spellVisible(state,item);
        });
        if(spell==snapshot.spells.end()) {
            if(rowCount(state)==0)return {};
            result.push_back(snapshot.spells.empty()?L"暂无魔法资料。":L"选择魔法查看说明和属性需求。");
            return result;
        }
        result={spellHint(*spell,state.showGuide?&snapshot:nullptr)};
        return result;
    }
    const auto* quote=arcane::CanConfirmWorkshop(state)?&*snapshot.preview:nullptr;
    if(state.tab==4) {
        const auto rows=arcane::RepairItems(snapshot);
        if(rows.empty())return {L"耐久已满的魔晶无需修复。",L"暂停使用的魔晶暂不提供修复。"};
        for(const auto& row:rows)if(row.item->id==state.selectedCrystal) {
            const auto& item=*row.item;
            result.push_back(item.name+L"　"+repairLocation(row));
            result.push_back(arcane::DurabilityText(item));
            if(const auto hint=variantHint(snapshot,item);!hint.empty())result.push_back(hint);
            result.push_back(workshopPoints(L"修复费用",quote?quote->cost:item.repairCost,lineWidth,font));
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
        result.push_back(socketName(state.socket)+L"  Lv"+std::to_wstring(open?socket.grade:0)+L"  "+socketStatus(snapshot,state.socket));
        if(snapshot.mpCapacity)result.push_back(socketMpText(snapshot,state.socket));
        if(open&&socket.grade>=snapshot.maxSocketGrade)
            result.push_back(socket.grade>=3?L"该晶孔已达到最高等级。":L"当前职业阶段无法继续升级。");
        else if(!open&&std::none_of(socket.openCost.begin(),socket.openCost.end(),[](int value){return value>0;}))
            result.push_back(L"请先开放同链前置晶孔。");
        else {
            const auto& cost=quote?quote->cost:(open?socket.upgradeCost:socket.openCost);
            result.push_back(workshopPoints(open?L"升级费用":L"开孔费用",cost,lineWidth,font));
        }
        result.emplace_back();
        result.push_back(L"王宫可升Lv2，大师可升Lv3。");
        result.push_back(L"同链晶孔依次开放。");
        if(!snapshot.workshopAvailable)result.push_back(L"请重新与导力工房师交谈。");
    } else if(const auto* item=selected(state)) {
        result.push_back(item->name+L"  "+std::to_wstring(item->itemLevel)+L"级魔晶");
        result.push_back(item->description);
        result.push_back(workshopPoints(L"属性值",item->points,lineWidth,font));
        if(const auto hint=variantHint(snapshot,*item);!hint.empty())result.push_back(hint);
        result.push_back(L"需要Lv"+std::to_wstring(item->minimumGrade)+L"晶孔，职业可装备至"+std::to_wstring(snapshot.maxItemLevel)+L"级。");
        if(state.tab==2)result.push_back(workshopPoints(L"制作费用",quote?quote->cost:item->cost,lineWidth,font));
        else if(const auto reason=arcane::EquipRestriction(snapshot,*item,state.socket);!reason.empty())result.push_back(reason);
    } else if(state.tab==2) {
        if(!offers(state).empty())result.push_back(L"选择魔晶查看属性和制作费用。");
    } else {
        result.push_back(socketName(state.socket)+L"  "+socketStatus(snapshot,state.socket));
        if(snapshot.mpCapacity)result.push_back(socketMpText(snapshot,state.socket));
        result.push_back(snapshot.required[state.socket]>=0?
            std::wstring(L"限定属性  ")+Schools[snapshot.required[state.socket]]:L"自由孔，可装配任一属性魔晶。");
        result.push_back((snapshot.openMask&(1<<state.socket))==0?
            L"请到法兰城（243，101）找导力工房师开孔。":L"背包双击自动装备，拖入已装孔可替换。");
    }
    if(snapshot.preview&&snapshot.preview->kind=="equip") {
        const auto& preview=*snapshot.preview;
        result.push_back(L"装配后  "+arcane::ModifiersText(preview.modifiers));
        result.push_back(L"新增魔法  "+spellNames(snapshot,preview.unlocks));
        result.push_back(L"失去魔法  "+spellNames(snapshot,preview.loses));
    }
    return result;
}
void invalidatePreview(arcane::State& state) {
    state.confirmPayload.clear();state.detailScroll=0;
    state.workshopPreviewRequested=state.workshop;
    if(state.workshop)state.feedback.clear();
    if(state.snapshot)state.snapshot->preview.reset();
}
// 晶孔拖出仅交给人物背包，避免触发普通物品移动或丢弃。松手走原窗口落点分派。
void socketPointer(session::ClientSession& session,std::int32_t message,std::int32_t events,std::int32_t socket) {
    auto& state=session.TacticalProtocol().arcane;
    if(message!=0){state.drag.reset();return;}
    const int page=session.UiFrame().native.business.bagCurrentPage;
    const auto* owner=WindowRuntime_States(session)[WindowId_Arcane].window;
    if(!owner || owner->scriptHidden || (owner->state&0x8000u) || (events&MouseFlag_RDownEvent) ||
       !arcane::CanOperate(session) || !arcane::equipmentBlocked(state).empty() ||
       !arcane::sameSocketSource(state,socket,page)) {
        WindowDrag_Cancel(session);
        return;
    }
    auto& mouse=*session.UiFrame().mouse.state;
    const auto x=static_cast<std::int32_t>(mouse.mouseX), y=static_cast<std::int32_t>(mouse.mouseY);
    const bool moved=arcane::socketDragMoved(x-WindowDrag_ReadX(session),y-WindowDrag_ReadY(session));
    if((platform::ReadSessionMouseEdgeButtons(session)&platform::LegacyMouseEdge_LUp)!=0) {
        WindowDrag_ResetMouse(session);
        if(!moved){state.drag.reset();return;}
        if(!WindowDrag_StartAtPosition(session,arcane::socketDragKind,socket,
            static_cast<std::int16_t>(x),static_cast<std::int16_t>(y),socketPointer))
            state.drag.reset();
        return;
    }
    if(!(events&MouseFlag_LHoldPhysical)){WindowDrag_Cancel(session);return;}
    if(!moved)return;
    const auto& item=*state.snapshot->sockets[socket].crystal;
    render::DrawArcaneCrystalIcon(item.itemTemplate,x-18,y-18,36,229,0xCCFFFFFFu,true);
    session.UiFrame().hoverText=L"拖到人物背包空格卸下，右键取消";
}
void startSocketDrag(session::ClientSession& session,int socket) {
    auto& state=session.TacticalProtocol().arcane;
    if(!arcane::equipmentBlocked(state).empty())return;
    const auto& item=state.snapshot->sockets[socket].crystal;
    const int page=session.UiFrame().native.business.bagCurrentPage;
    if(item && page>=0 && page<5 && WindowDrag_Start(session,arcane::socketDragKind,socket,socketPointer)) {
        auto& frame=session.UiFrame();
        frame.native.pointer.x=static_cast<std::int16_t>(frame.mouse.state->mouseX);
        frame.native.pointer.y=static_cast<std::int16_t>(frame.mouse.state->mouseY);
        state.drag=arcane::CrystalDrag{socket,page,item->itemTemplate,-1,item->lease,item->id};
    }
}
void releaseArcaneWindow(WindowInstance& window) {
    auto& state=window.ownerSession->TacticalProtocol().arcane;
    if(WindowDrag_ReadKind(*window.ownerSession)==arcane::socketDragKind)WindowDrag_Cancel(*window.ownerSession);
    state.drag.reset();
    state.openRequested=false;
    state.workshop=false;
    invalidatePreview(state);
    WindowRuntime_ReleaseDefault(window);
}
void previewSelection(session::ClientSession& session,arcane::State& state) {
    if(!state.workshopPreviewRequested||!state.workshop||state.busy||!state.snapshot||
        state.inventoryDirty||state.forceFullSync||state.revisionRead!=arcane::State::RevisionRead::none)return;
    // 选项或账本变化后只询价一次。校验失败时不能按帧重复发包。
    state.workshopPreviewRequested=false;
    const auto& snapshot=*state.snapshot;
    if(!snapshot.initialized||!snapshot.workshopAvailable||!snapshot.error.empty())return;
    if(state.tab==2) {
        if(state.selectedTemplate>=0)(void)arcane::PreviewBuy(session);
    } else if(state.tab==4) {
        if(!state.selectedCrystal.empty())(void)arcane::PreviewRepair(session);
    } else if(state.tab==3) {
        const auto& socket=snapshot.sockets[state.socket];
        if(snapshot.openMask&(1<<state.socket)) {
            if(socket.grade<snapshot.maxSocketGrade)(void)arcane::PreviewUpgrade(session);
        } else if(state.socket>0&&std::any_of(socket.openCost.begin(),socket.openCost.end(),[](int amount){return amount>0;})) {
            (void)arcane::PreviewUnlock(session);
        }
    }
}
void changePage(arcane::State& state,const Layout& box,int direction) {
    const int lastPage=static_cast<int>(std::max(std::size_t{1},rowCount(state))-1)/box.rows;
    const int next=std::clamp(state.bagPage+direction,0,lastPage);
    if(next==state.bagPage)return;
    state.bagPage=next;
    state.detailScroll=0;
    if(state.tab==1)state.selectedSpell=-1;
    if(state.tab==2||state.tab==4) {
        invalidatePreview(state);
        if(state.tab==2)state.selectedTemplate=-1;
        else state.selectedCrystal.clear();
    }
}
std::int32_t click(WindowInstance& window,ElementId id,std::int32_t mouse) {
    auto& session=*window.ownerSession;auto& state=session.TacticalProtocol().arcane;
    const auto box=layout(window.width,window.height,state);
    if(id==ChainSurface)return 0; // 只观察悬停，不截获晶孔点击和拖放。
    if(id>=SocketFirst&&id<SocketFirst+7&&(mouse&(MouseFlag_Dragging|MouseFlag_DragFinish))!=0) {
        const int socket=static_cast<int>(id-SocketFirst);
        if(WindowDrag_ReadKind(session)==arcane::socketDragKind)return 1;
        const auto* target=state.snapshot?&state.snapshot->sockets[socket]:nullptr;
        session.UiFrame().hoverText=target && target->crystal
            ?L"替换"+socketName(socket)+L"的「"+target->crystal->name+L"」"
            :L"将魔晶装入"+socketName(socket);
        const auto source=WindowDrag_ReadSourceIndex(session);
        const bool crystalSource=source>=8&&source<28&&session.WorldScene().playerItems[source].used&&
            session.WorldScene().playerItems[source].itemType==240;
        const bool releasedCrystal=!state.workshop&&(state.drag||crystalSource)&&WindowDrag_ReadKind(session)==2&&
            WindowDrag_ReadMousePhase(session)==1&&
            (platform::ReadSessionMouseEdgeButtons(session)&platform::LegacyMouseEdge_LUp)!=0;
        if((mouse&MouseFlag_DragFinish)!=0||releasedCrystal) {
            if(state.workshop)state.feedback=L"请在个人星盘装备魔晶。";
            else if(WindowDrag_ReadKind(session)==2)(void)arcane::DropCrystal(session,socket,WindowDrag_ReadSourceIndex(session));
            else state.feedback=L"请从人物背包拖入魔晶。";
            if(releasedCrystal)WindowDrag_ResetMouse(session);
            else WindowDrag_Reset(session);
            state.drag.reset();
        }
        return 1;
    }
    if((mouse&MouseFlag_Hover)!=0) {
        const int wheel=WindowPeekMouseWheelDelta(session);
        if(wheel&&(id==Detail||id==Scroll||(id>=RowFirst&&id<RowFirst+MaximumRows))) {
            if(id==Detail)state.detailScroll=std::clamp(state.detailScroll+(wheel>0?-1:1),0,1024);
            else if(!state.workshop||!state.busy||state.waitingPreview)changePage(state,box,wheel>0?-1:1);
            WindowConsumeMouseWheelDelta(session);
        }
        if(id==Confirm&&state.workshop&&state.snapshot&&state.snapshot->initialized) {
            if(arcane::CanConfirmWorkshop(state))
                session.UiFrame().hoverText=L"确认"+std::wstring(workshopAction(state))+L"，消耗 "+pointsText(state.snapshot->preview->cost);
            else if(state.waitingPreview||state.workshopPreviewRequested)session.UiFrame().hoverText=L"正在核对费用…";
            else if(!state.feedback.empty())session.UiFrame().hoverText=state.feedback;
        } else if(id>=FragmentFirst&&id<FragmentFirst+7&&state.snapshot) {
            session.UiFrame().hoverText=fragmentHint(*state.snapshot,static_cast<int>(id-FragmentFirst));
        } else if(id==SpellTab||id==GuideTab) {
            session.UiFrame().hoverText=id==SpellTab?L"查看当前魔晶组合已解锁的魔法。":L"按属性和解锁状态查看魔法及其需求。";
        } else if(id==School||id==GuideSchool||id==GuideStatus) {
            session.UiFrame().hoverText=id==School?L"筛选魔晶属性。左键下一项，右键上一项。":
                id==GuideSchool?L"筛选魔法属性。左键下一项，右键上一项。":L"筛选解锁状态。左键下一项，右键上一项。";
        } else if(id>=RowFirst&&id<RowFirst+MaximumRows&&state.tab==1&&state.snapshot) {
            const auto spells=listedSpells(state);
            const int index=state.bagPage*box.rows+static_cast<int>(id-RowFirst);
            if(index>=0&&index<static_cast<int>(spells.size()))
                session.UiFrame().hoverText=spellHint(*spells[index],state.showGuide?&*state.snapshot:nullptr);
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
            session.UiFrame().hoverText=socketName(index)+L" Lv"+std::to_wstring((state.snapshot->openMask&(1<<index))?socket.grade:0)+L" · "+socketStatus(*state.snapshot,index);
            if(const auto& mp=state.snapshot->mpCapacity) {
                session.UiFrame().hoverText+=L"\n"+socketMpText(*state.snapshot,index);
                if(!mp->native)session.UiFrame().hoverText+=L"\n星盘基础 MP "+std::to_wstring(mp->base);
                session.UiFrame().hoverText+=L"　MP 上限 "+std::to_wstring(mp->maximum);
            }
            if(socket.crystal) {
                session.UiFrame().hoverText+=L"\n"+socket.crystal->name+L"  "+socket.crystal->description;
                if(socket.crystal->enabled && socket.crystal->durability)
                    session.UiFrame().hoverText+=L"\n属性值  "+pointsText(socket.crystal->points);
                if(state.snapshot->durabilityRules)session.UiFrame().hoverText+=L"\n"+arcane::DurabilityText(*socket.crystal);
                if(const auto hint=variantHint(*state.snapshot,*socket.crystal);!hint.empty())
                    session.UiFrame().hoverText+=L"\n"+hint;
                else if(socket.crystal->enabled&&!socket.crystal->craftable)session.UiFrame().hoverText+=L"　特殊魔晶 · 不可制作";
            }
            if(!state.workshop)session.UiFrame().hoverText+=socket.crystal
                ?L"\\n拖入替换 · 双击、右键或拖回背包卸下"
                :L"\\n拖入魔晶，或双击背包魔晶自动装备";
            if(state.snapshot->required[index]>=0)session.UiFrame().hoverText+=L"\n限定属性 "+std::wstring(Schools[state.snapshot->required[index]]);
        }
    }
    if((id==School||(!state.workshop&&state.showGuide&&(id==GuideSchool||id==GuideStatus)))&&
        (mouse&(MouseFlag_LDownEvent|MouseFlag_RDownEvent))!=0&&WindowDrag_ReadKind(session)==0) {
        const int step=(mouse&MouseFlag_RDownEvent)?-1:1;
        if(id==School) {
            if(!canFilterCrafts(state))return 1;
            invalidatePreview(state);
            state.school=nextSchoolFilter(state.school,step);
            state.selectedTemplate=-1;
            state.bagPage=0;
            return 1;
        }
        auto& filter=state.guideFilter;
        if(id==GuideSchool) {
            filter.school=nextSchoolFilter(filter.school,step);
        } else {
            constexpr int count=static_cast<int>(std::size(GuideStatusNames));
            filter.status=static_cast<UnlockStatus>((static_cast<int>(filter.status)+step+count)%count);
        }
        resetSpellPage(state);
        return 1;
    }
    if((mouse&(MouseFlag_RDownEvent|MouseFlag_LDblClickEvent))!=0&&id>=SocketFirst&&id<SocketFirst+7&&
        !state.workshop&&state.snapshot&&WindowDrag_ReadKind(session)==0) {
        state.socket=static_cast<int>(id-SocketFirst);
        if(state.snapshot->sockets[state.socket].crystal)(void)arcane::Change(session,true);
        return 1;
    }
    if((mouse&MouseFlag_LDownEvent)==0)return 0;
    if(id==Close||id==WorkshopClose){window.state|=0x8000u;return 1;}
    if(state.workshop&&state.busy&&!state.waitingPreview)return 1;
    if(state.snapshot&&state.snapshot->activationRules&&!state.snapshot->initialized) {
        if(state.workshop&&id==Confirm)(void)arcane::Activate(session);
        return 1;
    }
    if(id==Confirm){(void)arcane::ConfirmChange(session);return 1;}
    if(id==Remove){if(state.tab==0)(void)arcane::Change(session,true);return 1;}
    if(id>=SocketFirst&&id<SocketFirst+7){
        invalidatePreview(state);state.socket=static_cast<int>(id-SocketFirst);state.selectedCrystal.clear();
        if(!state.workshop && WindowDrag_ReadKind(session)==0)startSocketDrag(session,state.socket);
        if(state.tab==4&&state.snapshot) {
            const auto rows=arcane::RepairItems(*state.snapshot);
            for(int i=0;i<static_cast<int>(rows.size());++i)if(rows[i].socket==state.socket) {
                state.selectedCrystal=rows[i].item->id;state.bagPage=i/box.rows;break;
            }
        }
    }
    else if(!state.workshop&&(id==SpellTab||id==GuideTab)) {
        if(state.showGuide!=(id==GuideTab)) {
            state.showGuide=id==GuideTab;
            resetSpellPage(state);
        }
    }
    else if(id==BagTab||id==ExchangeTab||id==WorkshopTab||id==RepairTab) {
        if(id==RepairTab&&(!state.workshop||!state.snapshot||!state.snapshot->durabilityRules))return 1;
        invalidatePreview(state);state.tab=id==BagTab?0:id==ExchangeTab?2:id==WorkshopTab?3:4;
        state.bagPage=0;state.selectedCrystal.clear();state.selectedTemplate=-1;
    }
    else if(id==Previous||id==Next) {
        changePage(state,box,id==Next?1:-1);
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
    if(state.drag && WindowDrag_ReadKind(session)!=2 && WindowDrag_ReadKind(session)!=arcane::socketDragKind)state.drag.reset();
    if(!arcane::CanOperate(session)){state.openRequested=false;state.workshop=false;window.state|=0x8000u;return 1;}
    if(state.openRequested&&!state.busy&&arcane::Request(session,true))state.openRequested=false;
    const bool repairTab=state.workshop&&state.snapshot&&state.snapshot->durabilityRules==1;
    if(!state.workshop)state.tab=1;
    else if(state.tab!=2&&state.tab!=3&&!(repairTab&&state.tab==4)){state.tab=3;state.bagPage=0;}
    previewSelection(session,state);
    const auto box=layout(window.width,window.height,state);
    area(window,Close,box.width-nativeMenuSkin::CloseInset,nativeMenuSkin::CloseY,
        nativeMenuSkin::CloseSize,nativeMenuSkin::CloseSize);
    window.secondaryCount=1;
    window.dragRects40[0].x=24;window.dragRects40[0].y=0;
    window.dragRects40[0].width=box.width-84;window.dragRects40[0].height=35;
    const bool awaiting=state.snapshot&&state.snapshot->activationRules&&!state.snapshot->initialized;
    const int tabCount=repairTab?3:2;
    const int tabWidth=(box.rightWidth-(tabCount-1)*TabGap)/tabCount;
    const int tabStep=tabWidth+TabGap;
    area(window,BagTab,0,0,0,0,false);
    area(window,SpellTab,box.right,TabY,box.tabWidth(),box.tabHeight(),!state.workshop);
    area(window,GuideTab,box.right+box.tabWidth()+TabGap,TabY,box.tabWidth(),box.tabHeight(),!state.workshop);
    area(window,ExchangeTab,box.right,TabY,tabWidth,box.tabHeight(),state.workshop);
    area(window,WorkshopTab,box.right+tabStep,TabY,repairTab?tabWidth:box.rightWidth-tabStep,box.tabHeight(),state.workshop);
    area(window,RepairTab,box.right+2*tabStep,TabY,repairTab?box.rightWidth-2*tabStep:0,box.tabHeight(),repairTab);
    area(window,School,box.right,box.headerY(),box.tabWidth(),box.tabHeight(),state.tab==2);
    const bool guide=!state.workshop&&state.showGuide&&!awaiting;
    area(window,GuideSchool,box.right,box.filterY(),box.tabWidth(),box.tabHeight(),guide);
    area(window,GuideStatus,box.right+box.tabWidth()+TabGap,box.filterY(),box.tabWidth(),box.tabHeight(),guide);
    area(window,Scroll,box.right,box.listTop,box.rightWidth,box.rows*box.rowHeight);
    for(int row=0;row<MaximumRows;++row)area(window,RowFirst+row,box.right,box.listTop+row*box.rowHeight,
        box.rightWidth,box.rowHeight-1,row<box.rows);
    const int pagerY=box.pagerControlsY(state.workshop);
    const int pagerLeft=box.pagerLeft();
    const int pagerNext=pagerLeft+box.pagerWidth()-PagerArrowSize;
    area(window,Previous,pagerLeft,pagerY,PagerArrowSize,PagerArrowSize);
    area(window,Next,pagerNext,pagerY,PagerArrowSize,PagerArrowSize);
    area(window,Detail,box.right,box.detailTop(state.workshop),box.rightWidth,box.detailHeight(state.workshop));
    area(window,Modifiers,20,TabY,box.leftWidth,box.tabHeight(),!state.workshop);
    const int half=(box.rightWidth-WorkshopButtonGap)/2;
    area(window,Confirm,box.right,box.buttons(),half,box.tabHeight(),state.workshop);
    area(window,Remove,0,0,0,0,false);
    const int closeOffset=half+WorkshopButtonGap;
    area(window,WorkshopClose,box.right+closeOffset,box.buttons(),box.rightWidth-closeOffset,box.tabHeight(),state.workshop);
    const auto points=positions(state,box);
    const int chainTop=box.hd()?HdPlateTop:52;
    const int chainBottom=box.fragmentLabelY();
    area(window,ChainSurface,22,chainTop,box.leftWidth,chainBottom-chainTop,
        state.snapshot&&!awaiting&&!state.snapshot->chains.empty());
    for(int i=0;i<7;++i) {
        const int socketHit=box.socketVisualSize(i)-6;
        area(window,SocketFirst+i,points[i][0]-socketHit/2,points[i][1]-socketHit/2,socketHit,socketHit);
    }
    for(int i=0;i<7;++i)area(window,FragmentFirst+i,box.fragmentX(i),box.fragmentY(i),box.fragmentWidth()-FragmentGap,box.fragmentHeight()-1,
        state.snapshot&&state.snapshot->crystalRules>=2&&(state.snapshot->initialized||awaiting));
    if(awaiting) {
        for(ElementId id=WorkshopClose;id<RowFirst+MaximumRows;++id) {
            if(((id==Confirm||id==WorkshopClose)&&state.workshop)||(id>=FragmentFirst&&id<FragmentFirst+7))continue;
            if(auto* element=window.FindElementById(id))element->visible=0;
        }
    }
    state.bagPage=std::min(state.bagPage,static_cast<int>((std::max)(std::size_t{1},rowCount(state))-1)/box.rows);
    WindowRuntime_UpdateElementOrder(window);
    return 1;
}
void drawDetails(WindowInstance& window,const Layout& box,arcane::State& state) {
    const int left=window.x+box.right,top=window.y+box.detailTop(state.workshop);
    const int height=box.detailHeight(state.workshop);
    if(height<18)return;
    std::vector<std::wstring> lines;
    const int lineWidth=box.rightWidth-22;
    for(const auto& paragraph:details(state,lineWidth,box.font())) {
        if(paragraph.empty()){lines.emplace_back();continue;}
        const auto wrapped=render::Font::split(paragraph,box.font(),lineWidth);
        lines.insert(lines.end(),wrapped.begin(),wrapped.end());
    }
    const int lineHeight=box.hd()?19:state.workshop?16:NativeSpellDescriptionLineHeight;
    const int visible=std::max(1,(height-8)/lineHeight);
    state.detailScroll=std::clamp(state.detailScroll,0,std::max(0,static_cast<int>(lines.size())-visible));
    nativeMenuSkin::DrawIvoryPane(left,top,box.rightWidth,height);
    for(int i=0;i<visible&&state.detailScroll+i<static_cast<int>(lines.size());++i) {
        const int y=top+(state.workshop||box.hd()?7:4)+i*lineHeight;
        text(left+10,y,lines[state.detailScroll+i],true,left+box.rightWidth-10,box.font(),PersonalRowTextColor);
    }
    if(static_cast<int>(lines.size())>visible&&height>24) {
        const int track=height-12;
        const int thumb=std::max(12,track*visible/static_cast<int>(lines.size()));
        const int offset=(track-thumb)*state.detailScroll/(static_cast<int>(lines.size())-visible);
        rect(left+box.rightWidth-5,top+5,2,track,0xFF5E5439u,223);
        rect(left+box.rightWidth-5,top+5+offset,2,thumb,0xFFC5AE70u,224);
    }
}
std::int32_t draw(WindowInstance& window, std::int32_t) {
    auto& session = *window.ownerSession;
    auto& state = session.TacticalProtocol().arcane;
    render::ClearTextQueueTail_456D50(3);
    const auto box = layout(window.width, window.height, state);
    const auto points = positions(state, box);
    const auto* snapshot = state.snapshot ? &*state.snapshot : nullptr;
    const bool canSelect = !state.busy||state.waitingPreview;
    nativeMenuSkin::DrawIvoryFrame(window);
    // 沿象牙底图原有的内边线加深直线段，两端接回素材本身的圆角。
    constexpr int innerBottomLeft=13, innerBottomRight=34, innerBottomInset=11;
    const int innerBottom=window.y+box.height-innerBottomInset;
    const int innerBottomWidth=box.width-innerBottomLeft-innerBottomRight;
    rect(window.x+innerBottomLeft,innerBottom,innerBottomWidth,1,0xFF847652u,221);
    rect(window.x+innerBottomLeft,innerBottom+1,innerBottomWidth,1,0xFFF6EBD1u,221);
    const int bodyColor=PersonalTextColor;
    constexpr auto ruleColor=0xFF9D854Fu;
    const int left=window.x+22, right=window.x+box.right, edge=right+box.rightWidth;
    const auto spells=listedSpells(state);
    const auto exchange=offers(state);
    const auto repairs=state.tab==4&&snapshot?arcane::RepairItems(*snapshot):std::vector<arcane::RepairTarget>{};
    const int count=static_cast<int>(state.tab==1?spells.size():state.tab==2?exchange.size():
        state.tab==4?repairs.size():rowCount(state));
    const std::wstring_view title=state.workshop?L"导力工房":L"个人星盘";
    nativeMenuSkin::DrawPanelTitle(window,title,3);
    nativeMenuSkin::DrawSpine(right-14,window.y+TabY,box.height-53);
    const int captionY=window.y+TabY+(box.hd()?5:3);
    const auto section=state.workshop?(state.tab==4?L"魔晶修复":state.tab==2?L"制作魔晶":L"晶孔维护"):L"魔晶配置";
    nativeMenuSkin::DrawNameplate(left,window.y+TabY,100,section,3);
    if(snapshot) {
        const auto limit=state.workshop?L"晶孔上限 Lv"+std::to_wstring(snapshot->maxSocketGrade):
            L"魔晶上限 Lv"+std::to_wstring(snapshot->maxItemLevel);
        if(const auto& mp=snapshot->mpCapacity) {
            const auto summary=L"MP "+std::to_wstring(mp->maximum);
            const int begin=left+render::TextMeasure(L"魔晶配置",box.font())+8;
            const int finish=right-36-render::TextMeasure(limit,box.font());
            const int width=render::TextMeasure(summary,box.font());
            if(width<=finish-begin)text(begin+(finish-begin-width)/2,captionY,summary,true,finish,box.font(),bodyColor);
        }
        text(right-28-render::TextMeasure(limit,box.font()),captionY,
            limit,true,right-26,box.font(),bodyColor);
    }
    nativeMenuSkin::DrawDivider(left,window.y+TabY+box.tabHeight()+2,right-left-27);
    const bool awaiting=snapshot&&snapshot->activationRules&&!snapshot->initialized;
    if(!state.workshop&&!awaiting) {
        button(window,SpellTab,L"可用魔法",true,!state.showGuide);
        button(window,GuideTab,L"魔法图鉴",true,state.showGuide);
        if(state.showGuide) {
            const auto& filter=state.guideFilter;
            const auto* status=GuideStatusNames[static_cast<int>(filter.status)];
            schoolFilterButton(window,GuideSchool,filter.school);
            button(window,GuideStatus,L"状态",true,false,status);
        }
    }
    arcaneDialSkin::DrawPlate(window.x+box.cx,window.y+box.cy,box.plateSize);
    int focusChain=snapshot&&!awaiting&&WindowDrag_ReadKind(session)==0
        ?hoveredChain(window,*snapshot,points,box):-1;
    if(focusChain>=0) {
        const auto total=chainTotal(*snapshot,focusChain);
        session.UiFrame().hoverText=L"链路 "+std::to_wstring(focusChain+1)+L"　"+
            (std::any_of(total.begin(),total.end(),[](int n){return n>0;})?pointsText(total):L"元素合计 0");
    }
    if(snapshot&&!state.workshop&&!awaiting) {
        const arcane::Spell* selectedSpell=nullptr;
        const arcane::Spell* hoveredSpell=nullptr;
        for(int row=0;row<box.rows;++row) {
            const int index=state.bagPage*box.rows+row;
            if(index>=static_cast<int>(spells.size()))break;
            const auto* spell=spells[index];
            if(spell->tech==state.selectedSpell) {
                selectedSpell=spell;
                break;
            }
            const auto* entry=window.FindElementById(RowFirst+row);
            if(focusChain<0&&entry&&entry->mouseState!=WindowMouseState_None)hoveredSpell=spell;
        }
        if(const auto* spell=selectedSpell?selectedSpell:hoveredSpell)focusChain=closestChain(*snapshot,*spell);
    }
    std::vector<render::CanvasShape> channelShapes;
    std::array<std::uint32_t,7> socketAccents{};
    if(snapshot)channelShapes.reserve(24);
    if (snapshot) for (int line=0;line<static_cast<int>(snapshot->chains.size());++line) {
        int previous = 0;
        const bool focused=line==focusChain;
        bool connected = (snapshot->openMask & 1) != 0;
        for (const int socket : snapshot->chains[line]) {
            connected = connected && (snapshot->openMask & (1 << socket)) != 0;
            appendChannel(channelShapes,points,box,previous,socket,connected,focused);
            if(focused) {
                socketAccents[0]=ChannelSocketHighlight;
                socketAccents[socket]=connected?ChannelSocketHighlight:ChannelFocusBlue;
            }
            previous = socket;
        }
    }
    if(!channelShapes.empty())render::DrawCanvasClipped(window.x,window.y,window.width,window.height,222,channelShapes);
    const int dragKind=WindowDrag_ReadKind(session);
    const bool carryingCrystal=!state.workshop&&state.drag&&snapshot&&dragKind==2;
    for (int i = 0; i < 7; ++i) {
        const int x = window.x + points[i][0], y = window.y + points[i][1];
        const auto* socket = snapshot ? &snapshot->sockets[i] : nullptr;
        const auto* item = socket && socket->crystal && (!state.workshop || state.tab==4) ? &*socket->crystal : nullptr;
        const bool open = snapshot && (snapshot->openMask & (1 << i)) != 0;
        // 拿起魔晶时外框跟随当前目标，取消后恢复原选中孔，不提前修改实际选择。
        const bool chosen=!carryingCrystal&&(state.tab==4 ? item&&item->id==state.selectedCrystal : state.socket==i);
        int ring = chosen ? 1 : !open ? 2 : socket && socket->status == 2 ? 3 : 0;
        const auto* element = window.FindElementById(SocketFirst + i);
        if (carryingCrystal && element && element->mouseState != WindowMouseState_None) {
            if(snapshot->equipmentRules>=1) {
                const auto reason=arcane::DropReason(session,i,state.drag->slot);
                ring=reason.empty()?4:5;
                if(!reason.empty())session.UiFrame().hoverText=reason;
            } else if(const auto* instance=arcane::InventoryCrystal(session,state.drag->slot)) {
                const auto reason=arcane::EquipRestriction(*snapshot,*instance,i);
                ring=reason.empty()?4:5;
                if(!reason.empty())session.UiFrame().hoverText=reason;
            }
        }
        const int socketDiameter=box.socketVisualSize(i),socketRadius=socketDiameter/2;
        const std::uint32_t routeAccent=ring<4?socketAccents[i]:0;
        const bool locked=!open&&!item;
        if(socket&&!awaiting&&locked) {
            const auto [faceLeft,top,faceRight,bottom]=arcaneDialSkin::LockedSocketLabelBounds(socketDiameter);
            const int font=box.hd()?1:bottom-top>=13.0f?13:8;
            const std::wstring label=L"Lv0";
            const int labelWidth=render::TextMeasure(label,font);
            const int labelHeight=render::GetFontMetrics(font).sHeight;
            const int labelX=x+static_cast<int>(std::lround((faceLeft+faceRight-labelWidth)/2));
            const int labelY=y+static_cast<int>(std::floor((top+bottom-labelHeight)/2));
            text(labelX,labelY,label,true,x+static_cast<int>(std::floor(faceRight)),font,NoTextShadow|10);
        }
        const bool core=i==0&&!locked&&(socketDiameter==CenterSocketDiameter||box.hd());
        const int plateTop=y+arcaneDialSkin::LevelPlateTop(socketDiameter);
        if(!locked&&socket&&!awaiting) {
            const int levelFont=box.hd()?1:13;
            const auto label=L"Lv"+std::to_wstring(socket->grade);
            const int labelX=x-render::TextMeasure(label,levelFont)/2;
            text(labelX,plateTop+(box.hd()?4:2),label,true,x+(box.hd()?20:15),levelFont,NoTextShadow|10);
            // 同层逆序绘制，等级牌先入队，保留在孔框前面。
            arcaneDialSkin::DrawLevelPlate(x,plateTop,core,socketDiameter);
        }
        if(locked)arcaneDialSkin::DrawLockedSocket(x,y,socketDiameter,ring,routeAccent);
        else if(!core||!arcaneDialSkin::DrawCore(x,y,item!=nullptr,ring,routeAccent,socketDiameter))
            arcaneDialSkin::DrawSocketBezel(x,y,socketDiameter,ring,routeAccent);
        // 拖动图标会遮住孔内的细边，使用选中外框和两侧标记显示可放入的目标。
        const bool hovered=element&&element->mouseState==WindowMouseState_Hover&&dragKind==0;
        const bool canDrop=ring==4,blocked=ring==5;
        if(snapshot&&!awaiting&&(chosen||hovered||canDrop||blocked)) {
            const auto hoverIndex=static_cast<std::uint8_t>(session.UiFrame().hoverFramePaletteIndex);
            const auto hoverColor=blocked?0xFFFF4338u:
                (hovered||canDrop)?0xFF000000u|render::gPaletteAutoMap[hoverIndex]:0u;
            arcaneDialSkin::DrawSocketFocus(x,y,i==0,chosen||canDrop,hoverColor,socketDiameter);
        }
        if (item) {
            const auto color = socket->status == 2 && item->enabled && item->durability ? 0xFFFFFFFFu : 0x88606060u;
            const int iconSize=box.hd()?(core?56:44):core?40:std::min(32,socketDiameter-18);
            const int iconTop=plateTop-1-iconSize;
            if (render::DrawArcaneCrystalIcon(item->itemTemplate,x-iconSize/2,iconTop,iconSize,224,color,true)<0)
                sprite(item->school,0,x-iconSize/2,iconTop,iconSize,color,224);
            if(!item->enabled || !item->durability) {
                rect(x-15,y-8,30,16,0xDE302224u,225);
                text(x-12,y-7,item->enabled?L"破损":L"暂停",true,std::nullopt,12,7);
            } else if(snapshot->durabilityRules && item->durability<item->maxDurability) {
                const int barWidth=box.hd()?(core?36:30):core?24:22;
                const int barTop=plateTop-3;
                const int remaining=std::max(1,barWidth*item->durability/item->maxDurability);
                rect(x-barWidth/2,barTop,remaining,2,item->durability<=40?0xFFF58568u:0xFFFFCD79u,226);
                rect(x-barWidth/2-1,barTop-1,barWidth+2,4,0xFF392E23u,225);
            }
        }
        if (snapshot && snapshot->required[i] >= 0) {
            const int inset=(socketRadius*7+5)/10;
            const int badgeSize=box.hd()?24:18;
            const int school=snapshot->required[i];
            const int badgeX=x+inset-badgeSize/2,badgeY=y-inset-badgeSize/2;
            const render::PngRectangle source{school*badgeSize,0,(school+1)*badgeSize,badgeSize};
            const auto* badges=box.hd()?L"effects/arcane-ui/core-school-emblems-24.png":L"effects/arcane-ui/core-school-emblems.png";
            if((locked&&!box.hd())||render::DrawPngImage(badges,&source,
                    badgeX,badgeY,badgeSize,badgeSize,0xFFFFFFFFu,225)<0)
                sprite(school,0,badgeX,badgeY,badgeSize,0xFFFFFFFFu,225);
        }
    }
    if (snapshot && snapshot->crystalRules>=2 && (snapshot->initialized||awaiting)) {
        text(left,window.y+box.fragmentLabelY(),L"碎片",true,right-25,box.font(),bodyColor);
        rule(left,window.y+box.fragmentLabelY()+(box.hd()?19:15),right-left-27,false,ruleColor);
        for (int school = 0; school < 7; ++school) {
            const int x=window.x+box.fragmentX(school),y=window.y+box.fragmentY(school);
            const int size=box.hd()?24:16;
            const int inset=box.hd()?14:FragmentValueInset;
            const int available=box.fragmentWidth()-(box.hd()?34:FragmentIconSpace)-inset;
            const int iconX=x+(box.hd()?6:3);
            const int iconY=y+(box.fragmentHeight()-size)/2;
            const auto* element=window.FindElementById(FragmentFirst+school);
            const bool hovered=element&&element->mouseState!=WindowMouseState_None;
            constexpr std::uint32_t hover=0xFFDEC18Eu;
            nativeMenuSkin::Panel(x,y,box.fragmentWidth()-FragmentGap,box.fragmentHeight()-1,
                PersonalGridBorder,hovered?hover:PersonalLightFill,222);
            if(render::DrawArcaneFragmentIcon(school,iconX,iconY,size,224,0xFFFFFFFFu,true)<0)
                text(iconX+2,iconY+2,Schools[school],true,std::nullopt,box.font(),bodyColor);
            const int countFont=NativeItemCountFont;
            const auto amount=snapshot->error=="INVENTORY_UNCONFIRMED"?L"—":
                fragmentAmount(snapshot->materials[school],available,countFont);
            const int amountRight=x+box.fragmentWidth()-inset;
            const int amountX=amountRight-render::TextMeasure(amount,countFont);
            const int amountY=y+(box.fragmentHeight()-NativeItemCountHeight)/2;
            text(amountX,amountY,amount,true,amountRight,countFont,bodyColor);
        }
    }
    if (awaiting) {
        text(right,window.y+43,L"星盘激活",true,edge,box.font(),bodyColor);
        nativeMenuSkin::DrawDivider(right,window.y+64,box.rightWidth);
        const int top=window.y+box.height/2-76;
        centered(box.font(),right,top,box.rightWidth,L"星盘尚未激活",true,bodyColor);
        centered(box.font(),right,top+34,box.rightWidth,state.workshop?L"星盘线路由职业决定。":L"请找法兰城星盘技师免费激活。",true,bodyColor);
        centered(box.font(),right,top+56,box.rightWidth,state.workshop?L"转回原职业时恢复原限定孔。":L"工房师在法兰城（243，101）。",true,bodyColor);
        centered(box.font(),right,top+88,box.rightWidth,L"已有碎片会保留在个人星盘中。",true,bodyColor);
        if(state.workshop) {
            centered(box.font(),right,top+110,box.rightWidth,L"初始魔晶需要 "+std::to_wstring(snapshot->starterCount)+L" 个背包空位。");
            button(window,Confirm,state.busy?L"正在同步…":snapshot->workshopAvailable?L"免费激活星盘":L"请重新与技师交谈",
                !state.busy&&snapshot->workshopAvailable&&snapshot->error.empty());
        }
    }
    if (!awaiting && state.workshop) {
        button(window, ExchangeTab, L"制作魔晶", canSelect, state.tab == 2);
        button(window, WorkshopTab, L"晶孔维护", canSelect, state.tab == 3);
        button(window, RepairTab, L"魔晶修复", canSelect, state.tab == 4);
        const int headerY=window.y+box.headerY()+(box.tabHeight()-box.fontHeight())/2;
        if(state.tab==2) {
            schoolFilterButton(window,School,state.school,canFilterCrafts(state));
        } else {
            text(right+box.nameInset(),headerY,state.tab==3?L"晶孔":L"魔晶",true,edge,box.font(),bodyColor);
            if(state.tab==4)text(edge-box.repairLocationInset(),headerY,L"位置",true,edge,box.font(),bodyColor);
        }
        const auto heading=state.tab==2?L"等级":state.tab==3?L"状态":L"耐久";
        text(edge-WorkshopValueInset-render::TextMeasure(heading,box.font()),headerY,heading,true,edge,box.font(),bodyColor);
    }
    if(!awaiting&&snapshot) {
        const int shownRows=std::clamp(count-state.bagPage*box.rows,0,box.rows);
        if(shownRows>0) {
            const int top=window.y+box.listTop,height=shownRows*box.rowHeight;
            rect(right+1,top,box.rightWidth-2,1,SpellListBorder,223);
            rect(right+1,top+height-1,box.rightWidth-2,1,SpellListBorder,223);
            rect(right,top+1,1,height-2,SpellListBorder,223);
            rect(edge-1,top+1,1,height-2,SpellListBorder,223);
        }
    }
    for (int row = 0; !awaiting && snapshot && row < box.rows; ++row) {
        const int index = state.bagPage * box.rows + row;
        if (index >= count) break;
        const int y = window.y + box.listTop + row * box.rowHeight;
        std::wstring label, trailing;
        const int textY=y+(box.rowHeight-box.fontHeight())/2;
        if (state.tab == 1) {
            label = spells[index]->name;
            const int school = spells[index]->school;
            const auto* areaRow=window.FindElementById(RowFirst+row);
            const bool selectedRow=state.selectedSpell==spells[index]->tech;
            const bool hovered=areaRow&&areaRow->mouseState!=WindowMouseState_None;
            const bool available=spells[index]->available;
            const int rowText=available||selectedRow||hovered?PersonalRowTextColor:PersonalMutedTextColor;
            drawListRow(window,box,row,selectedRow,state.showGuide&&available);
            if(school>=0&&school<7) {
                schoolIcon(box,school,right,y,available?0xFFFFFFFFu:0xD8FFFFFFu);
                if(!state.showGuide)text(edge-(box.hd()?25:19),textY,Schools[school],true,edge,box.font(),bodyColor);
            }
            if(state.showGuide)text(edge-(box.hd()?57:43),textY,available?L"已解锁":L"未解锁",true,edge-4,box.font(),
                available?PersonalUnlockedTextColor:rowText);
            text(right+box.nameInset(),textY,label,true,edge-(state.showGuide?(box.hd()?68:SpellStatusInset):(box.hd()?32:25)),box.font(),
                rowText);
            continue;
        }

        int school=-1,itemTemplate=-1;
        int labelRight=edge-70,valueColor=PersonalRowTextColor;
        bool selectedRow=false;
        if (state.tab == 4) {
            const auto& repair=repairs[index];
            const auto& item=*repair.item;
            selectedRow=item.id==state.selectedCrystal;
            label=item.name;
            labelRight=edge-box.repairLocationInset()-4;
            school=item.school;
            itemTemplate=item.itemTemplate;
            trailing=item.durability?std::to_wstring(item.durability)+L"/"+std::to_wstring(item.maxDurability):L"破损";
            if(!item.durability)valueColor=NoTextShadow|13;
            text(edge-box.repairLocationInset(),textY,repairLocation(repair),true,edge-(box.hd()?76:RepairDurabilityInset),box.font(),PersonalMutedTextColor);
        } else if (state.tab == 3) {
            const auto& socket = snapshot->sockets[index];
            label = socketName(index);
            selectedRow = index == state.socket;
            trailing = (snapshot->openMask & (1 << index)) != 0 ? L"Lv" + std::to_wstring(socket.grade) : L"Lv0";
            valueColor=(snapshot->openMask&(1<<index))?PersonalUnlockedTextColor:PersonalMutedTextColor;
            school = snapshot->required[index];
        } else {
            const auto& item = *exchange[index];
            itemTemplate = item.itemTemplate;
            label = item.name;
            school = item.school;
            trailing = std::to_wstring(item.itemLevel) + L"级";
            selectedRow = item.itemTemplate == state.selectedTemplate;
        }
        drawListRow(window,box,row,selectedRow);
        if (school >= 0 && school < 7) {
            const int size=box.hd()?24:18;
            const int x=right+(box.hd()?8:5),iconY=y+(box.rowHeight-size+1)/2;
            if(itemTemplate>=0) {
                if(render::DrawArcaneCrystalIcon(itemTemplate,x,iconY,size,224,0xFFFFFFFFu,true)<0)
                    sprite(school,0,x,iconY,size,0xFFFFFFFFu,224);
            } else {
                schoolIcon(box,school,right,y,0xFFFFFFFFu,true);
            }
        }
        text(right+box.nameInset(),textY,label,true,labelRight,box.font(),PersonalRowTextColor);
        text(edge-WorkshopValueInset-render::TextMeasure(trailing,box.font()),textY,trailing,true,
            edge-WorkshopValueInset,box.font(),valueColor);
    }
    if (!awaiting && snapshot && count == 0) text(window.x + box.right + 12, window.y + box.listTop + 12,
        state.tab==4 ? L"没有需要修复的魔晶" : state.workshop ? L"当前没有可制作的魔晶" :
        state.showGuide ? (snapshot->spells.empty()?L"暂无魔法资料":L"没有符合筛选条件的魔法") :
        snapshot->chains.empty() ? L"当前职业没有星盘链路" : L"当前组合尚未解锁魔法", true, window.x + box.width - 30,box.font(),bodyColor);
    if(!awaiting)drawDetails(window,box,state);
    const int pages=std::max(1,(count+box.rows-1)/box.rows);
    const bool canPage=!state.workshop||canSelect;
    pageArrow(window,Previous,canPage&&state.bagPage>0);
    pageArrow(window,Next,canPage&&state.bagPage+1<pages);
    if(!awaiting) {
        const int pagerY=window.y+box.pagerControlsY(state.workshop);
        const auto page=std::to_wstring(state.bagPage+1)+L"/"+std::to_wstring(pages);
        const int pagerLeft=window.x+box.pagerLeft();
        centered(box.font(),pagerLeft+PagerArrowSize+PersonalPagerGap,pagerY+(box.hd()?1:3),
            box.pageTextWidth(),page,true,bodyColor);
        if(snapshot)text(right+4,window.y+box.pager(state.workshop)+(box.hd()?1:3),L"共"+std::to_wstring(count)+L"项",true,pagerLeft-PersonalPagerGap,box.font(),bodyColor);
    }
    if(state.workshop) {
        if(!awaiting)button(window,Confirm,workshopAction(state),arcane::CanConfirmWorkshop(state));
        button(window,WorkshopClose,L"关闭",true);
    }
    nativeMenuSkin::DrawClose(window,Close,225);
    render::ClearTextQueueTail_456D50(3);
    return 1;
}
}
WindowPrototype gWindowPrototypeArcane{4,4,0,0,860,600,0x80000080u,0,nullptr,&update,&draw,&releaseArcaneWindow};
} // namespace cg::ui::detail
namespace cg::ui {
void WindowArcane_ArrangeWithInventory(session::ClientSession& session) {
    auto* window = detail::WindowRuntime_States(session)[WindowId_Arcane].window;
    auto* inventory = detail::WindowRuntime_States(session)[WindowId_Inventory].window;
    if (!window || !inventory || session.TacticalProtocol().arcane.workshop ||
        (window->state & 0x8000u) || (inventory->state & 0x8000u)) return;
    if (WindowRuntime_HasPopupPosition(session, WindowId_Arcane, 1)) {
        WindowRuntime_ClampPopupPosition(*window);
        return;
    }
    const bool preserveInventory = WindowRuntime_HasPopupPosition(session, WindowId_Inventory);
    const int inventoryX = inventory->x, inventoryY = inventory->y;
    const auto finishPlacement = [&] {
        if (preserveInventory) { inventory->x = inventoryX; inventory->y = inventoryY; }
        WindowRuntime_ClampPopupPosition(*window);
        WindowRuntime_ClampPopupPosition(*inventory);
    };
    const int width = render::GetRendererLogicalWidth(), height = render::GetRendererLogicalHeight();
    if (detail::useHdLayout(width,height)) {
        window->width = detail::HdWidth;
        window->height = detail::HdHeight;
        window->x = 16;
        window->y = (height - window->height) / 2;
        // 装备页向背包左侧展开。横向放不下两扇完整窗口时，上下错开，保留所有背包格。
        const bool sideBySide = width >= window->width + 514;
        inventory->x = width - inventory->width - 28;
        inventory->y = sideBySide ? (height - inventory->height) / 2 : height - inventory->height - 30;
        if (!sideBySide) {
            window->x = (inventory->x - window->width) / 2;
            window->y = std::max(6, (inventory->y - window->height + 12) / 2);
        }
        finishPlacement();
        return;
    }
    const int available = width - 514;
    const int standardWidth = available >= 860 && height >= 624 ? 860 :
        available >= 720 && height >= 544 ? 720 : available >= 620 ? 620 : 520;
    window->width = detail::arcaneWindowWidth(standardWidth,width);
    window->x = 12;
    detail::placeArcaneVertical(*window,height,standardWidth);
    if (width >= window->width + 490) {
        inventory->x = window->width + 224;
        inventory->y = std::max(0, (height - inventory->height) / 2);
    }
    finishPlacement();
}
void WindowArcane_Open(session::ClientSession& session,bool workshop) {
    if(!arcane::CanOperate(session))return;
    auto& state=session.TacticalProtocol().arcane;
    auto* window=detail::WindowRuntime_States(session)[WindowId_Arcane].window;
    if(window&&!workshop&&!state.workshop){state.workshop=false;window->state|=0x8000u;return;}
    if(!window)window=WindowRuntime_Open(session,WindowId_Arcane);
    if(!window)return;
    WindowRuntime_RememberPopupPosition(*window);
    window->state&=~std::uint32_t{0x8000u};
    const int width=render::GetRendererLogicalWidth(),height=render::GetRendererLogicalHeight();
    const int standardWidth=width>=884&&height>=624?860:width>=744&&height>=544?720:620;
    const int widthTier=width<=detail::CompactViewportWidth?520:standardWidth;
    window->width=detail::useHdLayout(width,height)?detail::HdWidth:detail::arcaneWindowWidth(widthTier,width);
    window->x=std::max(0,(width-window->width)/2);
    detail::placeArcaneVertical(*window,height,standardWidth);
    window->popupPositionBound=false;
    WindowRuntime_UsePopupPosition(*window,workshop?2u:1u);
    window->category=workshop?2:4;
    if(detail::WindowDrag_ReadKind(session)==arcane::socketDragKind)WindowDrag_Cancel(session);
    state.drag.reset();
    state.workshop=workshop;state.tab=workshop?3:1;state.bagPage=0;state.detailScroll=0;
    state.showGuide=false;state.guideFilter={};state.selectedSpell=-1;
    state.selectedCrystal.clear();
    state.school=-1;state.selectedTemplate=-1;
    detail::invalidatePreview(state);
    if(state.snapshot) {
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

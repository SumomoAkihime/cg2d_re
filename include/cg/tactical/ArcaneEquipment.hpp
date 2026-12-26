#pragma once
#include "cg/tactical/Arcane.hpp"
#include "cg/tactical/ArcaneVariants.hpp"

namespace cg::arcane {
// 单独的指针类型。孔位从不作为普通背包、银行或丢弃操作的来源。
inline constexpr int socketDragKind = 12;

// 人物背包绘制区以左上格为原点，格间两像素不接收卸下操作。
inline int bagDropSlot(int dx, int dy) {
    if (dx < 0 || dx >= 250 || dy < 0 || dy >= 200 || dx % 50 >= 48 || dy % 50 >= 48) return -1;
    return 8 + (dy / 50) * 5 + dx / 50;
}

inline bool socketDragMoved(int dx, int dy) {
    return dx <= -5 || dx >= 5 || dy <= -5 || dy >= 5;
}

inline int physicalBagSlot(int visible, int page) {
    return visible >= 8 && visible < 28 && page >= 0 && page < 5 ? visible + page * 20 : -1;
}

inline std::wstring equipmentBlocked(const State& state) {
    if (state.workshop) return L"请先关闭导力工房，再操作个人星盘。";
    if (state.busy || state.inventoryDirty || state.forceFullSync || state.revisionRead != State::RevisionRead::none ||
        !state.snapshot || state.snapshot->pending || !state.snapshot->error.empty())
        return L"星盘或背包正在同步，请稍后重试。";
    if (state.snapshot->battle) return L"战斗中不能更换魔晶。";
    if (!state.snapshot->initialized) return L"请先到导力工房激活星盘。";
    if (state.snapshot->equipmentRules < 1) return L"当前服务器不支持快捷装卸。";
    return {};
}

inline std::wstring equipmentReason(const Snapshot& snapshot,const Crystal& item,int socket) {
    if(socket<0||socket>=7)return L"请选择孔位";
    if(!item.enabled)return L"该魔晶已暂停使用";
    if(!item.durability)return L"魔晶已破损，请先到工房修复";
    if(VariantLocked(item.itemTemplate,snapshot.variantUnlocks))
        return VariantRequirement(FindQuestVariant(item.itemTemplate)->unlockBit);
    if(!snapshot.initialized)return L"星盘尚未激活";
    if(snapshot.profile.empty())return L"未取得星盘线路";
    if((snapshot.openMask&(1<<socket))==0)return L"需在导力工房开孔";
    if(item.itemLevel>snapshot.maxItemLevel)return L"职业阶段不足";
    if(item.minimumGrade>snapshot.sockets[socket].grade)return L"晶孔等级不足";
    if(snapshot.required[socket]>=0&&snapshot.required[socket]!=item.school)return L"属性不符合限定";
    if(item.exclusiveGroup>0)for(int other=0;other<7;++other) {
        const auto& held=snapshot.sockets[other].crystal;
        if(other!=socket && held && held->exclusiveGroup==item.exclusiveGroup)
            return L"与「"+held->name+L"」同类，请替换原孔或先卸下";
    }
    if(item.slot<8)return L"请先领取至背包";
    return {};
}

// 双击只装空孔。明确选中的孔优先，其次保留自由孔给其他属性。
inline int emptySocket(const Snapshot& snapshot, const Crystal& item, int selected) {
    const auto available = [&](int index) {
        return index >= 0 && index < 7 && !snapshot.sockets[index].crystal &&
               equipmentReason(snapshot,item,index).empty();
    };
    if (available(selected)) return selected;
    for (int i=0;i<7;++i) if (snapshot.required[i]>=0 && available(i)) return i;
    for (int i=0;i<7;++i) if (snapshot.required[i]<0 && available(i)) return i;
    return -1;
}

inline std::wstring noEmptySocket(const Snapshot& snapshot, const Crystal& item) {
    std::wstring reason;
    for (int i=0;i<7;++i) {
        if (!(snapshot.openMask & (1<<i))) continue;
        auto message=equipmentReason(snapshot,item,i);
        if (message.empty()) return L"没有合适的空孔。要替换，请把魔晶拖到目标孔。";
        if (reason.empty() || snapshot.required[i]<0 || snapshot.required[i]==item.school)
            reason=message;
    }
    return reason.empty()?L"请先到导力工房开孔。":reason;
}

inline bool sameBagSource(const CrystalDrag& drag, int visible, int page, const Crystal& current) {
    const int slot=physicalBagSlot(visible,page);
    return slot>=8 && drag.slot==visible && drag.page==page && drag.inventorySlot==slot &&
        drag.itemTemplate==current.itemTemplate && drag.identity==current.id && drag.lease==current.lease &&
        (current.id.empty() || current.slot==slot);
}

inline bool sameSocketSource(const State& state, int socket, int page) {
    if (!state.drag || !state.snapshot || socket<0 || socket>=7 || page<0 || page>=5) return false;
    const auto& drag=*state.drag;
    const auto& item=state.snapshot->sockets[socket].crystal;
    return drag.slot==socket && drag.page==page && drag.inventorySlot==-1 && item &&
        !item->id.empty() && drag.identity==item->id && drag.itemTemplate==item->itemTemplate;
}

inline std::string equipPayload(int source,int socket) {
    if ((source!=-1 && (source<8 || source>=108)) || socket<0 || socket>=7) return {};
    return std::to_string(source)+'|'+std::to_string(socket);
}

bool QuickEquip(session::ClientSession&, int visible);
bool Unequip(session::ClientSession&, int socket);
std::wstring DropReason(session::ClientSession&, int socket, int visible);
} // namespace cg::arcane

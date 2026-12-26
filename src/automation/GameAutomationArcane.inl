// Included by GameAutomation.cpp inside its private namespace. No network protocol is built here.
Node ArcaneNumbers(const auto& items)
{
    auto result=Array();
    for (const int value:items) result.push_back(Integer(value));
    return result;
}

Node ArcaneItem(const arcane::Crystal& item)
{
    auto out=Object();
    out["id"]=Integer(item.itemTemplate);
    out["name"]=Wide(item.name);
    out["slot"]=Integer(item.slot);
    out["instance"]=String(item.id);
    out["lease"]=Identity(item.lease);
    out["school"]=Integer(item.school);
    out["points"]=ArcaneNumbers(item.points);
    out["group"]=Integer(item.exclusiveGroup);
    out["minimum_grade"]=Integer(item.minimumGrade);
    out["level"]=Integer(item.itemLevel);
    out["durability"]=Integer(item.durability);
    out["maximum"]=Integer(item.maxDurability);
    out["effect"]=Wide(item.description);
    return out;
}

Node ArcaneStatus(session::ClientSession& session)
{
    const auto& state=session.TacticalProtocol().arcane;
    auto result=Object(), actions=Array();
    result["actions"]=actions;
    const auto* window=ui::WindowRuntime_FindInstance(session,ui::WindowId_Arcane);
    const bool opened=VisibleWindow(window,session);
    const bool workshop=opened && state.workshop;
    result["available"]=Boolean(state.snapshot.has_value());
    result["workshop"]=Boolean(workshop);
    result["busy"]=Boolean(state.busy || state.inventoryDirty || state.forceFullSync ||
        state.revisionRead!=arcane::State::RevisionRead::none || state.workshopPreviewRequested);
    if (!state.snapshot) return result;
    const auto& s=*state.snapshot;
    const auto& scene=session.WorldScene();
    const int focus=session.UiFrame().extension.focusedWindow;
    const bool idle=arcane::CanOperate(session) && !result["busy"].as<bool>() && !s.pending &&
        s.error.empty() && !s.battle && !state.drag && scene.npcDialog.type<0 &&
        !scene.map.waitingForRectangleData && !scene.movement.pathCount && !scene.movement.pendingDirectionCount &&
        !scene.movement.pathRebuildPending && !scene.movement.transitionRequestPending &&
        !scene.movement.directionalTransitionPending && !scene.map.movementStepXBits && !scene.map.movementStepYBits &&
        !script::getAutoCopliotState(session);
    const bool shop=idle && workshop && s.workshopAvailable &&
        (focus==ui::WindowId_Arcane || !VisibleWindow(ui::WindowRuntime_FindInstance(session,focus),session));
    const bool field=idle && !opened && !state.workshop && ActionFieldReady(session) && arcane::equipmentBlocked(state).empty();
    result["ready"]=Boolean(idle);
    result["initialized"]=Boolean(s.initialized);
    result["error"]=String(s.error);
    result["session"]=Identity(s.session);
    result["revision"]=Identity(s.revision);
    result["catalog"]=Unsigned(s.catalog);
    result["materials"]=ArcaneNumbers(s.materials);
    result["profile"]=String(s.profile);
    result["max_grade"]=Integer(s.maxSocketGrade);
    result["max_level"]=Integer(s.maxItemLevel);
    result["starter_count"]=Integer(s.starterCount);
    if(s.mpCapacity) {
        auto mp=Object();
        mp["native"]=Boolean(s.mpCapacity->native);
        mp["base"]=Integer(s.mpCapacity->base);
        mp["maximum"]=Integer(s.mpCapacity->maximum);
        mp["parts"]=ArcaneNumbers(s.mpCapacity->parts);
        mp["gains"]=ArcaneNumbers(s.mpCapacity->gains);
        result["mp"]=mp;
    }
    auto lines=Array(), sockets=Array(), spells=Array(), bag=Array();
    for(const auto& chain:s.chains) lines.push_back(ArcaneNumbers(chain));
    result["chains"]=lines;
    const auto token=std::to_string(s.session)+"/"+std::to_string(s.revision)+"/"+std::to_string(s.catalog)+"/"+
        std::to_string(opened ? window->generation : 0)+"/";
    const auto offer=[&](const std::string& kind,int socket,int slot,int item,const std::string& ref,
                         const std::array<int,7>& cost, const std::wstring& name) {
        auto o=Object();
        o["kind"]=String(kind); o["socket"]=Integer(socket); o["slot"]=Integer(slot);
        o["item"]=Integer(item); o["name"]=Wide(name); o["cost"]=ArcaneNumbers(cost);
        std::string key=token+kind+"/"+std::to_string(socket)+"/"+std::to_string(slot)+"/"+std::to_string(item)+"/"+ref;
        for(int i=0;i<7;++i) key+="/"+std::to_string(s.materials[i])+","+std::to_string(cost[i]);
        o["handle"]=String(std::move(key));
        actions.push_back(o);
    };
    if(shop) {
        offer("arcane_close",-1,-1,0,"",{},L"离开工房");
        if(!s.initialized && s.activationRules)offer("arcane_activate",-1,-1,0,"",{},L"激活星盘");
    }
    for(int i=0;i<7;++i) {
        const auto& v=s.sockets[i];
        const bool open=(s.openMask&(1<<i))!=0;
        auto row=Object();
        row["socket"]=Integer(i); row["grade"]=Integer(v.grade); row["open"]=Boolean(open);
        row["required"]=Integer(s.required[i]); row["status"]=Integer(v.status);
        row["crystal"]=v.crystal?ArcaneItem(*v.crystal):Null();
        sockets.push_back(row);
        if(field && open && v.crystal) offer("arcane_unequip",i,-1,v.crystal->itemTemplate,v.crystal->id,{},v.crystal->name);
        if(shop && s.initialized) {
            const auto& cost=open?v.upgradeCost:v.openCost;
            if((open?v.grade<s.maxSocketGrade:i>0) && std::any_of(cost.begin(),cost.end(),[](int n){return n>0;}))
                offer(open?"arcane_upgrade_quote":"arcane_unlock_quote",i,-1,0,"",cost,open?L"升级晶孔":L"开孔");
        }
    }
    result["sockets"]=sockets;
    for(const auto& spell:s.spells) {
        auto row=Object();
        row["tech"]=Integer(spell.tech);row["name"]=Wide(spell.name);row["available"]=Boolean(spell.available);
        row["required"]=ArcaneNumbers(spell.required);row["mp"]=Integer(spell.mp);
        row["cast"]=Integer(spell.cast);row["area"]=Wide(spell.area);row["effect"]=Wide(spell.effect);
        spells.push_back(row);
    }
    result["spells"]=spells;
    for(int slot=8;slot<28;++slot) {
        const auto* item=arcane::InventoryCrystal(session,slot);
        if(!item)continue;
        auto row=ArcaneItem(*item);
        const auto actual=arcane::physicalBagSlot(slot,session.UiFrame().native.business.bagCurrentPage);
        row["slot"]=Integer(actual);
        const auto version=scene.playerItems[slot].observationVersion;
        row["version"]=Identity(version);
        auto restrictions=Array();
        for(int i=0;i<7;++i) {
            const auto reason=arcane::EquipRestriction(s,*item,i);
            restrictions.push_back(Wide(reason));
            if(!field || !version || !reason.empty())continue;
            const auto& previous=s.sockets[i].crystal;
            if(previous && previous->itemTemplate==item->itemTemplate)continue;
            offer(previous?"arcane_replace":"arcane_equip",i,actual,item->itemTemplate,
                item->id+"/"+std::to_string(item->lease)+"/"+std::to_string(version)+"/"+(previous?previous->id:""),{},item->name);
        }
        row["restrictions"]=restrictions;
        bag.push_back(row);
    }
    result["bag"]=bag;
    if(shop && s.initialized) {
        for(const auto& item:s.exchange)if(item.matchesCraftFilter(-1))
            offer("arcane_craft_quote",-1,-1,item.itemTemplate,"",item.cost,item.name);
        for(const auto& row:arcane::RepairItems(s)) {
            const auto& item=*row.item;
            offer("arcane_repair_quote",row.socket,item.slot,item.itemTemplate,item.id,item.repairCost,item.name);
        }
        if(arcane::CanConfirmWorkshop(state)) {
            const auto& p=*s.preview;
            const std::string kind=p.kind=="buy"?"craft":p.kind=="open"?"unlock":p.kind;
            int slot=-1;
            std::wstring name;
            if(kind=="repair")for(const auto& row:arcane::RepairItems(s))
                if(row.item->id==state.selectedCrystal){slot=row.item->slot;name=row.item->name;}
            if(kind=="craft")for(const auto& item:s.exchange)if(item.itemTemplate==p.target)name=item.name;
            offer("arcane_"+kind+"_confirm",p.socket,slot,kind=="craft"||kind=="repair"?p.target:0,
                state.confirmPayload,p.cost,name);
        }
    }
    return result;
}

Node ArcaneAction(session::ClientSession& session,const Node& args)
{
    Keys(args,{"expected_floor","expected_x","expected_y","handle"});
    if(!MatchesFieldOrigin(session,args))return Failure("STALE_POSITION","星盘操作位置已变化");
    auto& state=session.TacticalProtocol().arcane;
    const auto current=ArcaneStatus(session);
    for(const auto& o:current["actions"]) {
        if(Text(o["handle"])!=Text(args["handle"]))continue;
        const auto kind=Text(o["kind"]);
        const int socket=Int(o["socket"]),slot=Int(o["slot"]),item=Int(o["item"]);
        bool ok=false;
        if(kind=="arcane_close") {
            ui::CgWindowClose(session,ui::WindowId_Arcane);
            return Success("applied");
        }
        if(kind=="arcane_activate")ok=arcane::Activate(session);
        else if(kind=="arcane_unequip")ok=arcane::Unequip(session,socket);
        else if(kind=="arcane_equip" || kind=="arcane_replace") {
            const int visible=slot-session.UiFrame().native.business.bagCurrentPage*20;
            arcane::RememberCrystalDrag(session,visible);
            if(!arcane::DropReason(session,socket,visible).empty()) {
                state.drag.reset();
                return Failure("STALE_ARCANE","拖放条件已变化");
            }
            ok=arcane::DropCrystal(session,socket,visible);
        } else if(kind.ends_with("_confirm"))ok=arcane::ConfirmChange(session);
        else {
            state.workshopPreviewRequested=false;
            state.confirmPayload.clear();
            if(kind=="arcane_craft_quote") {
                state.tab=2;state.school=-1;state.selectedTemplate=item;
                ok=arcane::PreviewBuy(session);
            } else if(kind=="arcane_repair_quote") {
                for(const auto& row:arcane::RepairItems(*state.snapshot))
                    if(row.socket==socket && row.item->slot==slot && row.item->itemTemplate==item) {
                        state.tab=4;state.selectedCrystal=row.item->id;
                        ok=arcane::PreviewRepair(session);break;
                    }
            } else {
                state.tab=3;state.socket=socket;
                ok=kind=="arcane_unlock_quote"?arcane::PreviewUnlock(session):arcane::PreviewUpgrade(session);
            }
        }
        return ok ? Success("queued") : Failure("ARCANE_UNAVAILABLE","星盘操作未成功排队");
    }
    return Failure("STALE_ARCANE","晶孔、物品、工房报价或版本已变化");
}

// 玩家桥只接受客户端现场枚举的选项。模型不传底层窗口编号、装备槽或命令。
import {createHash} from 'node:crypto';
const hash=x=>createHash('sha256').update(JSON.stringify(x),'utf8').digest('hex').slice(0,24);
const labels=new Map([[4,'是'],[8,'否'],[32,'下一步'],[1,'确定'],[2,'取消']]);
const stats=c=>Object.fromEntries(['attack','defense','agility','max_hp','max_mp'].filter(k=>Number.isFinite(c?.[k])).map(k=>[k,c[k]]));
const item=i=>i&&({id:i.id,type:i.type,image:i.image,level:i.level,count:i.count,version:i.version,slot:i.slot});
const list=z=>z.inventory?.items??[];
const at=(z,slot)=>list(z).find(i=>i.slot===slot);
// 客户端只枚举已占用槽。非堆叠物品原 count 常为 0，保留原值，统一另算有效数量。
export function inventoryItems(items) {
  return items?.filter(i=>i && Number.isSafeInteger(i.slot) && i.slot>=0 &&
    Number.isSafeInteger(i.id) && i.id>=0 && i.used!==0 && i.used!==false)
    .map(i=>({...i,equipment:i.slot<8,quantity:Number.isSafeInteger(i.count)&&i.count>0?i.count:1}));
}
export function quantities(z,equipment=false) {
  const totals={};
  for(const i of inventoryItems(list(z))) if(i.equipment===equipment)
    totals[i.id]=(totals[i.id]??0)+i.quantity;
  return totals;
}
export const delta=(a,b)=>[...new Set([...Object.keys(a),...Object.keys(b)])].map(k=>({id:Number(k),change:(b[k]??0)-(a[k]??0)})).filter(x=>x.change);

// 只比较最后一份野外快照与战后首次回图。结算窗口不是终点，不推断胜负或来源。
export function battleAudit() {
  let field, battle, latest, completed=0;
  const point=r=>({event_seq:r.event_seq,...Object.fromEntries(['floor','x','y','level','experience','hp','mp']
    .filter(k=>Number.isSafeInteger(r.state[k])).map(k=>[k,r.state[k]]))});
  const bag=r=>r.state.inventory_available!==false && Array.isArray(r.state.items)
    ? quantities({inventory:r.state}) : null;
  return {
    snapshot(r) {
      const s=r.state;
      if(s.in_battle===true && !battle)battle={start:r.event_seq,prior:field};
      if(s.phase!=='field'||s.in_battle!==false||s.stable_field===false)return;
      if(battle){
        const prior=battle.prior, old=prior&&bag(prior), current=bag(r);
        latest={first_battle_seq:battle.start,from:prior?point(prior):null,to:point(r),
          items:old&&current?delta(old,current):null,attribution:'unverified'};
        completed++;
        battle=null;
      }
      field=r;
    },
    summary:()=>({completed,latest,in_progress:!!battle})
  };
}

// 仅匹配已核对的 Event 末页。326 也用于普通 Window，单独的确定按钮不能证明剧情结束。
function terminalPage(z,o) {
  const d=z.dialogue,p=z.map,n=p.nearby_npcs?.find(v=>v.id===d.target);
  return o.button===1 && d.request===326 && d.type===0 && d.buttons?.length===1 && d.buttons[0]===1 &&
    d.options?.length===0 && p.floor===11015 && n?.name==='测试者' && n.x===54 && n.y===2 &&
    d.lines?.join('').replace(/\s/gu,'')==='幸运将伴随戒指跟着你' &&
    z.inventory?.available && quantities(z)[18218]>=1;
}
export function closeProof(a,result) {
  const c=result?.close_requested;
  return !!(a.terminal && result.status==='queued' && c && c.request===a.request && c.target===a.object &&
    c.generation===a.generation && c.button===1);
}
export const identity=z=>hash([z.sessionKey,z.playtest_binding?.connection,z.playtest_binding?.entry,z.playtest_binding?.registration]);
export const mapAxes={x_plus:'up_right',y_plus:'down_right',x_minus:'down_left',y_minus:'up_left'};
export function story(z,cfg) {
  const d=z.dialogue??{},p=z.map??{},out=[];
  const state={client_supported:d.reply_supported===true,bridge_supported:false,authorized:false,choices:out};
  if(!d.active || z.phase!=='dialogue' || d.kind!=='ordinary' || !d.reply_supported ||
      ![0,2,10].includes(d.type) || ![326,327].includes(d.request) || !Number.isSafeInteger(d.generation) ||
      !Number.isSafeInteger(d.target) || z.shop?.active || z.battle?.active) return state;
  const targets=(p.nearby_npcs??[]).filter(n=>n.id===d.target);
  const n=targets[0];
  if(targets.length!==1 || p.nearby_npcs.filter(q=>q.x===n.x&&q.y===n.y).length!==1) return state;
  const page=hash([identity(z),p.floor,n.id,d.type,d.request,d.generation,d.lines,d.buttons,d.options]);
  // 仅经操作员审阅的无费用剧情。专用服务窗口及敏感语句永不走剧情授权。
  const reviewed=cfg.npcs.some(q=>q.story_safe===true && q.floor===p.floor && n.x===q.x && n.y===q.y && n.name===q.name);
  const sensitive=/支付|收取|金币|魔币|费用|售价|花费|扣除|购买|出售|兑换|交易|交出|销毁|丢弃|消耗|永久|不可逆|无法撤销|转职|就职|遗忘|删除|绑定|賣|交換|[0-9]+\s*[ＧG]/u.test([...(d.lines??[]),...(d.options??[]).map(v=>v.text)].join(''));
  const enabled=cfg.long && cfg.allow.includes('story_reply') && reviewed && !sensitive;
  function push(label,raw) {
    out.push({kind:'story_reply',option_id:'q'+page+'_'+out.length,order:out.length+1,name:label,available:true,permitted:enabled,...raw});
  }
  for(const key of d.buttons??[]) if(labels.has(key))push(labels.get(key),{button:key});
  for(const o of d.options??[]) if(Number.isSafeInteger(o.row)&&o.row>=0&&o.text?.trim())push(o.text,{row:o.row});
  state.bridge_supported=out.length>0;state.authorized=state.bridge_supported&&enabled;
  if(!state.authorized)state.reason=sensitive?'protected_choice':!reviewed?'npc_not_reviewed':'not_granted';
  return state;
}
// 记忆仅存在于当前连接、当前地图。未出现过的地图标注绝不送给模型。
export function destinations(z,memory) {
  const p=z.map;
  if(!p || !z.checked_route || !p.route_limit)return [];
  const key=JSON.stringify([identity(z),p.floor,p.id,p.name,p.width,p.height]);
  if(memory.key!==key){memory.key=key;memory.seen=new Map();}
  const seen=memory.seen, visible=new Set();
  const remember=(kind,k,t)=>{
    visible.add(k);
    seen.set(k,{kind,x:t.x,y:t.y,name:kind==='npc'?t.name:kind==='stairs'?'楼梯':'传送点'});
  };
  for(const n of p.visible_npcs??[])if(n.name)remember('npc','n'+n.id,n);
  for(const t of p.landmarks??[])if(['stairs','visible_transition'].includes(t.kind))remember(t.kind,'p'+t.x+'_'+t.y,t);
  while(seen.size>128)seen.delete(seen.keys().next().value);
  return [...seen].map(([k,v])=>({...v,source:visible.has(k)?'visible':'last_seen',
    distance:Math.max(Math.abs(v.x-p.x),Math.abs(v.y-p.y)),key:k}))
    .sort((a,b)=>a.distance-b.distance);
}
export function fieldExtras(z,cfg,add,points) {
  if(!cfg.long || !z.can_act || z.map?.copilot) return;
  if(z.checked_route && cfg.allow.includes('walk')){
    for(const t of points){
      if(t.distance<2||t.distance>z.map.route_limit+1)continue;
      const id='g'+hash([identity(z),z.map.floor,t.key,t.x,t.y,t.name]);
      t.option_id=id;
      add({kind:'walk',permitted:true,option_id:id,approach:true,x:t.x,y:t.y,name:t.name,source:t.source});
    }
    for(const [i,[x,y]] of (z.map.short_destinations??[]).entries())
      add({kind:'walk',permitted:true,option_id:'w'+i,x,y});
  }
  if(!z.checked_equipment || !z.inventory?.available) return;
  const slot2=at(z,2);
  const eligible=i=>i?.equip_slot===2 && i.version && i.version!=='0' && i.count<=1;
  function offer(kind,src,dst,previous) {
    if(!cfg.allow.includes(kind))return;
    const impact={source:src.slot,destination:dst,previous:previous?.name??null,previous_to:previous?src.slot:null,
      level:src.level,job_requirement:src.job_requirement,job:z.character.job,attributes:stats(z.character)};
    add({kind,permitted:true,name:src.name,impact,option_id:'e'+hash([identity(z),kind,item(src),dst,item(previous)])});
  }
  if(eligible(slot2)){
    const limit=Math.min(100,8+20*(z.inventory.bag_pages||1));
    let dst=8;while(dst<limit && at(z,dst))dst++;
    if(dst<limit)offer('unequip',slot2,dst);
  }
  if(at(z,3) || (slot2&&!eligible(slot2))) return;
  for(const i of list(z)) if(i.slot>=8&&i.slot<100&&eligible(i)&&i.id!==slot2?.id)
    offer(slot2?'replace':'equip',i,2,slot2);
}
export const equipment=kind=>['equip','unequip','replace'].includes(kind);
export function equipmentBody(z,o){
  const {source,destination:target}=o.impact;
  return {source,target,source_version:at(z,source).version,target_version:at(z,target)?.version??'0'};
}
export function before(a,z,o) {
  if(['talk','story_reply','walk'].includes(o.kind)||equipment(o.kind)) a.context=identity(z);
  if(o.kind==='talk')a.generation=z.dialogue?.generation;
  if(o.kind==='story_reply') Object.assign(a,{generation:z.dialogue.generation,object:z.dialogue.target,request:z.dialogue.request,terminal:terminalPage(z,o),
    quantities:z.inventory?.available?quantities(z):null,wearing:z.inventory?.available?quantities(z,true):null});
  if(equipment(o.kind))Object.assign(a,{src:item(at(z,o.impact.source)),dst:o.impact.destination,old:item(at(z,o.impact.destination)),attrs:stats(z.character)});
}
export function fieldEvidence(a,z,now=Date.now()) {
  const p=z.map,d=z.dialogue;
  if(a.kind==='story_reply'){
    if(!a.context || a.context!==identity(z))return;
    const known=!!(a.quantities && z.inventory?.available);
    const changes=known?delta(a.quantities,quantities(z)):[];
    a.changes={items:changes,inventory_known:known,map_changed:p?.floor!=null && p.floor!==a.from.floor};
    if(known && a.wearing)a.changes.equipment=delta(a.wearing,quantities(z,true));
    if(d?.active && d.target===a.object && d.generation && d.generation!==a.generation && z.phase==='dialogue')
      return 'next_page_visible';
    if(!p||p.moving||p.transition_pending||p.waiting_for_map||p.copilot||d?.active||z.phase!=='field'||
       z.battle?.active||z.shop?.active||!z.inventory?.available){
      a.settling=undefined;return;
    }
    const signature=JSON.stringify([p.floor,p.x,p.y,changes,a.changes.equipment,z.focused_window]);
    if(a.settling!==signature){a.settling=signature;a.since=now;a.samples=0;return;}
    if(++a.samples<2 || now-a.since<450)return;
    if(a.changes.map_changed)return 'map_changed';
    if(changes.length)return 'inventory_changed';
    if(a.localClose)return 'dialogue_closed_locally';
    if(a.terminal && a.closeConfirmed && known && z.focused_window===-1 && d?.active===false &&
       p.x===a.from.x && p.y===a.from.y && quantities(z)[18218]>=1 &&
       p.nearby_npcs?.some(n=>n.id===a.object && n.name==='测试者' && n.x===54 && n.y===2))
      return 'dialogue_closed_locally';
    return;
  }
  if(a.kind==='walk'){
    if(p)a.last_position={floor:p.floor,x:p.x,y:p.y};
    if(z.battle?.active||z.phase==='battle_transition'||z.phase==='battle_ending')return 'encounter_visible';
    if(d?.active)return 'interrupted_dialogue';
    if(!p||p.transition_pending||p.waiting_for_map||p.moving||p.copilot)return;
    if(z.phase!=='field')return p.walk_status==='window'?'walk_stopped_window':undefined;
    if(p.floor!==a.from.floor)return 'map_changed';
    if(p.x===a.x&&p.y===a.y)return 'destination_visible';
    if(['blocked','timeout','cancelled','manual_override','window','transition','encounter'].includes(p.walk_status))
      return 'walk_stopped_'+p.walk_status;
    return;
  }
  if(equipment(a.kind)){
    if(z.phase!=='field'||!z.inventory?.available||p?.floor!==a.from.floor)return;
    const moved=at(z,a.dst),back=at(z,a.src.slot);
    const same=(x,y)=>x&&y&&['id','type','image','level','count'].every(k=>x[k]===y[k]);
    if(!same(moved,a.src)||(a.old?!same(back,a.old):!!back))return;
    const current=stats(z.character), sig=JSON.stringify(current);
    if(a.settling!==sig){a.settling=sig;return;}
    a.changes={from:a.src.slot,to:a.dst,id:a.src.id,previous_to:a.old?a.src.slot:null,
      before:a.attrs,after:current,matched_by:moved.version===a.src.version?'item_version':'slot_and_template'};
    return 'equipment_visible';
  }
}

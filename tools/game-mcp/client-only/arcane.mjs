// 星盘只消费客户端已核验的原生选项。向模型隐藏实例租约、内部命令和报价载荷。
import {createHash} from 'node:crypto';
import {identity} from './field.mjs';
const hash=x=>createHash('sha256').update(JSON.stringify(x),'utf8').digest('hex').slice(0,24);
export const currencies=['地','水','火','风','时','空','幻'];
export const paid=['arcane_unlock','arcane_upgrade','arcane_craft','arcane_repair'];
export const permissions=['arcane_view','arcane_activate','arcane_close','arcane_equip','arcane_replace','arcane_unequip',...paid];
export const vector=a=>Array.isArray(a)&&a.length===7&&a.every(n=>Number.isSafeInteger(n)&&n>=0);
export const zeros=()=>Array(7).fill(0);
const same=(a,b)=>JSON.stringify(a)===JSON.stringify(b);
const base=k=>k.replace(/_(quote|confirm)$/u,'');
const target=o=>[base(o.kind),base(o.kind)==='arcane_craft'?-1:o.socket,o.slot,o.item,o.cost];
const tag=(z,o)=>hash([identity(z),z.arcane.session,z.arcane.catalog,z.arcane.revision,o.handle]);
export function affordable(budget,spent,balance,cost){
  return !!budget && [spent,balance,cost,budget.once,budget.total,budget.reserve].every(vector) &&
    cost.every((n,i)=>n<=budget.once[i] && n<=budget.total[i]-spent[i] && n<=balance[i]-budget.reserve[i]);
}
const clean=i=>{
  if(!i)return null;
  const {instance,lease,...visible}=i;
  if(instance)visible.instance_tag=hash([instance,lease]);
  return visible;
};
export function projectArcane(z,cfg,book,add){
  if(!cfg.long || !cfg.allow.includes('arcane_view'))return undefined;
  const s=z.arcane;
  if(!s?.available)return {available:false};
  const {actions,session,sockets,bag,...info}=s;
  const out={...info,schools:currencies,sockets:sockets.map(o=>({...o,crystal:clean(o.crystal)})),
    bag:bag.map(clean),spent:book.spent,budget:cfg.fragments,options:[]};
  if(!s.ready || s.busy || z.battle?.active || z.dialogue?.active || z.shop?.active ||
    !(z.phase==='field'||(s.workshop&&z.phase==='window')))return out;
  for(const o of actions){
    const permission=base(o.kind);
    if(!permissions.includes(permission)||!cfg.allow.includes(permission))continue;
    const confirm=o.kind.endsWith('_confirm');
    if(confirm && (!book.quote || book.quote!==tag(z,o)))continue;
    const ok=!paid.includes(permission)||affordable(cfg.fragments,book.spent,s.materials,o.cost);
    const {handle,...publicFields}=o;
    const option={...publicFields,option_id:'a'+tag(z,o),permitted:true,affordable:ok,
      stage:confirm?'confirm':o.kind.endsWith('_quote')?'request_quote':'apply'};
    if(o.socket>=0 && o.kind!=='arcane_craft_confirm')option.previous=s.sockets[o.socket]?.crystal?.name??null;
    if(!ok)option.reason='FRAGMENT_BUDGET';
    if(permission==='arcane_activate')option.starter_count=s.starter_count;
    if(permission==='arcane_craft')option.socket=-1;
    out.options.push(option);
    add({...option,handle});
  }
  return out;
}
const amount=(z,id)=>z.inventory?.items?.filter(i=>i.id===id).reduce((n,i)=>n+Math.max(i.count||0,1),0)??0;
const effects=s=>s.spells.filter(i=>i.available).map(i=>i.tech);
export function rememberArcane(a,z,o){
  const s=z.arcane, socket=s.sockets[o.socket];
  const existing=socket?.crystal;
  Object.assign(a,{context:identity(z),arcaneSession:hash(s.session),rev:s.revision,subject:target(o),
    oldId:existing?.id,oldGrade:socket?.grade,balance:s.materials,known:effects(s),quantity:amount(z,o.item),
    oldQuantity:amount(z,existing?.id),fragments:o.kind.endsWith('_confirm')?o.cost:undefined});
}
export function arcaneEvidence(a,z,book){
  const s=z.arcane;
  if(!s?.available || identity(z)!==a.context || hash(s.session)!==a.arcaneSession ||
     z.map?.floor!==a.from.floor || z.battle?.active || s.busy || !s.ready)return;
  const [kind,index,slot,id,cost]=a.subject;
  if(a.kind==='arcane_close')return !s.workshop&&z.phase==='field'?'workshop_closed':undefined;
  if(a.kind.endsWith('_quote')){
    const confirm=s.actions.find(o=>o.kind===kind+'_confirm'&&same(target(o),a.subject));
    if(!confirm||s.revision!==a.rev||!same(a.balance,s.materials))return;
    book.quote=tag(z,confirm);
    a.changes={cost,subject:a.subject.slice(0,4)};
    return 'arcane_quote_visible';
  }
  if(s.revision===a.rev || !z.inventory?.available)return;
  const socket=s.sockets[index],current=socket?.crystal;
  const matches=kind==='arcane_activate'?s.initialized:
    kind==='arcane_unlock'?socket?.open:
    kind==='arcane_upgrade'?socket?.grade===a.oldGrade+1:
    kind==='arcane_craft'?amount(z,id)>a.quantity:
    kind==='arcane_repair'?(()=>{const i=index>=0?current:s.bag.find(v=>v.slot===slot);
      return i?.id===id&&i.durability===i.maximum;})():
    kind==='arcane_unequip'?!current&&amount(z,a.oldId)>a.oldQuantity:
    current?.id===id && amount(z,id)<a.quantity && (!a.oldId || amount(z,a.oldId)>a.oldQuantity);
  if(!matches)return;
  if(a.fragments && (!vector(s.materials)||!s.materials.every((n,i)=>n===a.balance[i]-cost[i])))return;
  const active=effects(s);
  a.changes={socket:index,grade:socket?.grade,item:current?.id??null,subject_item:id,materials:s.materials,
    unlocked:active.filter(t=>!a.known.includes(t)),lost:a.known.filter(t=>!active.includes(t))};
  return 'arcane_change_visible';
}

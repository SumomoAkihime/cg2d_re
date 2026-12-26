// 无游戏连接。合成标注、移动和战斗回执，用实际调度器核对安全边界。
import assert from 'node:assert/strict';
import {setTimeout as delay} from 'node:timers/promises';
import {createAtlas,navigator} from './navigation.mjs';
import {toolRegistry} from './pilot.mjs';

const atlasData={version:1,maps:{1:[300,180,'城内'],2:[60,40,'郊外'],3:[25,25,'村子'],4:[6,6,'无路']},
 actors:[[1,220,41,'护士'],[3,22,1,'护士']],edges:[[1,11,10,2,5,5],[2,7,6,3,5,1]],
 manual:[[1,21,12,['收费站']]]};
const atlas=createAtlas(atlasData), p={floor:1,x:10,y:10};
assert.equal(atlas.list(p,{query:'护士',global:true,limit:1}).next_offset,1);
assert.equal(atlas.list(p,{query:'护士'}).total,1);
assert.equal(atlas.list(p,{kind:'entrance'}).items.find(t=>t.x===21).automatic,false);
assert.equal(atlas.route(p,{floor:3,kind:'map'}).length,2);
assert.throws(()=>atlas.route({floor:3,x:5,y:1},p),/NO_FIXED_ROUTE/);
assert.throws(()=>atlas.target(p,{floor:1,x:300,y:0}),/OUT_OF_BOUNDS/);
assert.throws(()=>atlas.target(p,{point_id:'n0',x:5}),/AMBIGUOUS_TARGET/);
const cfg={long:true,allow:['step','walk','navigate','cross_map'],interval_ms:100};
assert.equal(toolRegistry('r',{...cfg,allow:['step','walk']}).size,6);
assert.equal(toolRegistry('r',cfg).size,13);
function fixture(auto=true){
  const map={...p,id:0,landmarks:[{kind:'stairs',x:11,y:10}]};
  const r={revision:1,z:{checked_navigation:true,phase:'field',map,can_act:true,battle:{active:false}},
    view:{state_version:1},opts:new Map([['s',{kind:'step',x:11,y:10,permitted:true,option_id:'s'}]])};
  const sent=[], receipts=new Map();
  let revoked=false,cancelled=0,ms=0;
  const nav=navigator({cfg:auto?cfg:{...cfg,allow:cfg.allow.slice(0,-1)},atlasData,gate(){if(revoked)throw Object.assign(Error(),{pilot:'REVOKED'});},
    observe:async()=>r,preview:async()=>[[map.x+1,map.y]],receipt:id=>receipts.get(id),
    async send(_,leg){sent.push(leg);const a={status:'submitted',kind:leg.kind,action_id:'a'+sent.length};receipts.set(a.action_id,a);return a;},
    cancel:async()=>{cancelled++;},now:()=>Date.now()+ms,log(){},clock:fn=>fn()});
  const call=(name,args={})=>nav.call('map_'+name,args);
  return {r,map,sent,receipts,call,revoke:()=>{revoked=true;},count:()=>cancelled,expire:()=>{ms+=31000;}};
}
const far={x:213,y:20};
{
  const f=fixture(false);
  await assert.rejects(f.call('route',{floor:3}),/CROSS_MAP_NOT_AUTHORIZED/);
  await assert.rejects(f.call('navigate',{}),/STALE_ROUTE/);
  const start=await f.call('route',far);f.expire();
  await assert.rejects(f.call('navigate',start),/STALE_ROUTE/);
  const v=await f.call('route',far);f.r.view.state_version++;
  await assert.rejects(f.call('navigate',v),/STALE_ROUTE/);
  assert.equal(f.sent.length,0);
}
{
  const f=fixture(), plan=await f.call('route',far),j=await f.call('navigate',plan);
  assert.equal((await f.call('navigate',plan)).navigation_id,j.navigation_id);
  await f.call('cancel',j);await f.call('cancel',j);
  assert.equal(f.count(),1);assert.equal(f.sent.length,1);
}
const landing=fixture(),revoked=fixture(),manual=fixture(),auto=fixture();
await landing.call('navigate',await landing.call('route',{floor:3}));
Object.assign(landing.receipts.get('a1'),{status:'observed',evidence:'map_changed'});
Object.assign(landing.map,{floor:2,x:2,y:2});
await revoked.call('navigate',await revoked.call('route',far));revoked.revoke();
for(const f of [manual,auto]){
  await f.call('navigate',await f.call('route',{...far,auto_resume:f===auto}));
  Object.assign(f.receipts.get('a1'),{status:'observed',evidence:'encounter_visible'});
  f.r.z.battle.active=true;
}
await delay(700);
assert.equal((await landing.call('progress')).reason,'UNEXPECTED_LANDING');
assert.equal((await revoked.call('progress')).reason,'REVOKED');
for(const f of [manual,auto]){
  assert.equal((await f.call('progress')).status,'battle');
  f.r.z.battle.active=false;f.map.x=15;f.map.y=11;
}
await delay(1200);
assert.equal((await manual.call('progress')).reason,'AFTER_BATTLE');
assert.equal(manual.sent.length,1);
await manual.call('resume',await manual.call('progress'));
for(const f of [manual,auto]){
  assert.equal(f.sent.length,2);
  assert.deepEqual(f.sent[1].path,[[16,11]]);
  await f.call('cancel',await f.call('progress'));
}
console.log('导航离线检查通过。覆盖授权、分页同名、单向多跳、过期、重复提交、取消、撤销、错误落地和战后偏移续走。');

// 脱敏用例，只模拟桥收到的可见状态和返回值，不连接游戏。
import assert from 'node:assert/strict';
import {readFileSync,writeFileSync,mkdtempSync} from 'node:fs';
import {resolve,join} from 'node:path';
import {parseArgs} from 'node:util';
import {createPilot} from './pilot.mjs';
import {affordable,arcaneEvidence,projectArcane,rememberArcane,zeros} from './arcane.mjs';
import {inventoryItems,quantities,battleAudit,closeProof,story,fieldEvidence,destinations,fieldExtras,identity} from './field.mjs';
import {replayJournal} from './task.mjs';
const {values:{work}}=parseArgs({options:{work:{type:'string'}}});
assert(work);
const {sessions,snapshots}=JSON.parse(readFileSync(new URL('./fixtures/snapshots.json',import.meta.url),'utf8'));
const z=structuredClone(snapshots.nurse);
const binding={account_tag:'123',endpoint:'127.0.0.1:25887',registration:3,slot:1,line:0};
z.playtest_binding={...binding,connection:'c',entry:'e'};
const npc=z.map.nearby_npcs[0];npc.name='引导员';
const cfg={run:'demo',long:true,character:z.character.name,allow:['step','talk','story_reply','walk','equip','replace','arcane_view','arcane_activate','arcane_craft'],
  binding,interval_ms:100,retries:0,npcs:[{...npc,floor:z.map.floor,story_safe:true}],budget:{once:0,total:0,reserve:0},max_actions:Infinity};
const grant={task_id:'test',grant:'x',revision:1,state:'running'};
let clock=100,writes=0,reject=false,network=false;
const events=[];
function open(prior={seq:0}){
 const raw={async call(method){
  const ok=result=>({value:{result:{...result,ok:true}}});
  if(method==='client.sessions')return ok(sessions);
  if(method==='playtest.snapshot')return ok(z);
  assert.equal(method,'field.turn');writes++;
  if(reject)return {isError:true,value:{result:{ok:false,error:{code:'NPC_NOT_FOUND'}}}};
  if(network)return {isError:true,value:{delivery:'unknown',error:{code:'PIPE_LOST'}}};
  return ok({status:'queued'});
 }};
 const api=createPilot(raw,cfg,{state:prior,marker:()=>false,control:()=>grant,grant,signal:new AbortController().signal,now:()=>clock,
  record:(event,data)=>events.push({event,...structuredClone(data)})});
 return async(method,args={})=>(await api.call(method,{run_id:cfg.run,...args})).value;
}
async function talk(){
 const call=open(),v=await call('observe'),o=v.field_actions.find(i=>i.kind==='talk');
 assert(o);
 const args={expected_version:v.state_version,option_id:o.option_id,action_id:v.action_id};
 const r=await call('act',args);
 return {r,call,args};
}
const page=()=>({active:true,kind:'ordinary',request:327,type:2,target:npc.id,generation:5,
  buttons:[4,8,32,1,2],lines:['请选择'],options:[{row:0,text:'第一项'}],reply_supported:true});
const first=await talk();
assert.equal(first.r.status,'submitted');
clock+=9600;z.notice='不能归因的非弹窗文字';
const lookup={action_id:first.r.action_id};
assert.equal((await first.call('receipt',lookup)).status,'submitted');
assert.equal((await first.call('act',first.args)).status,'submitted');
assert.equal(writes,1);
const saved=events.find(e=>e.event==='intent').recovery;
z.phase='dialogue';z.dialogue=page();
const resumed=open({incomplete:true,history:new Map([['a1',{...saved,run_id:'earlier'}]]),seq:9});
assert.equal((await resumed('receipt',lookup)).evidence,'dialogue_visible');
assert.equal(writes,1);
const reply=story(z,cfg);
assert.deepEqual(reply.choices.map(x=>x.name),['是','否','下一步','确定','取消','第一项']);
assert(reply.authorized);
z.dialogue.generation++;assert.notEqual(reply.choices[0].option_id,story(z,cfg).choices[0].option_id);
z.dialogue.lines=['支付 10 金币'];assert(!story(z,cfg).authorized);
z.dialogue.request=329;assert(!story(z,cfg).bridge_supported);
z.phase='field';z.dialogue={active:false};
reject=true;assert.equal((await talk()).r.status,'rejected');reject=false;
const silent=await talk();clock+=21000;assert.equal((await silent.call('receipt',lookup)).status,'unknown');
network=true;const lost=await talk();const count=writes;assert.equal((await lost.call('receipt',lookup)).status,'unknown');
assert.equal(writes,count);
const prior={incomplete:true,history:new Map([['a1',{...saved,run_id:'old'}]]),seq:9};
assert.equal((await open(prior)('receipt',lookup)).status,'unknown');assert.equal(writes,count);
const memory={};
z.map.route_limit=32;z.checked_route=true;z.map.visible_npcs=[{...npc,x:20}];
assert.equal(destinations(z,memory)[0].source,'visible');z.map.visible_npcs=[];
assert.equal(destinations(z,memory)[0].source,'last_seen');z.map.floor++;assert(!destinations(z,memory).length);
z.map.walk_status='cancelled';
assert.equal(fieldEvidence({kind:'walk',from:{floor:z.map.floor}},z),'walk_stopped_cancelled');
z.checked_equipment=true;z.inventory={available:true,items:[{id:1,type:3,slot:9,count:0,version:'1',equip_slot:2,name:'试用杖'}]};
const equip=()=>{const options=[];fieldExtras(z,cfg,x=>options.push(x),[]);return options.find(x=>x.kind==='equip');};
const old=equip();z.inventory.items[0].version='2';assert.notEqual(old.option_id,equip().option_id);
const seven=n=>Array(7).fill(n);
const f=cfg.fragments={once:seven(20),total:seven(30),reserve:seven(5)};
assert(affordable(f,zeros(),seven(25),seven(20)));
assert(!affordable(f,zeros(),seven(24),seven(20)));
assert(!affordable(f,seven(11),seven(30),seven(20)));
assert(!affordable(f,zeros(),seven(30),seven(21)));
const book={spent:zeros()};
const activate={kind:'arcane_activate',socket:-1,slot:-1,item:0,cost:zeros(),handle:'activation'};
z.arcane={available:true,ready:true,initialized:false,session:'1',workshop:true,revision:'1',actions:[activate],sockets:[],spells:[],materials:seven(25),bag:[]};
const opts=()=>projectArcane(z,cfg,book,()=>{}).options;
assert.equal(opts()[0].kind,activate.kind);
const a={kind:activate.kind,from:z.map};rememberArcane(a,z,activate);
z.arcane.initialized=true;z.arcane.revision='2';assert.equal(arcaneEvidence(a,z,book),'arcane_change_visible');
const q={...activate,kind:'arcane_craft_quote',item:222,cost:seven(20),handle:'q'},pay={...q,kind:'arcane_craft_confirm',handle:'confirmed'};
z.arcane.actions=[q,pay];assert.equal(opts().length,1);
const quote={kind:q.kind,from:z.map};rememberArcane(quote,z,q);assert.equal(arcaneEvidence(quote,z,book),'arcane_quote_visible');
assert.equal(opts().length,2);
pay.handle='changed';assert.equal(opts().length,1);
const file=join(mkdtempSync(join(resolve(work),'field-test-')),'fixture.jsonl');
const records=[{event:'intent',recovery:{fragments:seven(20)}},{event:'receipt',status:'observed'}];
writeFileSync(file,records.map((r,i)=>JSON.stringify({...r,action_id:'a1',schema:2,source:'client_only',task_id:'fixture',event_seq:i+1})).join('\n')+'\n','utf8');
assert.deepEqual(replayJournal(file).fragmentSpent,seven(20));assert(!affordable(f,replayJournal(file).fragmentSpent,seven(50),seven(11)));
const ring={slot:11,id:18218,count:0,equipment:false},stack={slot:12,id:18026,count:3};
const bag={inventory:{available:true,items:[null,{slot:10,used:0},ring,stack,{...ring,slot:2,equipment:true}]}};
assert.deepEqual(inventoryItems(bag.inventory.items).map(i=>[i.count,i.quantity]),[[0,1],[3,3],[0,1]]);
assert.deepEqual(quantities(bag),{18218:1,18026:3});assert.deepEqual(quantities(bag,true),{18218:1});
bag.inventory.items.splice(2,1);assert.equal(quantities(bag)[18218],undefined);
const terminal={kind:'story_reply',request:326,generation:19,object:704,terminal:true,from:{floor:11015,x:53,y:2},quantities:{}};
const res={status:'queued',close_requested:{generation:18,target:704,button:1,request:326}};
assert(!closeProof(terminal,res)); res.close_requested.generation=19;assert(closeProof(terminal,res));
const stable={phase:'field',map:{floor:1521,x:49,y:65},inventory:{available:true,items:[ring]},dialogue:{active:false},focused_window:-1};
for(const cancel of [false,true]){
  const reply={...terminal,context:identity(stable),localClose:cancel};
  const state=cancel?{...stable,map:terminal.from,inventory:{available:true,items:[]}}:stable;
  for(const now of [0,300])assert.equal(fieldEvidence(reply,state,now),undefined);
  assert.equal(fieldEvidence(reply,state,600),cancel?'dialogue_closed_locally':'map_changed');
  assert.deepEqual(reply.changes.items,cancel?[]:[{id:18218,change:1}]);
}
const fight=battleAudit();
const snap=(event_seq,phase,x,level,items)=>fight.snapshot({event_seq,state:{phase,x,y:42,floor:11015,
  level,in_battle:phase==='player_turn',items}});
snap(25,'field',22,1,[ring]);snap(26,'player_turn',22,1,[ring]);
snap(36,'battle_ending',21,3,[ring,stack]);snap(37,'window',21,3,[ring,stack]);
assert(fight.summary().in_progress);snap(38,'field',21,3,[ring,stack]);
assert.deepEqual(fight.summary().latest.items,[{id:18026,change:3}]);
assert.equal(fight.summary().latest.to.x,21);assert.equal(fight.summary().latest.from.level,1);
assert.equal(fight.summary().latest.to.level,3);assert.equal(fight.summary().latest.attribution,'unverified');
for(const [code,category] of [['bridge_limit','capacity'],['bridge_retired','retired'],['queue_full','busy'],['pipe_disconnected','connection']]){
  let attempts=0;
  const api=createPilot({call:async()=>{attempts++;return {isError:true,value:{error:{code}}};}},
    {...cfg,retries:category==='capacity'||category==='retired'?3:0},
    {state:{seq:0},marker:()=>false,control:()=>grant,grant,signal:new AbortController().signal,record:()=>1});
  const r=await api.call('observe',{run_id:cfg.run});
  assert.equal(r.value.error.category,category);assert.equal(attempts,1);
}
console.log('剧情与交谈恢复、断线防重、地图记忆、装备过期、星盘激活与报价、七系预算及账本回放通过。');

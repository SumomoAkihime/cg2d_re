// 仿真时钟与离线回放，不连接游戏、不读取正式授权。
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import { mkdtempSync,readFileSync,writeFileSync,appendFileSync } from 'node:fs';
import { join,resolve } from 'node:path';
import { parseArgs } from 'node:util';
import { config,operator,current,journal,replayJournal } from './task.mjs';
import { createPilot } from './pilot.mjs';
const {values}=parseArgs({options:{work:{type:'string'}}});
assert(values.work);
const dir=mkdtempSync(join(resolve(values.work),'long-test-'));
const {sessions,snapshots}=JSON.parse(readFileSync(new URL('./fixtures/snapshots.json',import.meta.url),'utf8'));
const binding={account_tag:'123',endpoint:'127.0.0.1:25887',line:0,slot:0,registration:3};
const base={mode:'long',pipe:'fixture',binding,character:'试玩员',allow:['step','talk','battle','hospital_quote','hospital_accept','hospital_close'],
 npcs:[{name:'护士尤美儿',floor:1112,x:8,y:30}],minutes:'unlimited',grant_until_ms:'manual',budget:{total:15,once:15,reserve:10},interval_ms:150,retries:0};
function setup(key,opts={}) {
  const path=join(dir,key+'.json');
  writeFileSync(path,JSON.stringify({...base,...opts}),'utf8');
  const cfg=config(path);
  operator(cfg,'authorize'); operator(cfg,'start');
  return cfg;
}
let clock=Date.now(), writes=0, lost=false, seq=0, z;
function frame(key) {
  z=structuredClone(snapshots[key]); z.playtest_binding={...binding,connection:'1',entry:'1'};
  z.character.name=base.character;
}
function open(cfg, real=true) {
  const run='mock-'+(++seq);
  const initial=current(cfg);
  const j=real?journal(cfg,run):{grant:initial,control:()=>initial.deadline&&initial.deadline<=clock?{...initial,state:'expired'}:initial,state:{seq:0},record:()=>++j.state.seq};
  const raw={async call(method,args){
    const ok=value=>({value:{result:{...value,ok:true}}});
    if (method==='client.sessions') return ok(sessions);
    if (method==='playtest.snapshot') return ok(z);
    assert.deepEqual(args.playtest_binding,z.playtest_binding);
    if (method==='battle.preview') return ok({available:true,targets:[178],target_valid:args.target===178,remaining_ms:8000});
    writes++;
    if (lost) return {value:{delivery:'unknown'},isError:true};
    if(method==='dialogue.reply')return ok({status:'queued',close_requested:{
      generation:args.generation,request:args.request,target:args.target,button:args.button}});
    return ok({status:'queued'});
  }};
  const p=createPilot(raw,{...cfg,run},{...j,marker:()=>false,signal:new AbortController().signal,now:()=>clock});
  return async(method,args={})=>(await p.call(method,{run_id:run,...args})).value;
}
function offer(v,k,target) {
  const o=[...v.field_actions,...v.battle.actions].find(o=>o.kind===k && (k!=='hospital_quote'||o.service===3));
  assert(o,k);
  return {action_id:v.action_id,option_id:o.option_id,expected_version:v.state_version,...(target===undefined?{}:{target})};
}
const walk=setup('walk');
let call=open(walk,false);
frame('field');
let v=await call('observe');
for(let i=1;i<=2001;i++){
  clock+=16000;
  const args=offer(v,'step');args.option_id=i%2?'s2':'s6';
  const r=await call('act',args);
  assert.equal(r.status,'submitted',JSON.stringify(r));
  frame(i%2?'moved':'field');
  v=await call('observe');
  assert.equal(v.action_count,i);assert.equal(v.pending,null);assert.equal(v.actions_left,null);
}
assert.equal(writes,2001);
assert(clock-Date.now()>480*60000);
clock=Date.now();
const timed=setup('timed',{minutes:510});
const until=current(timed).deadline;
clock=until-1; frame('field');
assert((await open(timed,false)('observe')).can_act);
clock=until;
assert.equal((await open(timed,false)('observe')).error.code,'EXPIRED');
assert.equal(current(timed,clock).state,'expired');
clock=Date.now();
function quote() {
  frame('dialogue');
  Object.assign(z.character,{hp:135,max_hp:164,mp:80,max_mp:80,gold:56});
  Object.assign(z.dialogue,{request:331,type:0,buttons:[4,8],generation:14,options:[],
    lines:['生命力29','的回复总共是15个金币','可以吗?','现金56个金币']});
}
const clinic=setup('clinic');
call=open(clinic);frame('dialogue');
let chosen=offer(await call('observe'),'hospital_quote');
assert.equal((await call('act',chosen)).status,'submitted');
quote();v=await call('observe');clock+=1100;
assert.equal((await call('act',{...chosen,action_id:v.action_id})).error.code,'STALE_VERSION');
const pay=offer(v,'hospital_accept');
assert.equal((await call('act',pay)).status,'submitted');
z.character.hp=164;z.character.gold=41;
assert.equal((await call('observe')).spent,15);
call=open(clinic);
assert.equal((await call('act',pay)).status,'observed');
assert.equal((await call('act',{...pay,option_id:'different'})).error.code,'ID_CONFLICT');
quote();clock+=1000;v=await call('observe');
assert.equal(v.budget_left,0);
assert.equal((await call('act',offer(v,'hospital_accept'))).error.code,'BUDGET_EXCEEDED');
operator(clinic,'takeover');assert.equal((await call('observe')).error.code,'TAKEOVER');
assert.throws(()=>open(clinic),/TAKEOVER/u);
operator(clinic,'resume');call=open(clinic);
assert.equal((await call('observe')).spent,15);
operator(clinic,'stop');assert.throws(()=>open(clinic),/STOPPED/u);
operator(clinic,'revoke');assert.throws(()=>open(clinic),/REVOKED/u);
const loss=setup('loss');call=open(loss);quote();lost=true;
const order=offer(await call('observe'),'hospital_accept');
await call('act',order);lost=false;
call=open(loss);
assert.equal((await call('act',order)).status,'unknown');
assert.equal((await call('observe')).error.code,'UNRESOLVED');
assert.equal(writes,2004);
const path=join(loss.dir,current(loss).task_id+'.jsonl');
appendFileSync(path,'{','utf8');assert.throws(()=>replayJournal(path),/TRUNCATED/u);
const match=setup('match');frame('field');call=open(match);
z.playtest_binding.registration++;
assert.equal((await call('observe')).error.code,'WRONG_BINDING');
const battle=setup('battle');frame('player_turn');call=open(battle);
assert.equal((await call('act',offer(await call('observe'),'move',178))).status,'submitted');
clock+=1000;frame('next_turn');
v=await call('observe');assert.equal(v.pending,null);
assert.equal((await call('act',offer(v,'attack',178))).status,'submitted');
const beforeReturn=writes;
clock+=2050;z.phase='battle_ending';z.battle.sequence='999';z.battle.ending=true;
Object.assign(z.map,{floor:11015,x:21,y:42});
assert.equal((await call('receipt',{action_id:'a2'})).status,'submitted');
clock+=3060;frame('after_battle');z.phase='window';z.focused_window=39;
assert.equal((await call('observe')).pending.status,'submitted');
clock+=4570;frame('after_battle');Object.assign(z.map,{floor:11015,x:21,y:42});
v=await call('observe');assert.equal(v.pending,null);assert.equal(v.map.x,21);
assert.equal((await call('receipt',{action_id:'a2'})).evidence,'field_visible');assert.equal(writes,beforeReturn);
const variants=setup('pet',{allow:[...base.allow,'battle_pet','battle_trait']});
call=open(variants);frame('player_turn');
z.battle.actions.push({kind:'pet',available:true,tech:2,key:'119'});
z.battle.actions.find(o=>o.kind==='attack').trait_option_key='86';
v=await call('observe');
assert(v.battle.actions.some(o=>o.variant==='battle_trait'));
assert(!JSON.stringify(v).includes('account_tag'));
const swap=offer(v,'pet',178);
z.battle.actions.at(-1).key='120';
assert.equal((await call('act',swap)).error.code,'STALE_VERSION');
v=await call('observe');
assert.equal((await call('act',offer(v,'pet',178))).status,'submitted');
frame('next_turn');z.battle.trait_choices=[1,2];
assert.equal((await call('observe')).can_act,false);
// 上一页先给戒指。只关闭末页时允许同任务重开只读核对，不能重复发奖。
const examiner={floor:11015,x:54,y:2,name:'测试者',story_safe:true};
function storyFrame(page) {
  frame('field');
  Object.assign(z.map,{floor:11015,x:53,y:2,nearby_npcs:[{...examiner,id:702}]});
  z.inventory={available:true,items:page===18?[]:[{slot:11,id:18218,count:0,equipment:false}]};
  z.focused_window=page?1:-1;
  z.dialogue=page?{active:true,reply_supported:true,kind:'ordinary',request:326,type:0,generation:page,
    target:702,buttons:page===18?[4,8]:[1],options:[],lines:page===18?['你拥有资格吗?']:['','幸运将伴随戒指跟着你']}:{active:false};
  if(page)z.phase='dialogue';
}
const storySetup=name=>setup(name,{allow:['talk','story_reply'],npcs:[examiner]});
const ring=storySetup('ring');
const beforeRing=writes;
clock+=500;call=open(ring);storyFrame(18);
assert.equal((await call('act',offer(await call('observe'),'story_reply'))).status,'submitted');
storyFrame(19);
const firstPage=await call('receipt',{action_id:'a1'});
assert.equal(firstPage.evidence,'next_page_visible');
assert.deepEqual(firstPage.changes.items,[{id:18218,change:1}]);
clock+=500;call=open(ring);
const args=offer(await call('observe'),'story_reply');
assert.equal((await call('act',args)).status,'submitted');
storyFrame(0);call=open(ring);
const checkRing=()=>call('receipt',{action_id:'a2'});
assert.equal((await checkRing()).status,'submitted');
clock+=250;assert.equal((await checkRing()).status,'submitted');
clock+=300;const end=await checkRing();
assert.equal(end.evidence,'dialogue_closed_locally');assert.deepEqual(end.changes.items,[]);
assert.equal((await call('act',args)).status,'observed');
assert.equal(writes,beforeRing+2);
for(const mode of ['silent','takeover','wrong_role','unrelated','lost']){
  const cfg=storySetup('ring-'+mode);call=open(cfg);storyFrame(19);clock+=500;
  if(mode==='unrelated')z.dialogue.lines=['另一个普通窗口'];
  const action=offer(await call('observe'),'story_reply'),count=writes;
  lost=mode==='lost';await call('act',action);lost=false;
  if(mode!=='silent')storyFrame(0);
  if(mode==='takeover'){operator(cfg,'takeover');operator(cfg,'resume');call=open(cfg);}
  if(mode==='wrong_role')z.playtest_binding.entry='2';
  for(let i=0;i<3;i++){clock+=300;assert.notEqual((await call('receipt',{action_id:'a1'})).status,'observed');}
  clock+=21000;
  assert.equal((await call('receipt',{action_id:'a1'})).status,'unknown');
  assert.equal(writes,count+1);
  if(mode==='unrelated'){
    const id=current(cfg).task_id,file=join(cfg.dir,id+'.jsonl');
    operator(cfg,'revoke');
    const original=readFileSync(file,'utf8');
    const audit=JSON.parse(execFileSync(process.execPath,[fileURLToPath(new URL('./control.mjs',import.meta.url)),
      'audit-story',cfg.file,'a1',id],{encoding:'utf8',windowsHide:true}));
    assert.equal(audit.status,'unknown');assert.equal(audit.can_auto_resume,false);
    assert.equal(audit.last_recorded.items[0].quantity,1);assert.equal(audit.resent,false);
    assert.equal(readFileSync(file,'utf8'),original);
  }
}
console.log('长期离线通过。剧情末页、重启接续、接管阻断、只读审计、2001 次走格、跨 480 分钟、510 分钟到期、重启去重、支付与预算、撤销接管、截断与未决、角色变化、宠物和人物连续行动。');

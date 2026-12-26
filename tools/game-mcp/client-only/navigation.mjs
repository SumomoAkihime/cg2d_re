// 仅消费发行包的地点与单向固定传送索引。标注不证明 NPC 正在场，换图必须核对现场。
import { readFileSync } from 'node:fs';
import { randomUUID } from 'node:crypto';

const distance=(a,b)=>Math.max(Math.abs(a.x-b.x),Math.abs(a.y-b.y));
const position=p=>({floor:p.floor,x:p.x,y:p.y});
const same=(a,b)=>!!a && !!b && a.floor===b.floor && distance(a,b)===0;
const fail=code=>{throw Object.assign(Error(code),{pilot:code});};
const index={type:'integer',minimum:0,maximum:2147483647};
const coordinate={type:'integer',minimum:0,maximum:32767};
const id={type:'string',minLength:1,maxLength:96};
const page={floor:index,kind:{type:'string',enum:['npc','entrance','map']},offset:index,limit:{type:'integer',minimum:1,maximum:50}};
const job={navigation_id:id};
export const mapMethods=[
  ['map_list','分页列出本图或指定地图的固定 NPC、入口。标注可能过期。',page,[]],
  ['map_search','地点或地图名称模糊搜索，默认本图。全服请用 global=true。',{...page,query:id,global:{type:'boolean'}},['query']],
  ['map_route','只读规划。传地点 point_id 或 floor、x、y，或仅传目标楼层。入口及 NPC 默认停在邻格。',{point_id:id,floor:index,x:coordinate,y:coordinate,auto_resume:{type:'boolean'}},[]],
  ['map_navigate','按预览的 plan_id、expected_version 开始分段导航。重复提交同一计划不重复移动。',{plan_id:id,expected_version:index},['plan_id','expected_version']],
  ['map_progress','查询导航进度和最近一段回执。',job,[]],
  ['map_resume','在战后稳定野外重新规划并恢复已暂停的目标。',job,['navigation_id']],
  ['map_cancel','取消导航，已迈出的单步仍可能完成。',job,['navigation_id']],
];

export function createAtlas({version,maps,edges,actors,manual=[]}){
  if(version!==1 || !maps || !Array.isArray(edges) || !Array.isArray(actors))fail('INVALID_ATLAS');
  const points=[], byId=new Map(), exits=new Map(), byFloor=new Map();
  const valid=({floor,x,y})=>Number.isSafeInteger(floor)&&Object.hasOwn(maps,floor)&&
    Number.isSafeInteger(x)&&Number.isSafeInteger(y)&&x>=0&&y>=0&&x<maps[floor][0]&&y<maps[floor][1];
  const name=f=>maps[f]?.[2]||('地图'+f);
  function add(point){
    if((point.kind!=='map'&&!valid(point)) || byId.has(point.point_id))fail('INVALID_ATLAS');
    points.push(point);byId.set(point.point_id,point);
    if(!byFloor.has(point.floor))byFloor.set(point.floor,[]);
    byFloor.get(point.floor).push(point);
  }
  for(const k of Object.keys(maps))add({kind:'map',floor:+k,name:name(+k),point_id:'m'+k});
  for(const [i,[floor,x,y,label]] of actors.entries())
    add({floor,x,y,kind:'npc',name:label,point_id:'n'+i});
  for(const [floor,x,y,d,dx,dy] of edges){
    const to={floor:d,x:dx,y:dy};
    if(d===floor||!valid(to))fail('INVALID_ATLAS');
    const entry={floor,x,y,kind:'entrance',automatic:true,name:'入口·'+name(d),to,point_id:['e',floor,x,y].join('.')};
    add(entry);
    if(!exits.has(floor))exits.set(floor,[]);
    exits.get(floor).push(entry);
  }
  for(const [floor,x,y,labels] of manual)
    add({floor,x,y,kind:'entrance',automatic:false,name:'入口·'+labels.join('／'),point_id:['e',floor,x,y].join('.')});
  function list(p,args){
    const floor=args.floor??p.floor, q=args.query?.trim().toLowerCase();
    if(args.query!==undefined&&!q)fail('INVALID_QUERY');
    if(args.global&&args.floor!=null)fail('INVALID_SCOPE');
    const items=(args.global?points:byFloor.get(floor)??[]).filter(t=>(!args.kind||args.kind===t.kind)&&
      (!q||t.name.toLowerCase().includes(q))).map(t=>({...t,map_name:name(t.floor),
      ...(t.floor===p.floor&&t.kind!=='map'?{distance:distance(p,t)}:{})}));
    const offset=args.offset??0,end=offset+(args.limit??20);
    items.sort((a,b)=>(a.distance??Infinity)-(b.distance??Infinity)||a.floor-b.floor);
    return {source:'static_atlas',total:items.length,items:items.slice(offset,end),next_offset:end<items.length?end:null};
  }
  function target(p,args){
    if(args.point_id!=null){
      if(args.floor!=null||args.x!=null||args.y!=null)fail('AMBIGUOUS_TARGET');
      return byId.get(args.point_id)??fail('UNKNOWN_POINT');
    }
    const floor=args.floor??p.floor;
    if(args.x==null&&args.y==null&&args.floor!=null)return byId.get('m'+floor)??fail('UNKNOWN_MAP');
    const t={floor,x:args.x,y:args.y,kind:'coordinate'};
    if(!valid(t) && !(floor===p.floor&&!Object.hasOwn(maps,floor)&&Number.isInteger(t.x)&&Number.isInteger(t.y)&&
      t.x>=0&&t.y>=0&&t.x<p.width&&t.y<p.height))fail('OUT_OF_BOUNDS');
    return t;
  }
  // 广度优先按楼层分层，每层优先累计行走距离较短的入口。只把有向边用于提议。
  function route(p,t){
    if(p.floor===t.floor)return [];
    const seen=new Set([p.floor]);
    let frontier=[{at:p,cost:0,hops:[]}];
    while(frontier.length){
      const best=new Map();
      for(const state of frontier)for(const e of exits.get(state.at.floor)??[]){
        const next=e.to.floor;
        if(seen.has(next)||same(state.at,e))continue;
        const cost=state.cost+distance(state.at,e)+(next===t.floor&&t.kind!=='map'?distance(e.to,t):0);
        if(cost<(best.get(next)?.cost??Infinity))best.set(next,{cost,at:e.to,hops:[...state.hops,e]});
      }
      if(best.has(t.floor))return best.get(t.floor).hops;
      frontier=[...best.values()];
      for(const key of best.keys())seen.add(key);
    }
    fail('NO_FIXED_ROUTE');
  }
  return {list,target,route};
}

export function navigator({cfg,observe,send,preview,cancel,receipt,now,gate,log,clock,atlasData}){
  let atlas,plan,job,timer;
  const enable=()=>{if(!cfg.long||!cfg.allow.includes('navigate')||!cfg.allow.includes('walk')||!cfg.allow.includes('step'))fail('NAVIGATION_NOT_AUTHORIZED');};
  const active=()=>job && !['arrived','cancelled','failed'].includes(job.status);
  const clear=()=>{clearTimeout(timer);timer=undefined;};
  function state(){
    if(!job)return {status:'idle'};
    const {navigation_id,status,reason,target,auto_resume,segments,transitions,from,current,action_id,last_evidence,waypoint,remaining_hops,npc_visible}=job;
    return {navigation_id,status,reason,target,auto_resume,segments,transitions,from,current,action_id,last_evidence,waypoint,remaining_hops,npc_visible};
  }
  function mark(status,reason){
    clear();
    if(job.status!==status || job.reason!==reason)log('navigation',{navigation_id:job.navigation_id,status,reason,segments:job.segments,transitions:job.transitions});
    job.status=status;job.reason=reason;
    return state();
  }
  function schedule(ms=450){
    clear();
    const ref=job;
    timer=setTimeout(()=>clock(async()=>{
      if(job!==ref || !active() || job.status==='paused')return;
      try{await advance();}
      catch(e){mark('failed',e.pilot??'NAVIGATION_ERROR');}
    }),ms);
    timer.unref?.();
  }
  const stable=r=>r.z.phase==='field'&&r.z.can_act&&!r.z.battle.active&&!r.z.dialogue?.active&&!r.z.shop?.active&&
    !r.z.map.moving&&!r.z.map.copilot&&!r.z.map.waiting_for_map&&!r.z.map.transition_pending&&!r.view.pending;
  const waiting=(s,ms)=>{mark(s);schedule(ms);return state();};
  function check(r){
    if(!r.z.checked_navigation)fail('NAVIGATION_CLIENT_REQUIRED');
    if(!stable(r))fail('FIELD_NOT_READY');
  }
  async function next(r,t){
    const p=r.z.map;
    if(t.floor!==p.floor&&!cfg.allow.includes('cross_map'))fail('CROSS_MAP_NOT_AUTHORIZED');
    const hops=atlas.route(p,t), via=hops[0], dest=via??t;
    const approach=['npc','entrance'].includes(dest.kind);
    if(!via && (dest.kind==='map'||distance(p,dest)===(approach?1:0)))return {kind:'arrived',hops};
    if(via && distance(p,via)===1){
      const visible=p.landmarks?.some(a=>['stairs','visible_transition'].includes(a.kind)&&a.x===via.x&&a.y===via.y);
      const step=[...r.opts.values()].find(o=>o.kind==='step'&&o.permitted&&o.x===via.x&&o.y===via.y);
      if(!visible)fail('ENTRANCE_NOT_CONFIRMED');
      // 斜邻格可能隔着墙角。先走到两者共用的正邻格，再按新观察核对入口。
      if(!step && p.x!==via.x && p.y!==via.y){
        const side=[...r.opts.values()].find(o=>o.kind==='step'&&o.permitted&&
          ((o.x===via.x&&o.y===p.y)||(o.y===via.y&&o.x===p.x))&&
          !p.landmarks.some(a=>a.x===o.x&&a.y===o.y&&a.kind!=='arrow'));
        if(side){
          const landing={floor:p.floor,x:side.x,y:side.y};
          const path=await preview(r,landing,false);
          if(path?.length===1&&path[0][0]===side.x&&path[0][1]===side.y)return {kind:'walk',hops,path,landing};
        }
      }
      if(!step)fail('ENTRANCE_BLOCKED');
      return {kind:'step',hops,path:[[via.x,via.y]],landing:position(via),to:via.to,option_id:step.option_id};
    }
    if(distance(p,dest)===0)fail('ON_ENTRANCE');
    const path=await preview(r,dest,approach);
    if(!Array.isArray(path)||!path.length||path.length>32)fail('NO_SAFE_SEGMENT');
    let last=p;
    for(const [x,y] of path){
      if(!Number.isSafeInteger(x)||!Number.isSafeInteger(y)||distance(last,{x,y})!==1||
         (approach&&x===dest.x&&y===dest.y))fail('INVALID_PATH');
      last={floor:p.floor,x,y};
    }
    return {kind:'walk',hops,path,landing:last};
  }
  function arrive(r){
    if(job.target.kind==='npc')job.npc_visible=!!r.z.map.visible_npcs?.some(n=>same({...n,floor:r.z.map.floor},job.target)&&n.name===job.target.name);
    return mark('arrived',job.target.kind==='npc'&&!job.npc_visible?'NPC_NOT_VISIBLE':undefined);
  }
  async function advance(first){
    gate();
    const r=await observe(),p=r.z.map;
    if(job.revision!==r.revision)return mark('failed','OPERATOR_CHANGED');
    if(p)job.current=position(p);
    if(job.pending){
      const a=receipt(job.action_id);
      if(!a || !['submitted','observed'].includes(a.status))return mark('failed',a?.reason??'UNRESOLVED');
      if(a.status==='submitted')return waiting('moving');
      job.pending=false;
      job.last_evidence=a.evidence;
      if(a.evidence==='encounter_visible'||a.evidence==='walk_stopped_encounter')job.fought=true;
      else if(job.cross){
        if(!['map_changed','destination_visible'].includes(a.evidence))return mark('failed','TRANSITION_INTERRUPTED');
      }else if(a.evidence!=='destination_visible')return mark('failed',a.evidence??'INTERRUPTED');
    }
    if(r.z.battle.active||r.z.phase==='battle_transition'||r.z.phase==='battle_ending'){
      job.fought=true;return waiting('battle',1100);
    }
    if(!stable(r)){
      if(job.fought||job.cross||r.view.pending){
        job.waitSince??=now();
        if(now()-job.waitSince<20000)return waiting('settling',700);
      }
      return mark('paused','WINDOW_OR_UNSTABLE');
    }
    job.waitSince=undefined;
    if(job.cross){
      if(same(p,job.cross)){
        job.transitions++;job.anchor=position(p);job.mapId=p.id;job.cross=undefined;job.visits.clear();
      }else if(same(p,job.waypoint)&&now()-job.sentAt<12000)return waiting('transition');
      else return mark('failed','UNEXPECTED_LANDING');
    }
    if(p.floor!==job.anchor.floor || p.id!==job.mapId)return mark('failed','MAP_CHANGED');
    if(job.fought){
      job.fought=false;job.anchor=position(p);job.visits.clear();
      if(!job.auto_resume)return mark('paused','AFTER_BATTLE');
    }
    if(!same(p,job.anchor))return mark('failed','POSITION_CHANGED');
    const leg=await next(r,job.target);
    if(first&&JSON.stringify(first)!==JSON.stringify(leg))return mark('failed','STALE_ROUTE');
    job.remaining_hops=leg.hops.length;
    if(leg.kind==='arrived')return arrive(r);
    const key=[p.floor,p.x,p.y,leg.landing.x,leg.landing.y].join('/');
    if(job.visits.has(key))return mark('failed','NO_PROGRESS');
    const throttle=(r.view.last_intent_ms??job.lastSent??0)+cfg.interval_ms-now();
    if(throttle>0)return waiting('planning',throttle+20);
    gate();
    const a=await send(r,leg);
    job.action_id=a.action_id;
    if(a.status!=='submitted')return mark('failed',a.reason??'NOT_SUBMITTED');
    job.visits.add(key);job.pending=true;job.segments++;job.sentAt=job.lastSent=now();
    job.waypoint=job.anchor=leg.landing;job.cross=leg.to;
    return waiting('moving');
  }
  async function call(method,args){
    enable();
    if(method==='map_progress'||method==='map_cancel'||method==='map_resume'){
      if(args.navigation_id!=null&&args.navigation_id!==job?.navigation_id)fail('UNKNOWN_NAVIGATION');
      if(method==='map_progress')return state();
      if(!active())return state();
      if(method==='map_cancel'){
        mark('cancelled','OPERATOR_CANCEL');
        if(job.pending&&receipt(job.action_id)?.kind==='walk'&&receipt(job.action_id)?.status==='submitted')await cancel(job.action_id);
        return state();
      }
      if(job.status!=='paused')fail('NOT_PAUSED');
      const r=await observe();
      check(r);
      if(job.fought && r.z.map.floor===job.anchor.floor && r.z.map.id===job.mapId){
        job.fought=false;job.anchor=position(r.z.map);job.visits.clear();
      }
      job.status='planning';
      try{return await advance();}catch(e){mark('failed',e.pilot??'NAVIGATION_ERROR');throw e;}
    }
    gate();
    if(method==='map_navigate'&&job&&args.plan_id===job.navigation_id)return state();
    const r=await observe(),p=r.z.map;
    if(!p||!r.z.checked_navigation)fail('NAVIGATION_CLIENT_REQUIRED');
    if(!atlas){
      try{atlas=createAtlas(atlasData??JSON.parse(readFileSync(new URL('./navigation.json',import.meta.url),'utf8')));}
      catch(e){fail(e.code==='ENOENT'?'MISSING_ATLAS':'INVALID_ATLAS');}
    }
    if(method==='map_list'||method==='map_search')return atlas.list(p,args);
    check(r);
    if(active())fail('NAVIGATION_ACTIVE');
    if(method==='map_route'){
      plan=undefined;
      const target=atlas.target(p,args),leg=await next(r,target);
      plan={plan_id:randomUUID(),expected_version:r.view.state_version,from:position(p),target,auto_resume:args.auto_resume!==false,
        created:now(),revision:r.revision,leg};
      const {created,revision,leg:segment,...brief}=plan;
      return {...brief,first_segment:segment,steps:segment.path?.length??0,hops:segment.hops.length};
    }
    if(method!=='map_navigate'||!plan||args.plan_id!==plan.plan_id||args.expected_version!==plan.expected_version||
       r.view.state_version!==plan.expected_version||r.revision!==plan.revision||now()-plan.created>30000||!same(plan.from,p))fail('STALE_ROUTE');
    const {leg,plan_id,from,target,auto_resume,revision}=plan;
    plan=undefined;
    job={navigation_id:plan_id,status:'planning',revision,target,from,anchor:from,current:from,auto_resume,mapId:p.id,
      visits:new Set(),segments:0,transitions:0};
    try{return await advance(leg);}catch(e){mark('failed',e.pilot??'NAVIGATION_ERROR');throw e;}
  }
  return {call,active,state};
}

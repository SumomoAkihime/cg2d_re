import {mapMethods,navigator} from './navigation.mjs';
import {projectArcane,rememberArcane,arcaneEvidence,zeros} from './arcane.mjs';
// Single visible client session. All effects are observations, never authoritative receipts.
import { setTimeout as wait } from 'node:timers/promises';

import {destinations,story,fieldExtras,equipment,equipmentBody,before,fieldEvidence,mapAxes,identity,inventoryItems,closeProof} from './field.mjs';
import { nurse, nurseEvidence } from './nurse.mjs';

const text = { type: 'string', minLength: 1, maxLength: 96 };
const integer = (minimum, maximum) => ({ type: 'integer', minimum, maximum });
const choice = { expected_version: integer(1, Number.MAX_SAFE_INTEGER), option_id: text, target: integer(-1, 288) };
const methods = [
  ...mapMethods,
  ['observe', '查看当前角色、可见地图、窗口、行动者及选项。可选 frame 请求稳定野外单帧，arcane_detail 查看完整魔法目录。', {frame:{type:'boolean'},arcane_detail:{type:'boolean'}}, []],
  ['options', '只读预览当前选项。战棋先不传 target 查目标，再传其中一项核对格子或单位。', choice, ['expected_version','option_id']],
  ['act', '按本轮授权提交一次已观察选项。移动和交谈不带 target。战棋使用预览给出的 target。请查回执，不能盲重试。',
    { ...choice, action_id: text }, ['expected_version','option_id','action_id']],
  ['receipt', '查看本次动作的客户端回执。observed 仅证明有后续可见变化，未知时停止。', { action_id: text }, ['action_id']],
  ['wait', '等待 50 至 2000 毫秒，返回新观察。', { timeout_ms: integer(50, 2000) }, ['timeout_ms']],
  ['summary', '查看本轮权限、动作统计、未决和停止原因。', {}, []],
];

export function toolRegistry(run, cfg) {
  const enabled=cfg?.long && cfg.allow.includes('navigate');
  return new Map(methods.filter(([name])=>enabled||!name.startsWith('map_')).map(([method, description, properties, required]) => {
    const name = 'playtest_' + method;
    return [name, { method, definition: {
      name, description: description + ' 纯客户端，本轮 run_id=' + run,
      inputSchema: { type: 'object', additionalProperties: false, required: ['run_id', ...required],
        properties: { run_id: { ...text, enum: [run] }, ...properties } },
      annotations: { readOnlyHint: !['act','map_navigate','map_resume','map_cancel'].includes(method) },
    } }];
  }));
}

const pick = (x, keys) => Object.fromEntries(keys.split(' ').filter(k => Object.hasOwn(x ?? {}, k)).map(k => [k, x[k]]));
const dirs = [[0,-1],[1,-1],[1,0],[1,1],[0,1],[-1,1],[-1,0],[-1,-1]];
const direction = (p, v) => dirs.findIndex(([dx, dy]) => p.x + dx === v.x && p.y + dy === v.y);
const point = x => pick(x, 'floor x y');
const stable = z => z.phase === 'field' && z.map && !z.battle.active && !z.map.moving &&
  !z.map.waiting_for_map && !z.map.transition_pending && !z.dialogue?.active && !z.shop?.active;
const battleKinds = new Set(['move','attack','defend','skill','escape','interrupt']);
const category = kind => battleKinds.has(kind) ? 'battle' : kind;
const fail = code => { throw Object.assign(new Error(code), { pilot: code }); };
const publicReceipt = a => pick(a, 'action_id kind status option_id target reason evidence event_seq run_id price service variant changes last_position observation');
const turn = b => JSON.stringify([b.lease, b.wave, b.sequence, b.actor]);

// Expose choices, never raw command identities, arbitrary reply buttons, keys or account operations.
function projection(z, cfg, spent, memory, book) {
  const points=destinations(z,memory);
  const b = z.battle, p = z.map, opts = new Map();
  const field = [], actions = [];
  const code = (v, n) => ({ option_id: n, ...v, permitted: cfg.allow.includes(category(v.kind)) });
  if (stable(z) && z.can_act && !p.copilot) {
    for (const v of z.neighbors ?? []) {
      const dir = direction(p, v);
      if (dir < 0 || !v.available) continue;
      const o = code({ kind: 'step', x: v.x, y: v.y }, 's' + dir);
      opts.set(o.option_id, o);
      field.push(o);
    }
    const nearby = p.nearby_npcs ?? [];
    for (const n of nearby) {
      const dir = direction(p, n);
      if (dir < 0 || !Number.isSafeInteger(n.id) || n.id < 0 ||
          nearby.filter(v => v.x === n.x && v.y === n.y).length !== 1 ||
          !cfg.npcs.some(q => q.floor === p.floor && n.x === q.x && n.y === q.y && n.name === q.name)) continue;
      const o = code({ kind: 'talk', ...pick(n, 'x y name') }, 'n' + dir);
      opts.set(o.option_id, { ...o, dir, object: n.id });
      field.push(o);
    }
  }
  if (stable(z) && !p.copilot) fieldExtras(z,cfg,o=>{opts.set(o.option_id,o);if(o.kind!=='walk')field.push(o);},points);
  const arcane=projectArcane(z,cfg,book,o=>opts.set(o.option_id,o));
  const {choices,...reply}=story(z,cfg);
  const visible=o=>pick(o,'kind name option_id permitted order available');
  for (const o of choices) {
    opts.set(o.option_id,o);
    if (o.permitted) field.push(visible(o));
  }
  for (const o of nurse(z,cfg,spent)) {
    opts.set(o.option_id,o);
    field.push(o);
  }
  const binding = b.control?.identity;
  const ready = z.phase === 'player_turn' && z.can_act && b.active && b.can_submit && !b.submitted &&
    b.remaining_ms > 2000 && binding && !b.trait_choices?.length && b.lease && b.wave != null &&
    b.sequence != null && Number.isSafeInteger(b.actor);
  if (ready) for (const [i, a] of (b.actions ?? []).entries()) {
    if (!a.available || !battleKinds.has(a.kind) || (a.kind === 'skill' && !Number.isInteger(a.tech))) continue;
    const o = code(pick(a, 'kind name tech level skill_slot sub_slot aim range move move_bonus unlimited_range cast recovery area mp cp timing'), 'b' + i);
    opts.set(o.option_id, o);
    actions.push(o);
  }
  if (ready && cfg.long) for (const [i,a] of (b.actions??[]).entries()) {
    if (!a.available) continue;
    const pet=a.kind==='pet' && cfg.allow.includes('battle_pet') && Number.isInteger(a.tech) &&
      a.tech>=0 && a.tech<=4 && typeof a.key==='string' && /^[1-9]\d*$/u.test(a.key);
    const trait=['attack','skill'].includes(a.kind) && a.trait_option_key==='86' &&
      cfg.allow.includes('battle_trait') && cfg.allow.includes('battle');
    if (!pet && !trait) continue;
    const o={...pick(a,'kind name tech cell mp cp range'), permitted:true,
      option_id:(pet?'pet':'trait')+i, variant:pet?'battle_pet':'battle_trait'};
    actions.push(o);
    opts.set(o.option_id,{...o,key:pet?a.key:a.trait_option_key});
  }
  const battle = {
    ...pick(b, 'active mode actor owner width height movement blocked opening submitted ending can_submit remaining_ms now casts last_action at_bonus trait_paths trait_moves trait_attacks trait_choices trait_choice_kind trait_events flying_units'),
    units: (b.units ?? []).map(u => pick(u, 'id owner master cell size enemy mercenary name hp max_hp mp max_mp cp max_cp range defending escaped revivable protection pet_trait pet_trait_name pet_trait_description pet_shield ailments timing')),
    actions,
  };
  const state = {
    ...(arcane?{arcane}:{}),
    phase: z.phase, window:{kind:arcane?.workshop?'arcane_workshop':z.window_kind??(z.focused_window===39?'timed_notice':'unknown'),
      auto_disappears:z.focused_window===39,wait_allowed:z.focused_window===39},
    guidance: arcane?.workshop?'inspect_arcane':z.focused_window===39 ? 'wait' : z.character?.hp===0 && !b.active ? 'takeover_dead' :
      b.trait_choices?.length ? 'takeover_trait' : z.phase==='dialogue' && !field.length ? 'takeover_dialogue' :
      z.shop?.active || z.phase==='window' ? 'takeover_window' : field.length || actions.length ? 'inspect' : 'wait',
    focused_window: z.focused_window, remaining_ms: b.remaining_ms,
    character: pick(z.character, 'level hp max_hp mp max_mp experience injury gold job attack defense agility'),
    map: {...pick(p, 'floor name width height x y facing moving waiting_for_map transition_pending nearby_npcs visible_npcs landmarks copilot walk_status'),
      axes:mapAxes, route_limit:p?.route_limit, destinations:points.map(({key,...t})=>t),
      walk_options:[...opts.values()].filter(o=>o.kind==='walk'&&!o.approach).map(o=>[o.option_id,o.x,o.y])},
    neighbors: z.neighbors ?? [], field_actions: field, battle,
    dialogue: { ...reply, choices:choices.map(visible), window_version:z.dialogue?.generation, ...pick(z.dialogue, 'active kind type request buttons options lines reply_supported') },
    shop: pick(z.shop, 'active mode title balance_text total scroll rows'),
    inventory: {...pick(z.inventory, 'available bag_page bag_pages pets skills'),items:inventoryItems(z.inventory?.items)},
  };
  // Do not change state_version merely because a wall-clock countdown advanced.
  const versionKey = JSON.stringify([turn(b), b.revision, binding, [...opts.values()].map(o=>[o.key,o.object]), z.dialogue?.target, z.dialogue?.generation,
    { ...state, remaining_ms: undefined, battle: { ...battle, remaining_ms: undefined } }]);
  return { state, opts, versionKey };
}

function evidence(a, z, book, time) {
  if(a.kind.startsWith('arcane_'))return arcaneEvidence(a,z,book);
  if (a.kind.startsWith('hospital_')) return nurseEvidence(a,z);
  if (a.kind==='walk'||a.kind==='story_reply'||equipment(a.kind))return fieldEvidence(a,z,time);
  const b = z.battle;
  if (a.kind === 'step') {
    if (b.active && b.lease && b.lease !== '0') return 'encounter_visible';
    if (!stable(z)) return;
    if (z.map.floor !== a.from.floor) return 'map_changed';
    if (z.map.x === a.x && z.map.y === a.y) return 'destination_visible';
    if (z.map.x !== a.from.x || z.map.y !== a.from.y) return 'unexpected_position';
  } else if (a.kind === 'talk') {
    if (a.workshopNpc && z.arcane?.workshop && z.arcane.ready && z.map?.floor===a.from.floor &&
        z.map.nearby_npcs?.some(n=>n.id===a.object))return 'workshop_visible';
    if (z.dialogue?.active && z.dialogue.target === a.object && z.phase === 'dialogue' &&
        (a.generation==null||z.dialogue.generation!==a.generation)) return 'dialogue_visible';
    if (z.dialogue?.active && z.dialogue.target===a.object && z.dialogue.kind==='specialized')
      a.observation='unsupported_target_window';
    else if (z.phase==='window') a.observation='unattributed_window';
    else if (!a.observation) a.observation='no_target_response';
  } else {
    if (stable(z)) return 'field_visible';
    if (z.phase==='battle_ending' || z.phase==='battle_transition' || z.phase==='window' || b.ending) return;
    if (b.active && b.lease && b.lease !== '0' && b.sequence != null && b.actor >= 0 && turn(b) !== a.turn)
      return 'turn_changed';
  }
}

// The local audit deliberately omits names, dialogue, account data and connection identifiers.
function meters(state) {
  return { phase: state.phase, ...point(state.map), ...pick(state.character, 'hp max_hp mp max_mp level experience injury gold'),
    actor: state.battle.actor, in_battle: state.battle.active,
    pets: state.inventory.pets?.map(v => pick(v, 'slot level hp mp experience status')),
    stable_field:stable(state) && !state.map.copilot,inventory_available:state.inventory.available,
    items: state.inventory.items?.map(v => pick(v, 'slot id count quantity equipment')) };
}

export function createPilot(raw, cfg, { record, signal, marker, now = Date.now, grant, state: prior, control, atlasData }) {
  const source = cfg.replay ? 'offline_replay' : 'client_only';
  const run = cfg.run, expires = grant ? (grant.deadline ?? Infinity) : now() + cfg.minutes * 60000;
  let spent=prior?.spent??0, last=prior?.last??0, revision=grant?.revision, connection, failures=0;
  const details = () => {
    if (!grant) return {};
    const ctrl=control();
    const reason=halted ?? (ctrl.task_id!==grant.task_id ? 'TASK_CHANGED' : ctrl.state!=='running' ? ctrl.state : null);
    return { mode:'long',task_id:grant.task_id,task_state:reason??'running',action_count:receipts.size,
      limited:Number.isFinite(expires),deadline_ms:Number.isFinite(expires)?expires:null,
      ...(cfg.fragments?{fragment_spent:book.spent}:{}),spent,budget_left:cfg.budget.total-spent,last_intent_ms:last || null,last_event_seq:prior.seq,
      bridge_stats:bridgeStats,pause_reason:reason,incomplete:Boolean(pending) };
  };
  const receipts = prior?.history ?? new Map();
  const memory={}, book={spent:prior?.fragmentSpent?.slice()??zeros()};
  const capture=Symbol('frame');
  let walking;
  function trackWalk(a,body) {
    const args={session_id:body.session_id,playtest_binding:body.playtest_binding,cancel:true};
    const current={a,cancel:()=>current.request??=raw.call('field.route',args)};
    walking=current;
    const timer=setInterval(()=>{
      if(walking!==current || pending!==a || a.status!=='submitted'){
        clearInterval(timer);
        if(walking===current)walking=undefined;
        return;
      }
      try {
        const c=control();
        if(!halted && c.revision===revision && c.task_id===grant.task_id && c.grant===grant.grant &&
          c.state==='running' && !signal.aborted && !marker('stop') && !marker('pause') && now()<expires)return;
      }catch{/* 无法读取授权也中止。 */}
      clearInterval(timer);
      current.cancel().catch(()=>{});
    },150);
    timer.unref();
  }
  let previewRoute, version = prior?.version ?? 0, offered, fingerprint, sessionKey, controlKey, pending, halted, latest, tail = Promise.resolve();
  if (prior?.incomplete) {
    pending=[...receipts.values()].find(a=>['submitted','unknown'].includes(a.status));
    if (pending.status==='unknown') halted='UNRESOLVED';
  }
  function log(event, fields) {
    try { return record(event, fields); }
    catch { halted = 'LOG_ERROR'; fail(halted); }
  }
  function stop(reason) {
    if (!halted && grant && reason!=='LOG_ERROR' && reason!=='STOPPED')
      log('interruption',{reason,revision,bridge_stats:bridgeStats});
    halted ??= reason;
    if (pending?.status === 'submitted') {
      pending.status = 'unknown';
      pending.reason = reason;
      pending.event_seq = log('receipt', publicReceipt(pending));
    }
    fail(halted);
  }
  function gate() {
    if (halted) fail(halted);
    if (grant) {
      const s=control();
      if (s.task_id!==grant.task_id || s.grant!==grant.grant) stop('TASK_CHANGED');
      if (revision!==s.revision) {
        revision=s.revision; offered=fingerprint=undefined;
        log('operator',{state:s.state,revision});
        if (pending) stop('UNRESOLVED');
        fail(s.state==='running'?'OBSERVE_FIRST':s.state.toUpperCase());
      }
      if (s.state!=='running') fail(s.state.toUpperCase());
    }
    if (signal.aborted || marker('stop') || now() >= expires) stop('STOPPED');
    if (marker('pause')) fail('PAUSED');
  }
  let bridgeStats, lastStats;
  const recovery = code => {
    if(code==='bridge_limit'||code==='bridge_retired')
      return {category:code==='bridge_limit'?'capacity':'retired',retryable:false,
        recovery:'重开配套新版桥并核对角色和旧账本。旧客户端需更新。禁止重发未决动作。'};
    if(['queue_full','pipe_busy','THROTTLED'].includes(code))
      return {category:'busy',retryable:!pending,retry_after_ms:600,recovery:'仅退避后重新观察，不重发操作。'};
    if(['pipe_disconnected','pipe_unavailable','bridge_timeout','bridge_closed'].includes(code))
      return {category:'connection',retryable:!pending,recovery:'检查管道与客户端，恢复后先核对角色和原号回执。'};
    return {};
  };
  async function get(method, args = {}) {
    const { value, isError } = await raw.call(method, args);
    if (isError || !value.result?.ok) {
      const reason=value.result?.error?.code ?? value.error?.code ?? (value.phase==='expired'?'request_expired':'CLIENT_UNAVAILABLE');
      const hint=recovery(reason);
      if (grant && !pending && method==='client.sessions' && hint.retryable && failures<cfg.retries) {
        offered=fingerprint=undefined;
        const delay=Math.min(8000,300*2**(++failures));
        log(hint.category==='busy'?'busy':'disconnected',{attempt:failures,reason,retry_after_ms:delay});
        await wait(delay,undefined,{signal});
        gate();
        return get(method,args);
      }
      stop(reason);
    }
    return value.result;
  }
  async function checkSession() {
    const sl = await get('client.sessions');
    bridgeStats=sl.bridge_stats;
    if(grant && bridgeStats && (!lastStats || lastStats.recycled!==bridgeStats.recycled ||
       bridgeStats.submissions-lastStats.submissions>=100)) {
      log('bridge_stats',bridgeStats);
      lastStats=bridgeStats;
    }
    const s = sl.sessions?.[0];
    const key = JSON.stringify([sl.instance_id, sl.process_id, sl.current_session_id]);
    if (!sl.instance_id || !sl.process_id || sl.sessions?.length !== 1 || !s?.initialized || !s.is_current ||
        s.disconnected || !s.session_id || sl.current_session_id !== s.session_id ||
        (sessionKey && sessionKey !== key)) stop('WRONG_INSTANCE');
    if (failures) {log('recovered',{attempts:failures});failures=0;}
    sessionKey = key;
    return s.session_id;
  }
  async function observe() {
    gate();
    const session_id = await checkSession();
    const z = {...await get('playtest.snapshot', { session_id, inventory: true,...(grant&&cfg.allow.includes('arcane_view')?{arcane:true}:{}) }),sessionKey};
    if (['login', 'disconnected', 'character_select'].includes(z.phase) || z.character?.name !== cfg.character) stop('WRONG_ROLE_OR_OFFLINE');
    if (grant) {
      const tag=z.playtest_binding;
      if (!tag || !tag.connection || !tag.entry || Object.entries(cfg.binding).some(([k,v])=>tag[k]!==v)) stop('WRONG_BINDING');
      const key=JSON.stringify([tag.connection,tag.entry]);
      if (connection && connection!==key) stop('CONTROL_CHANGED');
      connection=key;
    }
    if (!z.checked_step || !z.battle || (cfg.allow.includes('talk') && !z.checked_hospital)) stop('CLIENT_VERSION');
    const b = z.battle;
    const binding = b.control?.identity;
    if (grant && b.active && (b.units??[]).some(u=>!u.enemy && !u.mercenary &&
        Number.isInteger(u.owner) && u.owner>=0 && u.owner!==b.owner)) stop('PARTY_UNSUPPORTED');
    if (b.control?.centralized || binding?.centralized ||
        (binding && binding.command_session_id !== String(session_id))) stop('CONTROL_CHANGED');
    if (binding) {
      const key = JSON.stringify(pick(binding, 'server_instance connection_id binding_epoch'));
      if (controlKey && controlKey !== key) stop('CONTROL_CHANGED');
      controlKey = key;
    }
    gate(); // 读取期间接管或撤销不能被本次回执覆盖。
    if(!z.arcane?.workshop)book.quote=undefined;
    const { state, opts, versionKey } = projection(z, cfg, spent, memory, book);
    if (fingerprint !== versionKey) {
      previewRoute=undefined;
      fingerprint = versionKey;
      latest = log('snapshot', { state_version: ++version, state: meters(state) });
    }
    if (pending) {
      const resumedTalk=pending.kind==='talk' && pending.context && pending.context===identity(z) &&
        z.map?.floor===pending.from.floor && z.map?.x===pending.from.x && z.map?.y===pending.from.y &&
        now()<pending.deadline && z.map?.nearby_npcs?.some(n=>n.id===pending.object);
      const resumedStory=pending.kind==='story_reply' && pending.closeConfirmed && pending.terminal &&
        pending.revision===revision && pending.context===identity(z) && now()<pending.deadline &&
        z.map?.floor===pending.from.floor && z.map?.x===pending.from.x && z.map?.y===pending.from.y;
      if (pending.run_id && pending.run_id!==run && !resumedTalk && !resumedStory && (!['step','hospital_accept'].includes(pending.kind) ||
          (pending.kind==='step' && (!stable(z) || pending.from.floor!==z.map.floor)))) stop('UNRESOLVED');
      const time=now();
      if ((!grant || pending.kind==='story_reply') && time >= pending.deadline) stop('RESULT_TIMEOUT');
      const seen = evidence(pending, z, book, time);
      if (seen === 'unexpected_position') stop('UNEXPECTED_POSITION');
      if (seen) {
        if (pending.price) spent+=pending.price;
        if(pending.fragments)book.spent=book.spent.map((n,i)=>n+pending.fragments[i]);
        pending.status = 'observed';
        pending.evidence = seen;
        pending.event_seq = log('receipt', { ...publicReceipt(pending), snapshot_id: latest });
        pending = null;
      } else if (now() >= pending.deadline || (pending.run_id && pending.run_id!==run && !resumedTalk && !resumedStory)) stop('RESULT_TIMEOUT');
    }
    gate();
    const allowed = [...opts.values()].some(v => v.permitted && v.affordable!==false);
    if (grant && !b.active && z.character?.hp===0) stop('TAKEOVER_DEAD');
    const view = { run_id: run, source, state_version: version, ...state,
      can_act: allowed && !pending && receipts.size < cfg.max_actions,
      action_id: pending?.action_id ?? 'a' + (receipts.size + 1), allow: cfg.allow,
      ...(pending?.kind==='walk' && walking?.a===pending ? {cancel_option:'cancel_walk'} : {}),
      pending: pending ? publicReceipt(pending) : null, actions_left: grant?null:cfg.max_actions - receipts.size, ...details() };
    return { view, opts, z, session_id };
  }

  // 导航与外部工具共用串行队列。新目标只能派发已预览的短路段或经核准的单步入口。
  const nav=navigator({cfg,gate,log,now,atlasData,
    clock(fn){tail=tail.then(fn).catch(()=>{halted??='NAVIGATION_ERROR';});},
    async observe(){return {...await observe(),revision};},
    receipt:id=>receipts.get(id),
    cancel:id=>dispatch('act',{run_id:run,option_id:'cancel_walk',action_id:id,expected_version:version},true),
    async preview({session_id,z},target,approach){
      const p=z.map;
      const r=await raw.call('field.route',{session_id,playtest_binding:z.playtest_binding,segment:true,
        expected_floor:p.floor,expected_x:p.x,expected_y:p.y,x:target.x,y:target.y,approach});
      if(r.isError||!r.value.result?.ok)fail(r.value.result?.error?.code??r.value.error?.code??'NO_SAFE_SEGMENT');
      return r.value.result.path;
    },
    async send({view},leg){
      const option_id=leg.kind==='walk'?'nav-'+view.action_id:leg.option_id;
      offered={version:view.state_version,action_id:view.action_id};
      if(leg.kind==='walk')previewRoute={version:view.state_version,id:option_id,path:leg.path};
      try{return await dispatch('act',{run_id:run,action_id:view.action_id,expected_version:view.state_version,option_id},leg);}
      finally{offered=previewRoute=undefined;}
    }
  });
  async function dispatch(method, args, internal) {
    if (args.run_id !== run) fail('WRONG_RUN');
    if (method.startsWith('map_'))return nav.call(method,args);
    if (method === 'summary') {
      const counts = { submitted: 0, observed: 0, unknown: 0, rejected: 0 };
      for (const v of receipts.values()) counts[v.status]++;
      return { run_id: run, source, allow: cfg.allow, counts, actions_left: grant?null:cfg.max_actions - receipts.size, ...details(),
        pending: pending ? publicReceipt(pending) : null, halted: halted ?? null, paused: marker('pause') || (grant ? ['paused','takeover'].includes(control().state) : false),
        stopped: Boolean(halted || marker('stop') || now() >= expires || (grant && ['expired','stopped','revoked'].includes(control().state))), expires_ms: Number.isFinite(expires)?expires:null };
    }
    if (method === 'receipt') {
      const a = receipts.get(args.action_id) ?? fail('UNKNOWN_ACTION');
      if (a === pending && !halted && !marker('pause')) {
        try { await observe(); } catch (err) { if (!halted) throw err; }
      }
      return publicReceipt(a);
    }
    if(method==='act' && args.option_id==='cancel_walk'){
      if(!walking || walking.a.action_id!==args.action_id || args.target!==undefined)fail('NO_ACTIVE_WALK');
      const cur=walking;
      if(cur.a!==pending)return publicReceipt(cur.a);
      if(args.expected_version!==version)fail('STALE_VERSION');
      const result=await cur.cancel();
      if(result.isError || !result.value.result?.ok)stop('CANCEL_UNCONFIRMED');
      log('walk_cancel',{action_id:cur.a.action_id});
      await observe();
      return publicReceipt(cur.a);
    }
    const signature = JSON.stringify([args.expected_version, args.option_id, args.target]);
    if (method === 'act' && receipts.has(args.action_id)) {
      const prior = receipts.get(args.action_id);
      if (prior.signature !== signature) fail('ID_CONFLICT');
      return publicReceipt(prior);
    }
    gate();
    if (method === 'wait') await wait(args.timeout_ms, undefined, { signal });
    const reading = method === 'observe' || method === 'wait';
    if (!reading) {
      if (pending) fail('ACTION_PENDING');
      // A guessed next version or action ID must not authorize an unobserved state.
      if (!offered || args.expected_version !== offered.version) fail('STALE_VERSION');
      if (method === 'act' && args.action_id !== offered.action_id) fail('WRONG_ACTION');
    }
    const { view, z, opts, session_id } = await observe();
    if (reading) {
      if(cfg.allow.includes('navigate'))view.navigation=nav.state();
      if(view.arcane?.available && !args.arcane_detail){
        const {spells}=view.arcane;
        view.arcane.spell_count=spells.length;
        view.arcane.spells=spells.filter(o=>o.available);
      }
      if(method==='observe' && args.frame===true){
        if(!grant || !cfg.allow.includes('frame'))fail('NOT_AUTHORIZED');
        if(!z.checked_private_frame || pending || !stable(z) || z.map.copilot)fail('PRIVATE_FRAME_UNAVAILABLE');
        const v=version, p=z.map, timestamp=now();
        const r=await raw.call('ui.capture_frame',{session_id,playtest_binding:z.playtest_binding,
          expected_floor:p.floor,expected_x:p.x,expected_y:p.y});
        const f=r.value.result;
        if(r.isError || !f?.ok || !f.image_base64 || f.scope!=='game')fail('PRIVATE_FRAME_UNAVAILABLE');
        const check=await observe();
        if(v!==version || check.session_id!==session_id || !stable(check.z) || identity(z)!==identity(check.z))
          fail('STALE_FRAME');
        view.frame={...pick(f,'status mime_type width height source_width source_height origin_x origin_y'),
          scope:'game',mask:'center_half_only',captured_ms:timestamp,session:identity(z),state_version:v,
          ...point(p),axes:mapAxes};
        view[capture]=f.image_base64;
      }
      offered = pending ? undefined : { version, action_id: view.action_id };
      return view;
    }
    if (pending) fail('ACTION_PENDING');
    if (args.expected_version !== version) fail('STALE_VERSION');
    const o = internal?.kind==='walk' && stable(z) && z.can_act && !z.map.copilot && cfg.allow.includes('walk')
      ? {kind:'walk',option_id:args.option_id,x:internal.landing.x,y:internal.landing.y,permitted:true}
      : opts.get(args.option_id) ?? fail('UNKNOWN_OPTION');
    if(!internal && method==='act' && nav.active() && !z.battle?.active)fail('NAVIGATION_ACTIVE');
    if(internal?.kind==='step' && (o.kind!=='step'||o.x!==internal.landing.x||o.y!==internal.landing.y))fail('STALE_ROUTE');
    const submit = method === 'act';
    if ((submit || grant) && !o.permitted) fail('NOT_AUTHORIZED');
    if (submit && !view.can_act) fail('ACTION_LIMIT');
    if (submit && args.action_id !== view.action_id) fail('WRONG_ACTION');
    const b = z.battle, p = z.map;
    if (grant && submit && last && now()-last<cfg.interval_ms) fail('RATE_LIMIT');
    let wire, body;
    if(o.kind.startsWith('arcane_')){
      if(args.target!==undefined)fail('INVALID_TARGET');
      if(!submit){
        const {handle,...preview}=o;
        book.preview={version,id:o.option_id};
        return {state_version:version,...preview,available:o.affordable,materials:z.arcane.materials};
      }
      if(!o.affordable)fail('FRAGMENT_BUDGET');
      if(book.preview?.version!==version||book.preview.id!==o.option_id)fail('PREVIEW_REQUIRED');
      wire='arcane.apply';
      body={session_id,expected_floor:p.floor,expected_x:p.x,expected_y:p.y,handle:o.handle};
    } else if (!o.variant && category(o.kind) !== 'battle') {
      if (args.target !== undefined) fail('INVALID_TARGET');
      const origin={session_id,expected_floor:p.floor,expected_x:p.x,expected_y:p.y};
      if(o.kind==='walk'){
        wire='field.route';
        body={...origin,x:o.x,y:o.y,...(o.approach?{approach:true}:{}),playtest_binding:z.playtest_binding};
        if(!submit){
          previewRoute=undefined;
          const r=await raw.call(wire,body);
          const path=r.value.result?.path;
          if(r.isError||!Array.isArray(path)||!path.length||path.length>Math.min(32,p.route_limit??6))return {state_version:version,available:false,reason:r.value.result?.error?.code??'UNREACHABLE'};
          const [x,y]=path.at(-1);
          if(Math.max(Math.abs(x-o.x),Math.abs(y-o.y))!==(o.approach?1:0))fail('INVALID_ROUTE');
          previewRoute={version,id:o.option_id,path};
          return {state_version:version,available:true,...o,path,landing:{x,y},steps:path.length};
        }
        if(previewRoute?.version!==version||previewRoute.id!==o.option_id)fail('PREVIEW_REQUIRED');
        body.path=previewRoute.path;
      } else if (!submit) return { state_version:version, available:o.affordable!==false,
        ...pick(o,'option_id kind x y name permitted service price affordable afterHp afterMp impact order') };
      else if(equipment(o.kind)){
        wire='inventory.equip'; body={...origin,...equipmentBody(z,o)};
      } else if (o.kind==='story_reply'||o.kind.startsWith('hospital_')) {
        if (o.affordable===false) fail('BUDGET_EXCEEDED');
        wire='dialogue.reply';
        body={ session_id,...pick(z.dialogue,'generation request target'),...pick(o,'row button') };
        if (o.kind==='hospital_accept') Object.assign(body,{expected_hp:z.character.hp,expected_gold:z.character.gold},
          o.service===1 ? {expected_mp:z.character.mp} : {});
      } else {
      wire = o.kind === 'step' ? 'field.move' : 'field.turn';
      body = { session_id, expected_floor: p.floor, expected_x: p.x, expected_y: p.y,
        ...(o.kind === 'step' ? { x: o.x, y: o.y } : { direction: o.dir, interact: true, expected_target: o.object }) };
      }
    } else {
      wire = 'battle.action';
      body = { session_id, ...pick(b, 'lease wave sequence actor'), control: b.control.identity, kind: o.kind };
      if (o.kind === 'skill' || o.kind==='pet') body.tech = o.tech;
      if (o.variant) body.key=o.key;
      if (args.target !== undefined) body.target = args.target;
      if (grant) body.playtest_binding=z.playtest_binding;
      const preview = await get('battle.preview', body);
      if (!submit) return { state_version: version, permitted: o.permitted,
        ...pick(preview, 'available reason targets target_type target_valid remaining_ms origin steps path area affected_cells target_cells') };
      if (!preview.available || !preview.targets?.includes(args.target) || !preview.target_valid) fail('INVALID_TARGET');
      if (!(preview.remaining_ms > 2000)) fail('TURN_EXPIRING');
    }
    gate();
    if (grant) body.playtest_binding=z.playtest_binding;
    const a = { action_id: args.action_id, option_id: o.option_id, kind: o.kind, target: args.target,
      x: o.x, y: o.y, from: point(p), object: o.object, turn: turn(b), signature, status: 'submitted',
      deadline: now() + (wire === 'battle.action' ? 45000 : 20000) };
    if(o.kind==='walk'){[a.x,a.y]=body.path.at(-1);a.deadline=now()+42000;}
    if (grant) {
      a.run_id=run;
      before(a,z,o);
      if(o.kind==='talk' && o.name==='导力工房师')a.workshopNpc=true;
      if(o.kind.startsWith('arcane_')){
        rememberArcane(a,z,o);
        book.quote=book.preview=undefined;
      }
      if(o.kind==='story_reply'){
        a.revision=revision;
        a.localClose=o.button===2 || (o.button===1&&z.dialogue.request===327);
      }
      if (o.variant) a.variant=o.variant;
      if (o.kind.startsWith('hospital_')) Object.assign(a,pick(o,'service price afterHp afterMp'),{
        generation:z.dialogue.generation,object:z.dialogue.target,balance:z.character.gold,
        beforeHp:z.character.hp,beforeMp:z.character.mp,injury:z.character.injury});
    }
    a.event_seq = log('intent', { action_id: a.action_id, option_id: o.option_id, kind: o.kind,
      ...(grant?{recovery:{...a}}:{}), state_version: version, snapshot_id: latest, x: o.x, y: o.y, tech: o.tech, target: args.target });
    offered = undefined;
    receipts.set(a.action_id, a);
    pending = a;
    last=now();
    if (grant) gate();
    const { value, isError } = await raw.call(wire, body);
    if (isError || !value.result?.ok) {
      const code = value.result?.error?.code ?? value.error?.code ?? 'NO_RECEIPT';
      // Only an explicit validation failure or an unsent command is safe to mark rejected.
      if (value.delivery !== 'not_sent' && !(value.result?.ok === false &&
          ['STALE_POSITION','FIELD_UNAVAILABLE','NPC_NOT_FOUND','BLOCKED_CELL','STALE_BATTLE',
           'STALE_BATTLE_CONTROL','BATTLE_UNAVAILABLE','BATTLE_NOT_READY','OPTION_UNAVAILABLE',
           'STALE_ARCANE','ARCANE_UNAVAILABLE','STALE_DIALOGUE','DIALOGUE_UNSUPPORTED','DIALOGUE_REJECTED','STALE_EQUIPMENT','EQUIPMENT_NOT_QUEUED','STALE_PLAYTEST_ROLE','INVALID_ARGUMENT','THROTTLED'].includes(code))) stop(code);
      a.status = 'rejected';
      a.reason = code;
      pending = null;
      a.event_seq = log('receipt', publicReceipt(a));
      if (value.delivery === 'not_sent' || code === 'STALE_BATTLE_CONTROL') {
        if (grant) log('interruption',{reason:code,revision});
        halted=code;
      }
    } else {
      if(grant && a.kind==='walk')trackWalk(a,body);
      if(a.kind==='story_reply')a.closeConfirmed=closeProof(a,value.result);
      a.event_seq = log('submitted', { action_id: a.action_id, client_status: value.result.status,
        ...(a.closeConfirmed?{close_confirmed:true}:{}) });
    }
    return publicReceipt(a);
  }
  log('start', { allow:cfg.allow, max_actions:grant?null:cfg.max_actions, expires_ms:Number.isFinite(expires)?expires:null });
  return { name: cfg.replay ? 'cg2d-offline-replay' : 'cg2d-client-only', registry: toolRegistry(run,cfg), call(method, args) {
    const task = tail.then(async () => {
      try {
        const value=await dispatch(method,args);
        const image=value[capture];
        if(image)delete value[capture];
        return image?{value,image,isError:false}:{value,isError:false};
      } catch (err) {
        if (!err.pilot) {
          try { stop('BRIDGE_FAILURE'); } catch { /* report below */ }
        }
        const code=err.pilot ?? halted ?? 'BRIDGE_FAILURE';
        return { value: { error: { code, ...recovery(code) },
          pending: pending ? publicReceipt(pending) : null }, isError: true };
      }
    });
    tail = task.then(() => {});
    return task;
  } };
}

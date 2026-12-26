// Restricted, single-session pilot. No networking or game login here.
import { closeSync, existsSync, fsyncSync, openSync, readFileSync, readSync, statSync, unlinkSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { createHospital } from './hospital.mjs';
import { randomUUID } from 'node:crypto';
import { execFileSync } from 'node:child_process';
import { setTimeout as delay } from 'node:timers/promises';

const str = { type: 'string', minLength: 1, maxLength: 96 };
const number = (minimum, maximum) => ({ type: 'integer', minimum, maximum });
const version = number(1, Number.MAX_SAFE_INTEGER);
const pick = (obj, fields) => obj && Object.fromEntries(fields.split(' ').filter(k => Object.hasOwn(obj, k)).map(k => [k, obj[k]]));
const kinds = ['wait', 'move', 'attack', 'skill', 'interrupt', 'defend', 'escape', 'item', 'pet', 'transform'];
const allowed = new Set(['move', 'attack', 'defend', 'escape', 'interrupt', 'skill']);
const entries = [
  ['observe', '读取当前测试角色、附近可见格、对话和战斗。可操作项见 field_actions、hospital.actions 和 battle.actions。', {}, []],
  ['options', '按观察返回的选项查询合法目标，传 target 可预览路径。', { expected_version: version, option_id: str, target: number(-1, 288) }, ['expected_version', 'option_id']],
  ['act', '仅提交当前观察的选项。相邻格移动和医院操作不传 target，确认治疗会按本次报价扣费。使用观察分配的 action_id。结果未知时只能查回执。', { expected_version: version, option_id: str, action_id: str, target: number(-1, 288) }, ['expected_version', 'option_id', 'action_id']],
  ['receipt', '查询本次动作的服务端处理结果。', { action_id: str }, ['action_id']],
  ['wait', '有限等待后重新观察，不执行游戏动作。', { timeout_ms: number(50, 2000) }, ['timeout_ms']],
  ['summary', '获取本次已确认的动作数和最近结算。', {}, []],
];
export const registry = new Map(entries.map(([method, description, props, required]) => {
  const name = 'playtest_' + method;
  return [name, { method, definition: { name, description,
    inputSchema: { type: 'object', properties: { run_id: str, ...props }, required: ['run_id', ...required], additionalProperties: false },
    annotations: { readOnlyHint: method !== 'act' },
  } }];
}));

const fail = code => { throw Object.assign(new Error(code), { playtestCode: code }); };
const idPattern = /^[a-z0-9_-]{1,64}$/i;
function verifyProfile(p, preparing = false) {
  if (p.mode !== 'isolated_loopback' || !['battle_only', 'east_gate', 'hospital'].includes(p.scope) || typeof p.run_id !== 'string' || !idPattern.test(p.run_id) ||
      !p.instance_id || !p.character || !Number.isSafeInteger(p.process_id) || !Number.isSafeInteger(p.session_id) ||
      !Number.isSafeInteger(p.expires_ms) || p.expires_ms <= Date.now() || p.expires_ms > Date.now() + 28800000 ||
      !p.server_directory || (p.scope === 'hospital'
        ? !Number.isSafeInteger(p.budget) || p.budget < 0 || p.budget > 999999999 || p.can_spend !== (p.budget > 0)
        : p.can_spend !== false || (p.budget ?? 0) !== 0)) fail('INVALID_PROFILE');
  if (process.platform !== 'win32' || (!preparing && (!Number.isSafeInteger(p.server_pid) || !Number.isSafeInteger(p.database_pid))) ||
      !Number.isSafeInteger(p.game_port) || !Number.isSafeInteger(p.database_port) || !p.test_root ||
      ![p.game_port, p.database_port].every(n => n > 0 && n <= 65535) || p.game_port === p.database_port ||
      p.game_port === 25709 || p.database_port === 33317) fail('UNVERIFIED_TEST_ENVIRONMENT');
  // Parameters are JSON on stdin. Neither the operator profile nor game text is interpreted as shell code.
  const verify = String.raw`
$ErrorActionPreference='Stop'
[Console]::InputEncoding = [Text.UTF8Encoding]::new($false)
$cfg = [Console]::In.ReadToEnd() | ConvertFrom-Json
$root=[IO.Path]::GetFullPath($cfg.test_root).TrimEnd('\')
if ($root -notmatch '\\temp\\work\\[a-zA-Z0-9_-]+$' -or $cfg.server_directory -ne "$root\run") {throw 'root'}
foreach ($path in @($root,"$root\client","$root\run","$root\data-r2")) {
 if ((Get-Item -LiteralPath $path).Attributes -band [IO.FileAttributes]::ReparsePoint) {throw 'junction'}
}
$tcp=@(Get-NetTCPConnection -ErrorAction Stop)
if ($cfg.preparing) {
 $cfg.server_pid=[int]($tcp|Where-Object {$_.LocalPort -eq $cfg.game_port -and $_.State -eq 'Listen'}).OwningProcess
 $cfg.database_pid=[int]($tcp|Where-Object {$_.LocalPort -eq $cfg.database_port -and $_.State -eq 'Listen'}).OwningProcess
}
if ((Get-Process -Id $cfg.server_pid).Path -ne "$root\run\cgmsv.exe" -or
    (Get-Process -Id $cfg.process_id).Path -ne "$root\client\cg2d_re.exe") {throw 'binary'}
$db=Get-CimInstance Win32_Process -Filter ("ProcessId=" + [int]$cfg.database_pid)
if ($db.Name -ne 'mysqld.exe' -or !(($db.CommandLine.Replace('/','\')+' ').Contains("--datadir=$root\data-r2 "))) {throw 'database'}
foreach ($pair in @(@($cfg.game_port,$cfg.server_pid),@($cfg.database_port,$cfg.database_pid))) {
 $listeners=@($tcp|Where-Object {$_.LocalPort -eq $pair[0] -and $_.State -eq 'Listen'})
 if ($listeners.Count -ne 1 -or $listeners[0].LocalAddress -ne '127.0.0.1' -or $listeners[0].OwningProcess -ne $pair[1]) {throw 'listener'}
}
$client=@($tcp|Where-Object {$_.OwningProcess -eq $cfg.process_id -and $_.State -eq 'Established'})
$game=@($tcp|Where-Object {$_.OwningProcess -eq $cfg.server_pid -and $_.State -eq 'Established'})
if ($client.Count -ne 1 -or $client[0].RemoteAddress -ne '127.0.0.1' -or $client[0].RemotePort -ne $cfg.game_port -or
    !($game|Where-Object {$_.LocalPort -eq $cfg.game_port -and $_.RemotePort -eq $client[0].LocalPort}) -or
    !($game|Where-Object {$_.RemotePort -eq $cfg.database_port -and $_.RemoteAddress -eq '127.0.0.1'})) {throw 'connection'}
if (@($game|Where-Object {$_.LocalPort -eq $cfg.game_port}).Count -ne 1) {throw 'players'}
[Console]::Out.Write(("{0},{1}" -f $cfg.server_pid,$cfg.database_pid))
`;
  const check = execFileSync('powershell.exe', ['-NoProfile', '-NonInteractive', '-EncodedCommand',
    Buffer.from(verify, 'utf16le').toString('base64')], { input: JSON.stringify({ ...p, character: undefined, preparing, server_pid: p.server_pid ?? 0, database_pid: p.database_pid ?? 0 }),
    windowsHide: true, encoding: 'utf8', timeout: 15000, stdio: ['pipe', 'pipe', 'pipe'] });
  if (!/^[1-9]\d*,[1-9]\d*$/.test(check)) fail('UNVERIFIED_TEST_ENVIRONMENT');
  [p.server_pid, p.database_pid] = check.split(',').map(Number);
  return p;
}

// The route bounds are an operator restriction. Only the current visible neighbors are offered.
const sameCell = (a, b) => a && b && a.floor === b.floor && a.x === b.x && a.y === b.y;
const inRoute = (p, hospital) => p && (
  (hospital && p.floor === 1112 && p.x >= 5 && p.x <= 15 && p.y >= 29 && p.y <= 42 &&
    !(p.x >= 11 && p.x <= 13 && p.y >= 34 && p.y <= 37)) ||
  (p.floor === 1000 && p.x >= (hospital ? 218 : 235) && p.x <= 281 && p.y >= 77 && p.y <= 96) ||
  (p.floor === 100 && p.x >= 467 && p.x <= 488 && p.y >= 185 && p.y <= 207));
const directions = [[0,-1],[1,-1],[1,0],[1,1],[0,1],[-1,1],[-1,0],[-1,-1]];
function arrival(p) {
  if (p.floor === 1000 && p.x === 221 && p.y === 83) return { floor: 1112, x: 12, y: 42 };
  if (p.floor === 1112 && p.x === 12 && p.y === 42) return { floor: 1000, x: 221, y: 83 };
  if (p.floor === 1000 && p.x === 281 && p.y >= 87 && p.y <= 89) return { floor: 100, x: 475, y: 196 };
  if (p.floor === 100 && p.x === 470 && p.y >= 195 && p.y <= 197) return { floor: 1000, x: 277, y: 88 };
  return p;
}

// Operator-only bootstrap: no password, launch command, or writable path comes from an MCP request.
export async function preparePlaytest(raw, options) {
  const root = resolve(options['prepare-playtest']);
  const run = 'run-' + randomUUID();
  const sl = (await raw.call('client.sessions', {})).value.result;
  if (!sl?.ok || sl.sessions.length !== 1) fail('WRONG_INSTANCE');
  const p = verifyProfile({
    mode: 'isolated_loopback', scope: options.route ?? 'battle_only', test_root: root, server_directory: join(root, 'run'),
    process_id: sl.process_id, session_id: sl.current_session_id, instance_id: sl.instance_id,
    game_port: Number(options['game-port']), database_port: Number(options['database-port']),
    character: options.character, run_id: run, budget: Number(options.budget ?? 0), can_spend: Number(options.budget ?? 0) > 0, expires_ms: Date.now() + 1800000,
  }, true);
  const z = (await raw.call('playtest.snapshot', { session_id: p.session_id })).value.result;
  if (!z?.ok || z.character?.name !== p.character || z.phase !== 'field') fail('WRONG_ROLE_OR_PHASE');
  if (p.scope === 'hospital' && !z.checked_hospital) fail('UNSUPPORTED_ROUTE');
  if (p.scope !== 'battle_only' && (!z.checked_step || !inRoute(z.map, p.scope === 'hospital'))) fail('UNSUPPORTED_ROUTE');
  const path = join(root, run + '.json');
  writeFileSync(path, JSON.stringify(p, null, 2) + '\n', { encoding: 'utf8', flag: 'wx' });
  process.stdout.write(JSON.stringify({ run_id: run, profile: path, expires_ms: p.expires_ms }) + '\n', 'utf8');
}

// The observer reads only the local, opt-in server stream. Never infer completion from queued or the next turn.
function eventReader(file) {
  let offset = 0, fragment = '', cursor = 0;
  return consume => {
    if (!existsSync(file)) { if (offset) fail('EVENT_SOURCE_LOST'); return; }
    const size = statSync(file).size;
    if (size < offset || size - offset > 4194304) fail('EVENT_GAP');
    if (size === offset) return;
    const fd = openSync(file, 'r');
    const bytes = Buffer.alloc(size - offset);
    try { if (readSync(fd, bytes, 0, bytes.length, offset) !== bytes.length) fail('EVENT_GAP'); }
    finally { closeSync(fd); }
    const lines = (fragment + bytes.toString('utf8')).split('\n');
    fragment = lines.pop();
    if (fragment.length > 65536) fail('EVENT_GAP');
    for (const line of lines) {
      const ev = JSON.parse(line);
      if (ev.schema !== 1 || ev.source !== 'server' || ev.source_seq !== ++cursor) fail('EVENT_GAP');
      consume(ev);
    }
    offset = size;
  };
}

export function createPlaytest(raw, profilePath, signal) {
  const cfg = verifyProfile(JSON.parse(readFileSync(profilePath, 'utf8').replace(/^\uFEFF/, '')));
  const lock = join(cfg.server_directory, 'playtest-' + cfg.process_id + '.lock');
  const owner = process.pid + ':' + cfg.run_id;
  writeFileSync(lock, owner, { flag: 'wx', encoding: 'utf8' });
  process.once('exit', () => {
    try { if (readFileSync(lock, 'utf8') === owner) unlinkSync(lock); } catch { /* operator review */ }
  });
  const dir = dirname(profilePath);
  const journal = openSync(join(dir, cfg.run_id + '.jsonl'), 'wx');
  const pull = eventReader(join(cfg.server_directory, 'playtest-events.jsonl'));
  let seq = 0, current = 0, fingerprint = '', pending = null, halted = false, tail = Promise.resolve();
  let connection, role;
  const hospital = cfg.scope === 'hospital' ? createHospital(cfg, log, fail) : null;
  const guided = cfg.scope !== 'battle_only';
  let recent = null, nextId = 1, serverSeq = 0;
  const receipts = new Map(), leases = new Set(), casts = new Map();
  const commandKey = r => JSON.stringify([r.lease, Number(r.wave), r.sequence, r.actor, r.tech, r.target]);
  function log(event, data) {
    writeFileSync(journal, JSON.stringify({ schema: 1, label: 'ai_playtest', run_id: cfg.run_id,
      event_seq: ++seq, utc_ms: Date.now(), event, ...data }) + '\n', 'utf8');
    fsyncSync(journal);
    return seq;
  }
  function gate() {
    if (halted || signal.aborted || Date.now() >= cfg.expires_ms || existsSync(join(dir, cfg.run_id + '.stop')))
      fail('STOPPED');
    if (existsSync(join(dir, cfg.run_id + '.pause'))) fail('PAUSED');
  }
  function refresh() {
    pull(ev => {
      serverSeq = ev.source_seq;
      if (hospital && ['hospital_quote', 'hospital_result'].includes(ev.event)) {
        if (!ev.role || (role && role !== ev.role)) fail('HOSPITAL_MISMATCH');
        role = ev.role;
        hospital.consume(ev, pending);
        return;
      }
      if (guided && ev.event === 'field_transition') {
        const id = log('server', { fact: ev });
        const step = pending;
        if (step?.kind !== 'step' || !step.fact || step.warp || ev.role !== role ||
            ev.from?.map_type !== 0 || ev.to?.map_type !== 0 || !sameCell(ev.from, step.to) ||
            !sameCell(step.fact.to, step.to) || !sameCell(ev.to, arrival(step.to)) ||
            sameCell(step.to, ev.to)) fail('UNEXPECTED_MOVEMENT');
        step.warp = ev;
        step.event_ids.push(id);
        log('transition', { action_id: step.action_id, event_id: id });
        return;
      }
      if (guided && ev.event === 'field_step') {
        const id = log('server', { fact: ev });
        const step = pending;
        if (step?.kind !== 'step' || step.fact || ev.source_seq <= step.watermark ||
            !ev.role || (role && role !== ev.role) || ev.from?.map_type !== 0 || ev.to?.map_type !== 0 ||
            !sameCell(ev.from, step.from) || ev.direction !== step.direction) fail('UNEXPECTED_MOVEMENT');
        role = ev.role;
        step.fact = ev;
        step.event_ids.push(id);
        step.status = 'accepted';
        log('receipt', { action_id: step.action_id, status: step.status, event_id: id });
        return;
      }
      if (!leases.has(ev.lease)) return;
      const eventId = log('server', { fact: ev });
      if (ev.event === 'settled') {
        recent = { event_id: eventId, training: ev.training, wave_aborted: ev.wave_aborted,
          rewards_assigned: ev.rewards_assigned, loot_transfers: ev.loot_transfers };
      }
      const key = commandKey(ev);
      if (ev.event === 'settled') {
        for (const [id, cast] of casts) if (cast.lease === ev.lease) {
          cast.status = 'unknown';
          cast.reason = 'NO_RELEASE_EVIDENCE';
          casts.delete(id);
          log('receipt', { action_id: cast.action_id, status: cast.status, event_id: eventId });
        }
      }
      const resolving = ev.event === 'resolved';
      const r = resolving ? casts.get(key) : pending;
      if (!r || ev.source_seq <= r.watermark || ev.lease !== r.lease || ev.sequence !== r.sequence ||
          ev.actor !== r.actor || ev.wave !== Number(r.wave) || ev.kind !== kinds.indexOf(r.kind) ||
          ev.tech !== r.tech || ev.target !== r.target) return;
      if (ev.event === 'accepted') {
        if (r.accepted) fail('AMBIGUOUS_RECEIPT');
        r.accepted = true;
        r.status = 'accepted';
      } else if (r.accepted && (ev.event === 'executed' || ev.event === 'rejected' || resolving)) {
        if (resolving && ![2, 3].includes(ev.phase)) fail('AMBIGUOUS_RECEIPT');
        if (ev.phase === 1) {
          if (casts.has(key)) fail('AMBIGUOUS_RECEIPT');
          r.status = 'casting';
          casts.set(key, r);
        } else r.status = ev.event === 'rejected' ? 'rejected' : 'completed';
        r.outcome = pick(ev, 'actual_kind actual_target actual_tech phase escape');
        if (resolving) casts.delete(key);
        else pending = null;
      } else return;
      r.event_ids.push(eventId);
      log('receipt', { action_id: r.action_id, status: r.status, event_id: eventId });
    });
    if (pending && pending.status !== 'unknown' && Date.now() - pending.sent > 10000) {
      pending.status = 'unknown';
      log('receipt', { action_id: pending.action_id, status: pending.status });
    }
  }
  async function get(method, args = {}) {
    const { value, isError } = await raw.call(method, args);
    if (isError || !value.result?.ok) fail(value.result?.error?.code ?? value.error?.code ?? 'BRIDGE_ERROR');
    return value.result;
  }
  const receipt = r => pick(r, 'action_id status event_ids outcome reason');
  function reconcileStep(z, snapshotId) {
    const step = pending;
    if (step?.kind !== 'step' || !step.fact) return;
    const ev = step.fact;
    const battle = z.battle?.active && z.battle.lease && z.battle.lease !== '0';
    if (z.phase !== 'field' && !battle) return;
    if (!battle && (z.map?.moving || z.map?.waiting_for_map || z.map?.transition_pending)) return;
    if (ev.battle !== '0' && (!battle || z.battle.lease !== ev.battle)) return;
    const dest = arrival(step.to);
    // On encounter the client freezes the field sprite at the previous tile. The battle
    // lease proves entry. Require the server tile again before allowing another field step.
    const entered = battle && ev.battle === z.battle.lease && ev.battle !== '0';
    const moved = sameCell(step.warp?.to ?? ev.to, dest) && (sameCell(z.map, dest) || entered);
    const blocked = ev.result !== 0 && sameCell(ev.from, ev.to) && sameCell(z.map, ev.from) && !battle;
    if (!moved && !blocked) return;
    const status = moved ? 'completed' : 'rejected';
    if (entered) returnPoint = dest;
    step.outcome = { position: moved ? dest : step.from, transition: moved && dest.floor !== step.from.floor,
      in_battle: Boolean(battle) };
    if (blocked) step.reason = 'STEP_BLOCKED';
    step.status = status;
    step.event_ids.push(snapshotId);
    log('step_result', { action_id: step.action_id, status, snapshot_id: snapshotId, outcome: step.outcome });
    pending = null;
  }
  let snapshotId, returnPoint;
  async function observe() {
    gate();
    const sessions = await get('client.sessions');
    if (sessions.process_id !== cfg.process_id || sessions.instance_id !== cfg.instance_id ||
        sessions.current_session_id !== cfg.session_id || sessions.sessions.length !== 1) fail('WRONG_INSTANCE');
    const z = await get('playtest.snapshot', { session_id: cfg.session_id, inventory: true });
    if (z.character?.name !== cfg.character) fail('WRONG_ROLE');
    if ((guided && !z.checked_step) || (hospital && !z.checked_hospital)) fail('UNSUPPORTED_ROUTE');
    const b = z.battle;
    const binding = b.control?.identity;
    if (b.control?.centralized || (binding && binding.command_session_id !== String(cfg.session_id)))
      fail('CONTROL_CHANGED');
    if (binding) {
      const key = JSON.stringify(pick(binding, 'server_instance connection_id binding_epoch'));
      connection ??= key;
      if (key !== connection) fail('CONTROL_CHANGED');
    }
    if (b.lease && !leases.has(b.lease)) {
      recent = null;
      leases.add(b.lease);
    }
    refresh();
    const opts = new Map();
    const can = z.phase === 'player_turn' && z.can_act && b.can_submit && !b.submitted &&
      Boolean(binding) && !b.trait_choices?.length && b.remaining_ms > 2000;
    if (can) for (const [i, v] of (b.actions ?? []).entries()) {
      if (v.available && allowed.has(v.kind)) opts.set('o' + i, v);
    }
    if (returnPoint && z.phase === 'field' && !b.active && !z.map?.moving &&
        !z.map?.waiting_for_map && !z.map?.transition_pending) {
      if (!sameCell(z.map, returnPoint)) fail('UNEXPECTED_MOVEMENT');
      log('field_return', { position: returnPoint });
      returnPoint = null;
    }
    let treatment;
    if (hospital && pending?.kind.startsWith('hospital_')) {
      const result = hospital.complete(pending, z);
      if (result) treatment = { result, action: pending };
    }
    const walking = guided && z.phase === 'field' && z.can_act && !b.active && !z.map?.moving &&
      !z.map?.waiting_for_map && !z.map?.transition_pending && inRoute(z.map, hospital);
    if (walking) for (const cell of z.neighbors ?? []) {
      const to = { floor: z.map.floor, x: cell.x, y: cell.y };
      const direction = directions.findIndex(([dx, dy]) => z.map.x + dx === cell.x && z.map.y + dy === cell.y);
      if (direction >= 0 && cell.available && inRoute(to, hospital)) opts.set('s' + direction, { kind: 'step', to, direction });
    }
    const care = hospital?.choices(z, opts, walking);
    const state = {
      phase: z.phase,
      ...(care ? { hospital: care, pets: hospital.petsOf(z.inventory?.pets) } : {}),
      ...(guided ? { field_actions: [...opts].filter(([,v]) => ['step', 'hospital_talk'].includes(v.kind)).map(([option_id, v]) =>
        ({ option_id, kind: v.kind, x: v.to?.x, y: v.to?.y })) } : {}),
      character: pick(z.character, 'level hp max_hp mp max_mp experience injury gold job'),
      map: pick(z.map, 'floor name x y moving waiting_for_map transition_pending nearby_npcs'), neighbors: z.neighbors,
      shop: pick(z.shop, 'active mode title balance_text total scroll rows'),
      dialogue: pick(z.dialogue, 'active kind buttons options lines reply_supported'),
      battle: { ...pick(b, 'active actor width height movement blocked opening submitted ending can_submit'),
        units: b.units?.map(u => pick(u, 'id owner cell size enemy mercenary name hp max_hp mp max_mp cp max_cp range defending escaped revivable ailments pet_shield')),
        actions: [...opts].filter(([,v]) => allowed.has(v.kind)).map(([option_id, v]) => ({ option_id, ...pick(v, 'kind name tech range aim area mp cp cast recovery') })) },
    };
    const identity = { ...pick(b, 'lease wave sequence actor'), control: binding };
    const key = JSON.stringify([identity, state, z.focused_window, z.dialogue?.generation, z.inventory]);
    if (fingerprint !== key) {
      fingerprint = key;
      ++current;
      snapshotId = log('snapshot', { state_version: current, state, identity, focused_window: z.focused_window,
        ...(hospital ? { window: pick(z.dialogue, 'generation target request type') } : {}), inventory: z.inventory });
    }
    if (treatment) {
      const { action, result } = treatment;
      action.outcome = result;
      action.status = result.applied === false ? 'rejected' : 'completed';
      action.event_ids.push(snapshotId);
      log('hospital_receipt', { action_id: action.action_id, status: action.status,
        outcome: result, snapshot_id: snapshotId, fact_id: action.fact_id, ...hospital.budget() });
      pending = null;
    }
    reconcileStep(z, snapshotId);
    return { opts, identity, z, view: { run_id: cfg.run_id, state_version: current, ...state,
      remaining_ms: b.remaining_ms, can_act: (can || walking || Boolean(care?.actions.length)) && opts.size > 0 && !pending, action_id: pending?.action_id ?? 'a' + nextId,
      pending: pending && receipt(pending), event_seq: seq } };
  }
  async function dispatch(method, args) {
    if (args.run_id !== cfg.run_id) fail('WRONG_RUN');
    refresh();
    if (method === 'receipt' && (pending?.kind === 'step' || pending?.kind.startsWith('hospital_')) && pending.action_id === args.action_id &&
        !halted && !existsSync(join(dir, cfg.run_id + '.pause')) && !existsSync(join(dir, cfg.run_id + '.stop')))
      await observe();
    if (method === 'receipt') return receipt(receipts.get(args.action_id) ?? fail('UNKNOWN_ACTION'));
    if (method === 'summary') return { run_id: cfg.run_id, actions: receipts.size, ...(hospital ? { hospital: hospital.budget() } : {}),
      completed: [...receipts.values()].filter(r => r.status === 'completed').length,
      pending: pending && receipt(pending), casting: [...casts.values()].map(receipt),
      unknown: [...receipts.values()].filter(r => r.status === 'unknown').length, settlement: recent, event_seq: seq };
    const signature = JSON.stringify([args.expected_version, args.option_id, args.target ?? -1]);
    if (method === 'act' && receipts.has(args.action_id)) {
      const prior = receipts.get(args.action_id);
      if (prior.signature !== signature) fail('ID_CONFLICT');
      return receipt(prior);
    }
    gate();
    if (method === 'wait') await delay(args.timeout_ms, undefined, { signal });
    const { view, opts, identity, z } = await observe();
    if (method === 'observe' || method === 'wait') return view;
    if (pending) fail('ACTION_PENDING');
    if (args.expected_version !== current) fail('STALE_VERSION');
    if (!view.can_act) fail('NOT_ACTIONABLE');
    const choice = opts.get(args.option_id);
    if (!choice) fail('UNKNOWN_OPTION');
    const step = choice.kind === 'step';
    const from = pick(view.map, 'floor x y');
    const visit = hospital && choice.kind.startsWith('hospital_') ? hospital.prepare(choice, z, method === 'act') : null;
    const body = visit ? { session_id: cfg.session_id, ...visit.body } : step ? { session_id: cfg.session_id, x: choice.to.x, y: choice.to.y,
      expected_floor: from.floor, expected_x: from.x, expected_y: from.y }
      : { session_id: cfg.session_id, ...identity, kind: choice.kind };
    if (visit) {
      if (args.target !== undefined) fail('INVALID_TARGET');
      if (method === 'options') return { state_version: current, available: true, target_type: 'hospital',
        kind: choice.kind, service: choice.service, ...view.hospital };
    } else if (step) {
      if ((args.target ?? -1) !== -1) fail('INVALID_TARGET');
      if (method === 'options') return { state_version: current, available: true, target_type: 'neighbor',
        targets: [-1], target_valid: true, destination: choice.to };
    } else {
      if (choice.kind === 'skill') body.tech = choice.tech;
      if (args.target !== undefined) body.target = args.target;
      const preview = await get('battle.preview', body);
      if (method === 'options') return { state_version: current,
        ...pick(preview, 'available reason targets target_type target_valid remaining_ms origin steps path area affected_cells target_cells') };
      if (!preview.available || !preview.targets.includes(args.target ?? -1)) fail('INVALID_TARGET');
      if (!(preview.remaining_ms > 2000)) fail('TURN_EXPIRING');
    }
    if (method !== 'act' || args.action_id !== view.action_id) fail('WRONG_ACTION');
    // Serialize writes, record intent before crossing the pipe and never retry an uncertain send.
    refresh();
    gate();
    const r = { ...(visit ? visit.intent : step ? { from, to: choice.to, direction: choice.direction } : pick(identity, 'lease wave sequence actor')),
      kind: choice.kind, tech: body.tech ?? 0,
      target: args.target ?? -1, signature, action_id: args.action_id, watermark: serverSeq,
      sent: Date.now(), status: 'in_progress', event_ids: [] };
    r.event_ids.push(log('intent', { action: r, state_version: current }));
    receipts.set(r.action_id, r);
    pending = r;
    ++nextId;
    gate();
    if (visit) hospital.issue(r);
    const { value, isError } = await raw.call(visit?.method ?? (step ? 'field.move' : 'battle.action'), body);
    r.event_ids.push(log('transport', { action_id: r.action_id, request_id: value.request_id,
      phase: value.phase, status: value.result?.status, code: value.result?.error?.code ?? value.error?.code }));
    if (isError) {
      r.reason = value.result?.error?.code ?? value.error?.code ?? 'NO_RECEIPT';
      if (value.result?.ok === false && ['STALE_BATTLE', 'STALE_BATTLE_CONTROL', 'BATTLE_NOT_READY',
        'BATTLE_UNAVAILABLE', 'INVALID_ARGUMENT', 'BLOCKED_CELL', 'THROTTLED', 'FIELD_UNAVAILABLE', 'STALE_POSITION',
        'STALE_DIALOGUE', 'STALE_RESOURCES', 'OPTION_UNAVAILABLE', 'DIALOGUE_UNSUPPORTED', 'NPC_NOT_FOUND'].includes(r.reason)) {
        if (visit) hospital.release();
        pending = null;
        r.status = 'rejected';
      } else r.status = 'unknown';
      log('receipt', { action_id: r.action_id, status: r.status, reason: r.reason });
    }
    refresh();
    return receipt(r);
  }
  // Read the opt-in server preamble before offering even one action. Never replay older battles.
  pull(ev => {
    if (ev.source_seq === 1 && (ev.event !== 'ready' || ev.pid !== cfg.server_pid || (hospital && !ev.hospital) || (guided && (!ev.field_step || !ev.field_transition)))) fail('UNVERIFIED_EVENT_SOURCE');
    serverSeq = ev.source_seq;
  });
  if (serverSeq === 0) fail('UNVERIFIED_EVENT_SOURCE');
  log('start', { schema_revision: 2, budget: cfg.budget ?? 0, source_watermark: serverSeq, scope: cfg.scope, client_pid: cfg.process_id, server_pid: cfg.server_pid });
  const scoped = new Map([...registry].map(([name, tool]) => [name, {
    ...tool, definition: { ...tool.definition, description: tool.definition.description + ' 本次 run_id=' + cfg.run_id },
  }]));
  return { registry: scoped, call(method, args) {
    const result = tail.then(async () => {
      try { return { value: await dispatch(method, args), isError: false }; }
      catch (err) {
        const code = err.playtestCode ?? 'INTERNAL_FAILURE';
        if (['INTERNAL_FAILURE', 'EVENT_GAP', 'EVENT_SOURCE_LOST', 'WRONG_INSTANCE', 'WRONG_ROLE',
          'CONTROL_CHANGED', 'AMBIGUOUS_RECEIPT', 'UNSUPPORTED_ROUTE', 'UNEXPECTED_MOVEMENT', 'HOSPITAL_MISMATCH', 'APPROVAL_CHANGED', 'STOPPED'].includes(code)) halted = true;
        return { value: { error: { code, message: '请求未获确认，请读取回执或检查运行环境。' } }, isError: true };
      }
    });
    tail = result.then(() => undefined);
    return result;
  } };
}

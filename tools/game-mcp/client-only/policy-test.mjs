// In-memory tests only. No process or pipe is opened.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { createPilot } from './pilot.mjs';
const sample = JSON.parse(readFileSync(new URL('./fixtures/snapshots.json', import.meta.url), 'utf8'));
const same = (frame, config = {}) => {
  const input = { z: structuredClone(sample.snapshots[frame]), sessions: structuredClone(sample.sessions),
    now: 1, writes: [], events: [], target: 178 };
  const pilot = createPilot({ async call(method, args) {
    const ok = data => ({ value: { result: { ok: true, status: 'observed', ...data } } });
    if (method === 'client.sessions') return ok(input.sessions);
    if (method === 'playtest.snapshot') return ok(input.z);
    if (method === 'battle.preview') return ok({ available: true, targets: [input.target],
      target_valid: args.target === input.target, remaining_ms: input.left ?? 10000 });
    input.writes.push({ method, args });
    return input.uncertain ? { value: { delivery: 'submitted_or_unknown' }, isError: true } : ok({ status: 'queued' });
  } }, { run: 'test', allow: ['step','talk','battle'], max_actions: 3, minutes: 20,
    npcs: [{ floor: 1112, x: 8, y: 30, name: '护士尤美儿' }], character: '试玩员', ...config },
  { signal: new AbortController().signal, now: () => input.now, marker: () => false,
    record: (e, v) => input.events.push({ e, ...v }) });
  input.call = async (method, args = {}) => (await pilot.call(method, { run_id: 'test', ...args })).value;
  input.choose = async (kind, target) => {
    const v = await input.call('observe');
    const o = [...v.field_actions, ...v.battle.actions].find(f => f.kind === kind);
    assert(o);
    return { action_id: v.action_id, expected_version: v.state_version, option_id: o.option_id, target };
  };
  return input;
};
{
  const t = same('field');
  const guess = { action_id: 'a1', expected_version: 1, option_id: 's2' };
  assert.equal((await t.call('act', guess)).error.code, 'STALE_VERSION');
  await t.call('observe');
  t.z = structuredClone(sample.snapshots.moved);
  assert.equal((await t.call('act', guess)).error.code, 'STALE_VERSION');
  assert.equal((await t.call('act', { ...guess, expected_version: 2 })).error.code, 'STALE_VERSION');
  assert.equal(t.writes.length, 0);
}
{
  const t = same('nurse');
  const a = await t.choose('talk');
  const results = await Promise.all([t.call('act', a), t.call('act', a)]);
  assert.deepEqual(results[0], results[1]);
  assert.deepEqual(t.writes, [{ method: 'field.turn', args: { session_id: 1, expected_floor: 1112, expected_x: 8,
    expected_y: 31, direction: 0, interact: true, expected_target: 701 } }]);
  assert.equal((await t.call('act', { ...a, action_id: 'a2' })).error.code, 'ACTION_PENDING');
  t.z = structuredClone(sample.snapshots.dialogue);
  t.z.dialogue.target++;
  assert.equal((await t.call('receipt', { action_id: 'a1' })).status, 'submitted');
  t.z.dialogue.target--;
  assert.equal((await t.call('receipt', { action_id: 'a1' })).evidence, 'dialogue_visible');
  assert.equal((await t.call('observe')).can_act, false);
  assert(!JSON.stringify(t.events).includes('试玩员'));
}
for (const k of ['overlap', 'name', 'old', 'sid', 'wrongControl', 'choice', 'seconds']) {
  const t = same(['overlap','name','old'].includes(k) ? 'nurse' : 'player_turn');
  if (k === 'overlap') t.z.map.nearby_npcs.push({ ...t.z.map.nearby_npcs[0], id: 777 });
  if (k === 'name') t.z.map.nearby_npcs[0].name = '另一位';
  if (k === 'old') t.z.checked_hospital = false;
  if (k === 'sid') t.sessions.sessions.push({ session_id: 2 });
  if (k === 'wrongControl') t.z.battle.control.identity.command_session_id = '2';
  if (k === 'choice') t.z.battle.trait_choices = [12];
  if (k === 'seconds') t.z.battle.remaining_ms = 1900;
  const z = await t.call('observe');
  if (['overlap','name'].includes(k)) assert(!z.field_actions.some(o => o.kind === 'talk'));
  else if (k === 'old') assert.equal(z.error.code, 'CLIENT_VERSION');
  else if (k === 'sid') assert.equal(z.error.code, 'WRONG_INSTANCE');
  else if (k === 'wrongControl') assert.equal(z.error.code, 'CONTROL_CHANGED');
  else assert.equal(z.can_act, false);
  assert(!t.writes.length);
}
{
  const t = same('player_turn');
  const a = await t.choose('move', 178);
  assert.equal((await t.call('act', { ...a, target: 0 })).error.code, 'INVALID_TARGET');
  t.left = 10;
  assert.equal((await t.call('act', a)).error.code, 'TURN_EXPIRING');
  t.left = 7000;
  assert.equal((await t.call('act', a)).status, 'submitted');
  assert.equal(t.writes.length, 1);
  assert.equal(t.writes[0].args.actor, 5);
  assert.equal(t.writes[0].args.target, 178);
  assert.equal(t.writes[0].args.control.command_session_id, '1');
  t.z = structuredClone(sample.snapshots.next_turn);
  assert.equal((await t.call('receipt', { action_id: 'a1' })).evidence, 'turn_changed');
  t.z.battle.control.identity.connection_id = '8';
  assert.equal((await t.call('observe')).error.code, 'CONTROL_CHANGED');
}
{
  const t = same('attack_turn');
  t.target = 10;
  const a = await t.choose('attack', 10);
  assert.equal((await t.call('act', a)).status, 'submitted');
  t.z = sample.snapshots.after_battle;
  assert.equal((await t.call('receipt', { action_id: 'a1' })).evidence, 'field_visible');
}
for (const kind of ['timeout', 'delivery', 'instance', 'unexpected', 'movement', 'encounter', 'warp']) {
  const t = same('field');
  const a = await t.choose('step');
  if (kind === 'delivery') t.uncertain = true;
  await t.call('act', a);
  if (kind === 'timeout') t.now += 21000;
  if (kind === 'instance') t.sessions.instance_id = 'replacement';
  if (kind === 'unexpected') t.z.map.x += 12;
  if (kind === 'movement') t.z.phase = 'moving';
  if (kind === 'encounter') t.z = sample.snapshots.player_turn;
  if (kind === 'warp') t.z = sample.snapshots.nurse;
  const r = await t.call('receipt', { action_id: a.action_id });
  if (kind === 'movement') assert.equal(r.status, 'submitted');
  else if (kind === 'encounter') assert.equal(r.evidence, 'encounter_visible');
  else if (kind === 'warp') assert.equal(r.evidence, 'map_changed');
  else {
    assert.equal(r.status, 'unknown');
    assert((await t.call('summary')).stopped);
    assert.equal((await t.call('act', a)).status, 'unknown');
  }
  assert.equal(t.writes.length, 1);
}
console.log('离线策略检查通过。覆盖 NPC、战棋预览、授权与防重、身份变化、未决超时、异常落点、换图和遇敌。');

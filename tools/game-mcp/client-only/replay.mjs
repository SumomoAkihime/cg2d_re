// Three guided single-transition drills. No game pipe, no real metrics, no side effects.
import { readFileSync } from 'node:fs';
import { randomUUID } from 'node:crypto';
import { parseArgs } from 'node:util';
import { serve } from '../transport.mjs';
import { createPilot } from './pilot.mjs';

const fixtures = JSON.parse(readFileSync(new URL('./fixtures/snapshots.json', import.meta.url), 'utf8'));
const scenes = {
  field: ['moved', 'step'],
  nurse: ['dialogue', 'talk'],
  player_turn: ['next_turn', 'battle'],
  attack_turn: ['after_battle', 'battle'],
};
const { values: { scene = 'field' } } = parseArgs({ options: { scene: { type: 'string' } } });
if (!Object.hasOwn(scenes, scene)) throw Error('请选择 field / nurse / player_turn / attack_turn');
const [next, allow] = scenes[scene];
const cfg = {
  run: 'replay-' + randomUUID(), replay: true, allow: [allow], minutes: 60, max_actions: 1,
  character: '试玩员', npcs: [{ floor: 1112, x: 8, y: 30, name: '护士尤美儿' }],
};
let index = scene, seq = 0;
const success = result => ({ value: { result: { ok: true, status: 'observed', ...result } }, isError: false });
const simulated = { async call(method, args) {
  if (method === 'client.sessions') return success(fixtures.sessions);
  if (method === 'playtest.snapshot') {
    const z = structuredClone(fixtures.snapshots[index]);
    if (index === 'field') for (const o of z.neighbors) o.available = o.x === 278 && o.y === 88;
    return success(z);
  }
  const move = scene === 'player_turn';
  const kind = move ? 'move' : 'attack', target = move ? 178 : 10;
  if (method === 'battle.preview') {
    const available = index === scene && args.kind === kind;
    return success({ available, target_type: move ? 'cell' : 'unit', targets: available ? [target] : [],
      remaining_ms: 15000, ...(args.target === undefined ? {} : { target_valid: available && args.target === target }) });
  }
  if (index !== scene || !(
    (allow === 'step' && method === 'field.move' && args.x === 278 && args.y === 88) ||
    (allow === 'talk' && method === 'field.turn' && args.expected_target === 701 && args.direction === 0) ||
    (allow === 'battle' && method === 'battle.action' && args.kind === kind && args.target === target)
  )) throw Error('回放不支持该操作');
  index = next;
  return success({ status: 'queued' });
} };
await serve({ pipe: null }, (_, signal) => createPilot(simulated, cfg, {
  signal, record: () => ++seq, marker: () => false,
}));

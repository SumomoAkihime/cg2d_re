// 只接受本入口的客户端审计日志，不把回放和增强服记录合并进试玩。
import { battleAudit } from './field.mjs';
import { readFileSync } from 'node:fs';
import { parseArgs } from 'node:util';
const { values } = parseArgs({ options: { journal: { type: 'string' }, json: { type: 'boolean' } } });
if (!values.journal) throw Error('请传 --journal 本次运行的.jsonl');
const text = readFileSync(values.journal, 'utf8');
const lines = text.split('\n');
const partial = lines.pop() !== '';
const actions = new Map(), snapshots = new Map();
const battles=battleAudit();
let run, start, last, visits = 0, previous;
function require(ok, index) {
  if (!ok) throw Error('客户端记录不完整或顺序冲突，行号 ' + index);
}
for (const [i,line] of lines.entries()) {
  const row = JSON.parse(line);
  const n = i + 1;
  if (!i) {
    run = row.run_id;
    require(row.event === 'start' && /^client-[a-f0-9-]{36}$/u.test(run), n);
  }
  require(row.run_id === run && row.event_seq === n && row.schema === 1 &&
    row.source === 'client_only' && row.label === 'ai_playtest', n);
  if (!i) continue;
  const id = row.action_id;
  if (row.event === 'snapshot') {
    const z = row.state;
    battles.snapshot(row);
    snapshots.set(n, row);
    if (z.in_battle === true && previous === false) visits++;
    if (typeof z.in_battle === 'boolean') previous = z.in_battle;
    if (z.phase === 'field') {
      const point = { event_seq: n, floor: z.floor, x: z.x, y: z.y, hp: z.hp, mp: z.mp,
        injury: z.injury, gold: z.gold, level:z.level, experience: z.experience, pets: z.pets };
      start ??= point;
      last = point;
    }
  } else if (row.event === 'intent') {
    require(id === 'a' + (actions.size + 1) && snapshots.get(row.snapshot_id)?.state_version === row.state_version, n);
    actions.set(id, { id, intent: n, kind: row.kind, status: 'unknown' });
  } else if (row.event === 'submitted') {
    const a = actions.get(id);
    require(a && !a.submitted && !a.receipt, n);
    a.submitted = n;
  } else if (row.event === 'receipt') {
    const a = actions.get(id);
    require(a && !a.receipt && a.kind === row.kind && ['observed','rejected','unknown'].includes(row.status), n);
    if (row.status === 'observed') require(a.submitted && row.snapshot_id > a.submitted && snapshots.has(row.snapshot_id), n);
    Object.assign(a, { receipt: n, status: row.status, evidence: row.evidence, reason: row.reason });
  } else require(false, n);
}
require(run, 1);
const list = [...actions.values()];
const unknown = list.filter(a => a.status === 'unknown').map(a => a.id);
const counts = Object.fromEntries(['observed','rejected','unknown'].map(k => [k, list.filter(a => a.status === k).length]));
const summary = { source: 'client_only', run_id: run, lines: lines.length, partial, counts, unknown, visits, start, last, battles:battles.summary(), actions: list };
if (values.json) console.log(JSON.stringify(summary, null, 2));
else {
  const render = p => p ? '第 ' + p.event_seq + ' 行，地图 ' + p.floor + ' (' + p.x + ',' + p.y +
    ')，HP ' + p.hp + '，MP ' + p.mp + '，经验 ' + p.experience + '，金币 ' + p.gold : '未取得';
  console.log(['# 纯客户端试玩核对', '', '运行号 ' + run, '',
    '- 首次稳定地图观察为' + render(start), '- 最后稳定地图观察为' + render(last),
    '- 从非战斗转为战斗的可见次数为 ' + visits + '。不判胜负或发奖。',
    ...(summary.battles.latest ? ['- 最近战斗前后可见状态与背包净变化（来源未核实） '+JSON.stringify(summary.battles.latest)] : []),
    '- 观察到后续变化 ' + counts.observed + ' 次，明确拒绝 ' + counts.rejected + ' 次。',
    '- 未决 ' + counts.unknown + ' 次。' + (unknown.length ? '请核对 ' + unknown.join('、') : ''),
    partial ? '- 末行不完整，已舍弃。该次数据不完整。' : '',
    '', '|动作|操作|意图行|回执行|状态|证据或原因|','|---|---|---:|---:|---|---|',
    ...list.map(a => [a.id, a.kind, a.intent, a.receipt ?? '—', a.status, a.evidence ?? a.reason ?? '待核'].join(' | ')),
  ].join('\n'));
}
if (partial || unknown.length) process.exitCode = 2;

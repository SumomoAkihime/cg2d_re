// Windows 离线验收。只连接本进程刚创建的随机命名管道，不读取外部客户端配置。
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { randomUUID } from 'node:crypto';
import { once } from 'node:events';
import { existsSync, mkdtempSync, readFileSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:net';
import { dirname, join, resolve } from 'node:path';
import { createInterface } from 'node:readline';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';
import { createPipeClient } from '../transport.mjs';
import { config as loadConfig,operator } from './task.mjs';

const { values } = parseArgs({ options: { work: { type: 'string' } } });
assert.equal(process.platform, 'win32', '离线管道验收需要 Windows。');
assert(values.work?.trim(), '请用 --work 指定本机可写的测试目录。');
const root = resolve(values.work);
assert(/^[a-z]:\\/iu.test(root), '请使用本机盘符下的测试目录。');
const dir = mkdtempSync(join(root, 'client-selftest-'));
const runs = join(dir, 'runs');
const entry = fileURLToPath(new URL('./client.mjs', import.meta.url));
const { sessions, snapshots } = JSON.parse(readFileSync(new URL('./fixtures/snapshots.json', import.meta.url), 'utf8'));
const pipe = 'cg2d-selftest-' + randomUUID();
const base = { pipe, character: '试玩员', minutes: 20, max_actions: 60, allow: [] };
const write = (file, value) => writeFileSync(file, value, { encoding: 'utf8', flag: 'wx' });
const start = snapshots.field.map, end = snapshots.moved.map;
const requests = new Set();
const issued=new Set();
let testLease=false;
let writes = 0, frame = snapshots.field, mockError;

function respond(q) {
  assert.equal(q.version, 1);
  assert.match(q.request_id, /^[0-9a-f]{32}:[1-9]\d*$/u);
  assert(!requests.has(q.request_id));
  requests.add(q.request_id);
  if (q.method === 'client.sessions') {
    assert.deepEqual(q.args, {});
    return sessions;
  }
  assert.equal(q.session_id, 1);
  if (q.method === 'playtest.snapshot') {
    assert.deepEqual(q.args, { inventory: true });
    return frame;
  }
  assert.equal(q.method, 'field.move', '出现未授权的客户端方法');
  assert.equal(++writes, 1, '发生多次移动或越权操作');
  assert.deepEqual(q.args, { expected_floor: start.floor, expected_x: start.x, expected_y: start.y, x: end.x, y: end.y });
  frame = snapshots.moved;
  return { ok: true, status: 'queued' };
}

const server = createServer(socket => {
  socket.on('error', err => { mockError ??= err; });
  const reader = createInterface({ input: socket, crlfDelay: Infinity });
  reader.once('line', line => {
    try {
      const q = JSON.parse(line);
      const reply = { request_id: q.request_id, phase: 'completed', session_id: 1, result: respond(q) };
      if(testLease){
        if(q.method==='client.sessions' && q.request_id.endsWith(':1')){
          reply.bridge_lease='0123456789abec01'+(issued.size+1).toString(16).padStart(16,'0');
          issued.add(reply.bridge_lease);
        } else assert(issued.has(q.request_id.slice(0,32)));
      }
      socket.end(JSON.stringify(reply) + '\n', 'utf8');
    } catch (err) {
      mockError ??= err;
      socket.end();
    }
  });
});

// 串行读取每条响应，通知没有响应。所有子进程均通过 stdin EOF 正常退出。
async function session(config, verify, crash=false) {
  const hook = "process.stdin.on('data',x=>{if(x.toString().includes('test_exit_only'))process.exit(17)})";
  const preload = crash ? ['--import','data:text/javascript,'+encodeURIComponent(hook)] : [];
  const child = spawn(process.execPath, [...preload,entry, '--config', config], {
    cwd: dir, windowsHide: true, stdio: ['pipe', 'pipe', 'pipe'],
  });
  const closed = once(child, 'close');
  const reader = createInterface({ input: child.stdout, crlfDelay: Infinity });
  const lines = reader[Symbol.asyncIterator]();
  let index = 0, stderr = '';
  child.stderr.setEncoding('utf8').on('data', data => { stderr += data; });
  const send = message => child.stdin.write(JSON.stringify({ jsonrpc: '2.0', ...message }) + '\n', 'utf8');
  async function rpc(method, params, expectedError) {
    const id = ++index;
    send({ id, method, params });
    let timer;
    try {
      const line = await Promise.race([lines.next(), new Promise((_, reject) => {
        timer = setTimeout(() => reject(Error('stdio 响应超时 ' + method)), 15000);
      })]);
      if (mockError) throw mockError;
      assert(!line.done, 'stdio 意外结束 ' + stderr);
      const reply = JSON.parse(line.value);
      assert.equal(reply.jsonrpc, '2.0');
      assert.equal(reply.id, id);
      assert.equal(reply.error?.code, expectedError, JSON.stringify(reply.error));
      assert.equal(Object.hasOwn(reply, 'result'), expectedError === undefined);
      return reply.result;
    } finally {
      clearTimeout(timer);
    }
  }
  try {
    if (verify) {
      const protocolVersion = '2025-06-18';
      const hello = await rpc('initialize', { protocolVersion, capabilities: {}, clientInfo: { name: 'offline-test', version: '1' } });
      assert.equal(hello.protocolVersion, protocolVersion);
      assert.equal(hello.serverInfo.name, 'cg2d-client-only');
      assert.deepEqual(hello.capabilities, { tools: {} });
      await rpc('tools/list', {}, -32002);
      send({ method: 'notifications/initialized' });
      const { tools } = await rpc('tools/list', {});
      assert.deepEqual(tools.map(t => t.name).sort(),
        ['act', 'observe', 'options', 'receipt', 'summary', 'wait'].map(k => 'playtest_' + k));
      const run = tools[0].inputSchema.properties.run_id.enum[0];
      assert.match(run, /^client-[a-f0-9-]{36}$/u);
      for (const t of tools) {
        assert.deepEqual(t.inputSchema.properties.run_id.enum, [run]);
        assert(t.inputSchema.required.includes('run_id'));
        assert.equal(t.inputSchema.additionalProperties, false);
        assert.equal(t.annotations.readOnlyHint, t.name !== 'playtest_act');
      }
      const before = requests.size;
      for (const name of ['game_list_sessions', 'game_move']) {
        await rpc('tools/call', { name, arguments: {} }, -32602);
      }
      async function call(method, args = {}, error) {
        const result = await rpc('tools/call', { name: 'playtest_' + method, arguments: { run_id: run, ...args } });
        const out = result.structuredContent;
        assert.deepEqual(result.content, [{ type: 'text', text: JSON.stringify(out) }]);
        assert.equal(result.isError, error !== undefined, JSON.stringify(out.error));
        assert.equal(out.error?.code, error);
        return out;
      }
      await call('observe', { run_id: 'client-other' }, 'invalid_arguments');
      assert.equal(requests.size, before, '未注册工具或错误运行号不应访问管道');
      await verify(call, run);
    }
  } finally {
    if (crash) send({method:'test_exit_only'});
    else child.stdin.end();
    const [code, signal] = await closed;
    if (mockError) throw mockError;
    assert.equal(signal, null);
    assert.equal(code, crash ? 17 : verify ? 0 : 1, stderr);
    if (verify) assert.equal(stderr, '');
    else assert.match(stderr, /RUN_LOCK_OR_USED_PERMIT/u);
    assert.equal((await lines.next()).done, true, '子进程多发了 stdio 消息');
    assert(!existsSync(join(dirname(config), 'runs', pipe + '.lock')), '正常退出应释放运行锁');
  }
}

function selectStep(view, allowed) {
  assert.equal(view.source, 'client_only');
  assert.equal(view.phase, 'field');
  assert.equal(view.map.floor, start.floor);
  assert.equal(view.map.x, start.x);
  assert.equal(view.map.y, start.y);
  assert.deepEqual(view.inventory.items, snapshots.field.inventory.items.map(i=>({...i,quantity:Math.max(1,i.count)})));
  assert.equal(view.can_act, allowed);
  const step = view.field_actions.find(o => o.kind === 'step' && o.x === end.x && o.y === end.y);
  assert.equal(step.permitted, allowed);
  return { expected_version: view.state_version, option_id: step.option_id, action_id: view.action_id };
}

function config(name, fields) {
  const path = join(dir, name + '.json');
  write(path, JSON.stringify({ ...base, ...fields }) + '\n');
  return path;
}

server.listen({ path: '\\\\.\\pipe\\' + pipe, exclusive: true });
await once(server, 'listening');
try {
  // 模拟配套客户端，确认桥使用签发编号。这里只验证传输，C++ 回收需实机另验。
  testLease=true;
  for(let i=0;i<65;i++){
    const raw=createPipeClient({pipe:'\\\\.\\pipe\\'+pipe,timeoutMs:3500},new AbortController().signal);
    const a=await raw.call('client.sessions',{});
    assert(!a.isError && !a.value.bridge_lease);
    const b=await raw.call('playtest.snapshot',{session_id:1,inventory:true});
    assert.equal(b.value.request_id,'0123456789abec01'+(i+1).toString(16).padStart(16,'0')+':2');
    assert(!b.isError);
  }
  assert.equal(issued.size,65);
  testLease=false;
  await session(config('readonly', {}), async call => {
    const step = selectStep(await call('observe'), false);
    await call('act', step, 'NOT_AUTHORIZED');
    assert.equal((await call('summary')).actions_left, 60);
  });
  await session(config('wrong-role', { character: '其他角色', allow: ['step'], permit: 'wrong-role' }), async call => {
    await call('observe', {}, 'WRONG_ROLE_OR_OFFLINE');
    assert.equal((await call('summary')).stopped, true);
  });
  assert.equal(writes, 0);
  const file = config('move', { allow: ['step'], permit: 'move' });
  await session(file, async () => {});
  await session(file, async () => {},true);
  assert(!existsSync(join(runs,'permit-move.used')));
  await session(file, async (call, run) => {
    const alternate = mkdtempSync(join(dir, 'copy-'));
    const shadow = join(alternate, 'other.json');
    write(shadow, JSON.stringify({ ...base, pipe: pipe.toUpperCase() }));

    await call('act', { expected_version: 1, option_id: 's2', action_id: 'a1' }, 'OBSERVE_FIRST');
    const view = await call('observe');
    await session(shadow, c => c('observe', {}, 'RUN_LOCK_OR_USED_PERMIT'));
    const step = selectStep(view, true);
    const { expected_version, option_id, action_id } = step;
    const option = await call('options', { expected_version, option_id });
    assert.deepEqual(option, { state_version: expected_version, available: true, option_id, kind: 'step', x: end.x, y: end.y, permitted: true });
    assert.equal(writes, 0);
    const submitted = await call('act', step);
    assert.equal(submitted.status, 'submitted');
    assert.equal(submitted.action_id, action_id);
    assert.equal(writes, 1);
    assert.deepEqual(await call('act', step), submitted);
    const moved = await call('observe');
    assert.equal(moved.map.x, end.x);
    assert.equal(moved.map.y, end.y);
    assert(moved.state_version > expected_version);
    assert.notEqual(moved.action_id, action_id);
    const receipt = await call('receipt', { action_id });
    assert.equal(receipt.status, 'observed');
    assert.equal(receipt.evidence, 'destination_visible');
    assert.equal(receipt.action_id, action_id);
    assert.deepEqual(await call('act', step), receipt);
    await call('act', { ...step, option_id: 'different' }, 'ID_CONFLICT');
    await call('act', { ...step, action_id: moved.action_id }, 'STALE_VERSION');
    assert.equal((await call('wait', { timeout_ms: 50 })).state_version, moved.state_version);
    const summary = await call('summary');
    assert.deepEqual(summary.counts, { submitted: 0, observed: 1, rejected: 0, unknown: 0 });
    assert.equal(summary.actions_left, 59);
    assert.equal(summary.pending, null);
    assert.equal(writes, 1);
    const events = readFileSync(join(runs, run + '.jsonl'), 'utf8').trim().split('\n').map(line => JSON.parse(line));
    assert(events.every((e, i) => e.event_seq === i + 1 && e.source === 'client_only' && e.run_id === run));
    assert.deepEqual(events.filter(e => e.action_id === action_id).map(e => e.event), ['intent', 'submitted', 'receipt']);
    const before = requests.size;
    write(join(runs, run + '.pause'), '');
    await call('observe', {}, 'PAUSED');
    assert.equal((await call('summary')).paused, true);
    write(join(runs, run + '.stop'), '');
    await call('observe', {}, 'STOPPED');
    assert.equal((await call('summary')).stopped, true);
    assert.equal(requests.size, before);
  });
  const before = requests.size;
  await session(file, c => c('observe', {}, 'RUN_LOCK_OR_USED_PERMIT')); // 重启不能复用已消耗的操作许可。
  assert.equal(requests.size, before);
  assert.equal(writes, 1);
  const binding={account_tag:'77',endpoint:'127.0.0.1:25887',line:0,registration:123,slot:0};
  const profile=join(dir,'long.json');
  write(profile,JSON.stringify({pipe,character:base.character,mode:'long',binding,minutes:'unlimited',
    grant_until_ms:'manual',allow:[],npcs:[],budget:{total:0,once:0,reserve:0},retries:0,interval_ms:250}));
  const cfg=loadConfig(profile);
  operator(cfg,'authorize');
  const id=operator(cfg,'start').task_id;
  const path=join(runs,id+'.jsonl');
  await session(profile, async()=>{});
  await session(profile, async()=>{},true);
  assert(!existsSync(path));
  frame={...snapshots.field,playtest_binding:{...binding,entry:'1',connection:'1'}};
  let firstRun;
  await session(profile,async(c,run)=>{
    firstRun=run;
    assert.equal((await c('observe')).task_id,id);
    await session(profile, other=>other('observe',{},'RUN_LOCK_OR_USED_PERMIT'));
    assert.equal((await c('summary')).action_count,0);
  });
  await session(profile,async(c,run)=>{
    assert.notEqual(run,firstRun);
    const v=await c('observe');
    assert.equal(v.task_id,id);assert.equal(v.actions_left,null);
    assert(v.state_version>=2);
  });
  operator(cfg,'stop');
  await session(profile,c=>c('observe',{},'STOPPED'));
  assert.equal(writes,1);
  process.stdout.write('离线 stdio 自检通过。已核对六项工具、只读与角色限制、移动与回执、重复操作、旧观察、暂停和终止、许可不可复用。模拟移动共 1 次。\n', 'utf8');
} finally {
  await new Promise(resolveClose => server.close(resolveClose));
}

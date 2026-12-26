// 此入口只注册客户端观察与受限操作。无配置或配置无效时退出。
import { mkdirSync, readFileSync, existsSync, openSync, writeFileSync, closeSync, fsyncSync, unlinkSync } from 'node:fs';
import { join } from 'node:path';
import { randomUUID } from 'node:crypto';
import { createServer } from 'node:net';
import { once } from 'node:events';
import { parseArgs } from 'node:util';
import { serve } from '../transport.mjs';
import { createPilot, toolRegistry } from './pilot.mjs';

import { config, journal } from './task.mjs';
import { createHash } from 'node:crypto';

function start(raw, signal, cfg, run) {
  const dir = cfg.dir;
  mkdirSync(dir, { recursive: true });
  const lock = join(dir, cfg.pipe.toLowerCase() + '.lock');
  const marker = (suffix) => existsSync(join(dir, suffix)) || existsSync(join(dir, run + '.' + suffix));
  if (marker('stop')) throw Error('STOPPED');
  if (cfg.long) {
    const j = journal(cfg, run);
    return createPilot(raw,{...cfg,run},{...j,signal,marker});
  }
  writeFileSync(lock, run, { flag: 'wx', encoding: 'utf8' });
  let fd;
  process.once('exit', () => {
    if (fd !== undefined) closeSync(fd);
    if (existsSync(lock) && readFileSync(lock, 'utf8') === run) unlinkSync(lock);
  });
  // A new stdio child must never silently acquire the same write permission after restart.
  if (cfg.allow.length) writeFileSync(join(dir, 'permit-' + cfg.permit + '.used'), run, { flag: 'wx', encoding: 'utf8' });
  fd = openSync(join(dir, run + '.jsonl'), 'wx');
  let seq = 0;
  function record(event, fields) {
    const row = { ...fields, schema: 1, label: 'ai_playtest', source: 'client_only', run_id: run, event_seq: ++seq, utc_ms: Date.now(), event };
    writeFileSync(fd, JSON.stringify(row) + '\n', { encoding: 'utf8' });
    if (event !== 'snapshot') fsyncSync(fd);
    return seq;
  }
  return createPilot(raw, { ...cfg, run }, { record, signal, marker });
}
const guards = [];
async function exclusive(id) {
  const guard = createServer(socket => socket.destroy());
  guard.listen({ path: '\\\\.\\pipe\\cg2d-pilot-lock.' + id, exclusive: true });
  await once(guard,'listening');
  guards.push(guard);
}
function lazy(raw,signal,cfg) {
  const run = 'client-' + randomUUID();
  let activating;
  const reject = code => ({ isError:true, value:{error:{code}} });
  async function activate() {
    try {
      await exclusive(cfg.pipe.toLowerCase());
      // A second game pipe must not let another controller claim the same character.
      await exclusive('role.'+createHash('sha256').update(cfg.character.normalize('NFC').toLowerCase(),'utf8').digest('hex'));
      if (signal.aborted) throw Error('STOPPED');
      return start(raw,signal,cfg,run);
    } catch (err) {
      for (const g of guards.splice(0)) g.close();
      return { call:()=>reject(err.pilot ?? (['EEXIST','EADDRINUSE','EACCES'].includes(err.code) ?
        'RUN_LOCK_OR_USED_PERMIT' : err.message==='STOPPED' ? 'STOPPED' : 'CONFIG_OR_IO')) };
    }
  }
  return { name:'cg2d-client-only', registry:toolRegistry(run,cfg), async call(method,args) {
    if (!activating && method !== 'observe') return reject('OBSERVE_FIRST');
    activating ??= activate();
    return (await activating).call(method,args);
  }};
}
try {
  const { values } = parseArgs({ options:{config:{type:'string'}} });
  const cfg=config(values.config);
  if (process.platform!=='win32') throw Error('WINDOWS_REQUIRED');
  await serve({pipe:'\\\\.\\pipe\\'+cfg.pipe,timeoutMs:3500},(raw,signal)=>lazy(raw,signal,cfg));
} catch {
  process.stderr.write('纯客户端入口中止，请核对配置及操作授权。\n','utf8');
  process.exitCode=1;
} finally {
  for (const guard of guards.splice(0)) guard.close();
}

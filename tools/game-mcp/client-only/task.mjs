import {battleAudit} from './field.mjs';
import {permissions,paid,vector,zeros} from './arcane.mjs';
// 操作员状态与逐动作持久化。命令不注册为 MCP 工具。
import { readSync, readFileSync, writeFileSync, openSync, closeSync, fsyncSync, renameSync, unlinkSync, existsSync, mkdirSync } from 'node:fs';
import { resolve, dirname, join, basename } from 'node:path';
import { randomUUID, createHash } from 'node:crypto';
import { pipeNamePattern } from '../transport.mjs';

const digest = x => createHash('sha256').update(x, 'utf8').digest('hex');
const check = (ok, why = 'CONFIG') => { if (!ok) throw Object.assign(Error(why), { pilot: why }); };
const uint = n => Number.isSafeInteger(n) && n >= 0;
const load = file => JSON.parse(readFileSync(file, 'utf8').replace(/^\uFEFF/u,''));
export function config(path) {
  const file = resolve(path), x = load(file);
  const long = x.mode === 'long';
  const keys = ['pipe','character','allow','minutes','npcs', ...(long ?
    ['mode','binding','budget','fragments','interval_ms','grant_until_ms','retries'] : ['max_actions','permit'])];
  check(Object.keys(x).every(k => keys.includes(k)) && typeof x.pipe === 'string' && pipeNamePattern.test(x.pipe) &&
    typeof x.character === 'string' && x.character.trim() && x.character.length <= 64 && !/[\x00-\x1f]/u.test(x.character));
  const cfg = { allow: [], npcs: [], ...x };
  const allowed = ['step','talk','battle', ...(long ? ['hospital_quote','hospital_accept','hospital_close','battle_pet','battle_trait','story_reply','equip','unequip','replace','walk','navigate','cross_map','frame',...permissions] : [])];
  check(Array.isArray(cfg.allow) && cfg.allow.every(k => allowed.includes(k)) &&
    Array.isArray(cfg.npcs) && cfg.npcs.length <= 32 && cfg.allow.includes('talk') === (cfg.npcs.length > 0) &&
    cfg.npcs.every(n => typeof n?.name === 'string' && n.name.trim() && [n.floor,n.x,n.y].every(uint)));
  if (!long) {
    if (x.minutes === undefined) cfg.minutes = 20;
    if (x.max_actions === undefined) cfg.max_actions = 60;
    check(uint(cfg.minutes) && cfg.minutes >= 1 && cfg.minutes <= 480 &&
      uint(cfg.max_actions) && cfg.max_actions >= 1 && cfg.max_actions <= 2000 &&
      (cfg.allow.length ? typeof cfg.permit === 'string' && /^[a-zA-Z0-9_-]{1,48}$/u.test(cfg.permit) : cfg.permit === undefined));
  } else {
    const b = x.binding, a = x.budget;
    check(b && typeof b.endpoint === 'string' && /^[^\s]{1,160}:\d{1,5}$/u.test(b.endpoint) &&
      typeof b.account_tag === 'string' && /^\d{1,20}$/u.test(b.account_tag) && [b.line,b.slot,b.registration].every(uint) &&
      Object.keys(b).sort().join() === 'account_tag,endpoint,line,registration,slot');
    check((x.minutes === 'unlimited' || (uint(x.minutes) && x.minutes > 0 && Number.isSafeInteger(Date.now()+x.minutes*60000))) &&
      (x.grant_until_ms === 'manual' || uint(x.grant_until_ms)) && a && [a.total,a.once,a.reserve].every(uint) &&
      a.once <= a.total && uint(x.interval_ms) && x.interval_ms >= 100 && x.interval_ms <= 60000 &&
      uint(x.retries) && x.retries <= 10);
    check(!cfg.allow.some(k => k.startsWith('battle_')) || cfg.allow.includes('battle'));
    check(!cfg.allow.some(k => k.startsWith('hospital_')) || cfg.allow.includes('talk'));
    check(!cfg.allow.includes('story_reply') || (cfg.allow.includes('talk') && cfg.npcs.some(n=>n.story_safe===true)));
    check(!cfg.allow.includes('cross_map') || cfg.allow.includes('navigate'));
    check(!cfg.allow.includes('navigate') || cfg.allow.includes('walk'));
    check(!cfg.allow.includes('walk') || cfg.allow.includes('step'));
    check(!cfg.allow.some(k=>k.startsWith('arcane_'))||cfg.allow.includes('arcane_view'));
    if(cfg.fragments!==undefined||cfg.allow.some(k=>paid.includes(k))){
      const f=cfg.fragments;
      check(f && Object.keys(f).sort().join()==='once,reserve,total' && [f.once,f.total,f.reserve].every(vector)
        && f.once.every((n,i)=>n<=f.total[i]));
    }
    cfg.max_actions = Infinity;
  }
  return { ...cfg, long, file, key: digest(JSON.stringify(x)), dir: join(dirname(file),'runs') };
}
function append(file, data, flags='a') {
  const fd = openSync(file, flags);
  try { writeFileSync(fd, JSON.stringify(data)+'\n','utf8'); fsyncSync(fd); } finally { closeSync(fd); }
}
const control = cfg => cfg.file+'.control.json';
export function operator(cfg, cmd, now = Date.now()) {
  check(cfg.long);
  const file = control(cfg);
  const fd = openSync(file+'.busy','wx');
  try {
    let s = existsSync(file) ? load(file) : { state: 'none', revision: 0 };
    if (cmd === 'status') return s;
    const previous = s.state;
    if (cmd === 'authorize') {
      check(['none','revoked'].includes(previous),'REVOKE_FIRST');
      s = { key: cfg.key, grant: randomUUID(), revision: s.revision, state:'authorized' };
    } else if (cmd === 'revoke') s.state='revoked';
    else {
      check(s.key === cfg.key && s.grant && previous !== 'revoked','GRANT_REQUIRED');
      if (cmd === 'start') {
        check(['authorized','stopped'].includes(previous),'TASK_EXISTS');
        const deadline = cfg.minutes === 'unlimited' ? null : now + cfg.minutes*60000;
        s = { ...s, task_id: randomUUID(), started_ms: now, deadline, state:'running' };
      } else {
        const next = { pause:'paused', takeover:'takeover', resume:'running', stop:'stopped' }[cmd];
        check(next && s.task_id && ['running','paused','takeover'].includes(previous) &&
          (cmd !== 'resume' || previous !== 'running'),'INVALID_TRANSITION');
        s.state=next;
      }
      if (s.state==='running') check((!s.deadline || now < s.deadline) &&
        (cfg.grant_until_ms==='manual' || now < cfg.grant_until_ms),'EXPIRED');
    }
    s.revision++; s.changed_ms=now;
    const tmp=file+'.'+randomUUID();
    append(tmp,s,'wx');
    renameSync(tmp,file);
    append(file+'.history.jsonl',{ ...s, cmd, previous });
    return s;
  } finally { closeSync(fd); unlinkSync(file+'.busy'); }
}
export function current(cfg, now=Date.now()) {
  const s=load(control(cfg));
  check(digest(JSON.stringify(load(cfg.file)))===cfg.key,'CONFIG_CHANGED');
  check(s.key===cfg.key && s.grant && s.task_id,'GRANT_REQUIRED');
  if (!['revoked','stopped'].includes(s.state) && ((s.deadline && now >= s.deadline) ||
    (cfg.grant_until_ms !== 'manual' && now >= cfg.grant_until_ms))) s.state='expired';
  return s;
}
// 分块重放，避免数天的 UTF-8 文件超过 V8 的单字符串长度。
function* records(path) {
  const fd=openSync(path,'r');
  const decoder=new TextDecoder('utf-8',{fatal:true});
  const buf=Buffer.allocUnsafe(256*1024);
  let tail='';
  try {
    for (;;) {
      const n=readSync(fd,buf,0,buf.length,null);
      if (!n) break;
      const lines=(tail+decoder.decode(buf.subarray(0,n),{stream:true})).split('\n');
      tail=lines.pop();
      yield* lines;
      check(tail.length<4*1024*1024,'INVALID_ROW');
    }
    check(!tail && !decoder.decode(),'TRUNCATED_JOURNAL');
  } finally { closeSync(fd); }
}
export function replayJournal(path) {
  const history = new Map(), battles=battleAudit();
  let bridgeStats,latestSeq;
  const fragmentSpent=zeros();
  let seq=0, version=0, spent=0, last=0, latest=null, incomplete=false, interruption=null;
  const task_id=basename(path,'.jsonl');
  for (const line of records(path)) {
    const r=JSON.parse(line);
    check(r.schema===2 && r.task_id===task_id && r.source==='client_only' && r.event_seq===++seq,'EVENT_GAP');
    if (r.event==='interruption') interruption=r;
    if (r.event==='bridge_stats') bridgeStats=r;
    if (r.event==='interruption' && r.bridge_stats) bridgeStats=r.bridge_stats;
    if (r.event==='snapshot') { version=r.state_version; latest=r.state; latestSeq=seq; battles.snapshot(r); }
    if (r.event==='intent') {
      check(!history.has(r.action_id),'DUPLICATE_ACTION');
      history.set(r.action_id,{...r.recovery,run_id:r.run_id,status:'submitted',intent_seq:seq,event_seq:seq});
      last=r.utc_ms;
    }
    if (r.event==='submitted') {
      const a=history.get(r.action_id);
      check(a?.status==='submitted' && !a.submitted_seq && a.run_id===r.run_id,'SUBMISSION_CONFLICT');
      a.submitted_seq=seq;
      if(a.kind==='story_reply' && a.terminal && r.close_confirmed===true && r.client_status==='queued')
        a.closeConfirmed=true;
    }
    if (r.event==='receipt') {
      const a=history.get(r.action_id);
      check(a?.status==='submitted','RECEIPT_CONFLICT');
      check(['observed','unknown','rejected'].includes(r.status),'INVALID_RECEIPT');
      history.set(r.action_id,{...(r.status==='unknown'?a:{signature:a.signature,intent_seq:a.intent_seq,submitted_seq:a.submitted_seq,closeConfirmed:a.closeConfirmed}), ...r});
      if (r.status==='observed') {
        spent+=a.price??0;
        if(a.fragments) {
          check(vector(a.fragments),'FRAGMENT_LEDGER');
          for(let i=0;i<7;i++)fragmentSpent[i]+=a.fragments[i];
          check(vector(fragmentSpent),'FRAGMENT_LEDGER');
        }
      }
    }
  }
  for (const a of history.values()) if (['unknown','submitted'].includes(a.status)) incomplete=true;
  return {history,seq,version,spent,fragmentSpent,last,latest,latestSeq,incomplete,interruption,bridgeStats,battles:battles.summary()};
}
export function journal(cfg, run) {
  const grant=current(cfg);
  check(grant.state==='running',grant.state.toUpperCase());
  mkdirSync(cfg.dir,{recursive:true});
  const path=join(cfg.dir,grant.task_id+'.jsonl');
  const first=control(cfg)+'.'+grant.task_id+'.initialized';
  if (!existsSync(first)) {
    writeFileSync(first,run,{flag:'wx',encoding:'utf8'});
    writeFileSync(path,'',{flag:'wx',encoding:'utf8'});
  }
  const state=replayJournal(path);
  if (state.interruption && state.interruption.revision>=grant.revision && !state.incomplete)
    check(false,'OPERATOR_REQUIRED');
  const record=(event,fields) => {
    const event_seq=state.seq+1;
    append(path,{...fields,schema:2,label:'ai_playtest',source:'client_only',task_id:grant.task_id,
      run_id:run,event_seq,utc_ms:Date.now(),event});
    return state.seq=event_seq;
  };
  return {grant,state,record,control:()=>current(cfg)};
}

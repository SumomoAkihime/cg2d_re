import { identity } from './field.mjs';
import { config, current, operator, replayJournal } from './task.mjs';
import { existsSync, readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { createPipeClient, pipeNamePattern } from '../transport.mjs';

// 只读核账。既有未决不迁移、不推断成功，也不向游戏发送第二次交谈。
async function audit(cfg,task,path,id) {
  if(!cfg.long || !id || !existsSync(path))throw Error('JOURNAL_REQUIRED');
  const {history,seq}=replayJournal(path),a=history.get(id);
  if(!a || a.kind!=='talk')throw Error('UNKNOWN_TALK');
  const result={task_id:task.task_id,event_seq:seq,action_id:id,status:a.status,
    evidence:a.evidence,reason:a.reason,observation:a.observation,resent:false,read_only:true};
  if(!['submitted','unknown'].includes(a.status))return result;
  if(['revoked','stopped','expired'].includes(task.state))return {...result,current:'grant_inactive'};
  const raw=createPipeClient({pipe:'\\\\.\\pipe\\'+cfg.pipe,timeoutMs:3500},new AbortController().signal);
  const sl=(await raw.call('client.sessions',{})).value.result;
  if(sl?.sessions?.length!==1||!sl.sessions[0]?.is_current||sl.sessions[0].disconnected)throw Error('WRONG_INSTANCE');
  const z=(await raw.call('playtest.snapshot',{session_id:sl.current_session_id})).value.result;
  if(!z?.playtest_binding || z.character?.name!==cfg.character ||
     Object.entries(cfg.binding).some(([k,v])=>z.playtest_binding[k]!==v)) throw Error('WRONG_BINDING');
  z.sessionKey=JSON.stringify([sl.instance_id,sl.process_id,sl.current_session_id]);
  const same=!!a.context && a.context===identity(z) && z.map?.floor===a.from?.floor &&
    z.map?.x===a.from.x && z.map?.y===a.from.y && z.map.nearby_npcs?.some(n=>n.id===a.object);
  const targeted=same && z.dialogue?.active && z.dialogue.target===a.object &&
    (a.generation==null||a.generation!==z.dialogue.generation);
  return {...result,phase:z.phase,deadline_elapsed:Date.now()>=a.deadline,
    current:!a.context?'legacy_without_context':!same?'context_changed':targeted?
      (z.phase==='dialogue'?'same_target_dialogue_now':'target_window_unsupported'):
      z.phase==='window'?'unattributed_window':'no_target_response',
    note:'仅反映当前观察，不能证明历史命令在服务器执行。原记录保持不变。'};
}
async function bind(file,pipe,allowlist) {
  if (!pipeNamePattern.test(pipe) || existsSync(file)) throw Error('INVALID_BIND');
  const raw=createPipeClient({pipe:'\\\\.\\pipe\\'+pipe,timeoutMs:3500},new AbortController().signal);
  const get=async (key,args) => (await raw.call(key,args)).value.result;
  const sl=await get('client.sessions',{});
  if (!sl?.ok || sl.sessions.length!==1 || !sl.sessions[0].is_current) throw Error('WRONG_INSTANCE');
  const z=await get('playtest.snapshot',{session_id:sl.current_session_id,inventory:true});
  if (!z?.playtest_binding || z.phase!=='field' || !z.character?.name) throw Error('LOGIN_FIRST');
  const { connection,entry,...binding }=z.playtest_binding;
  const tags=JSON.parse(readFileSync(allowlist,'utf8').replace(/^\uFEFF/u,''));
  if (!Array.isArray(tags) || !tags.includes(binding.account_tag)) throw Error('NOT_TEST_ACCOUNT');
  const cfg={mode:'long',pipe,binding,character:z.character.name,allow:[],npcs:[],minutes:60,
    interval_ms:350,retries:3,grant_until_ms:'manual',budget:{total:0,once:0,reserve:0}};
  writeFileSync(file,JSON.stringify(cfg,null,2)+'\n',{encoding:'utf8',flag:'wx'});
  console.log('已从当前角色生成只读配置。请核对线路、角色和预算后再授权。');
}
try {
  const [cmd,file,pipe,allowlist]=process.argv.slice(2);
  if (cmd==='bind') await bind(file,pipe,allowlist);
  else {
    const cfg=config(file);
    const s=['status','audit-talk'].includes(cmd)?current(cfg):operator(cfg,cmd);
    const path=join(cfg.dir,s.task_id+'.jsonl');
    if(cmd==='audit-talk') console.log(JSON.stringify(await audit(cfg,s,path,pipe),null,2));
    else {
    const result={task_id:s.task_id,state:s.state,deadline:s.deadline,revision:s.revision};
    if (existsSync(path)) {
      const {history,seq,spent,fragmentSpent,last,latest,incomplete,interruption}=replayJournal(path);
      Object.assign(result,{actions:history.size,event_seq:seq,spent,fragment_spent:fragmentSpent,remaining:cfg.budget.total-spent,
        last_intent_ms:last,latest,incomplete,interruption:interruption?.reason??null,pending:[...history.values()].filter(a=>['submitted','unknown'].includes(a.status)).map(a=>a.action_id)});
    }
    if (cmd==='stop' || cmd==='revoke') writeFileSync(file+'.'+s.task_id+'.report.json',JSON.stringify(result,null,2)+'\n','utf8');
    console.log(JSON.stringify(result,null,2));
    }
  }
} catch (e) {
  console.error('操作未完成。',e.pilot ?? e.code ?? e.message);
  process.exitCode=1;
}

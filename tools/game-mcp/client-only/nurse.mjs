// 仅按玩家可见窗口报价。未见明确价格与现金时不推算、不付款。
function parse(d, c) {
  const s=d.lines?.join('').replace(/\s/gu,'') ?? '';
  if (d.request===329) {
    const m=/现在魔法力[：:](\d+)\/(\d+)[─—-]生命力[：:](\d+)\/(\d+)回复后魔法力[：:](\d+)\/(\d+)[─—-]生命力[：:](\d+)\/(\d+)回复需要花费(\d+)个金币现有金钱是(\d+)个金币要回复吗[?？]$/u.exec(s);
    if (!m) return null;
    const [,mp,mm,hp,mh,afterMp,maxMp,afterHp,maxHp,price,balance]=m.map(Number);
    if (mp!==c.mp || mm!==c.max_mp || hp!==c.hp || mh!==c.max_hp || maxMp!==mm || maxHp!==mh ||
        balance!==c.gold || afterMp<mp || afterHp<hp || (afterMp===mp && afterHp===hp) || afterMp>mm || afterHp>mh) return null;
    return {price,afterHp,afterMp};
  }
  if (d.request!==331) return null;
  if (s==='未满等级10是免费的' && c.level<10 && c.hp<c.max_hp) return {price:0,afterHp:c.max_hp,afterMp:c.mp};
  const m=/^生命力(\d+)的回复总共是(\d+)个金币可以吗[?？]现金(\d+)个金币$/u.exec(s);
  if (!m || Number(m[3])!==c.gold || Number(m[1])<=0 || c.hp+Number(m[1])>c.max_hp) return null;
  return {price:Number(m[2]),afterHp:c.hp+Number(m[1]),afterMp:c.mp};
}
export function nurse(z,cfg,spent) {
  const p=z.map,d=z.dialogue,c=z.character, out=[];
  if (!cfg.long || z.phase!=='dialogue' || !d?.active || !d.reply_supported || d.kind!=='ordinary' ||
    !Number.isSafeInteger(d.generation) || p?.floor!==1112 || p.x!==8 || p.y!==31 || z.shop?.active || z.battle?.active) return out;
  const matches=n=>n.name==='护士尤美儿' && n.x===8 && n.y===30;
  if (!cfg.npcs.some(n=>matches(n) && n.floor===p.floor) ||
    !p.nearby_npcs?.some(n=>matches(n) && n.id===d.target) || p.nearby_npcs.filter(matches).length!==1) return out;
  function push(kind,field,extra={}) {
    if (cfg.allow.includes(kind)) out.push({option_id:'h'+d.generation+'-'+(field.row??('b'+field.button)),kind,permitted:true,...field,...extra});
  }
  const close=button=>{ if (d.buttons.includes(button)) push('hospital_close',{button}); };
  if (d.request===328 && d.type===2) {
    for (const row of [0,2]) if (d.options.some(o=>o.row===row)) push('hospital_quote',{row},{service:row+1});
    close(2);
  } else if (d.type===0 && [329,331].includes(d.request)) {
    close(8);
    const quote=parse(d,c);
    if (quote && Number.isSafeInteger(quote.price) && d.buttons.includes(4)) {
      const a=cfg.budget;
      push('hospital_accept',{button:4},{...quote,service:d.request===329?1:3,
        affordable:quote.price<=a.once && quote.price<=a.total-spent && c.gold-quote.price>=a.reserve});
    }
  } else if (d.request===330 && d.type===0) close(1);
  return out;
}
export function nurseEvidence(a,z) {
  const d=z.dialogue,c=z.character;
  if (a.kind==='hospital_close' && !d?.active && z.phase==='field') return 'closed_visible';
  if (a.kind==='hospital_accept' && c.hp===a.afterHp && c.mp===a.afterMp && c.gold===a.balance-a.price &&
      c.injury===a.injury && (a.beforeHp!==c.hp || a.beforeMp!==c.mp)) return 'recovery_visible';
  if (!d?.active || d.target!==a.object || d.generation===a.generation) return;
  if (a.kind==='hospital_quote' && d.request===(a.service===1?329:331)) return 'quote_visible';
  if (a.kind==='hospital_quote' && d.request===330) return 'notice_visible';
  if (a.kind==='hospital_close' && d.request===328) return 'menu_visible';
}

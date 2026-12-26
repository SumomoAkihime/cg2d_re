// Only the isolated East Hospital route can instantiate this handler. No arbitrary dialog answers.
import { existsSync, readFileSync, unlinkSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';

const request = new Map([[1, 329], [3, 331], [5, 332]]);
const label = new Map([[1, '补充 MP 并恢复部分 HP'], [3, '补充 HP'], [5, '恢复随身宠物']]);
const atNurse = p => p?.floor === 1112 && p.x === 8 && p.y === 31;
const valid = n => Number.isSafeInteger(n) && n >= 0;
const project = ({ hp, mp, max_hp, max_mp }) => ({ hp, mp, max_hp, max_mp });
const petsOf = pets => pets?.map(p => ({ slot: p.slot, ...project(p) }));
const resources = z => ({ ...project(z.character), gold: z.character.gold, pets: petsOf(z.inventory?.pets) });
const samePets = (a, b) => Array.isArray(a) && Array.isArray(b) && a.length === b.length &&
  a.every(p => b.some(q => p.slot === q.slot && ['hp', 'mp', 'max_hp', 'max_mp'].every(k => valid(q[k]) && p[k] === q[k])));
function matches(a, b, service) {
  if (!a || !b || !valid(a.gold) || a.gold !== b.gold) return false;
  if (service === 5) return samePets(a.pets, b.pets);
  return (service === 3 ? ['hp', 'max_hp'] : ['hp', 'max_hp', 'mp', 'max_mp'])
    .every(k => valid(a[k]) && a[k] === b[k]);
}
function validOffer(ev) {
  const { service, price, before, after } = ev;
  if (!request.has(service) || !valid(price) || !valid(before?.gold) || !valid(after?.gold) ||
      before.gold - price !== after.gold) return false;
  if (service === 5) return price === 0 && Array.isArray(after.pets) &&
    after.pets.every(p => p.hp === p.max_hp && p.mp === p.max_mp);
  return after.hp >= before.hp && after.hp <= before.max_hp && (service === 3 ? after.hp > before.hp :
    after.mp > before.mp && after.mp <= before.max_mp);
}

export function createHospital(cfg, log, fail) {
  const path = join(cfg.server_directory, 'playtest-hospital-approval.txt');
  if (existsSync(path)) fail('APPROVAL_PENDING');
  let spent = 0, reserved = 0, quote = null, approval, nurse;
  const budget = () => ({ budget: cfg.budget, spent, reserved, remaining: cfg.budget - spent - reserved });
  function clearApproval() {
    if (!approval) return;
    if (readFileSync(path, 'ascii') !== approval) fail('APPROVAL_CHANGED');
    unlinkSync(path);
    approval = undefined;
  }
  function release() {
    clearApproval();
    reserved = 0;
  }
  function issue(r) {
    if (r.kind !== 'hospital_accept') return;
    const expires = Math.min(Date.now() + 8000, cfg.expires_ms);
    const data = [cfg.server_pid, r.quote_seq, r.service, r.price, budget().remaining, expires].join(' ') + '\n';
    writeFileSync(path, data, { encoding: 'ascii', flag: 'wx' });
    approval = data;
    reserved = r.price;
  }
  function consume(ev, r) {
    const id = log('server', { fact: ev });
    const offer = ev.event === 'hospital_quote';
    if (!r || r.kind !== (offer ? 'hospital_quote' : 'hospital_accept') || r.fact ||
        ev.source_seq <= r.watermark || ev.object !== r.object || ev.service !== r.service ||
        (!offer && ev.quote_seq !== r.quote_seq)) fail('HOSPITAL_MISMATCH');
    r.fact = ev;
    r.fact_id = id;
    r.event_ids.push(id);
    if (!offer) clearApproval();
  }
  function complete(r, z) {
    const d = z.dialogue;
    if (!atNurse(z.map)) fail('HOSPITAL_MISMATCH');
    if (r.kind === 'hospital_close') {
      if (d.active || z.phase !== 'field') return;
      nurse = quote = null;
      return { closed: true };
    }
    if (!d.active || !d.reply_supported || z.phase !== 'dialogue' || !z.can_act) return;
    if (d.target !== r.object) fail('HOSPITAL_MISMATCH');
    if (d.request === r.request && d.generation === r.generation) return;
    if (['hospital_talk', 'hospital_cancel', 'hospital_back'].includes(r.kind)) {
      if (d.request !== 328 || d.type !== 2) return;
      nurse = d.target;
      quote = null;
      return { menu: true };
    }
    const ev = r.fact;
    if (r.kind === 'hospital_quote') {
      if (!ev && d.request === 330) return { unavailable: true };
      if (!ev || d.request !== request.get(r.service) || d.type !== 0) return;
      if (!validOffer(ev)) fail('HOSPITAL_MISMATCH');
      quote = { ...ev, generation: d.generation };
      return { service: ev.service, price: ev.price };
    }
    if (!ev || d.request !== 330 || d.type !== 0) return;
    if (ev.applied === false && ev.before.gold === ev.after.gold) {
      release();
      quote = null;
      return { applied: false, reason: ev.reason };
    }
    if (!ev.applied || ev.price !== reserved || !matches(ev.before, quote.before, ev.service) ||
        !matches(ev.after, quote.after, ev.service) || ev.before.gold - ev.after.gold !== reserved)
      fail('HOSPITAL_MISMATCH');
    if (!matches(resources(z), ev.after, ev.service)) return;
    spent += reserved;
    release();
    quote = null;
    return { applied: true, price: ev.price, service: ev.service, ...budget() };
  }
  function choices(z, opts, walking) {
    const actions = [];
    const add = (kind, service, extra = {}) => {
      const option_id = 'h-' + kind.slice(9) + (service ?? '');
      opts.set(option_id, { kind, service, ...extra });
      actions.push({ option_id, kind, service, label: label.get(service) });
    };
    const d = z.dialogue;
    if (atNurse(z.map) && walking) {
      const nearby = z.map.nearby_npcs.filter(n => n.x === 8 && n.y === 30);
      if (nearby.length === 1 && valid(nearby[0].id)) add('hospital_talk', undefined, { object: nearby[0].id });
    } else if (atNurse(z.map) && z.phase === 'dialogue' && z.can_act && d.reply_supported && nurse === d.target) {
      if (d.request === 328 && d.type === 2) {
        for (const service of request.keys()) {
          if (d.options.some(o => o.row === service - 1)) add('hospital_quote', service);
        }
        if (d.buttons.includes(2)) add('hospital_close');
      } else if (d.request === 330 && d.type === 0 && d.buttons.includes(1)) add('hospital_back');
      else if (d.type === 0 && quote && quote.generation === d.generation && d.request === request.get(quote.service)) {
        if (d.buttons.includes(4) && matches(resources(z), quote.before, quote.service))
          add('hospital_accept', quote.service);
        if (d.buttons.includes(8)) add('hospital_cancel', quote.service);
      }
    }
    return { ...budget(), actions, quote: quote && { service: quote.service, price: quote.price,
      before: quote.before, after: quote.after, affordable: quote.price <= budget().remaining } };
  }
  function prepare(choice, z, submit) {
    const { kind, service } = choice;
    const d = z.dialogue;
    if (kind === 'hospital_talk') return {
      method: 'field.turn', body: { direction: 0, interact: true, expected_x: 8, expected_y: 31,
        expected_floor: 1112, expected_target: choice.object }, intent: { object: choice.object },
    };
    const body = { request: d.request, target: d.target, generation: d.generation };
    const intent = { object: d.target, request: d.request, generation: d.generation, service };
    if (kind === 'hospital_quote') body.row = service - 1;
    else body.button = { hospital_accept: 4, hospital_cancel: 8, hospital_close: 2, hospital_back: 1 }[kind];
    if (kind === 'hospital_accept') {
      if (!quote || quote.generation !== d.generation || !matches(resources(z), quote.before, service)) fail('STALE_RESOURCES');
      if (submit && quote.price > budget().remaining) {
        log('budget_rejected', { quote_seq: quote.source_seq, price: quote.price, ...budget() });
        fail('BUDGET_EXCEEDED');
      }
      body.expected_gold = quote.before.gold;
      if (service !== 5) body.expected_hp = quote.before.hp;
      if (service === 1) body.expected_mp = quote.before.mp;
      Object.assign(intent, { price: quote.price, quote_seq: quote.source_seq, available: budget().remaining });
    }
    return { method: 'dialogue.reply', body, intent };
  }
  return { complete, choices, consume, prepare, issue, release, budget, petsOf };
}

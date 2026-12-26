import { parseArgs } from 'node:util';
import { pipeNamePattern, serve } from './transport.mjs';
import { toolsByName, validateArguments } from './tools.mjs';

function readOptions() {
  const { values } = parseArgs({ options: { pipe: { type: 'string' }, 'request-timeout-ms': { type: 'string' }, playtest: { type: 'string' },
    'prepare-playtest': { type: 'string' }, route: { type: 'string' }, budget: { type: 'string' }, character: { type: 'string' },
    'game-port': { type: 'string' }, 'database-port': { type: 'string' } } });
  const preparing = values['prepare-playtest'] !== undefined;
  if (preparing ? (!values['prepare-playtest'] || values.playtest !== undefined ||
      (values.route !== undefined && !['east_gate', 'hospital'].includes(values.route)) ||
      (values.budget !== undefined && (values.route !== 'hospital' || !/^(0|[1-9][0-9]{0,8})$/.test(values.budget))) || !values.character || !values['game-port'] || !values['database-port']) :
      ['character', 'game-port', 'database-port', 'route', 'budget'].some(k => Object.hasOwn(values, k))) throw new Error('invalid configuration');
  const name = values.pipe ?? process.env.CG_GAME_MCP_PIPE;
  const timeout = values['request-timeout-ms'] ?? '5000';
  if (!pipeNamePattern.test(name ?? '') || !/^[1-9][0-9]{0,4}$/u.test(timeout) || Number(timeout) > 30000) {
    throw new Error('invalid configuration');
  }
  return { pipe: `\\\\.\\pipe\\${name}`, timeoutMs: Number(timeout), playtest: values.playtest, prepare: preparing ? values : undefined };
}

let options;
try {
  options = readOptions();
} catch {
  process.stderr.write('需要 --pipe NAME 或 CG_GAME_MCP_PIPE。NAME 只允许 1 至 64 个 ASCII 字母、数字、下划线或连字符。--request-timeout-ms 的范围是 1 至 30000。\n', 'utf8');
  process.exitCode = 1;
}
if (options) {
  try {
    await serve(options, async (raw, signal) => {
      if (options.prepare) return (await import('./playtest.mjs')).preparePlaytest(raw, options.prepare);
      if (options.playtest !== undefined) {
        const restricted = (await import('./playtest.mjs')).createPlaytest(raw, options.playtest, signal);
        return { ...restricted, name: 'cg2d-playtest', validate: validateArguments };
      }
      return { ...raw, registry: toolsByName, name: 'cg2d-game', validate: validateArguments };
    });
  } catch (err) {
    if (options.prepare || options.playtest !== undefined) {
      process.stderr.write('试玩入口未启动或中断，请核对隔离环境、运行档及占用情况。' + (err.playtestCode ?? '') + '\n', 'utf8');
    } else process.stderr.write('MCP 网桥的标准输入输出已关闭或无法读取。\n', 'utf8');
    process.exitCode = 1;
  }
}

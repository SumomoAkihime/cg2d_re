import { randomUUID } from 'node:crypto';
import { createConnection } from 'node:net';
import { setTimeout as delay } from 'node:timers/promises';
import { parseArgs, TextDecoder } from 'node:util';
import { definitions, isObject, toolsByName, validateArguments } from './tools.mjs';

const protocolVersion = '2025-06-18';
const requestBytes = 64 * 1024;
const responseBytes = 4 * 1024 * 1024;
const pendingLimit = 8;
const pollIntervalMs = 50;
const pipeNamePattern = /^[A-Za-z0-9_-]{1,64}$/u;
const terminalPhases = new Set(['completed', 'expired', 'unknown']);
const phases = new Set(['queued', 'running', ...terminalPhases]);
const gameStatuses = new Set(['observed', 'queued', 'applied']);
const utf8 = new TextDecoder('utf-8', { fatal: true, ignoreBOM: true });

function readOptions() {
  const { values } = parseArgs({ options: { pipe: { type: 'string' }, 'request-timeout-ms': { type: 'string' } } });
  const name = values.pipe ?? process.env.CG_GAME_MCP_PIPE;
  const timeout = values['request-timeout-ms'] ?? '5000';
  if (!pipeNamePattern.test(name ?? '') || !/^[1-9][0-9]{0,4}$/u.test(timeout) || Number(timeout) > 30000) {
    throw new Error('invalid configuration');
  }
  return { pipe: `\\\\.\\pipe\\${name}`, timeoutMs: Number(timeout) };
}

// 保留有界的单行字节片段。过长行报错一次，丢弃直到下一分隔符。
class LineReader {
  #size = 0;
  #parts = [];
  #discard = false;

  constructor(limit) {
    this.limit = limit;
  }

  *read(chunk) {
    for (let offset = 0; offset < chunk.length;) {
      const newline = chunk.indexOf(0x0a, offset);
      const end = newline === -1 ? chunk.length : newline;
      if (!this.#discard) {
        const part = chunk.subarray(offset, end);
        this.#size += part.length;
        if (this.#size > this.limit) {
          this.#parts = [];
          this.#discard = true;
          yield null;
        } else if (part.length) {
          this.#parts.push(part);
        }
      }
      if (newline === -1) return;
      if (!this.#discard) {
        yield this.#parts.length === 1 ? this.#parts[0] : Buffer.concat(this.#parts, this.#size);
      }
      this.#size = 0;
      this.#parts = [];
      this.#discard = false;
      offset = newline + 1;
    }
  }
}

const bridgeError = (code, message, sent = false) => ({ code, message, sent });
const timedOut = (sent) => bridgeError('bridge_timeout', '等待客户端响应超时。', sent);
const closed = (sent) => bridgeError('bridge_closed', 'MCP 会话已关闭。', sent);
const rejectedFrame = (sent) => bridgeError('pipe_protocol_error', '客户端管道返回了无效响应。', sent);
const rpcReply = (id, result) => ({ jsonrpc: '2.0', id, result });
const rpcError = (id, code, message) => ({ jsonrpc: '2.0', id, error: { code, message } });

function hasPublicError(value) {
  return isObject(value) && typeof value.code === 'string' && typeof value.message === 'string';
}

function parsePipeReply(frame, requestId) {
  const reply = JSON.parse(utf8.decode(frame));
  if (!isObject(reply) || reply.request_id !== requestId || !phases.has(reply.phase)) throw new Error('bad status');
  const hasResult = Object.hasOwn(reply, 'result');
  const hasError = Object.hasOwn(reply, 'error');
  if (hasError && !hasPublicError(reply.error)) throw new Error('bad error');
  if (reply.phase === 'completed' && hasResult === hasError) throw new Error('bad outcome');
  if (hasResult) {
    const result = reply.result;
    if (!isObject(result) || (result.ok === true ? !gameStatuses.has(result.status) : result.ok !== false || !hasPublicError(result.error))) {
      throw new Error('bad result');
    }
  }
  return reply;
}

// 每次连接提交一行，收到完整响应即关闭连接以释放客户端的管道实例。
function exchangeOnce(pipe, request, deadline, signal) {
  if (signal.aborted) return Promise.reject(closed(false));
  const remaining = deadline - performance.now();
  if (remaining <= 0) return Promise.reject(timedOut(false));

  return new Promise((resolve, reject) => {
    let outcome;
    let sent = false;
    const lines = new LineReader(responseBytes);
    const socket = createConnection(pipe);
    const timer = setTimeout(() => fail(timedOut(sent)), remaining);
    const abort = () => fail(closed(sent));
    signal.addEventListener('abort', abort, { once: true });

    function fail(error) {
      if (outcome) return;
      outcome = { error };
      clearTimeout(timer);
      signal.removeEventListener('abort', abort);
      socket.destroy();
      reject(error);
    }

    socket.once('connect', () => {
      if (outcome) return;
      if (performance.now() >= deadline || (request.deadline_unix_ms !== undefined && Date.now() >= request.deadline_unix_ms)) {
        fail(timedOut(false));
        return;
      }
      const frame = Buffer.from(`${JSON.stringify(request)}\n`, 'utf8');
      if (frame.length - 1 > requestBytes) {
        fail(bridgeError('invalid_arguments', '请求超过管道的 64 KiB 限制。'));
        return;
      }
      sent = true;
      socket.write(frame);
    });
    socket.on('data', (chunk) => {
      if (outcome) return;
      for (const line of lines.read(chunk)) {
        if (line === null) {
          fail(rejectedFrame(sent));
          return;
        }
        try {
          outcome = { value: parsePipeReply(line, request.request_id) };
        } catch {
          fail(rejectedFrame(sent));
          return;
        }
        socket.destroy();
        return;
      }
    });
    socket.on('error', (error) => {
      if (sent) {
        fail(bridgeError('pipe_disconnected', '等待响应时客户端管道断开。', true));
      } else if (error.code === 'EBUSY') {
        fail(bridgeError('pipe_busy', '客户端管道繁忙。'));
      } else {
        fail(bridgeError('pipe_unavailable', '无法连接客户端。请确认同一 Windows 用户下的客户端已用匹配的 --mcp-pipe 参数启动。'));
      }
    });
    socket.once('close', () => {
      clearTimeout(timer);
      signal.removeEventListener('abort', abort);
      if (outcome?.value) {
        resolve(outcome.value);
      } else if (!outcome) {
        fail(bridgeError('pipe_disconnected', '客户端管道关闭前未返回完整响应。', sent));
      }
    });
  });
}

function publicBridgeFailure(error, requestId, sent, phase) {
  return {
    request_id: requestId,
    ...(phase ? { phase } : {}),
    delivery: sent ? 'submitted_or_unknown' : 'not_sent',
    error: { code: error.code, message: error.message },
  };
}

function createPipeClient({ pipe, timeoutMs }, signal) {
  const identity = randomUUID().replaceAll('-', '');
  let sequence = 0n;
  let pipeTail = Promise.resolve();

  // 首次发送按序列化的链处理，避免稍晚生成的高水位先抵达。
  function exchange(request, deadline) {
    const task = pipeTail.then(async () => {
      for (;;) {
        try {
          return await exchangeOnce(pipe, request, deadline, signal);
        } catch (error) {
          // 本机上一连接刚释放时可能暂时忙。这里只重连确定还未写入的请求。
          if (error.code !== 'pipe_busy' || deadline - performance.now() <= pollIntervalMs) throw error;
          await delay(pollIntervalMs);
        }
      }
    });
    pipeTail = task.catch(() => {});
    return task;
  }

  function readStatus(requestId, deadline) {
    return exchange({ version: 1, method: 'request.get', request_id: requestId }, deadline);
  }

  async function call(method, argumentsObject) {
    const deadlineUnixMs = Date.now() + timeoutMs;
    const deadline = performance.now() + timeoutMs;
    if (method === 'request.get') {
      const requestId = argumentsObject.request_id;
      try {
        const value = await readStatus(requestId, deadline);
        return { value, isError: Boolean(value.error || value.result?.ok === false) };
      } catch (error) {
        return { value: { request_id: requestId, error: { code: error.code, message: error.message } }, isError: true };
      }
    }

    const requestId = `${identity}:${++sequence}`;
    const { session_id: sessionId, ...args } = argumentsObject;
    const request = {
      version: 1,
      request_id: requestId,
      method,
      ...(sessionId === undefined ? {} : { session_id: sessionId }),
      args,
      timeout_ms: timeoutMs,
      deadline_unix_ms: deadlineUnixMs,
    };

    let status;
    try {
      status = await exchange(request, deadline);
    } catch (error) {
      if (signal.aborted || !error.sent || performance.now() >= deadline) {
        return { value: publicBridgeFailure(error, requestId, error.sent), isError: true };
      }
      // 请求可能已被客户端接收。后续连接只查同一个编号。
    }

    while (!status || !terminalPhases.has(status.phase)) {
      if (signal.aborted) {
        return { value: publicBridgeFailure(closed(true), requestId, true, status?.phase), isError: true };
      }
      if (deadline - performance.now() <= pollIntervalMs) {
        return { value: publicBridgeFailure(timedOut(true), requestId, true, status?.phase), isError: true };
      }
      await delay(pollIntervalMs);
      try {
        status = await readStatus(requestId, deadline);
      } catch (error) {
        return { value: publicBridgeFailure(error, requestId, true, status?.phase), isError: true };
      }
    }
    return { value: status, isError: status.phase !== 'completed' || Boolean(status.error || status.result?.ok === false) };
  }

  return { call };
}

function validFrame(metadata, data) {
  const { mime_type: mimeType, width, height, source_width: sourceWidth, source_height: sourceHeight } = metadata;
  if (metadata.status !== 'observed' || mimeType !== 'image/png' ||
      ![width, height, sourceWidth, sourceHeight].every((size) => Number.isSafeInteger(size) && size > 0) ||
      width > sourceWidth || height > sourceHeight) return false;
  if (typeof data !== 'string' || data.length < 60 || data.length > responseBytes || data.length % 4 !== 0 ||
      /[^A-Za-z0-9+/=]|=[^=]|={3}/u.test(data)) return false;

  const header = Buffer.from(data.slice(0, 32), 'base64');
  const tail = Buffer.from(data.slice(-20), 'base64');
  return header.length === 24 && header.toString('hex', 0, 16) === '89504e470d0a1a0a0000000d49484452' &&
    header.readUInt32BE(16) === width && header.readUInt32BE(20) === height &&
    tail.subarray(-12).toString('hex') === '0000000049454e44ae426082';
}

function toolResult(value, isError, method) {
  const result = value.result;
  if (isObject(result) && (Object.hasOwn(result, 'image_base64') || (method === 'ui.capture_frame' && result.ok === true))) {
    const { image_base64: data, ...metadata } = result;
    value = { ...value, result: metadata };
    if (!isError && result.ok === true) {
      if (validFrame(metadata, data)) {
        const { width, height, source_width: sourceWidth, source_height: sourceHeight } = metadata;
        return {
          content: [
            { type: 'image', data, mimeType: 'image/png' },
            { type: 'text', text: `游戏画面 ${width}×${height}，原始尺寸 ${sourceWidth}×${sourceHeight}。` },
          ],
          structuredContent: value,
          isError: false,
        };
      }
      value.result = { ok: false, error: { code: 'pipe_protocol_error', message: '客户端返回的 PNG 游戏画面无效。' } };
      isError = true;
    }
  }
  return { content: [{ type: 'text', text: JSON.stringify(value) }], structuredContent: value, isError };
}

async function serve({ pipe, timeoutMs }) {
  const shutdown = new AbortController();
  const client = createPipeClient({ pipe, timeoutMs }, shutdown.signal);
  const lines = new LineReader(requestBytes);
  const pending = new Set();
  let lifecycle = 'new';
  let outputClosed = false;

  process.stdin.once('end', () => shutdown.abort());
  process.stdin.once('close', () => shutdown.abort());
  process.stdout.on('error', () => {
    outputClosed = true;
    shutdown.abort();
    process.stdin.destroy();
  });

  function write(message) {
    if (!message || outputClosed) return Promise.resolve();
    const line = `${JSON.stringify(message)}\n`;
    return new Promise((resolve) => process.stdout.write(line, 'utf8', () => resolve()));
  }

  function dispatch(message) {
    if (!isObject(message) || message.jsonrpc !== '2.0' || typeof message.method !== 'string' || Object.hasOwn(message, 'result') || Object.hasOwn(message, 'error')) {
      return rpcError(null, -32600, '无效的 JSON-RPC 请求。');
    }
    const { id, method, params } = message;
    if (!Object.hasOwn(message, 'id')) {
      if (method === 'notifications/initialized' && lifecycle === 'negotiated') lifecycle = 'ready';
      return undefined;
    }
    if (typeof id !== 'string' && !Number.isSafeInteger(id)) return rpcError(null, -32600, '无效的 JSON-RPC 请求编号。');
    if (params !== undefined && !isObject(params)) return rpcError(id, -32602, 'params 必须是对象。');

    if (method === 'ping') return rpcReply(id, {});
    if (method === 'initialize') {
      if (lifecycle !== 'new') return rpcError(id, -32600, 'MCP 会话已初始化。');
      if (!params || typeof params.protocolVersion !== 'string' || !isObject(params.capabilities) ||
          !isObject(params.clientInfo) || typeof params.clientInfo.name !== 'string' || typeof params.clientInfo.version !== 'string') {
        return rpcError(id, -32602, 'initialize 需要协议版本、客户端能力及名称和版本。');
      }
      lifecycle = 'negotiated';
      return rpcReply(id, { protocolVersion, capabilities: { tools: {} }, serverInfo: { name: 'cg2d-game', version: '1.0.0' } });
    }
    if (method !== 'tools/list' && method !== 'tools/call') return rpcError(id, -32601, '未知的 MCP 方法。');
    if (lifecycle !== 'ready') return rpcError(id, -32002, 'MCP 会话尚未初始化。');
    if (method === 'tools/list') {
      if (params?.cursor !== undefined) return rpcError(id, -32602, '无效的工具列表游标。');
      return rpcReply(id, { tools: definitions });
    }

    const entry = toolsByName.get(params?.name);
    if (!entry) return rpcError(id, -32602, '缺少有效的工具名称。');
    const args = params.arguments === undefined ? {} : params.arguments;
    const invalid = validateArguments(entry, args);
    if (invalid) return rpcReply(id, toolResult({ error: { code: 'invalid_arguments', message: invalid } }, true));
    if (pending.size >= pendingLimit) {
      return rpcReply(id, toolResult({ error: { code: 'bridge_busy', message: '桥接进程已有 8 个待完成的请求。' } }, true));
    }
    return client.call(entry.method, args).then(
      ({ value, isError }) => rpcReply(id, toolResult(value, isError, entry.method)),
      () => rpcError(id, -32603, 'MCP 网桥处理失败。'),
    );
  }

  function handleFrame(frame) {
    if (frame === null) return rpcError(null, -32700, 'MCP 请求超过 64 KiB。');
    let message;
    try {
      message = JSON.parse(utf8.decode(frame));
    } catch {
      return rpcError(null, -32700, '无法解析 MCP 请求。');
    }
    return dispatch(message);
  }

  for await (const chunk of process.stdin) {
    for (const frame of lines.read(chunk)) {
      const response = handleFrame(frame);
      if (response instanceof Promise) {
        const reply = response.then(write);
        pending.add(reply);
        void reply.then(() => pending.delete(reply));
      } else {
        await write(response);
      }
    }
  }
  shutdown.abort();
  await Promise.all(pending);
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
    await serve(options);
  } catch {
    process.stderr.write('MCP 网桥的标准输入输出已关闭或无法读取。\n', 'utf8');
    process.exitCode = 1;
  }
}

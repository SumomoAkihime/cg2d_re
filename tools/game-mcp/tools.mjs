import { isObject, uint64Max, uint64Pattern, validateValue } from './validation.mjs';
export { isObject };

const int32Min = -2147483648;
const int32Max = 2147483647;

const integer = (minimum, maximum, description) => ({ type: 'integer', minimum, maximum, description });
const string = (minLength, maxLength, description) => ({ type: 'string', minLength, maxLength, description });
const choices = (type, values, description) => ({ type, enum: values, description });
const object = (properties, required = []) => ({
  type: 'object',
  properties,
  additionalProperties: false,
  ...(required.length ? { required } : {}),
});
const fixedArray = (count, maximum, description) => ({
  type: 'array',
  minItems: count,
  maxItems: count,
  items: integer(0, maximum),
  description,
});

const sessionId = integer(1, Number.MAX_SAFE_INTEGER, '目标会话的稳定编号，由 game_list_sessions 读取。省略时用当前会话。');
const slot = choices('string', ['left', 'right'], '服务器角色列表中的左槽或右槽。');
const uint64 = (description) => ({
  type: 'string',
  pattern: uint64Pattern,
  description,
});
const battleIdentity = {
  lease: uint64('战斗快照 lease，原样传入。'),
  wave: uint64('战斗快照 wave，原样传入。'),
  sequence: uint64('战斗快照 sequence，原样传入。'),
  actor: integer(0, 19, '当前行动者的战斗显示位。'),
};

const battleControlIdentityFields = {
  server_instance: { ...string(0, 32, '服务端运行标识，旧服务端为空字符串。'), pattern: '^(?:[a-f0-9]{32})?$' },
  command_session_id: uint64('实际指令会话的稳定编号。'),
  connection_id: uint64('实际指令会话的连接代次。'),
  binding_epoch: uint64('实际指令会话的角色绑定代次。'),
  command_owner: integer(0, 19, '实际指令会话的玩家显示位。'),
  controller_session_id: uint64('当前主控会话的稳定编号。'),
  mode_epoch: uint64('集中操作设置代次。'),
  revision: uint64('显示与发送须同步的快照修订。'),
  centralized: { type: 'boolean', description: '读取快照时是否启用了本场集中操作。' },
};
const battleControlIdentity = {
  ...object(battleControlIdentityFields, Object.keys(battleControlIdentityFields)),
  description: '集中操作时必填，从 game_get_battle 的 control.identity 或 game_get_ui 的 tactical.control.identity 原样复制。',
};

function tool(name, method, description, { properties = {}, required = [], readOnly = false, session = true } = {}) {
  return {
    method,
    definition: {
      name,
      description,
      inputSchema: object(session ? { session_id: sessionId, ...properties } : properties, required),
      annotations: { readOnlyHint: readOnly },
    },
  };
}

const tools = [
  tool('game_list_sessions', 'client.sessions', '列出客户端已初始化的会话、当前会话、连接状态及场景。', { readOnly: true, session: false }),
  tool('game_create_session', 'client.session.create', '通过原入口新建会话并选中新标签。', { session: false }),
  tool('game_select_session', 'client.session.select', '切换到指定的已初始化会话。', {
    properties: { session_id: { ...sessionId, description: '要切换到的会话编号，由 game_list_sessions 读取。' } },
    required: ['session_id'],
    session: false,
  }),
  tool('game_close_session', 'client.session.close', '关闭已正常登出的指定会话标签页。最后一个会话使用 game_close_client。', {
    properties: { session_id: sessionId }, required: ['session_id'], session: false,
  }),
  tool('game_get_state', 'session.state', '读取登录阶段、服务器列表、角色、地图位置和进图状态。', { readOnly: true }),
  tool('game_login', 'session.login', '在账号页提交账号表单。服务器列表就绪后，再用列表中的编号和当次凭据发起认证。每次提交后读取游戏状态。', {
    properties: {
      server_index: integer(0, 799, '在服务器列表就绪后必填，取 game_get_state 返回的可用服务器编号。账号页提交时省略。'),
      account: string(1, 50, '当次账号，客户端另外验证 GBK 字节长度。'),
      password: string(1, 50, '当次口令，客户端另外验证 GBK 字节长度。'),
    },
    required: ['account', 'password'],
  }),
  tool('game_select_character', 'character.select', '使用现有左槽或右槽角色进入游戏，随后读取游戏状态确认。', {
    properties: { slot },
    required: ['slot'],
  }),
  tool('game_confirm_character_entry', 'character.confirm_entry', '确认当前已显示的角色入场用途提示。先读取 game_get_state 中的提示内容。', {
    properties: { slot },
    required: ['slot'],
  }),
  tool('game_confirm_entry_failure', 'character.confirm_failure', '确认当前角色入场失败提示并返回服务器选择。先读取 game_get_state 中的 character_login_failure。', {
    properties: { attempt: uint64('当 notice_ready 为 true 时，原样传入 character_login_failure.attempt。') },
    required: ['attempt'],
  }),
  tool('game_begin_create_character', 'character.begin_create', '对空的角色槽打开原创建界面。', {
    properties: { slot },
    required: ['slot'],
  }),
  tool('game_get_creation_options', 'character.creation_options', '读取当前版本的创建约束、属性顺序和可选外观。', { readOnly: true }),
  tool('game_create_character', 'character.create', '在原创建界面就绪后填写并提交角色表单。', {
    properties: {
      slot,
      name: string(1, 16, '角色姓名，遵循原禁字符与 GBK 字节限制。'),
      attributes: fixedArray(5, 15, '按创建选项所列顺序填写五项，总和 30。'),
      elements: fixedArray(4, 10, '按创建选项所列顺序填写四项，总和 10。下标 0 与 2、1 与 3 各自互斥。'),
      appearance: object({
        family: integer(0, 2, '外观系列。'),
        character: integer(0, 13, '该系列内的角色编号。'),
        variant: integer(0, 3, '变体编号。'),
        style: integer(0, 4, '样式编号。'),
        color: integer(0, 4, '配色编号。'),
      }),
    },
    required: ['slot', 'name', 'attributes', 'elements'],
  }),
  tool('game_move', 'field.move', '向当前坐标相邻的一格发起移动。随后读取位置和是否遇敌。', {
    properties: { x: integer(0, 32767, '目标地图横坐标。'), y: integer(0, 32767, '目标地图纵坐标。'),
      expected_floor: integer(0, 2147483647, '起点地图编号。三个起点参数需同时提供。'),
      expected_x: integer(0, 32767, '起点横坐标。'), expected_y: integer(0, 32767, '起点纵坐标。') },
    required: ['x', 'y'],
  }),
  tool('game_turn', 'field.turn', '改变朝向，可选与前方邻格合法 NPC 互动。', {
    properties: {
      direction: integer(0, 7, '0 至 7 依次为北、东北、东、东南、南、西南、西、西北。'),
      interact: { type: 'boolean', default: false, description: '为 true 时尝试激活前方邻格 NPC。' },
      expected_floor: integer(0, int32Max, '交互起点地图。绑定 NPC 时四个 expected 参数必须一起提供。'),
      expected_x: integer(0, 32767, '交互起点横坐标。'),
      expected_y: integer(0, 32767, '交互起点纵坐标。'),
      expected_target: integer(0, int32Max, '相邻格唯一对象的 nearby_npcs[].id。'),
    },
    required: ['direction'],
  }),
  tool('game_get_dialogue', 'dialogue.get', '读取当前 NPC 对话、按钮、选择行和防过期身份。', { readOnly: true }),
  tool('game_reply_dialogue', 'dialogue.reply', '应答当前普通 NPC 对话，严格使用最新快照中的身份和可选按钮或行。', {
    properties: {
      generation: integer(0, 4294967295, '对话快照 generation。'),
      request: integer(int32Min, int32Max, '对话快照 request。'),
      target: integer(int32Min, int32Max, '对话快照 target。'),
      button: choices('integer', [1, 2, 4, 8, 16, 32], '当前窗口可用的单个按钮，与 row 二选一。'),
      row: integer(0, int32Max, '当前窗口返回的零基选择行，与 button 二选一。'),
      expected_hp: integer(0, int32Max, '已观察的人物 HP，变化则拒绝提交。'),
      expected_mp: integer(0, int32Max, '已观察的人物 MP，变化则拒绝提交。'),
      expected_gold: integer(0, int32Max, '已观察的随身金币，变化则拒绝提交。'),
    },
    required: ['generation', 'request', 'target'],
  }),
  tool('game_get_inventory', 'inventory.get', '读取客户端已取得的背包、宠物和相关技能资料。', { readOnly: true }),
  tool('game_get_battle', 'battle.get', '读取战斗身份、双方单位、AT、咏唱、资源和可用动作。pet_trait、pet_shield 为单位天性和护盾，trait_events 为已触发原型。trait_paths 为真时普通移动、攻击以 trait_moves、trait_attacks 为准。追加阶段按 trait_choice_kind 从 trait_choices 选择，或用 defend 放弃。', { readOnly: true }),
  tool('game_battle_ui', 'battle.ui', '操作当前行动者的战棋菜单、选目标预览、镜头和紧凑 HUD。', {
    properties: {
      ...battleIdentity,
      control: battleControlIdentity,
      action: choices('string', [
        'commands', 'skills', 'crafts', 'magic', 'back', 'attack', 'move', 'skill', 'items', 'pets',
        'camera_reset', 'attributes_open', 'attributes_close', 'chat_open', 'chat_close',
        'settings_open', 'settings_close',
      ], '要执行的本地菜单、选目标预览、镜头复位或 HUD 窗口开关。'),
      tech: integer(0, int32Max, '仅在 action 为 skill 时填写，使用快照中的技能编号。'),
    },
    required: [...Object.keys(battleIdentity), 'action'],
  }),
  tool('game_battle_action', 'battle.action', '使用最新战棋快照为当前人物或宠物提交合法动作。追加阶段仅接受列出的 move 格或 attack 战位，defend 表示放弃本次追加。', {
    properties: {
      ...battleIdentity,
      control: battleControlIdentity,
      kind: choices('string', ['move', 'attack', 'skill', 'interrupt', 'defend', 'escape', 'item', 'pet', 'transform'], '当前行动者可用的动作。'),
      target: integer(-1, int32Max, '移动为棋盘格，攻击、打断和物品为单位显示位，技能按快照的目标类型，变身为快照中的模式。无需目标时省略。'),
      tech: integer(0, int32Max, '技能的 tech、物品槽 8 至 27，或宠物槽 0 至 4、255。其它动作省略。'),
      key: uint64('物品或收换宠按快照传入非零 key。仅当动作带 trait_option_key 时，可传入该字符串以启用 Shift 天性，省略则照常出手。'),
    },
    required: [...Object.keys(battleIdentity), 'kind'],
  }),
  tool('game_get_ui', 'ui.get', '读取场景、分辨率、可见窗口、战棋控件和镜头结构。', { readOnly: true }),
  tool('game_capture_frame', 'ui.capture_frame', '截取游戏视口或完整 SDL 客户端窗口，可选裁剪并返回 PNG。', {
    properties: {
      scope: choices('string', ['game', 'window'], 'game 为游戏区域（默认），window 为含会话标签栏的完整 SDL 客户端。'),
      region: object({ x: integer(0, 16383, '截图源图像中的横坐标。'), y: integer(0, 16383, '截图源图像中的纵坐标。'), width: integer(1, 16384, '裁剪宽度。'), height: integer(1, 16384, '裁剪高度。') }, ['x', 'y', 'width', 'height']),
    }, readOnly: true }),
  tool('game_mouse', 'ui.mouse', '在客户端游戏视口注入本地鼠标操作；坐标使用 game_get_ui 提供的逻辑游戏像素。', {
    properties: {
      action: choices('string', ['move', 'click', 'double_click', 'drag', 'scroll'], '鼠标动作。'),
      x: integer(0, 16383, '逻辑游戏像素横坐标，范围 0 至 16383。'), y: integer(0, 16383, '逻辑游戏像素纵坐标，范围 0 至 16383。'),
      button: choices('string', ['left', 'right'], 'click、double_click、drag 可选，默认 left。'),
      end_x: integer(0, 16383, 'drag 终点逻辑横坐标。'), end_y: integer(0, 16383, 'drag 终点逻辑纵坐标。'),
      delta: integer(-10, 10, 'scroll 的非零滚轮刻度。'),
      modifiers: { type: 'array', minItems: 0, maxItems: 3, uniqueItems: true, items: choices('string', ['ctrl', 'shift', 'alt'], '修饰键。') },
    }, required: ['action', 'x', 'y'] }),
  tool('game_press_key', 'ui.key', '在客户端游戏窗口发送按键；随后通过 game_get_ui 或截图读取结果。', {
    properties: { key: string(1, 24, '支持字母数字、F1-F12、方向键、常用编辑键、标点与数字小键盘。'), modifiers: { type: 'array', minItems: 0, maxItems: 3, uniqueItems: true, items: choices('string', ['ctrl', 'shift', 'alt'], '修饰键。') }, hold_frames: integer(1, 60, '按住帧数，默认 1。') }, required: ['key'] }),
  tool('game_type_text', 'ui.text', '将文本输入当前游戏内焦点控件。', { properties: { text: { ...string(1, 1024, '插入活动游戏输入框的文本。'), pattern: '^[^\\u0000-\\u001F\\u007F]*$' } }, required: ['text'] }),
  tool('game_confirm_disconnect', 'session.confirm_disconnect', '确认当前会话已就绪的原断线提示并返回服务器选择。先读取 game_get_state 中的 disconnect_notice_ready。'),
  tool('game_logout', 'session.logout', '发起原客户端登出流程，随后读取场景确认已回到服务器选择。'),
  tool('game_close_client', 'client.close', '所有会话均正常登出并回到稳定登录页后，请求在当前客户端进程上走原关闭流程。'),
  tool('game_get_request_status', 'request.get', '使用原 request_id 查询阶段和处理结果，可用于复查回执中断的操作。', {
    properties: { request_id: { type: 'string', pattern: '^[a-f0-9]{32}:[1-9][0-9]{0,19}$' } },
    required: ['request_id'],
    readOnly: true,
    session: false,
  }),
];

const dialogueSchema = tools.find(({ method }) => method === 'dialogue.reply').definition.inputSchema;
dialogueSchema.oneOf = [{ required: ['button'] }, { required: ['row'] }];

const action = tools.find(({ method }) => method === 'battle.action').definition.inputSchema;
tools.push(
  tool('game_get_shop', 'shop.get', '仅读取已打开的商店窗口、报价、数量限制与选择状态。货币按窗口文字解释，不默认按金币计算。', { readOnly: true }),
  tool('game_get_playtest_snapshot', 'playtest.snapshot', '同一帧读取场景、可操作阶段、人物、地图、对话与战斗。仅供当前标签，inventory=true 附带背包、宠物与技能。', {
    readOnly: true, properties: { inventory: { type: 'boolean', default: false } },
  }),
  tool('game_get_legal_actions', 'battle.preview', '查询指定动作当前可选的全部目标，不发令。传 target 可另查该目标的路径和范围。沿用战斗快照的身份、选项与 key，无目标动作返回 [-1]。', {
    readOnly: true, properties: { ...action.properties }, required: [...action.required],
  }),
);

const battleUiSchema = tools.find(({ method }) => method === 'battle.ui').definition.inputSchema;
battleUiSchema.if = { properties: { action: { const: 'skill' } } };
battleUiSchema.then = { required: ['tech'] };
battleUiSchema.else = { not: { required: ['tech'] } };

const battleSchema = tools.find(({ method }) => method === 'battle.action').definition.inputSchema;
battleSchema.allOf = [
  { if: { properties: { kind: { enum: ['move', 'attack', 'interrupt', 'transform'] } } }, then: { required: ['target'] } },
  { if: { properties: { kind: { const: 'skill' } } }, then: { required: ['tech'] } },
  { if: { properties: { kind: { const: 'item' } } }, then: { required: ['target', 'tech', 'key'] } },
  { if: { properties: { kind: { const: 'pet' } } }, then: { required: ['tech', 'key'] } },
];

tools.find(({ method }) => method === 'battle.preview').definition.inputSchema.allOf =
  battleSchema.allOf.slice(1).map(({ if: condition, then }) => ({
    if: condition, then: { required: then.required.filter((name) => name !== 'target') },
  }));

export const definitions = tools.map(({ definition }) => definition);
export const toolsByName = new Map(tools.map((entry) => [entry.definition.name, entry]));
export function validateArguments(entry, args) {
  const schema = entry.definition.inputSchema;
  const error = validateValue(schema, args, 'arguments');
  if (error) return error;

  if (entry.method === 'field.move') {
    const count = ['expected_floor', 'expected_x', 'expected_y'].filter(k => Object.hasOwn(args, k)).length;
    if (count !== 0 && count !== 3) return '必须同时提供 expected_floor、expected_x 和 expected_y。';
  }
  if (entry.method === 'field.turn') {
    const count = ['expected_floor', 'expected_x', 'expected_y', 'expected_target'].filter(k => Object.hasOwn(args, k)).length;
    if (count && (count !== 4 || !args.interact)) return '绑定 NPC 需开启 interact 并同时提供起点及目标对象。';
  }
  if (entry.method === 'dialogue.reply' && Object.hasOwn(args, 'button') === Object.hasOwn(args, 'row')) {
    return 'button 与 row 必须且只能提供一个。';
  }
  if (entry.method === 'ui.mouse') {
    const optional = { click: ['button'], double_click: ['button'], drag: ['button', 'end_x', 'end_y'], scroll: ['delta'] };
    const allowed = new Set(['session_id', 'action', 'x', 'y', 'modifiers', ...(optional[args.action] ?? [])]);
    if (Object.keys(args).some((key) => !allowed.has(key))) return '当前鼠标 action 不接受所提供的参数。';
    if (args.action === 'drag' && (!Object.hasOwn(args, 'end_x') || !Object.hasOwn(args, 'end_y'))) {
      return 'drag 必须提供 arguments.end_x 和 arguments.end_y。';
    }
    if (args.action === 'scroll' && (!Object.hasOwn(args, 'delta') || args.delta === 0)) return 'scroll 必须提供非零 arguments.delta。';
  }
  if (entry.method === 'request.get') {
    const sequence = args.request_id.slice(33);
    if (sequence.length === uint64Max.length && sequence > uint64Max) return 'request_id 的序号超出无符号 64 位整数范围。';
  }
  if (entry.method === 'battle.ui' && (args.action === 'skill') !== Object.hasOwn(args, 'tech')) {
    return args.action === 'skill' ? 'action 为 skill 时必须提供 arguments.tech。' : '当前 action 不接受 arguments.tech。';
  }
  if (entry.method === 'battle.action' || entry.method === 'battle.preview') {
    for (const rule of schema.allOf) {
      const kind = rule.if.properties.kind;
      if (kind.const === args.kind || kind.enum?.includes(args.kind)) {
        const missing = rule.then.required.find((key) => !Object.hasOwn(args, key));
        if (missing) return `当前动作需要 arguments.${missing}。`;
      }
    }
  }
  return undefined;
}

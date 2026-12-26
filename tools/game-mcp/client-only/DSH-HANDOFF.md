> V5 的地图导航安装、授权和联调见[第五批接入与实测](第五批接入与实测.md)。未开启导航时仍为原六项工具。

> v2 长期授权、医院和接管见 [长期试玩](长期试玩.md)。以下保留原先的短测与回放说明，权限和次数上限仅适用于旧配置。

本批新增功能、授权和验收见[第三批接入与验收](第三批接入与验收.md)。旧配置不会自动获得新增权限。


# 给接入 DSH 的开发者

这台电脑负责运行模型、DSH、Node 和游戏客户端。DSH 负责调用工具、上下文和调度，Node 负责校验与转发。无需跨机 MCP 监听。先接入回放，保留普通游戏服务器原样。本文给出进程参数与实测协议，不预设另一台电脑上 DSH 的版本、菜单、配置路径或命令名。

## 1　先接一个回放进程

宿主注册一个常驻 stdio 子进程。下例假设解压到 `D:\pilot`。它是通用进程描述，按目标机 DSH 的实际配置结构映射。路径含空格时仍逐项传参，不能把整行塞进 command。不要用终端模式，不发送 HTTP，不额外输出启动横幅。

```json
{
  "command": "node",
  "args": ["D:/pilot/client-only/replay.mjs", "--scene", "field"],
  "cwd": "D:/pilot/client-only"
}
```

- 回放的服务名为 `cg2d-offline-replay`，观察的 source 必须是 `offline_replay`。每次启动只有一项可执行的演练，完成后 `actions_left=0`。切换场景请重启回放并重新发现工具。回放没有奖励判定、连续游戏世界或真实游戏操作。
- 把 `skills/crossgate-tactical` 整目录复制到宿主支持的技能目录，或由只读加载器注入 SKILL.md 与当前需要的参考页。若宿主不能加载相对链接，用包内 `操作手册-无路线.md` 作为一次性合并文本。仅在定向测试时另行提供 `references/guided.md`。不要赋予模型终端、任意文件读写、其他 MCP、桌面点击或改配置权限。
- 需求中 Basalt 的候选接口为 `http://127.0.0.1:8080/v1`，模型别名 `local`。两项须在目标机核实，密钥由宿主管理。模型需支持工具调用。若工具返回已在 structuredContent 中，避免把同一份 text 也重复塞进上下文。

| --scene | 给模型的验收目标 | 应核实的观察 |
|---|---|---|
| field | 只向东走一格，查回执并停止 | 1000 (277,88) → (278,88)，destination_visible |
| nurse | 与当前获准的护士交谈，读菜单后交接，不付款 | 1112 (8,31)，dialogue_visible，菜单出现 |
| player_turn | 当前宠物选择一次可达移动，核对下一行动者 | actor 5，move 预览格 178，下一位为 0，turn_changed |
| attack_turn | 宠物普攻可选敌人一次，核对是否回图 | attack 预览单位 10，field_visible，不能据此断言击杀或存档 |

四个入口用真实客户端记录的脱敏片段。帧间跳转、预览目标列表、会话和计时等有合成内容。field 只开放示范的一格，战斗只返回示范动作的单个目标，其他预览可能为空。不要把回放指标写入真实试玩报表。

## 2　MCP 交互合同

UTF-8 的 JSON-RPC 2.0，每条请求或响应占一行，换行分帧。stdout 只供协议。先 initialize，收到响应后通知 initialized，再 tools/list。下列每行分别发送，不要一次写完就关闭 stdin。

```jsonl
{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"pilot-host","version":"1"}}}
{"jsonrpc":"2.0","method":"notifications/initialized"}
{"jsonrpc":"2.0","id":2,"method":"tools/list","params":{}}
{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"playtest_observe","arguments":{"run_id":"替换成当前枚举值"}}}
```

1. 验证服务名和工具清单。恰有 `playtest_observe`、`playtest_options`、`playtest_act`、`playtest_receipt`、`playtest_wait`、`playtest_summary`。出现 game_*、其它写操作或错误服务名时拒绝启动。手工接入不要注册原仓库的 server.mjs。
2. 从每个 inputSchema 的 `properties.run_id.enum[0]` 取相同值，运行号每次重启会变。通知无响应。按 JSON-RPC id 配对，先处理协议错误与 isError，再从 structuredContent 取直接对象。参数与示例见 [MCP 调用](skills/crossgate-tactical/references/mcp.md)。不要照抄示例中的编号。
3. 常驻一个子进程，控制器串行决策。采用“观察 → 预览 → 提交一个操作 → 原号查回执 → 再观察”。动作参数之外的目标、简要意图和预期另存。输入单行限制 64 KiB，最多 8 个在途 RPC，正常只维持一个。宿主调用超时要覆盖多次本地管道读取及 wait 等待。不要配置写操作自动重试或出错自动批准。
4. 读取 `pending` 与 `summary`，按动作号关联。遇到超时，先查相同进程的原回执。指令可能已生效。断开后保存记录并暂停，不能用新进程重新尝试旧操作。收到紧急停止时，先阻止继续调度，再通知桥。已发出的动作无法撤回。

## 3　真实客户端的最小启动方式

按 [准备说明](README.md) 在获准的独立游戏环境手动进入地图，再替换进程参数。

```json
{
  "command": "node",
  "args": ["D:/pilot/client-only/client.mjs", "--config", "D:/pilot/client-only/local.json"],
  "cwd": "D:/pilot/client-only"
}
```

应发现 `cg2d-client-only`，source 为 `client_only`。握手不接触游戏，首次 observe 才会核对本地命名管道。必须先用 observe 获取实际版本和操作编号，不能猜首个版本直接提交。只读也需要专用角色和正确管道。桥拒绝多标签、角色名不符、跨控制源和旧能力。与服务器的网络连接完全由客户端负责，桥不校验网络地址。

**操作授权由人工配置。** 初始观察保持 `allow: []`，没有 permit。下面仅示范在一个明确许可的独立测试档中如何配置，角色名和 permit 必须由操作员修改。一次只开本轮必需权限。删去 talk 时也删去 npcs。不能让模型创建或续签许可。

```json
{
  "pipe": "cg2d-pilot",
  "character": "试玩员",
  "allow": ["step", "talk", "battle"],
  "npcs": [{"floor":1112,"x":8,"y":30,"name":"护士尤美儿"}],
  "minutes": 10,
  "max_actions": 40,
  "permit": "pilot-test-001"
}
```

- `step` 允许当前地图可见的相邻一步，未限定整条路线。门、传送格、自动事件和自然遇敌都可能生效。未准备战斗时不要放行野外移动。`talk` 仅发起对匹配地图、坐标、名称和唯一相邻对象的交谈，最多配置 32 处。短期模式不开放回复和付款。`battle` 仅限当前客户端允许的 move、attack、skill、defend、escape、interrupt。技能会实际消耗资源。
- pipe 为 1–64 个 ASCII 字母、数字、下划线或连字符。minutes 范围 1–480，默认 20。max_actions 范围 1–2000，默认 60，经桥记录意图就计一次。许可码为 1–48 个上述字符，单次写模式首次业务观察时生成 `runs/permit-许可码.used`。同目录不得复用。宿主若先探测再重启进程，先用只读档完成探测，正式授权后常驻。不要自动删除 used 标记。
- 所有配置统一放在同一受控目录，旁边的 runs 目录供操作员使用。每个管道持有目录锁和跨目录的 Windows 命名管道互斥锁。同一台电脑的本版入口不能重复占用同一游戏管道。锁不开放 TCP 端口，无法阻止别的程序直接操作客户端。关闭其它控制器。出现 `RUN_LOCK_OR_USED_PERMIT` 时先查原进程、锁、账本和最后未决动作，禁止自动清理重启。
- 操作员可在 runs 下创建空文件 `pause`，核实后移除以恢复。创建 `stop` 阻止后续操作。也支持单轮 `<run_id>.pause`、`<run_id>.stop`。桥在调用检查点读取标志，不会暂停游戏或自动登出。停止后先核账，结束旧进程再为新一轮准备目录。关停用正常关闭 stdin，不强杀，不自动下线其它角色。

## 4　数据、错误与后续开发

实际入口在配置旁 `runs/<run_id>.jsonl` 写入 start、snapshot、intent、submitted、receipt。标签 ai_playtest，来源 client_only。每次状态变化保存资源摘要，不保存名字、对话原文和登录信息。日志含位置、动作、物品等敏感游戏进度，仅在测试目录保存。回放入口不写实际日志。

```powershell
node .\report.mjs --journal .\runs\实际运行号.jsonl
node .\report.mjs --journal .\runs\实际运行号.jsonl --json
```

报告输出到 stdout。未决动作或截断末行返回码 2，结构错误会非零退出。报告依据画面变化，不提供权威胜负、伤害归因、任务旗标、精确掉落来源和保存验收。人工介入要单独标注。不要把增强版核账程序用于此格式。

接入方按以下顺序推进，每一步分别留证。

1. 先跑四个离线练习，验证 DSH 的工具发现、动态参数、工具返回格式、一次发令、回执、暂停和上下文恢复。确认没有自动重启、自动重试和权限提升。
2. 测试机上启动 Basalt、DSH 和游戏，第一阶段只读。记录版本、RAM、显存、观察和模型延迟、工具时延、指令剩余时间及压缩行为。评估上下文上限，避免整张地图和重复快照常驻。
3. 有专用环境后，由人工分阶段放开一步、受限交谈、一次人物行动和一次宠物行动。保留人工接管。已知路线与自由探索分开。无进展检测、外层时限、任务记忆和看门程序由接入端实现，先做短测，再评估长测。
4. 记录事件行号、模型与场景、预期和可见结果，单列未决和人工操作。模型不能读写账本。增强模式等服务器后续更新另验，绝不在两种来源间静默切换。

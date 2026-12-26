# cg2d_re 客户端 MCP 工具

MCP 进程通过本机 Windows 命名管道连接 `cg2d_re`。登录、选角、移动、对话和战斗指令均由客户端主线程走各自现有入口。使用 Node.js 20 或更高版本，直接运行 `server.mjs` 即可。

## 纯客户端模式与 DSH 交接

不更新服务端时，从[纯客户端交接说明](client-only/README.md)开始。离线演练注册 `client-only/replay.mjs`，真实只读从 `client-only/client.mjs --config 配置文件` 开始，两者都只提供六个受限工具。新版的共享文件为 `transport.mjs` 和 `validation.mjs`，搬迁时保留相对位置。普通桥与增强入口也使用这两个共享文件。

## P0-B 隔离试玩

本工作树的原始桥有 32 项工具。新增的 `game_get_playtest_snapshot` 在一次主线程请求内读取状态，传 `inventory=true` 包含背包、技能和宠物。`game_get_legal_actions` 接收本回合身份与动作，返回合法目标，指定目标时另给选格预览。`game_get_shop` 只读已开窗口，不执行购买。字段以 `tools.mjs` 及实际 `tools/list` 为准。旧客户端没有新增入口。

**只把 [受限试玩入口](PLAYTEST.md) 注册给决策模型。** 下方通用配置提供登录、键鼠等高权限操作，只供受信测试操作员使用。

隔离试玩支持战斗、东门往返和东医院三种权限。医院档需单独开启测试服校验并由操作员指定整轮金币上限。受限工具只提供护士在当前窗口可用的服务，默认预算为零。准备、复验和核账步骤见 [东医院补给](PLAYTEST.md#东医院补给可选)。

## 启动与注册

2026-12-02 已发布包含 22 个 MCP 工具的 Release 测试客户端。后台实测已走通登录、左槽选角、用途提示、逐格移动、NPC 对话、人物与宠物战棋指令、菜单预览、游戏内部截图、胜利及逃跑回图、保存登出和正常关闭。已检查 1280×960 与 1280×720；创建角色、右槽与多会话组合等未执行项仍待验证。旧的 18 工具模拟协议检查只代表桥接层。

1. 从映射好的客户端工作目录按平常方式启动 `cg2d_re.exe`，加上 `--mcp-pipe=cg2d-tactical`。原有服务器选择和测试端点参数照常使用。省略 `--mcp-pipe` 时，客户端关闭 MCP 管道。
2. 使用与客户端相同的 Windows 用户运行 Codex。按需手动将以下示例加入 Codex 的 `config.toml`，并按实际安装位置修改路径。Node 未加入 `PATH` 时，把 `command` 改为实际 `node.exe` 的绝对路径。

   ```toml
   [mcp_servers.cg2d_game]
   command = 'node'
   args = ['D:/CGMSV/crossgate_rework/cg2d_re/tools/game-mcp/server.mjs', '--pipe', 'cg2d-tactical']
   ```

3. 让 MCP 宿主重新载入配置，调用 `game_list_sessions`。返回的 `result.current_session_id` 为当前会话编号，`result.process_id` 和 `result.instance_id` 标明是哪个客户端进程实例。`result.sessions` 中每项有 `session_id`、`is_current`、`initialized`、`disconnected`、`scene_type` 和 `scene_state`。多会话操作时，把选定项的 `session_id` 显式传给后续游戏工具。

`--pipe NAME` 也可通过环境变量 `CG_GAME_MCP_PIPE` 提供，同时设置时优先使用命令行。裸名可用 1 至 64 个 ASCII 字母、数字、下划线或连字符。手动从源码根目录运行时，命令为 `node tools/game-mcp/server.mjs --pipe cg2d-tactical`。该进程在标准输入等待 MCP 2025-06-18 请求。

用 `--request-timeout-ms` 调整单次工具调用的等待上限，范围为 1 至 30000 毫秒，默认 5000 毫秒。执行请求从工具调用开始计算固定期限，管道排队时间计入期限。客户端按 UTC 绝对期限 `deadline_unix_ms` 拒绝过期请求。账号和口令仅通过当次 `game_login` 调用传入。MCP 宿主可能保存工具调用记录，测试时使用测试凭据，配置内只放管道参数。

## 操作工具

普通游戏工具可接收 `session_id`，范围是 1 至 9007199254740991，省略时在执行时选择当前会话。会话列表、新建、切换和请求状态查询各有独立参数。`game_get_state`、`game_get_battle`、`game_get_inventory` 和 `game_get_creation_options` 可读取后台会话。其它游戏工具需要目标会话位于当前客户端标签页。

| 工具 | 参数与操作 |
| --- | --- |
| `game_list_sessions` | 无参数。列出已初始化会话和当前会话。 |
| `game_create_session` | 无参数。沿原入口初始化会话并选中新标签，返回 `session_id` 和 `current_session_id`。 |
| `game_select_session` | 必须传入已初始化的 `session_id`。成功后返回选中的会话编号。 |
| `game_close_session` | 传入已正常登出并回到稳定登录页的 `session_id`，关闭该标签页。最后一个标签用 `game_close_client` 关闭。 |
| `game_get_state` | 读取登录阶段、可用服务器、左右角色、人物、地图坐标、朝向、操作状态和进图诊断。 |
| `game_login` | 两个阶段均须提供 `account`、`password`，客户端按各 1 至 50 个 GBK 字节校验。账号页提交时省略 `server_index`。服务器列表就绪后，必须加上其中一个可选的 `server_index`（0 至 799）才会发起认证。 |
| `game_select_character` | `slot` 为 `left` 或 `right`，使用该槽现有角色走原选角和资料加载流程。 |
| `game_confirm_character_entry` | `slot` 为刚才选择的 `left` 或 `right`，确认当前已显示的角色入场用途提示。先用 `game_get_state` 读取 `usage_notice_pending`、`usage_notice_ready` 和 `usage_notice_lines`，查看提示内容后再显式确认。 |
| `game_confirm_entry_failure` | 从 `game_get_state` 读取 `character_login_failure` 的 `attempt`、`code` 和 `notice_ready`。提示就绪后把 `attempt` 按十进制字符串原样传入，按原提示的确定键返回服务器选择。再次登录须另行发起。 |
| `game_begin_create_character` | `slot` 为 `left` 或 `right`，在空槽打开原创建界面。 |
| `game_get_creation_options` | 读取属性和元素顺序、当前版本的创建约束及实际可用外观。 |
| `game_create_character` | 创建界面就绪后，传入原 `slot`、`name`、`attributes` 五项、`elements` 四项及可选的 `appearance`。详见下文。 |
| `game_move` | `x`、`y` 为相邻一格的坐标，各为 0 至 32767。客户端检查通行、对角两肩和当前状态，实际位置与遇敌结果随后读取。 |
| `game_turn` | `direction` 为 0 至 7，依次为北、东北、东、东南、南、西南、西、西北。`interact: true` 时同时尝试激活面前邻格合法 NPC。 |
| `game_get_dialogue` | 读取当前 NPC 对话的内容、类型、按钮、选项与身份。 |
| `game_reply_dialogue` | 仅应答无需输入文本的普通 NPC 对话。传入最新快照给出的 `generation`、`request`、`target`，再从 `button` 和 `row` 中选一个。按钮值为当前窗口可用的 1、2、4、8、16、32 之一，`row` 为快照中的零基选择序号。 |
| `game_get_inventory` | 读取客户端已取得的背包、宠物和技能资料。 |
| `game_get_battle` | 读取战棋租约、波次、序列、行动者、单位、AT、咏唱、资源和可用选项。普通战斗仅支持读取状态。 |
| `game_battle_ui` | 用最新战棋快照的 `lease`、`wave`、`sequence`、`actor` 操作当前行动者的菜单、选目标预览、镜头和紧凑 HUD。 |
| `game_battle_action` | 传入最新战棋快照的 `lease`、`wave`、`sequence`、`actor` 及动作 `kind`。目标、技能和选项键按动作填写。详见下文。 |
| `game_get_ui` | 返回当前场景、视口、可见窗口、焦点窗口、战棋控件与镜头。`focused_window` 是当前可见焦点窗口的 ID，无可见焦点时为 `-1`。 |
| `game_capture_frame` | 截取当前会话的游戏画面或含标签栏的完整客户端窗口，返回 PNG。可选 `scope` 和裁剪 `region`。 |
| `game_mouse` | 在 SDL 客户端本地注入 `move`、`click`、`double_click`、`drag` 或 `scroll`。`x`、`y` 是 0 至 16383 的逻辑游戏像素；按钮动作可用 `button`（默认 left），drag 需要 `end_x`、`end_y`，scroll 需要非零 `delta`（-10 至 10），修饰键可选 ctrl/shift/alt。 |
| `game_press_key` | 本地发送支持的按键，可选修饰键和 `hold_frames`（1 至 60，默认 1）。支持字母数字、F1-F12、方向键、常用编辑键、标点及数字小键盘。 |
| `game_type_text` | 将 1 至 1024 个无控制字符的文本输入当前游戏焦点控件。 |
| `game_confirm_disconnect` | 当前标签的 `disconnect_notice_ready` 为 `true` 时，确认原断线提示并返回服务器选择。随后用 `game_get_state` 确认 `server_select_ready`。 |
| `game_logout` | 发起原登出流程，随后读取状态，确认已回到服务器选择。 |
| `game_close_client` | 请求通过客户端原关闭流程退出进程。可省略参数，或指定当前 `session_id`。先正常登出并核对各会话状态。 |
| `game_get_request_status` | 传入曾返回的 `request_id`，查询同一请求的阶段、结果或拒绝原因。 |

进图过渡期间也可以读取 `game_get_state.world_entry`。其中 `pending_reply_mask` 为原入场等待位掩码，`suppressed` 为原回复抑制值，`player_object_index` 为本角色对象编号，`player_action` 表示动作对象已建立。嵌套的 `map` 提供 `waiting_for_rectangle_data`、`width`、`height` 和 `crypt_present`，用于判断地图回复与运行状态。

首次启动处于账号页时，等 `game_get_state` 的 `login_form_ready` 为 `true` 后调用 `game_login`，提供账号和口令。账号页仅处理原表单提交，若这时已给出 `server_index`，客户端暂不使用。这次 `queued` 表示账号表单已进入原场景转换流程。随后读取 `game_get_state`，等 `server_select_ready` 为 `true`，从 `servers` 选择实际可用的编号。再次调用 `game_login` 时传入所选 `server_index` 和当次账号口令，再读取登录及角色列表状态。服务器选择阶段缺少 `server_index` 会收到明确错误。

创建角色时，先打开空槽创建界面，再读取当前状态和创建选项。姓名需为 1 至 16 个 GBK 字节并通过原命名规则。按创建选项列出的顺序填写 `attributes`，五项各为 0 至 15、总和 30。`elements` 四项各为 0 至 10、总和 10，下标 0 与 2、1 与 3 各自互斥。`appearance` 可含 `family`、`character`、`variant`、`style`、`color`，合法组合从当前 `game_get_creation_options` 取得。

操作战棋菜单或提交战斗指令时，把 `lease`、`wave`、`sequence` 按快照原样作为十进制字符串传入，`actor` 是 0 至 19 的当前行动者显示位。使用最新快照提供的动作和选项，行动者或战斗序列变化后重新读取。

集中操作开启时，从主控页最新的 `game_get_battle` 读取上述四个字段，把 `control.identity` 原样作为 `control` 参数传给 `game_battle_ui` 或 `game_battle_action`。也可一次从 `game_get_ui` 的 `tactical` 读取相同四项及 `tactical.control.identity`。身份包含服务端运行标识、实际指令会话及连接代次、角色绑定与归属、主控会话、模式和快照修订。等 `can_submit` 或 `tactical.controls.ready` 为真再提交。缺少身份时返回 `BATTLE_CONTROL_REQUIRED`，身份变化时返回 `STALE_BATTLE_CONTROL`。各页独立操作时仍可使用原参数，提供 `control` 时也会核对。

`game_battle_ui` 的 `action` 可用 `commands`、`skills`、`crafts`、`magic`、`back`、`items`、`pets` 打开指令、战技、魔法、物品、宠物菜单或返回。`skills` 保留战技菜单的兼容入口。`attack`、`move`、`skill` 进入相应的选目标预览，仅 `skill` 必须提供 `tech`，取最新快照中的技能编号。立即型或自动选目标的技能不能进入此预览。实际的防御、逃跑、收宠等战斗动作由 `game_battle_action` 提交。

战斗中滚轮调整视距后，`game_get_ui` 的 `tactical.zoom_locked` 为真，`zoom_goal` 保留本场战斗选定的倍率，`zoom` 是平滑过渡中的实际倍率。`manual_camera` 表示手动平移，单独缩放仍允许镜头自动追踪。点击右下角“恢复视距”、按 Home 或发送 `camera_reset` 可恢复自动构图。收到 `queued` 后回读 `zoom_locked` 和 `manual_camera`，二者应恢复为假。

用 `attributes_open`、`attributes_close`、`chat_open`、`chat_close`、`settings_open`、`settings_close` 打开或关闭紧凑 HUD 的对应入口。窗口已在所请求的状态时也返回 `applied`。通过 `game_get_ui` 的可见窗口确认，属性为 8，设置为 24，聊天依当前模式为 35 或 57。这些本地操作沿用相同的会话及战斗身份校验，仅在当前客户端标签页的战棋指令帧就绪时可用，也不需要将客户端窗口切到系统前台。

| `kind` | 其它参数 |
| --- | --- |
| `move` | `target` 是当前 17×17 棋盘的零基格号，0 至 288。 |
| `attack`、`interrupt` | `target` 是目标单位的战斗显示位，0 至 19。 |
| `skill` | `tech` 是快照中的技能编号。`target` 按该技能的目标类型填写，自动选目标时可省略。 |
| `defend`、`escape` | 使用动作本身。 |
| `item` | `target` 为目标显示位，`tech` 为可用物品槽 8 至 27，`key` 为快照给出的非零十进制字符串。 |
| `pet` | `tech` 为宠物槽 0 至 4，收宠用 255，`key` 为快照给出的非零十进制字符串。 |
| `transform` | `target` 为快照给出的该行动者变身模式。 |

## 读取本轮结果

`structuredContent` 保存请求状态。普通工具的 `content[0].text` 是同一对象的 JSON 文本。`game_capture_frame` 的 `scope` 默认 `game`，也可选 `window`（完整 SDL 客户端含会话标签栏）；可选 `region` `{x,y,width,height}` 从源图裁剪，坐标非负且尺寸为正，均不超过 16384。截图结果含 `width`、`height`、`source_width`、`source_height`、`mime_type`、`scope`、`origin_x`、`origin_y` 和以源图像素计的 `game_viewport`。鼠标坐标使用逻辑游戏像素；当截图视口尺寸较大时，依 `game_viewport` 和 `input_width`/`input_height`（`game_get_ui`）换算。响应上限仍为 4 MiB。操作仅作用于客户端本地 SDL 游戏区域；系统原生对话框不在支持范围。无需 computer-use：调用输入工具后，读取 `game_get_ui` 或 `game_capture_frame` 确认画面状态，再决定下一步。

客户端已经受理一次操作时可以返回如下结果。

```json
{
  "request_id": "ea3759b149b149c698727e5cf198910a:7",
  "phase": "completed",
  "session_id": 1,
  "result": { "ok": true, "status": "queued" }
}
```

`phase` 描述请求在主线程的处理阶段。桥会用已分配的 `request_id` 轮询 `queued` 和 `running`。`completed` 表示此次主线程处理已返回。`result.status` 的 `observed` 表示读到状态，`applied` 表示本地动作已生效，`queued` 表示正常客户端入口已受理，仍须读取 `game_get_state`、`game_get_dialogue` 或 `game_get_battle` 确认相应结果。服务器拒绝、过期窗口和场景不符等会返回公开错误。

桥返回超时或断连且 `delivery` 为 `submitted_or_unknown` 时，保存原 `request_id`，恢复连接后调用 `game_get_request_status`，并读取实际游戏状态。请求编号由 32 位小写十六进制标识、冒号和正十进制序号组成。`expired` 表示请求已过期或旧编号的结果已逐出，`unknown` 表示当前客户端无法找到该编号。客户端保留最近 256 份结果或最多 32 MiB，旧结果逐出后仍拒绝重复执行旧编号。游戏进程退出后，内存中的结果也随之失效。查询复用原编号，桥侧的重连和轮询不会重新提交动作。

关闭前先对仍在线的已入场会话执行 `game_logout`。会话已断线并显示原确认提示时，按 `game_confirm_disconnect` 返回。用 `game_get_state` 核对每个已初始化会话都回到稳定的账号页或服务器选择页，并用 `game_list_sessions` 记下本次客户端的 `process_id`。若有会话仍在地图、战斗、请求或场景过渡中，客户端会拒绝关闭。`game_close_client` 返回 `queued` 表示原关闭操作已投递。游戏进程关闭时，管道可能先断开。超时或断管时先核对同一 `process_id` 的退出状态。管道仍可连接时可查询原 `request_id`。

## 人工联调顺序

1. 读取会话。从就绪的账号页提交表单，等服务器列表就绪后选服认证，再查看左右槽。选已有角色，或在空槽打开创建界面，再提交创建。选角后的用途提示出现时，先读取并查看提示文本，再调用 `game_confirm_character_entry`。每次都从状态确认原流程推进。
2. 进入地图后移动至相邻格，确认实际坐标。面对邻格 NPC 互动，读取当前对话，再按窗口身份应答。换出窗口后检查旧身份被拒绝。
3. 读取物品与战斗状态，以最新版快照分别提交人物和宠物的合法动作，核对实际战局及换波后旧指令的拒绝。将返回的视口、窗口、镜头、AT 和指令选项与屏幕实际对照。
4. 多会话时固定传入操作页的 `session_id`。集中操作时用当前主控页取得指令，核对返回的 `control.command_session_id` 对应当前角色或宠物的实际连接。各页独立操作时核对指令会话与操作页一致。最后正常登出并核对各会话状态，使用 `game_close_client` 请求关闭，核对原客户端进程已退出。

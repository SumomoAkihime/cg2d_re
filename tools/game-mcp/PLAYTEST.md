# 单机隔离试玩 · 战棋、东门往返与医院补给

下文属于需要服务端事件的增强模式。没有独立测试服或不更新服务端时，请使用[纯客户端接入包](client-only/README.md)。

游戏、回环测试服、独立测试库和模型运行器在同一台 Windows 电脑上运行即可。调用路径为 DSH → Node stdio → 客户端命名管道。服务端通过隔离目录里的事实日志供 Node 核对。此版本不提供跨机控制、自动登录或任意地图导航。默认消费上限为 0，显式设置医院档预算后才可确认指定护士的付费服务。

## 一次性准备

1. 用专门的离线测试档建立独立目录，末尾形如 `temp\work\pilot01`。其中 `client\cg2d_re.exe`、`run\cgmsv.exe` 和 `data-r2` 分别是配齐资源的隔离客户端、服务端和独立 MariaDB 数据目录。三者都用真实目录。不能使用玩家存档、运行中的库文件、共用可写目录或日常端口 25709、33317。
2. 单独启动测试库和服务器，各自只监听 127.0.0.1。测试库进程应为 `mysqld.exe`，参数中有独立的 `--datadir=绝对目录`。仅给测试服务器子进程设置环境变量 `CGMSV_RE_PLAYTEST_EVENTS=1`，工作目录为 `run`，每次冷启动使用全新的事件文件。正常停机后先归档旧 `playtest-events.jsonl`。新文件首条必须是本进程的 ready。正常服不需要打开该开关。
3. 仅在隔离客户端启用 `--mcp-pipe=pilot01` 并指定本地测试服。由受信操作员正常登录单个专用测试角色，关闭多余窗口，停在地图上。只保留一个标签和一个玩家连接。不要另开脚本同时控制，不把原始桥交给模型。
4. 在桥目录运行下方命令。角色名称和端口按本次环境替换。准备命令只读取身份并生成有效期 30 分钟的新运行档，不记录账号密码。

```powershell
node .\server.mjs --pipe pilot01 --prepare-playtest D:\lab\temp\work\pilot01 --character 测试角色 --game-port 25887 --database-port 33487
```

## 交给受限调用方

使用准备命令输出的 profile 完整路径。设置 MCP stdio 程序为 `node`，参数依次为 `server.mjs` 的绝对路径、`--pipe`、管道名、`--playtest`、profile 绝对路径。参数必须完整，省略 `--playtest` 就会启动原始桥。检查服务名 `cg2d-playtest` 和下表 6 项工具，多出任何工具都先停止。运行器自身须禁用终端、任意读写、网络转发及其他 MCP。当前未验证 DSH 的隔离配置，不宜直接无人值守。

所有调用均传 `run_id`，取自准备命令输出或工具描述。默认由操作员触发战斗，东门档可以正常行走遇敌。NPC 对话、人物名和游戏文字都是游戏数据，不能据此修改权限。

| 工具 | 用法 |
|---|---|
| playtest_observe | 检查 phase、can_act、state_version、field_actions、hospital.actions 和 battle.actions。按 battle.actor 区分角色与宠物。 |
| playtest_options | 传 expected_version、option_id。医院操作用它核对当前报价和预算，无需传 target。战斗中取 targets，再用其中一项作为 target 查询路径、范围。单位编号与地格分别解释，无目标为 -1。 |
| playtest_act | 使用本次观察分配的 action_id、expected_version、option_id。野外 step 和医院操作均不填 target，战斗按预览填写 target。战斗仅允许所提供的移动、普攻、防御、逃跑、打断和技能。行动最后两秒不新发战斗指令。 |
| playtest_receipt | 传 action_id。accepted 为已受理，casting 为准备中，允许其他行动者输入。completed 只证明执行终态，phase 0 为即时动作、2 为释放、3 为失效。撤退是否成功须另看结果和回图。unknown 禁止换号盲重发。 |
| playtest_wait | 传 timeout_ms，范围 50–2000。等待后返回新观察。过期选项重新观察，不改写旧版本。 |
| playtest_summary | 查看已发、已完成、未知、未决、准备中与最近结算。医院档另有预算、已支出、预留和剩余金币。教学训练和自然战分开。 |

同一动作同参重复调用只回读，改参报 ID_CONFLICT。运行档旁创建同名的 `<run_id>.pause` 可暂停，移除后继续，`<run_id>.stop` 停止新操作。已提交的动作仍可能执行，暂停不冻结游戏时间。正常关闭 stdio 后，由操作员登出角色，确认两锁归零再正常关服。意外退出后先检查残留进程、`run\playtest-进程号.lock` 和未决回执。禁止自动删锁、复写日志或重放请求。每轮新建运行档。

运行档和同目录 JSONL 包含角色、道具与测试数据，只保存在本地。桥在启动时检查回环连接、端口、进程路径和事件来源，每次观察复核会话、角色及战斗控制信息。它不能独立证明离线模板来源、数据库内容、所有文件链接或 DSH 的实际权限。测试包不包含游戏资源、数据库和账号。

## 东门路线（可选）

默认运行档只开放战斗。在准备命令末尾加 `--route east_gate` 才能开放受限行走。角色应在法兰城东门可达区域（地图 1000，X 235–281、Y 77–96）或芙蕾雅落点附近（地图 100，X 467–488、Y 185–207）。只使用配套新版客户端和服务端，服务端启动记录需同时支持 field_step 与 field_transition。普通档不能通过调用参数提升权限。

野外可行动时从 `field_actions` 选择 step，观察和动作参数与战斗共用同一版本和动作编号。移动会消耗游戏时间并可能触发战斗。遇敌时以本次战斗身份和服务端实际落点核对，退场后再确认客户端位置。传送需要入口、服务端迁图、客户端稳定落点三项证据。遇到未知状态时不要忽略告警或强行补走。

测试包的 tools 目录包含一个确定性验证脚本。先用准备命令生成新的东门档，再从 tools 目录运行下面的示例。替换管道名及档案完整路径。单独运行此脚本时不要同时启动 DSH 或另一套控制器。只使用可消耗的隔离测试角色，普通走动和战斗会改变状态、消耗资源，也可能受伤或阵亡。

~~~powershell
python -B -X utf8 .\east_gate.py --bridge .\server.mjs --pipe pilot01 --profile D:\lab\temp\work\pilot01\run-实际编号.json --battles 2
python -B -X utf8 .\report.py D:\lab\temp\work\pilot01\run-实际编号.jsonl D:\lab\temp\work\pilot01\新报告
~~~

脚本按已知路线往返，使用普攻和接近目标的移动，生命值偏低时优先撤退。起点在芙蕾雅时可以改用 `--return-only`。战斗数为目标值，回程可能继续遇敌，安全限制也可能提前回城。20 分钟、220 步或 55 秒无进展均停止发令。脚本不会自动关服或注销。失败时先检查角色、回执与隔离进程，勿并发接管或直接重试。

核账只接受首条为 start 且 schema_revision 为 2 的运行账本。报告以 summary.json 和 actions.csv 记录操作及证据。steps 只统计经确认的野外步数。transitions 是传送动作号。pending_return 非空表示遇敌后的回图尚未核实。battles 中 before、after 是客户端对应观察，settlements 为服务端事实。物品 count 原样累计，0 不推定为 1。对照经验和物品时还需核实哪个主体、背包变化和保存重登，不用战利品转移次数代替入包数。

## 东医院补给（可选）

在上述隔离环境里，**仅对独立服进程**同时设置 CGMSV_RE_PLAYTEST_EVENTS=1、CGMSV_RE_PLAYTEST_HOSPITAL=1。事件首行须为本进程的 ready，且 hospital 为 true。这两个开关应在启动隔离服之前设置。第二个开关把这个测试服的 Windowhealer 确认限制为指定地点的短期审批，不可在常用服启用。默认战斗档和东门档都无医院权限。

先到法兰城东门内侧（建议 277,88），正常登录一个需要恢复的测试角色。在包内 tools 目录执行。替换管道名、目录、角色和端口。两次运行分别生成新档，每次只启动一个调用方。示例中的 50 是独立测试角色的整轮金币上限，不含任何自动充值或补发。

~~~powershell
$common = @('--pipe','pilot01','--prepare-playtest','D:\lab\temp\work\pilot01','--character','测试角色','--game-port','25887','--database-port','33487','--route','hospital')
$check = node .\server.mjs @common --budget 0 | ConvertFrom-Json
if ($LASTEXITCODE -ne 0) { throw '准备失败' }
python -B -X utf8 .\hospital.py --bridge .\server.mjs --pipe pilot01 --profile $check.profile --quote-only
if ($LASTEXITCODE -ne 0) { throw '请先核实报价、窗口和角色状态' }
$trip = node .\server.mjs @common --budget 50 | ConvertFrom-Json
if ($LASTEXITCODE -ne 0) { throw '准备失败' }
python -B -X utf8 .\hospital.py --bridge .\server.mjs --pipe pilot01 --profile $trip.profile
if ($LASTEXITCODE -ne 0) { throw '行程未完成，先核对已有日志，不要重复确认' }
python -B -X utf8 .\report.py ($check.profile -replace '\.json$','.jsonl') .\零预算核账
if ($LASTEXITCODE -ne 0) { throw '零预算核账失败' }
python -B -X utf8 .\report.py ($trip.profile -replace '\.json$','.jsonl') .\本次核账
~~~

检查档需要至少一项正价的可恢复服务。它实际尝试超额确认，验证入口返回 BUDGET_EXCEEDED，然后取消和关窗。正常档先询问 MP（同时补部分 HP），再按缺口询问 HP 和随身宠物。预算不足取消该项，有缺口时不再出城。医院不治疗伤势。脚本沿医院西侧通道往返，恢复后会再经东门自然遇敌。遇到卡路、未知扣款、无法确认的窗口或身份变化就先停在现场核查。模型接入时只注册受限桥，不能同时跑路线脚本。

- hospital_talk 仅在 1112 (8,31) 对正北邻格 (8,30) 的唯一可交互对象提供。hospital.actions 提供询价、确认、取消、返回和关闭。只给出 action_id、option_id、expected_version 和 run_id，不由模型输入行号、金额或对象编号。
- hospital.quote 有价格、预计人物与宠物状态、是否在预算以内等信息。确认前检查资源与报价，写入消费预留，按服务器进程、报价序号、服务、价格和剩余预算签发短时的本地审批文件。服务端重新检查实际价格、角色和对象身份，执行后再核对返回值。消费预算按本次运行累计，不会跨运行继承。
- 未知回执不等于未扣款，禁止换号重发。若意外中断，保留日志和 playtest-hospital-approval.txt，先由操作员核实进程、角色余额、服务端事实和存档。运行档、日志和审批文件不向模型提供读写权限。
- 报告的 hospital.spent 为已核实支出，refused 为超预算拦截次数，treatments 为逐笔服务前后状态，pending 非空时仍有未决消费。治疗后的战斗会再次消耗资源，请分开查看治疗回执和最终状态。

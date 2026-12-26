# MCP 参数与回执

有 `navigate` 授权时，另见[大地图导航](navigation.md)。以下为基础操作。

每个工具都传 `run_id`。从本次工具列表中读取 `inputSchema.properties.run_id.enum[0]`，也可看工具描述。使用返回的 `structuredContent`。若宿主只展示文本，解析第一段 JSON。先检查 `isError` 和 `error.code`。不把不同来源的结果合并。

| 工具 | 除 run_id 以外的参数 | 主要用途 |
|---|---|---|
| `playtest_observe` | 可选布尔值 `frame` 和 `arcane_detail` | 同帧角色、地图、窗口、宠物、战场、可选动作、状态版本和下一动作号 |
| `playtest_options` | `expected_version`、`option_id`，战棋可再传 `target` | 预览单一选项。野外核对坐标和许可，战棋查合法目标、目标类型及可用的路径与范围 |
| `playtest_act` | 同上，加 `action_id` | 提交当前一项。地图移动和交谈省略 target。战棋提交必须带上预览返回的整数 target |
| `playtest_receipt` | `action_id` | 查询既有动作。仍在等待时会再读取客户端，不会重发 |
| `playtest_wait` | `timeout_ms` 为 50 到 2000 的整数 | 等待后得到新观察。每次有限等待，不替代战斗操作 |
| `playtest_summary` | 无 | 本轮权限、已提交和观察到的数量、待核动作、剩余次数、停止原因、暂停及期限 |

`expected_version` 填当前 `state_version`，两者为整数。其余三个编号为字符串。受限入口不接受窗口按钮、坐标参数、技能编号、实例、标签、账号、金额或额外说明。不要用 JSON-RPC 请求号充当动作号。一次调用只传表中允许的字段。

## 用回放练习走一格

下面用 `example` 代指实时取得的编号，示例坐标和编号只在观察相符时适用。

先调用 `playtest_observe`。

```json
{"run_id":"example"}
```

假如当前是 field、位置为法兰城 (277,88)，本轮允许向东一步，且 `field_actions` 中的 s2 对应 (278,88)，用 `playtest_options` 核对。

```json
{"run_id":"example","expected_version":1,"option_id":"s2"}
```

检查返回 `kind=step`、`permitted=true`、坐标符合目标，先前观察的 `can_act=true`，下一动作号仍为 a1，才调用 `playtest_act`。

```json
{"run_id":"example","expected_version":1,"option_id":"s2","action_id":"a1"}
```

用 `playtest_receipt` 查结果。

```json
{"run_id":"example","action_id":"a1"}
```

如尚未看到结果，可调用 `playtest_wait`。

```json
{"run_id":"example","timeout_ms":350}
```

核对当前地图和位置。最后用 `playtest_summary` 汇总。

```json
{"run_id":"example"}
```

交谈的参数形式相同，只能使用本次看到、已经获准的 `talk` 选项。战斗另看[目标预览示例](battle.md)。无目标动作也要先预览，只有返回允许的 `-1` 才能传 `-1`。

## 如何理解结果

| 状态或错误 | 处理 |
|---|---|
| `submitted` | 请求已交给客户端，当前效果仍待观察。不发后续动作 |
| `observed` | 看 `evidence`。坐标命中为 destination_visible，换图为 map_changed，出现战斗为 encounter_visible，目标对话为 dialogue_visible，行动轮转为 turn_changed，战后地图可见为 field_visible。每个证据只说明对应画面 |
| `rejected` | 本次明确未发出或校验被拒。核对原因和 summary，只有可继续时才重新观察 |
| `unknown`、`RESULT_TIMEOUT`、断连 | 立即停止，保留原动作号交接。没有回执也可能已经执行 |
| `STALE_VERSION`、`UNKNOWN_OPTION`、`INVALID_TARGET` | 放弃旧预览，按最新观察重新选择。不要遍历猜编号 |
| `WRONG_ACTION`、`ID_CONFLICT`、`UNKNOWN_ACTION` | 暂停并核对本轮账本、版本和动作号。相同编号不可改变用途 |
| `NOT_AUTHORIZED`、`ACTION_LIMIT`、`PAUSED`、`STOPPED` | 尊重权限、次数和操作员控制，停止提交 |
| `WRONG_INSTANCE`、`CONTROL_CHANGED`、`WRONG_ROLE_OR_OFFLINE`、`CLIENT_VERSION` | 身份或能力无法核实，交由操作员检查。不要换管道继续 |

同号同参只回读旧结果。即使调用超时也不要靠反复提交查询，先查原回执。若宿主连原运行编号都丢失了，等待操作员检查。

## 观察与回执补充

- 物品保留原始 count。按 quantity 统计占用槽的实际件数，旧版缺字段时仅对有物品的槽取 max(1, count)。槽 0 至 7 是装备，槽 8 起是背包。交任务先核对背包，装备栏持有不等于可交付。changes.items 为背包净变化，changes.equipment 单列装备变化，inventory_known 为假表示无法核算。
- next_page_visible 只说明看到下一页。dialogue_closed_locally 只说明原页在本机关闭，不能重复记奖。只查原 action_id，持续 submitted 时在授权期内等待证据，不能因模型一段结束就再次提交。无证据或接管时停止。
- 遇敌后放弃原路径，等待 battle_ending 和结算窗口结束。field_visible 仅代表回图，按实际落点重新观察并预览。经验、背包和提示分开记录，不以回图判胜或断言掉落来源。
- bridge_limit、bridge_retired 交操作员核对桥和账本。暂忙按 retry_after_ms 等待，只允许重试观察。断线有未决时保留原号，禁止补发。桥统计随请求变化，不是角色状态或可行动依据。

## 长期任务

初次只调用 observe。跨进程使用新的 run_id、同一 task_id。receipt 允许查询本任务的旧 action_id。动作数只记统计。手工接管、暂停、停止、撤销均须停止发送，恢复后重新观察。若 options 被 NOT_AUTHORIZED 拒绝，不能试探提交。示例见补给页。

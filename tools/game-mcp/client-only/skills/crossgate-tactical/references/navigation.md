# 大地图导航

首次调用仍用 `playtest_observe`。下列七项工具都传当前 `run_id`，仅限 `allow` 已含 `step`、`walk`、`navigate` 的长期测试。仅当另有 `cross_map` 时跨地图。只能用工具返回的索引，不直接读地图文件、任务脚本或操作系统。

| 工具 | 除 run_id 外的参数 | 用法 |
|---|---|---|
| `playtest_map_list` | 可选 floor、kind、offset、limit | 默认本图，kind 取 npc、entrance 或 map。每页默认 20，最多 50，继续用 next_offset |
| `playtest_map_search` | query，可选 global 及列表参数 | 默认本图模糊匹配。global=true 全服搜索，与 floor 二选一。同名时核对楼层、名称和坐标，不盲选第一条 |
| `playtest_map_route` | point_id 或 floor、x、y，可选 auto_resume | 仅坐标时默认本图。仅传 floor 时到达该图就停。核对 from、target、first_segment.path、landing、hops 和各入口。steps 仅为首段步数 |
| `playtest_map_navigate` | plan_id、expected_version | 照抄预览，在 30 秒内开始，记录 navigation_id。状态过期须重新观察和预览 |
| `playtest_map_progress` | 可选 navigation_id | 间隔约 1 至 2 秒查询。桥自行续段，不把轮询当作移动指令 |
| `playtest_map_resume` | navigation_id | 只在 paused 且已回稳定野外时用。人工暂停和撤销不能用它解除 |
| `playtest_map_cancel` | navigation_id | 停止后续各段，正在执行的一步可能走完。再观察实际坐标及原 action_id 的回执 |

例如找医院，先搜索 `{"query":"医院","kind":"entrance"}`。选择入口本身只到门口。要进门，请核验入口的 `to.floor` 后按该楼层预览，或直接搜索目标楼层的护士并用她的 `point_id` 规划。标注写的 NPC 可能不在场。核对 `npc_visible`、`map.visible_npcs` 和合法 `talk` 选项后再交谈。不可将静态标注当任务结论。

- `moving`、`planning`、`transition` 或 `settling` 时等待。地图缓存只用于提出远端方向，每段不超过 32 步。不要再发走格或另起路线。
- `battle` 时按[战斗说明](battle.md)处理。导航不代打。没有战斗授权或生存有风险时交人工。默认战后按真实位置重新规划，`auto_resume=false` 时等 `paused / AFTER_BATTLE` 再主动恢复。结算和地图名提示未消失时不走路。
- `arrived` 时核对 current。NPC 和入口只承诺相邻，普通坐标精确到格。入口的 `automatic=false` 表示只能定位，不能作为自动换图边。只走固定传送，收费、任务条件、动态迷宫与 NPC 传送交上层判断。
- `failed`、`cancelled`、`UNRESOLVED` 或未知窗口时先停。记录 reason、当前位置、最后 action_id、last_evidence。地图不符、重复路段或无安全路径不可盲重试。桥重启后原导航不会自行恢复，先查旧账本和当前位置。

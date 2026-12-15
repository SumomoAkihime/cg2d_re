# 二维空间演出目录（schema 3）

编码：UTF-8。新播放器优先读 catalog-spatial-v3.json，缺失时回退 catalog.json；原 catalog.json 字节不变，旧运行程序不会读取新 schema。schema 1/2 仍可读取；旧字段缺省保持原行为。此目录只描述客户端演出，不能产生或改写费用、命中、目标、HP 或 AT。

## 公共语义

`Track.anchor` 可为 target、projectile、caster、location、area、screen；`scope` 为 target（逐真实接触受体）、action（每行动一次）、area（每个真实作用区域一次）。一次轨迹由世界接点负责去重。弹体只能逐受体。区域/地点锚点锁定在本行动的实际位置，`follow` 表示是否追随仍有效的单位。`grounded` 使用脚底位置，不能同时再加单位身体中心偏移。旧目录及保留轨迹缺省为 true，因为其 from/to 已包含原身体高度；明确的新身体环/局部命中才使用 false，避免旧演出被重复抬高。

`layer` 为 ground、behind、front、screen。世界层把 behind/front 与角色共用深度排序，通过 DrawTrack 的最后一个 layer 参数提交，不能只靠提高全局图层模拟前后遮挡。`fit_area` 只允许 area/location，由世界接点按本行动实际作用区计算共同的有界缩放倍率。`Recipe.presentation` 为 target、projectile、area、global，供镜头模板选择；真实目标和作用范围仍来自服务端行动。

## 图帧和稳定原点

每个 sprite 的 rect 为原 PNG 内 left/top/right/bottom。可选 canvas 是未裁透明边时的画布大小，trim 是裁图在该画布的位置，pivot 是该画布内的统一锚点；缺省为裁图大小、零偏移、中心锚点。最大画布 2048，裁图必须位于画布之内。

轨迹可带 frames（最多 128 项），每项引用 sprite 和正整数 duration。各帧 canvas/pivot 必须一致，总时长必须严格等于 track.duration（20～4000ms）。裁边变化通过 trim 保持脚底/接触点稳定。实际帧序列未核准时不填 frames，不把几张不连续图片冒充原作动画。

共同 scale 之外可带 scale_x/scale_y 起止乘数。height_curve 为 2～8 个归一化 at/height 关键点，at 从 0 严格递增到 1；高度只改变视觉 Y，不改变棋盘格。TrackOffset 是镜头和绘制共同的位移/高度采样接口，避免二者各算一套弹道。旋转、翻转、trim/pivot 均在 DrawTrack 内处理，轴向分片采用共同边界取整避免裂缝。

## 时间与混合

at 仍相对已有接触 impact，范围 -2000～2000ms；世界层统一绑定到本行动时间线。聚焦停留由外层延迟动作时钟，不能再给每个轨迹重复加聚焦时间。音效列表、原文件和 cue 时点保持原来源。

alpha、additive、multiply 保持既有原材质合同。ONE+ONE 淡出同时调制 RGB；不将黑底一律转成透明，也不新增未经核准的预乘转换。缺失或无效目录整体沿既有基础演出回退并记录原因，不能卡住战斗。

## 本次迁移边界

全 82 项按已核技能映射确定镜头类别。进攻圆/全场主体在区域播放一次，保留同法术原轨迹派生的小型逐受体命中。辅助/回复保持逐受益者，直线仍保留原接触编排，未猜原束方向。

石之锤使用同一原贴图中已观察的完整岩石裁片，新增脚底锚点和落到原 impact 的高度曲线；它仍属于二维适配，不是三维模型预渲染。风之轮原环裁片上下分层并共享画布/原点。水之矢保留原弹体和命中轨迹，供镜头连续跟随。所有原 PNG/WAV 字节保持。

生成工具：`tools/prepare_sora_spatial_catalog.py`，要求独立的 schema 2 源目录和已核 spell-implementation-map。来源、前后 SHA、逐项迁移及静态核验在 `crossgate_rework/temp/work/tactical-presentation-20261209/effects/`。原模型/序列帧未完成通用烘焙；已知缺引用继续保留。当前只有源码和离线校核，未编译、未运行客户端、未声明实机观感通过。

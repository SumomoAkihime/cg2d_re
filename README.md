# cg2d 完整复刻

## 版权与使用范围

本项目为 `cg.exe` 客户端行为的重实现，用于研究与学习，不用做任何商业行为。
原客户端程序、图像、音频和游戏文本的著作权，以及相关商标权，均归各自权利人所有。


## 项目目录

- `src/`：按已取证的真实边界实现代码。
- `include/`：对应实现所需头文件。
- `doc/`：实际取得的基线、盘点与验证证据，由取证任务按需创建。
- `plan/`：独立执行计划与唯一执行进度。
- `tests/`：保留此前的资源名验证脚本；当前按用户要求暂停新增及执行测试用例。

## 当前代码目录

- `src/resource/`、`include/cg/resource/`：资源名／路径、图形文件与动画资源。
- `src/render/`、`include/cg/render/`：绘图、调色板、字体、队列和渲染后端。
- `src/input/`、`include/cg/input/`：输入正文、光标与按键分派；平台事件仍在platform。
- `src/audio/`、`include/cg/audio/`：音频业务与既有固定WAV资源；SDL后端仍在platform。
- `src/scene/login/`、`include/cg/scene/login/`：登录场景、登录／角色请求及保存状态。
- `src/scene/character_select/`、`include/cg/scene/character_select/`：选人、创建／删除交互及进度场景。
- `src/world/`、`include/cg/world/`：世界状态、地图、邮件、公会资料与黑名单；公会文件为GuildState。
- `src/Yobi/`、`include/cg/Yobi/`：Yobi动作及各动画／功能分组，统一使用 `cg::yobi`。
- `include/cg/core/`：跨模块的共用基础接口。
- `src/platform/RuntimeInitialization.cpp`：集中保留跨模块的原静态初始化、RNG和析构顺序。
- `platform/`、`ui/`、`network/`、`text/`保留既有职责；实现私有头紧邻所属源码。


## 其他

- 函数要写业务注释、包括不限于原有的函数来源、参数、返回值等。但业务变更需要及时更新

## 战棋分支

`feature/tactical-battle` 使用原生客户端承接战棋。启动参数 `IP:0:127.0.0.1:25709` 将第一个选服项指向项目测试服，并启用该测试端点的握手和战棋扩展。其它端点沿原连接入口。

从映射好的客户端工作目录启动 `cg2d_re.exe`。工作目录的 `cgmsv.yml` 提供图档配置，`bin` 等资源目录可使用目录映射。地图缓存、用户数据和日志写入该工作目录。

从法兰城 `(93,109)` 的战棋教官进入。服务端决定站位、行动、CP 和咏唱，客户端呈现 17×17 棋盘、人物及宠物指令、AT 列表和技能预览。非聊天状态可用 `WASD` 或方向键移动镜头。

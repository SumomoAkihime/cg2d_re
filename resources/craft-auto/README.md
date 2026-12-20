# 自动制作按钮

部署时请自行把下列三张 PNG 导入发行客户端使用的图档 BIN（例如 v999），并同步生成对应的 GraphicInfo 索引。表中图号为索引中的 `MapNo`，顺序号和文件偏移由打包工具按目标图档分配。保留原图的透明像素及 52×17 画布，三张图的坐标偏移均为 `X=-24, Y=-9`。

| 按钮状态 | MapNo | PNG |
| --- | ---: | --- |
| 普通 | 60077 | [60077-normal.png](60077-normal.png) |
| 自动制作中（按下） | 60078 | [60078-pressed.png](60078-pressed.png) |
| 鼠标悬停 | 60079 | [60079-hover.png](60079-hover.png) |

客户端检查三个图号是否均可加载。若发行包已经占用这些图号，请在打包前协调分配，并同步更新 `WindowCraft.cpp` 中的三个图号常量。

## 引擎授权

登录时向玩家发送 `craftAuto 1` 显示按钮，发送 `craftAuto 0` 可关闭授权。重新连接后需要重新授权。使用 CGMSV Lua 时，可将[示例模块](../../scripts/craft_auto_server.lua)放入引擎的 `lua/Modules/`，再在 `ModuleConfig.lua` 中加载。

```lua
loadModule('craft_auto_server')
```

示例模块默认向普通玩家授权。打开生产技能并选好配方后，点「自动」开始连续制作，再点一次可取消。魔力或材料不足时，按钮自动弹起。

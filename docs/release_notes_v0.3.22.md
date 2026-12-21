# PAL4Mods 0.3.22

本版更新 MOD 宿主和作者接口，不预装舞台 MOD 或其他 MOD。

- 新增骨骼姿势和蒙皮网格回调。原生 MOD 可在游戏计算骨骼矩阵或绘制蒙皮网格时提供当次姿势和顶点，宿主不负责动作、资源或物理求解。
- 新增 CS 到原生 MOD 的私有布尔查询。脚本可用 `giGetVisibleObject("P4M:作者.MOD:查询")` 获取状态，不占用原版存档变量，普通对象查询保持原样。
- 新接口只在已支持的 RW 1.1 且存在订阅者时接入。原有 MOD SDK ABI 不变。

## 安装与升级

- 已有兼容宿主：退出游戏，在游戏目录的管理器中检查宿主更新。更新不改变已安装 MOD 的版本和设置，也不会补建首次安装备份或卸载器。
- 首次安装或完整迁移：只下载并运行 `PAL4Mods_Setup_v0.3.22.exe`。选择正版游戏的安装目录。标准 CPK 校验有异常时，请先从原购买平台修复，再重新检查。安装器不修改游戏 CPK；卸载器还原安装前备份，并保留存档及后装 MOD。
- `PAL4Plus_Host_v0.3.22_win32.zip` 和 `update.json` 用于现有宿主自动更新，首次安装不必下载。

[安装与卸载](https://gitee.com/betesla/pal4_inject/blob/v0.3.22/docs/mod_host.md) · [作者 SDK 接口](https://gitee.com/betesla/pal4_inject/blob/v0.3.22/docs/mod_author_guide.md)

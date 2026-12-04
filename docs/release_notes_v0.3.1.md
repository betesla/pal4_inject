# PAL4Plus v0.3.1

v0.3.1 将 PAL4Plus 组织为独立管理器、MOD 宿主和作者 SDK。支持玩家已有的 32 位 RW 1.1 `PAL4.exe`，文件 SHA-256 为 `9b7f7824b47cb6a06893a544323bb4f9692a79321a052aeabb341ce4035f88c3`。

## 安装包

- `PAL4Plus_Host_v0.3.1_win32.zip` 提供独立管理器、D3D9 代理、宿主运行时和诊断工具。
- `PAL4Plus_Recommended_MODs_v0.3.1.zip` 提供 10 个签名单项 MOD，可整体导入，也可单独安装、配置、更新和回滚。
- `PAL4Plus_MOD_SDK_v0.3.1.zip` 提供 C ABI、模板、面板示例、签名工具、函数索引和 `pal4-mod-author` Skill。
- `PAL4Plus-Reference-Source.zip` 提供遵循原许可的离线参考源码。

把宿主包解压到独立目录，打开 `PAL4Plus.exe`，在「MODs」选择玩家现有的 RW 1.1 程序并安装 D3D9 宿主。可在同一页面导入推荐套装，之后直接启动游戏。游戏中按 F8 打开 MOD 配置。

从 v0.2.8 升级时，请先手动安装一次新版宿主。安装后可从新版管理器检查宿主更新。导入推荐套装时会读取原有 MOD 设置。

推荐套装包含宽屏与 HUD、无边框窗口、画面设置、SDL 手柄、对白音量、相机俯仰保护、gamepatch、CS 文本脚本、SteamVR 和四人出战。四人出战作者为一行琉璃，其他首批增强由北风7P 制作。SteamVR 是 RW 1.1 游戏的 VR MOD。[一行琉璃主页](https://space.bilibili.com/524991397) · [北风7P 主页](https://space.bilibili.com/109801988)

完整 CS 剧情脚本、四人战斗画面和按键路由，以及 SteamVR 头显与其他 MOD 的组合需要在相应场景和设备上验收。

[安装说明](https://github.com/betesla/pal4_inject/blob/v0.3.1/docs/mod_host.md) · [作者指南](https://github.com/betesla/pal4_inject/blob/v0.3.1/docs/mod_author_guide.md) · [官方 MOD 目录](https://gitee.com/betesla/pal4_inject/tree/mod-catalog)

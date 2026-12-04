# PAL4Plus v0.3.2

新版管理器入口为 `PAL4Mods.exe`。支持 32 位 RW 1.1 `PAL4.exe`，文件 SHA-256 为 `9b7f7824b47cb6a06893a544323bb4f9692a79321a052aeabb341ce4035f88c3`。

## 管理器

- 更新为深灰界面。启动器和各 MOD 有新版时，版本号旁显示更新箭头。悬停可查看目标版本，点击可打开宿主更新窗口或下载安装单项 MOD。单项 MOD 更新在下次启动游戏时生效。
- 「已安装」通过同一张表显示各 MOD 的版本、设置和加载优先级。悬停名称可查看说明和上次启动状态，右键可回滚或编辑更新源。ZIP 导入和网络安装集中在「其他来源」。关闭「启用 MOD」总开关会保留各项勾选，下次启动停用全部 MOD。游戏中按 F8 打开 MOD 设置。
- 「游戏」页可设置普通窗口、无边框窗口或独占全屏，并可为无边框选择显示器。退出游戏后，可将多余顶层项目收纳到 `mods/rootelse`，再用「恢复目录」放回原位。原版 `config.cfg` 和 `pal4.set` 保留在游戏根目录。管理器会备份并转换旧版生成的非原版格式 `config.cfg`，保留显示设置。
- 「MOD 开发」提供作者 Skill、SDK 和离线参考源码，「复制给 AI」可一次复制三个开发地址。支持区可通过头像打开北风7P 的 B 站主页，或通过链接和二维码加入 QQ 群「仙剑4研究所」。`mods/cli.exe` 支持 MOD 安装、配置、更新和卸载。 [命令行手册](https://github.com/betesla/pal4_inject/blob/v0.3.2/docs/mod_cli.md)

## 官方 MOD

七个官方 MOD 继续使用各自签名的 `1.2.0` 包，包括宽屏与 HUD、画面设置、SDL 手柄、对白音量、CS 文本脚本、SteamVR 和四人出战。镜头俯仰扩展和防翻转保护由 SDL 手柄 MOD 提供，探索中使用右摇杆生效。四人出战由一行琉璃制作，其他首批增强由北风7P 制作。 [官方 MOD 目录](https://gitee.com/betesla/pal4_inject/tree/mod-catalog) · [一行琉璃主页](https://space.bilibili.com/524991397) · [北风7P 主页](https://space.bilibili.com/109801988)

松散资源可做成独立内容 MOD。把资源按原游戏目录结构放进包模板的 `files/gamedata/`，打包后从「其他来源 → 本地导入」安装。发生覆盖时，管理器的「资源覆盖」显示实际提供该文件的 MOD。 [作者指南](https://github.com/betesla/pal4_inject/blob/v0.3.2/docs/mod_author_guide.md)

CS 文本脚本预览包包含 37 个剧情和系统脚本。此前在 RW 1.1 新游戏开场的运行日志中确认读取了 `script.cs`、`Q01.cs` 和 `Music.cs`。停用并重启后恢复 CSB。完整 CS 剧情、四人出战的各战斗场景及按键行为、SteamVR 头显与其他 MOD 的组合仍需在对应场景和设备上验证。 [脚本来源](https://github.com/betesla/pal4_descripts/tree/cbfd97d37eb768715091ccf0abd761cc4422f4bc)

## 下载与安装

| 文件 | 用途 |
| --- | --- |
| `PAL4Plus_Host_v0.3.2_win32.zip` | 管理器、D3D9 宿主和七个官方 MOD。新安装默认启用宽屏与 HUD、SDL 手柄。 |
| `PAL4Plus_Pure_Host_v0.3.2_win32.zip` | 纯宿主，按需安装单项 MOD。 |
| `PAL4Plus_MOD_SDK_v0.3.2.zip` | C ABI、模板、面板示例、签名工具、函数索引和作者 Skill。 |
| `PAL4Plus-Reference-Source.zip` | 保留原许可的离线参考源码。 |

解压所选宿主包并打开 `PAL4Mods.exe`，选中现有的 RW 1.1 游戏程序。启用 MOD 时会自动部署 D3D9 宿主。已有第三方 `d3d9.dll` 时，管理器会保留文件并提示冲突。使用旧名称 `PAL4Plus.exe` 的用户应将快捷方式改为指向 `PAL4Mods.exe`。 [安装与迁移说明](https://github.com/betesla/pal4_inject/blob/v0.3.2/docs/mod_host.md)

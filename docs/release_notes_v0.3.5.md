# PAL4Mods 0.3.5 · 宿主与 MOD 独立发布

- 宿主仓库只构建和发布宿主、管理器与作者 SDK。六个官方 MOD 的源码、测试、构建与签名打包改由[独立 MOD 仓库](https://gitee.com/betesla/pal4plus-mods/tree/host-v2)维护，单独修 MOD 不需要重发宿主。
- 标准安装包收录原样签名的**宽屏与 HUD 1.3.3**，其余五个官方 MOD 维持 **1.3.0**。仍仅默认启用宽屏与 HUD、SDL 手柄。宽屏 1.3.3 修正战斗飘字残余的横向偏移，保留 ShiZi-OuO 提交的投影换算和 1.3.1 的切页布局修复。已使用 0.3.4 且只想更新宽屏的玩家，可以从「MOD 管理 → 已安装」单独更新。
- 第三方「四人出战」由 ShiZi-OuO 自行维护，通过[官方目录](https://gitee.com/betesla/pal4_inject/raw/mod-catalog/catalog-v2.json)安装，不属于预装 MOD；旧版内置四人出战不恢复分发。

**游戏验证**：在 RW 1.1「醉花荫」以 1920×1080 对比实战。宽屏 1.3.3 的伤害飘字回到实际被击角色上方。与第三方「四人出战」2.0.1 同开时检查了四张状态卡、行动条头像和第四人行动。此结论限本次测试存档及 MOD 组合。

**首次安装**选 `PAL4Plus_Standard_Host_v0.3.5_win32.zip`；想自行选择 MOD，选 `PAL4Plus_Pure_Host_v0.3.5_win32.zip`。两包均包含经过指纹验证的 RW 1.1 `PAL4.exe`，不包含游戏数据。请解压到独立目录，再用管理器选择已有原版资源的游戏目录。

**已安装玩家**可以从管理器检查宿主更新。专用更新包 `PAL4Plus_Host_v0.3.5_win32.zip` 不替换游戏 EXE；原有设置与已装 MOD 由管理器保留。

**MOD 作者**可下载 `PAL4Plus_MOD_SDK_v0.3.5.zip` 和 `PAL4Plus-Reference-Source.zip`，也可在「MOD 开发」点击「复制给 AI」取得同版下载地址。公开接口与构建示例见[作者指南](mod_author_guide.md)。

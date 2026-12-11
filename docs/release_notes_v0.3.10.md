# PAL4Mods 0.3.10

- **宿主和游戏程序分开下载。** 本版只发布一个宿主 ZIP：`PAL4Plus_Host_v0.3.10_win32.zip`，不包含 `PAL4.exe`、游戏资源或预装 MOD。宽屏、手柄等可从「MOD 管理 → 官方目录」按需安装。
- **只补装缺失的原版程序。** 解压并启动 `PAL4Mods.exe` 后，在「MOD 管理 → 选择游戏目录」选中含原版 `gamedata` 的实际游戏目录。缺少 `PAL4.exe` 时，管理器才会从 [Gitee 的 RW 1.1 独立发行](https://gitee.com/betesla/pal4_originalexe/releases/tag/rw-1.1)下载，经 SHA-256 校验后补入。已有游戏 EXE 不会被替换；指纹不匹配时会提示并保留原文件。

## 更新

0.3.8 和 0.3.9 用户可在管理器内检查并安装本版，无需手动迁移。首次安装和自动更新使用同一个 ZIP；`update.json` 是自动更新清单，不用手动下载。升级只更新宿主文件，保留游戏 EXE、已安装 MOD、设置和存档。

0.3.10 新增了对未来宿主辅助文件的管理能力，只允许在 `mods/host-assets/` 下更新这类文件，不操作用户的 MOD 目录。本次仍用兼容旧版的 schema 2 清单，不附带这类额外文件。

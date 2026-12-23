# PAL4Mods 0.3.25

## 对白配音查表修复

- 随机路人 NPC 的对白不经过 `giTalk`，此前不会查询配音表。现在宿主在对白文本显示入口补查配音表，命中时播放对应语音；`giTalk` 自身路径不会重复播放。
- 只要已启用 MOD 提供 `gamedata/dialogue_voice/*.tsv` 配音表，宿主就会安装查表所需的钩子，不再依赖「对白音量」等其他 MOD 一并启用。
- 修复说话人名字的 GBK 编码恰好跨字符边界时（例如「王福海」）说话人切分错位、导致该角色台词查不到配音的问题。

## 旧版 VC++ 运行库防护

- 依赖动态 CRT 的原生 MOD 需要 x86 `msvcp140.dll` 不低于 14.40.33807.0（MSVC 14.40 起 `std::mutex` 使用新的静态布局）。系统运行库过旧时，宿主会在加载前跳过该 MOD，并在 `mods/mod_host.log` 记录 `mod_runtime_warning` / `mod_load_error`，提示安装最新 Microsoft Visual C++ 2015–2022 Redistributable (x86)，不再让游戏在第一次对白时崩溃。
- 启动日志新增 `host_runtime msvcp140=...`；崩溃报告附 `msvcp140_path` / `msvcp140_version`，便于排查运行库问题。
- 安装器新增「VC++ 运行库检查」：x86 `msvcp140.dll` 缺失或低于 14.40.33807.0 时给出提示，可在确认后从 Microsoft 官方下载 `vc_redist.x86.exe`（下载后校验 Microsoft 数字签名），也可选择本地文件，再以管理员权限运行；不会静默安装。
- 宿主、管理器和 `modhost.dll` 仍静态链接 CRT，未使用依赖动态 CRT 的原生 MOD 时无需额外安装运行库。SDK 示例工程默认改为静态 CRT。

## 安装与升级

- 已有兼容宿主：退出游戏，在游戏目录的管理器中检查宿主更新。更新不改变已安装 MOD 的版本和设置，也不会补建首次安装备份或卸载器。
- 首次安装或完整迁移：只下载并运行 `PAL4Mods_Setup_v0.3.25.exe`。选择正版游戏的安装目录。标准 CPK 校验有异常时，请先从原购买平台修复，再重新检查。安装器不修改游戏 CPK；卸载器还原安装前备份，并保留存档及后装 MOD。
- `PAL4Plus_Host_v0.3.25_win32.zip` 和 `update.json` 用于现有宿主自动更新，首次安装不必下载。

[安装与卸载](https://gitee.com/betesla/pal4_inject/blob/v0.3.25/docs/mod_host.md) · [作者 SDK 接口](https://gitee.com/betesla/pal4_inject/blob/v0.3.25/docs/mod_author_guide.md)

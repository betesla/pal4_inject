# PAL4Mods 0.3.23

本版更新 MOD 宿主，为没有语音号的台词增加按文本查表的配音支持。不预装舞台 MOD 或其他 MOD。

- 部分对白的语音参数为空或不是单个数字，原版播放时没有声音。宿主现在会在 `giTalk` 回调中按台词文本查询已启用 MOD 提供的配音表，命中时替换语音号，由 Miles 音频覆盖层播放对应语音。
- 配音表由内容 MOD 提供，放在 `files/gamedata/dialogue_voice/` 下的 `.tsv` 文件；所有已启用 MOD 的表都会合并，新增配音包只需随包放入表和 mp3，不必改宿主。
- 查找结果逐句写入 `mods/dialogue_voice_lookup.log`（`hit` / `silent` / `miss` / `no_match` / `ambiguous`）。表中语音号 `0` 表示原文即静默；无法区分的重复文本保持静默并记录原因。
- 原本就是单个纯数字语音号的台词继续使用原版配音，不会被表覆盖。没有启用相关配音包，或使用旧宿主时，原有台词行为不变。

## 安装与升级

- 已有兼容宿主：退出游戏，在游戏目录的管理器中检查宿主更新。更新不改变已安装 MOD 的版本和设置，也不会补建首次安装备份或卸载器。
- 首次安装或完整迁移：只下载并运行 `PAL4Mods_Setup_v0.3.23.exe`。选择正版游戏的安装目录。标准 CPK 校验有异常时，请先从原购买平台修复，再重新检查。安装器不修改游戏 CPK；卸载器还原安装前备份，并保留存档及后装 MOD。
- `PAL4Plus_Host_v0.3.23_win32.zip` 和 `update.json` 用于现有宿主自动更新，首次安装不必下载。

[安装与卸载](https://gitee.com/betesla/pal4_inject/blob/v0.3.23/docs/mod_host.md) · [作者 SDK 接口](https://gitee.com/betesla/pal4_inject/blob/v0.3.23/docs/mod_author_guide.md)

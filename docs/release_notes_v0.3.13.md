# PAL4Mods 0.3.13

## 玩家更新

- **内容 MOD 现在可以覆盖配音。** 把与原游戏同名的 `.mp3` / `.wav` 放进内容包的 `gamedata/PALSound/`，启用 MOD 后即可生效；游戏目录里的原版配音不会被改写，停用 MOD 即恢复原版。
- 覆盖发生在宿主新增的 Miles 音频层，不修改游戏程序或 MOD 包内的路径规则。当前游戏的主线 BGM 使用虚拟文件名，因此本版实际支持的是按真实路径请求的配音/音效；虚拟名音乐仍按原版播放。
- 音频路径只在命中包内文件时替换，找不到或无法表示路径时继续使用游戏原文件。安装导入表钩子时增加了回读校验和失败回滚，避免只替换文件读取函数、不替换文件大小函数的不一致状态。
- 新安装下载 `PAL4Plus_Host_v0.3.13_win32.zip`。0.3.12 及兼容旧版可通过管理器检查宿主更新；更新不替换 `PAL4.exe`、游戏资源、存档或已安装 MOD。`update.json` 供启动器自动更新使用。

## MOD 作者

- 配音文件按游戏请求的相对路径放入 `files/gamedata/PALSound/`，例如 `files/gamedata/PALSound/40858.mp3`。路径规则与现有松散资源覆盖一致，扩展名仅接受 `.mp3` 和 `.wav`。
- 宿主不校验音频文件内容。损坏的音频只会让对应声音缺失，不会自动回退；发布前应在原版游戏中逐句试听。旧宿主没有这一层，包内 mp3 不会生效。
- 本次也补充了 [MOD 作者指南](https://gitee.com/betesla/pal4_inject/blob/v0.3.13/docs/mod_author_guide.md) 和作者 Skill 中的配音说明。

[功能合并记录](https://gitee.com/betesla/pal4_inject/pulls/2)

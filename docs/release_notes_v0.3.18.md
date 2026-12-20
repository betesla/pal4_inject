# PAL4Mods 0.3.18

## 玩家更新

- **高 DPI 方案换了：不再把画面缩小再放大。** 0.3.17 的「窗口缩放」把写入 `config.cfg` 的尺寸除以 Windows 缩放比例（150% 下选 2560 × 1600 写成 1707 × 1067），靠 Windows 再放大铺满。代价是实际渲染分辨率变低、画面发软，而且只对普通窗口有效。0.3.18 移除这个下拉和换算，改为给游戏程序设置 Windows 兼容标志「替代高 DPI 缩放行为：应用程序」（`HIGHDPIAWARE`），让 Windows 不再二次缩放游戏窗口。普通窗口、无边框窗口、独占全屏三种模式都直接写入所选物理分辨率，画面不再先压缩再放大。
- **默认开启，可以关。** 「画面选项 → 启用高 DPI，兼容 Windows 缩放（实验性）」默认勾选；旧配置没有这一项时也按开启处理。勾选时管理器会为 `PAL4.exe` 和同目录的 `PAL4-LAA.exe` 写入当前用户注册表 `HKCU\Software\Microsoft\Windows NT\CurrentVersion\AppCompatFlags\Layers` 的 `HIGHDPIAWARE` 值，并保留这两个程序已有的其他兼容标志。把游戏移到别的目录后，保存设置或下一次启动游戏时会给新路径补写。取消勾选则移除该标志，恢复 Windows 默认缩放行为——此时高缩放下普通窗口可能超出桌面，请把 Windows 缩放设为 100%，或选一个较低的分辨率。
- **从 0.3.17 升级时的配置迁移。** 预览版写在 `mods/display.ini` 的 `scale` / `config_scale` 不再生效。新版本会读旧的 `config_scale`，把你当初选的物理分辨率反算回来（例如 150% 下界面显示 1707 × 1067，会还原成 2560 × 1600），保存后只写 `dpi_aware`，不再写出 `scale` / `config_scale`。不需要手动改 `display.ini`。
- **CLI 行为一致。** `set-display` 保存设置和 `launch` 启动游戏时都会同步写入或移除兼容标志，与启动器里的勾选遵循同一套规则。
- **更新方式。** 新安装下载 `PAL4Plus_Host_v0.3.18_win32.zip`。0.3.17 及兼容旧版可通过管理器检查宿主更新；更新不替换 `PAL4.exe`、游戏资源、存档或已安装 MOD。改动的是启动器保存设置与启动时的行为，下一次启动游戏生效。若启动器提示游戏程序指纹与原版 RW 1.1 不符，先确认所选目录包含 `gamedata`；能正常启动的玩家无需处理。

## MOD 作者

- 这版只改宿主的显示配置与 Windows 兼容标志，不改公共 C ABI、MOD 包格式或更新机制，已安装的 MOD 不用重打。
- 若 MOD 读取 `config.cfg` 的窗口尺寸、按进程名做判断，或在高 DPI 下做坐标换算，请注意：现在写入的是所选的物理分辨率，不再按 Windows 缩放比例折减。依赖 `mods/display.ini` 中 `scale` / `config_scale` 的外部工具需要改读 `dpi_aware`；旧字段在新版本保存后不再写出。

[完整变更记录](https://gitee.com/betesla/pal4_inject/compare/v0.3.17...v0.3.18)

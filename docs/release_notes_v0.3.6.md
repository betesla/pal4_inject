# PAL4Mods 0.3.6

- **下载进度与大小。** 在线安装、更新会显示已下载量、总大小与百分比，并区分校验、解压和安装。目录显示下载 ZIP 的大小，已安装列表显示当前版本的文件总大小。下载中断或空间不足不会替换现有版本。
- **官方和第三方宽屏二选一。** 两者使用同一套宽屏接口。启用一个会停用其他宽屏提供者，重启游戏生效。标准包预装已签名的「宽屏与 HUD」1.3.4，其余五个官方 MOD 保持 1.3.0。
- **单文件替换 BIK。** 内容 MOD 可按原名把视频放在 `files/gamedata/video/`，无需重打整个 CPK。没有匹配的替换，或替换打不开时，游戏继续播放原版。

在 RW 1.1 原版的 1920×1080 窗口中验证了第三方宽屏布局与鼠标点击、切回官方宽屏、`PAL4A.bik` 单文件播放及坏文件回退。游戏 EXE 和原始 CPK 未修改。

**首次安装**可下载 `PAL4Plus_Standard_Host_v0.3.6_win32.zip`。想自行选择 MOD 时下载 `PAL4Plus_Pure_Host_v0.3.6_win32.zip`。两包均附带通过指纹校验的 RW 1.1 `PAL4.exe`，不含游戏资源；解压到独立目录后，在管理器选择已有原版资源的游戏目录。

**已安装玩家**可在管理器检查宿主更新。`PAL4Plus_Host_v0.3.6_win32.zip` 和 `update.json` 供自动更新使用，不替换原版游戏 EXE。

**MOD 作者**可下载 `PAL4Plus_MOD_SDK_v0.3.6.zip`，内含新版接口、第三方宽屏示例、打包工具和作者文档；`PAL4Plus-Reference-Source.zip` 提供可离线查阅的已审核参考源码。[GitHub 作者指南](https://github.com/betesla/pal4_inject/blob/v0.3.6/docs/mod_author_guide.md) · [Gitee 作者指南](https://gitee.com/betesla/pal4_inject/blob/v0.3.6/docs/mod_author_guide.md)

# 启动器自动更新

## 用户流程

启动器打开后立即显示界面，并在工作线程中查询 Gitee 和 GitHub 的最新正式 Release。只有版本高于当前版本、具有合法 `update.json` 且对应更新 ZIP 已存在时，版本号旁才会显示环形更新按钮。离线、服务超时和旧发布缺少清单不会弹窗。

点击更新按钮显示版本说明；点击“更新并重启”才开始下载。下载、校验或等待游戏退出期间可以取消。检测到本安装目录的 `PAL4.exe` / `launch.exe` 时会等待玩家保存并自行退出，不结束游戏进程。准备完成后保存当前启动器设置，退出启动器，由独立 helper 安装并重新打开启动器，不自动进入游戏。

稳定版使用 `vMAJOR.MINOR.PATCH` 数字比较，忽略草稿、预发布和非标准版本号。镜像不同步时优先选择具有合法清单的较新版本，不允许降级。两边清单声明同版本、同大小、同 SHA256 的更新包时，可在下载失败后切换发布源。

## 文件所有权与校验

- 纯宿主（schema 2）的必需文件为 `PAL4Mods.exe`、`d3d9.dll`、`mods/modhost.dll` 和 `mods/cli.exe`。已有同名 D3D9 代理时，通过所有权记录确认是否可以覆盖。
- 旧整合包（schema 1）的必需文件为 `PAL4.exe`、`PAL4Plus.exe`、`pal4_inject/runtime.dll`、`pal4_inject/cli.exe`。
- schema 1 额外托管文件：`pal4_inject/rtx_remix_compatibility.conf`。当前标准发布脚本不打包此可选文件。
- 随包更新第三方许可，纯宿主版本保存为 `mods/THIRD_PARTY_NOTICES.txt`。
- v0.2.8 起，托管文件还包括 `pal4_inject/openvr_api.dll`、`pal4_inject/OPENVR_LICENSE.txt` 和 `pal4_inject/vr_probe.exe`。
- 允许清理已停用的 `PAL4_inject.exe`。远程清单不能指定白名单以外的覆盖或删除路径。
- schema 3 可在 `files` 中声明 `mods/host-assets/` 下的新宿主文件。更新器校验路径、大小和哈希，可以新增或替换这些文件；不删除新版清单未列出的旧文件。存档、`config.cfg`、游戏 EXE 和 `mods/packages/` 仍不归宿主更新管理。旧 0.3.9 ZIP 的 `game_exe` 字段继续兼容：更新器只校验原版程序，不解压或覆盖。
- 对压缩包和每个解压文件验证长度与 SHA256。拒绝多余、重复、路径穿越、链接及超限文件。宿主更新压缩包上限 3072 MiB，解压内容总上限 6144 MiB。
- 下载前按压缩包大小检查暂存盘空间；解压前按清单的解压总量再查一次。任一步空间不足都不替换现有版本。
- 所有下载使用 HTTPS 和系统证书验证，禁止重定向到 HTTP。SHA256 用于内容完整性校验；本实现没有离线签名或 Authenticode 验签，信任官方 Release 账户及 HTTPS。

## MOD 在线安装与更新

从目录或作者链接安装、更新 MOD 时，对应 MOD 的安装按钮或更新按钮下方会显示下载百分比及已下载／总大小，下载完成后依次显示校验、解压、安装及最终结果。本地 ZIP 导入只在导入按钮下方显示校验、安装状态和结果。下载和解压分别检查暂存盘空间；中断或空间不足时保留现有版本，可重试。

官方目录和其他网络来源的「大小」显示待下载 ZIP 的字节数。目录条目可用可选 `size` 字段填写对应版本的 ZIP 大小；旧目录没有该字段时，管理器从实际下载用的发布清单后台读取版本和大小，读取不到大小显示「—」。已安装列表显示当前版本的 MOD 文件总大小，不含历史版本和设置。

MOD 压缩包上限 8768 MiB（媒体 8 GiB + 其余 512 MiB + 64 MiB 余量）。`*.cpk`、`gamedata/PALSound/*.mp3` / `*.wav` 和 `gamedata/video/*.bik` 共用 8 GiB 独立配额，其余内容仍限 512 MiB。不按 MOD 类型区分媒体配额。下载总超时按包体积放宽，连接中断后用 HTTP Range 从已下载位置续传；解压超时按展开总量放宽，解压前始终按展开总量检查暂存盘空间。

## 发布

用 `scripts/package-mod-host.ps1` 生成唯一宿主 ZIP 与 `host-update/update.json`，不包含 `PAL4.exe` 或任何 MOD，最后上传清单。默认生成 schema 2，0.3.8 和 0.3.9 可自动升到这个版本。首次安装缺少 `PAL4.exe` 时从 [Gitee 独立发行](https://gitee.com/betesla/pal4_originalexe/releases/tag/rw-1.1)下载并验哈希，自动更新不下载或替换它。

等用户先升级到支持扩展的版本，再在后续发包时传 `-HostAssetsDirectory <目录>`：目录内容保留相对路径，写入 ZIP 的 `mods/host-assets/`，清单切换到 schema 3。0.3.8 和已发布的 0.3.9 不认识新增托管路径；如果用户跳过兼容的过渡版本，需先手动安装支持扩展的版本。

### 旧整合包

正常使用 `scripts/release.ps1`。脚本要求 `dist/PAL4.exe` 存在并在刷新目录时保留它，再由 `scripts/update-package.ps1` 从明确列表一次性生成完整 ZIP 和清单。手动安装与自动更新使用同一个包含 `PAL4.exe` 的 ZIP。

每个 Release 上传两个附件：

1. `PAL4Plus_vX.Y.Z_win32.zip`：含 `PAL4.exe`、增强启动器、运行库、CLI 和第三方许可的统一安装包。
2. `update.json`：最后上传，包含 schema、平台、稳定渠道、版本、说明、ZIP 名称/大小/哈希、逐文件大小/哈希和删除清单。

本地验证且不发布：

```powershell
powershell -ExecutionPolicy Bypass -File scripts/release.ps1 -SkipGitHubRelease -SkipGiteeRelease
```

统一 ZIP 输出到仓库根目录，清单输出到 `<BuildDir>/update-release`。首次需要手动安装一个包含此功能的版本；旧版启动器无法凭空获得自动替换能力。之后的发布必须携带更新附件，并提升 `CMakeLists.txt` 中的版本号。仅修改构建号不触发更新。

v0.2.4 已改为统一包格式。此前双包版本的启动器需要手动覆盖一次。v0.2.6 的自动更新器使用旧版文件白名单，请手动解压 v0.2.8 完整包覆盖一次，以安装新增的 OpenVR 文件和新版更新器。

## 事务与恢复

准备目录为游戏目录内的 `.pal4plus-update/{GUID}`，与目标文件同盘。该目录保存下载包、解压文件、旧文件备份和 JSON 日志。helper 使用独占文件句柄锁住安装目录；只有原启动器退出且游戏不在运行时才替换文件。

先完成全部备份并持久化 journal / pending 指针，再以临时文件和 `MoveFileEx` 逐个替换，启动器最后替换。单文件替换是原子的，多文件事务依赖恢复日志。新版启动器完成设置读取和首帧界面构建后发送命名事件确认；helper 等待最多 90 秒。新版提前退出或未确认时，helper 仅结束自己启动的新版启动器并恢复旧文件。提交后清理失败不触发回滚，后续启动继续清理残余文件。

安装过程中意外退出或重启：下次打开启动器若发现未提交日志，会启动恢复 helper 并立即退出，由 helper 恢复备份再打开旧版。恢复重复执行仍有效。若目录不可写、文件被其他进程占用或备份受损，保留日志和备份并报告错误，不删除存档。若启动器本身已损坏而无法运行，需要手动解压完整安装包修复入口。

运行依赖：Windows WinHTTP / BCrypt、Windows PowerShell 及至少 .NET Framework 4.7.2 的 ZIP 支持。Win7 SP1 建议安装 WMF 5.1 和 .NET Framework 4.8。Win7 使用系统 WinHTTP 默认代理配置并要求 TLS 1.2；现代系统使用自动代理。管理器不修改系统代理或证书设置，也不会自动提升权限。

## 验证

`pal4_update_tests` 在随机临时目录执行，不使用真实游戏目录。覆盖版本比较、两类 Release JSON、清单白名单、哈希、中文/空格路径、实际发布脚本生成的 ZIP、恶意 ZIP、安装/回滚、锁定文件、新文件撤销、配置与存档保留、helper 启动确认、新版失败恢复、中断恢复、游戏占用，以及离线网络/镜像/重试策略。

```powershell
cmake -S . -B build -A Win32 -DPAL4_INJECT_ENABLE_DEV_PUBLISH=OFF
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

线上发布后另行验证实际客户端的发现、下载、解压与哈希校验；默认测试不创建或修改远程 Release。

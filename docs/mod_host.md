# PAL4Plus MOD 宿主

## 安装

1. 将 `PAL4Plus_Host_vX.Y.Z_win32.zip` 解压到独立目录，启动其中的 `PAL4Mods.exe`。宿主包不包含游戏数据；实际游戏目录须已有原版资源（`gamedata`）。
2. 在「MOD 管理」点击「选择游戏目录」，选择实际游戏目录。缺少 `PAL4.exe` 时管理器会从 [Gitee 独立发行](https://gitee.com/betesla/pal4_originalexe/releases/tag/rw-1.1)下载并校验 RW 1.1 程序后补入（旧宿主随附的原版文件也可离线使用）；已有同指纹的文件直接沿用，已有不同指纹则提示并保留，不会改写 `launch.exe`。新版宿主不预装任何 MOD；宽屏、手柄等都在「官方目录」联网安装。已有游戏配置、MOD 开关和设置会保留。
3. 用游戏原有入口启动，游戏内按 F8 打开 MOD 设置。开关、配置、排序和更新按 MOD 保存。「MOD 管理」顶部的「启用 MOD」控制下次启动是否加载 MOD。关闭总开关时，列表的勾选框会变灰并保留原状。

第三方 MOD 可从官方目录安装，或在「MOD 管理 → 其他来源」联网安装、导入已经下载的 ZIP。

启用 MOD 时管理器会自动部署 D3D9 宿主。游戏目录已有第三方 `d3d9.dll` 时，管理器会显示冲突并保留现有文件，本次启用操作不会生效。仅安装为停用状态的 MOD 时，宿主会在之后启用 MOD 时部署。

宿主运行库、诊断工具和日志放在游戏目录的 `mods` 下。已安装 MOD 及其设置放在 `mods/packages`。

官方目录同时展示原有条目和已登记作者自行发布的 MOD。入驻后作者可自行新增 MOD 和发布更新，官方不逐项审核；游戏内效果、兼容性和后续维护由作者负责。

新版管理器从 `mod-catalog` 分支读取 `catalog-v2.json`。在「MOD 管理 → 官方目录」即可浏览，也可用 `PAL4Mods.exe --mods-catalog` 直达。从目录安装会自动记录该 MOD 的更新源，已从旧官方目录安装的条目会使用对应的新官方更新源。0.3.10 仍从中央目录的平铺 `entries` 读取原有条目，不读取作者目录。 [Gitee 当前官方目录](https://gitee.com/betesla/pal4_inject/raw/mod-catalog/catalog-v2.json) · [单项 MOD 发布仓库](https://gitee.com/betesla/pal4plus-mods/tree/host-v2)

打开官方目录时先显示可用的本地缓存，再联网刷新。作者清单最多同时读取 4 份；已安装 MOD 的更新检查与可见行的大小查询共用 4 个请求位置，相同 ID、地址、公钥的请求只发一次。更新检查在后台进行，检查进度显示在按钮旁。

「官方目录」和「其他来源」按作者显示名分组，标题标明 MOD 数量。多位作者默认折叠，点击标题单独展开或收起，也可全部展开或折叠。刷新时保留各组的展开状态。折叠组不为显示大小而请求单项清单；已安装 MOD 仍正常检查更新。直接读取作者链接会展开对应的组。同名分组不表示共用签名，主页链接和验签仍按每个 MOD 独立处理。「已安装」保持原加载顺序，便于管理优先级和依赖。

说明栏只显示一行；鼠标悬停在说明文字上可查看全文。

SteamVR 和 CS 默认关闭。「CS 文本脚本」自带原版 RW 1.1 使用的 37 个文本脚本。勾选后，下次启动会切换到 CS 模式并从该 MOD 的 `gamedata/editData/script/` 读取。停用后重新启动会继续使用游戏原有脚本。 [CS 脚本来源](https://github.com/betesla/pal4_descripts/tree/cbfd97d37eb768715091ccf0abd761cc4422f4bc) · [北风7P 主页](https://space.bilibili.com/109801988)

旧版四人出战由一行琉璃制作，已移出官方目录；新版宿主也不再预装任何 MOD。升级时保留已安装的旧版 MOD。如需移除，退出游戏后在「MOD 管理 → 已安装」单独卸载。 [一行琉璃主页](https://space.bilibili.com/524991397)

ShiZi-OuO 维护的第三方「四人出战」仍可从当前官方目录选择安装，下载和更新由作者提供；不要与旧版同时启用。 [作者仓库](https://github.com/ShiZi-OuO/pal4-mods)

### Windows 7 SP1

从 0.3.8 起，管理器、CLI 和宿主使用兼容 Win7 的 SHA-256 接口，宿主二进制不再依赖单独安装 VC++/UCRT 运行库。已经在 Win7 遇到“找不到 BCryptHash 入口”的旧版不能从管理器内更新，请手动下载 0.3.8 安装包。

- 系统须安装提供安全 DLL 搜索选项的 Windows 更新（KB2533623 或后续包含该修复的更新）。
- 本地装包、解压和更新建议安装 Windows PowerShell 5.1（WMF 5.1）及 .NET Framework 4.8；ZIP 属性检查至少需要 .NET Framework 4.7.2。
- 从目录下载的原生 MOD 是独立 DLL，仍可能需要与其构建版本兼容的 x86 VC++/UCRT 运行库。这不是宿主自身的依赖。
- 在线下载依赖系统 WinHTTP、启用的 TLS 1.2 和受信任的服务器证书。离线可从其他设备下载发行包或 MOD ZIP 再导入。

## 管理器设置

打开侧栏的「使用说明」可查看首次安装、F8 游戏内设置、MOD 优先级和总开关等操作。也可用 `PAL4Mods.exe --usage` 直接打开。

「游戏」页可设置显示模式、分辨率和垂直同步。选择「显示模式 → 无边框窗口」后，可在「显示器」中选择游戏窗口铺满的屏幕。列表里的桌面分辨率读取 Windows 当前输出的实际像素。「分辨率」下拉框列出所选显示器支持的分辨率，也可以选「自定义…」输入宽高。设置在下次启动游戏时生效。

退出游戏后，在「游戏」页点击「清理目录」。游戏程序、运行库、资源、存档和已列出的游戏日志会保留在根目录，其余顶层项目会移入 `mods/rootelse`。归档中的同名项会自动加后缀。按钮变为「恢复目录」后，再点一次可将这次移动的项目放回原位。若根目录出现同名项，恢复会提示冲突并保留两份文件。

原版在根目录读取 `config.cfg`，并在原位置读写 `pal4.set`。清理时会保留这两项以及现有的 `config.cfg.bak`。

「MOD 管理 → 已安装」的表格显示每项 MOD 的版本。检查发现新版后，版本号旁会出现环形更新按钮，悬停可查看目标版本，点击即可下载安装。更新在下次启动游戏时生效。将鼠标停在 MOD 名称上可查看说明、运行状态和更新说明，右键名称可回滚或编辑更新源。点击带链接的作者名字即可打开作者主页。「操作」列提供卸载，以及 MOD 声明的设置、反馈和赞助入口。退出游戏后确认卸载会移除该 MOD 的安装版本并保留设置。用「优先级」列的上下箭头调整加载顺序；若 MOD 声明依赖，管理器会在启用和相关升级、回滚时校验依赖版本与加载约束，不会自动下载或启用依赖。停用或卸载仍被启用 MOD 依赖的项目会被阻止。配置面板使用各 MOD 随包声明的选项，也可在游戏内通过 F8 打开。

启动游戏时，管理器会把早期版本生成的显示配置转换为原版游戏可读的格式，保留原有分辨率和显示选项，并备份旧配置。

SDL 手柄支持热插拔，并包含镜头俯仰扩展与防翻转保护。探索时左摇杆移动，右摇杆可在扩展的俯仰范围内转镜头，接近垂直方向时会限制镜头以避免翻转。十字键打开人物、物品、装备和仙术页面。战斗时 X 攻击、Y 防御，左摇杆可选择行动轮，按住 LT 后用 X / A / B 切换左 / 中 / 右替补。已安装并开启旧版四人出战时，非战斗队列界面的 Y 用于切换出战人数。

命令行可直接安装、启停、设置、检查更新及卸载 MOD。 [命令行手册](mod_cli.md)

「MOD 开发」提供 AI 作者 Skill 和开发包入口。「复制给 AI」可一次复制版本固定的 Skill、SDK、参考源码和 Gitee 发行镜像地址。帮助与支持区域提供北风7P 的 B 站主页，以及「仙剑4研究所」QQ 群邀请链接和二维码。

## 本地打包

先完成 Win32 Release 构建和测试。宿主打包只需要构建产物，不需要 `PAL4.exe`、官方 MOD 包或参考源码。

```powershell
pwsh -NoProfile -File ./scripts/package-mod-host.ps1 -BuildDirectory ./build -Destination ./out
```

官方 MOD 独立发布在 [MOD 仓库](https://gitee.com/betesla/pal4plus-mods/tree/host-v2)。需要作者 SDK 时可单独打包：`python sdk/tools/package_release.py --sdk-only --destination ./out-sdk --reference-root H:/PAL4/pal4_rewrite`。宿主 Release 不另附 SDK ZIP。

### 维护官方 MOD 目录

宿主维护者只登记第三方作者的身份、HTTPS 目录直链、MOD ID 前缀及签名公钥。登记前确认申请人控制该目录和私钥，并核对前缀不与其他已登记作者重叠；不逐个录入作者的 MOD。作者发布流程、目录示例和申请入口见[作者指南](mod_author_guide.md#作者入驻与自助发布)。

`mod-catalog` 分支的 `catalog-v2.json` 保留 `schema: 1` 和原有 `entries`，另可列出 `authors`。每条作者登记包含 `id`、`name`、`catalog_url`、`prefixes`、`public_key`，可附 `homepage`。例如 `prefixes: ["example."]` 只允许 `example.` 命名空间。默认 `migrate_legacy` 为 `false`，遇到同 ID 时保留平铺条目。维护者设置 `authors[].migrate_legacy: true` 后，新版管理器只有成功读取并验证该作者目录（联网成功或可用的匹配缓存）时，才以作者目录接管同时匹配登记前缀和公钥的平铺条目：作者目录还列出的条目由作者版本替代，未列出的条目视为下架。下载或校验失败且无可用缓存时保留旧条目。无签名或公钥不同的平铺条目不会迁移；中央 `entries` 仍保留给 0.3.10。

作者目录本身使用 HTTPS，不要求签名；从中安装的内容和原生包均须使用登记的公钥验证单项更新清单和 ZIP。原有条目保持既有规则。 [当前官方目录](https://gitee.com/betesla/pal4_inject/raw/mod-catalog/catalog-v2.json) · [官方 MOD 发布分支](https://gitee.com/betesla/pal4plus-mods/tree/host-v2)

例如由[中央目录](https://gitee.com/betesla/pal4_inject/raw/mod-catalog/catalog-v2.json)登记北风7P 的作者目录地址、前缀、公钥及迁移设置；作者在[北风7P 的作者目录](https://gitee.com/betesla/pal4plus-mods/raw/host-v2/author-catalog.json)维护单项列表。每项建议同时填写 `version` 和 `size`（ZIP 的正整数总字节数），管理器可直接显示版本和大小，不必逐条请求更新清单查询大小。发布新版时同步更新这两个字段；安装时仍验证签名和下载内容。

北风7P 的 MOD 发新版时，先发布 ZIP 并核对下载大小和 SHA-256，更新 `host-v2` 的单项清单与签名，在 MOD 仓库运行 `python tools/author_catalog.py`、`python tools/author_catalog.py --check`，将作者目录和更新清单一起提交。无需修改中央目录。

| 产物 | 用途 |
| --- | --- |
| `PAL4Plus_Host_vX.Y.Z_win32.zip` | 唯一安装包，只含宿主管理器和工具，不含 `PAL4.exe`、MOD 或游戏资源 |
| `host-update/update.json` | 自动更新用的 JSON 清单，不是第二个 ZIP |

发布时上传一个宿主 ZIP 和对应的更新清单。管理器使用同一个 ZIP 更新宿主，不覆盖用户现有的游戏 EXE。宿主基础包仍兼容 0.3.8 和 0.3.9 的自动更新。分发 MOD 时，由作者发布单项包与签名更新清单。

## 运行与兼容

本版本支持 `pal4_rw_11` 游戏程序。32 位 RW 1.1 `PAL4.exe` 不随宿主发行，缺失时从 Gitee 下载；玩家原有同一文件可直接使用。完整文件 SHA-256 为 `9b7f7824b47cb6a06893a544323bb4f9692a79321a052aeabb341ce4035f88c3`。管理器按完整指纹识别，启用 MOD 后可直接启动该游戏程序。

SteamVR 是该 RW 1.1 游戏版本的 VR 功能 MOD。完整 CS 剧情脚本和 SteamVR 头显与多 MOD 渲染组合需在对应场景和设备中验证。

`<游戏目录>/mods/mod_host.log` 记录宿主就绪、MOD 启用及原生 DLL 注册情况。`mod_enabled` 表示选中官方配置，`mod_loaded` 表示原生 DLL 已成功注册。

每个资源补丁作为独立内容 MOD 安装，游戏资源目录树保存在 `mods/packages/<MOD ID>/versions/<版本>/gamedata/`。同一路径由多个已启用 MOD 提供时，采用管理器列表里排序靠前的版本。资源读取日志位于 `mods/loose_file_load.log`。

在「已安装」勾选任一宽屏 MOD，会切换到该提供者并停用其他宽屏 MOD；官方宽屏和第三方宽屏使用同一规则。重启游戏生效。只停用当前宽屏时不会自动选中另一个。

视频内容包可只包含 `gamedata/video/<原名>.bik`。启用后仅替换该视频，禁用或替换打不开时使用原版，无需修改 `VideoA.cpk` 或 `videob.cpk`。

用 `p4mod.py init content` 创建内容包模板。按游戏原有相对路径把资源放进模板的 `files/gamedata/`，填写 `mod.json` 后运行 `p4mod.py pack`。在「MOD 管理 → 其他来源 → 本地导入」导入 ZIP 并启用该 MOD。 [作者指南](mod_author_guide.md)

## 当前接口

- SDK v1 提供帧、键盘、配置和渲染回调。宿主统一注册引擎入口并分发回调。独占标识和原程序修改区间由签名清单声明，管理器会阻止同一游戏版本中的重叠声明。资源覆盖按玩家设置的优先级选择。
- 每个 MOD 使用自己的配置和版本目录。当前游戏会话使用启动时选定的版本，更新或回滚在下一次启动使用。运行中的 F8 面板可立即应用声明为实时的字段。
- 官方 MOD 各自带有签名 DLL。宿主提供引擎入口、共享状态和配置，宽屏规则、SDL 采集和 OpenVR 会话分别由各自的 DLL 提供。已有功能接口下的 MOD 变更，可以单独编译、签名和升级。

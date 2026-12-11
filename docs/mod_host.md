# PAL4Plus 0.3.8 MOD 宿主

## 安装

1. 将 `PAL4Plus_Standard_Host_v0.3.8_win32.zip` 解压到独立目录，启动其中的 `PAL4Mods.exe`。宿主包不包含游戏数据；实际游戏目录须已有原版资源（`gamedata`）。
2. 在「MOD 管理」点击「选择游戏目录」，选择实际游戏目录。缺少 `PAL4.exe` 时管理器会从宿主包补入经过指纹验证的 RW 1.1 程序；已有同指纹的文件直接沿用，已有不同指纹则提示并保留，不会改写 `launch.exe`。首次识别到受支持的游戏时，管理器自动准备随包附带的官方 MOD，默认启用宽屏与 HUD、SDL 手柄，其余 MOD 可按需启用。已有游戏配置、MOD 开关和设置会保留。
3. 用游戏原有入口启动，游戏内按 F8 打开 MOD 设置。开关、配置、排序和更新按 MOD 保存。「MOD 管理」顶部的「启用 MOD」控制下次启动是否加载 MOD。关闭总开关时，列表的勾选框会变灰并保留原状。

使用 `PAL4Plus_Pure_Host_v0.3.8_win32.zip` 可获得独立的纯宿主包。其他作者的单项 MOD 可以在「MOD 管理 → 其他来源」中使用「本地导入」或「网络安装」，也可从官方目录安装。

启用 MOD 时管理器会自动部署 D3D9 宿主。游戏目录已有第三方 `d3d9.dll` 时，管理器会显示冲突并保留现有文件，本次启用操作不会生效。仅安装为停用状态的 MOD 时，宿主会在之后启用 MOD 时部署。

宿主运行库、诊断工具和日志放在游戏目录的 `mods` 下。已安装 MOD 及其设置放在 `mods/packages`。

新版管理器从 `mod-catalog` 分支读取 `catalog-v2.json`。在「MOD 管理 → 官方目录」即可浏览，也可用 `PAL4Mods.exe --mods-catalog` 直达。从目录安装会自动记录该 MOD 的更新源，已从旧官方目录安装的条目会使用对应的新官方更新源。旧宿主仍可读取原目录。 [Gitee 当前官方目录](https://gitee.com/betesla/pal4_inject/raw/mod-catalog/catalog-v2.json) · [单项 MOD 发布仓库](https://gitee.com/betesla/pal4plus-mods/tree/host-v2)

「官方目录」和「其他来源」的说明栏只显示一行；鼠标悬停在说明文字上可查看全文。

SteamVR 和 CS 默认关闭。「CS 文本脚本」自带原版 RW 1.1 使用的 37 个文本脚本。勾选后，下次启动会切换到 CS 模式并从该 MOD 的 `gamedata/editData/script/` 读取。停用后重新启动会继续使用游戏原有脚本。 [CS 脚本来源](https://github.com/betesla/pal4_descripts/tree/cbfd97d37eb768715091ccf0abd761cc4422f4bc) · [北风7P 主页](https://space.bilibili.com/109801988)

旧版四人出战由一行琉璃制作，现已移出当前官方目录和标准宿主预装。升级时保留已安装的旧版 MOD。如需移除，退出游戏后在「MOD 管理 → 已安装」单独卸载。 [一行琉璃主页](https://space.bilibili.com/524991397)

ShiZi-OuO 维护的第三方「四人出战」仍可从当前官方目录选择安装，下载和更新由作者提供；不要与旧版同时启用。 [作者仓库](https://github.com/ShiZi-OuO/pal4-mods)

### Windows 7 SP1

从 0.3.8 起，管理器、CLI 和宿主使用兼容 Win7 的 SHA-256 接口，宿主二进制不再依赖单独安装 VC++/UCRT 运行库。已经在 Win7 遇到“找不到 BCryptHash 入口”的旧版不能从管理器内更新，请手动下载 0.3.8 安装包。

- 系统须安装提供安全 DLL 搜索选项的 Windows 更新（KB2533623 或后续包含该修复的更新）。
- 本地装包、解压和更新建议安装 Windows PowerShell 5.1（WMF 5.1）及 .NET Framework 4.8；ZIP 属性检查至少需要 .NET Framework 4.7.2。
- 标准包内各原生 MOD 是独立 DLL，仍可能需要与其构建版本兼容的 x86 VC++/UCRT 运行库。这不是宿主自身的依赖。
- 在线下载依赖系统 WinHTTP、启用的 TLS 1.2 和受信任的服务器证书。离线可从其他设备下载发行包或 MOD ZIP 再导入。

## 管理器设置

打开侧栏的「使用说明」可查看首次安装、F8 游戏内设置、MOD 优先级和总开关等操作。也可用 `PAL4Mods.exe --usage` 直接打开。

「游戏」页可设置显示模式、分辨率和垂直同步。选择「显示模式 → 无边框窗口」后，可在「显示器」中选择游戏窗口铺满的屏幕。列表里的桌面分辨率读取 Windows 当前输出的实际像素。「分辨率」下拉框列出所选显示器支持的分辨率，也可以选「自定义…」输入宽高。设置在下次启动游戏时生效。

退出游戏后，在「游戏」页点击「清理目录」。游戏程序、运行库、资源、存档和已列出的游戏日志会保留在根目录，其余顶层项目会移入 `mods/rootelse`。归档中的同名项会自动加后缀。按钮变为「恢复目录」后，再点一次可将这次移动的项目放回原位。若根目录出现同名项，恢复会提示冲突并保留两份文件。

原版在根目录读取 `config.cfg`，并在原位置读写 `pal4.set`。清理时会保留这两项以及现有的 `config.cfg.bak`。

「MOD 管理 → 已安装」的表格显示每项 MOD 的版本。检查发现新版后，版本号旁会出现更新箭头，悬停可查看目标版本，点击即可下载安装。更新在下次启动游戏时生效。将鼠标停在 MOD 名称上可查看说明、运行状态和更新说明，右键名称可回滚或编辑更新源。点击带链接的作者名字即可打开作者主页。「操作」列提供卸载，以及 MOD 声明的设置、反馈和赞助入口。退出游戏后确认卸载会移除该 MOD 的安装版本并保留设置。用「优先级」列的上下箭头调整加载顺序；若 MOD 声明依赖，管理器会在启用和相关升级、回滚时校验依赖版本与加载约束，不会自动下载或启用依赖。停用或卸载仍被启用 MOD 依赖的项目会被阻止。配置面板使用各 MOD 随包声明的选项，也可在游戏内通过 F8 打开。

启动游戏时，管理器会把早期版本生成的显示配置转换为原版游戏可读的格式，保留原有分辨率和显示选项，并备份旧配置。

SDL 手柄支持热插拔，并包含镜头俯仰扩展与防翻转保护。探索时左摇杆移动，右摇杆可在扩展的俯仰范围内转镜头，接近垂直方向时会限制镜头以避免翻转。十字键打开人物、物品、装备和仙术页面。战斗时 X 攻击、Y 防御，左摇杆可选择行动轮，按住 LT 后用 X / A / B 切换左 / 中 / 右替补。已安装并开启旧版四人出战时，非战斗队列界面的 Y 用于切换出战人数。

命令行可直接安装、启停、设置、检查更新及卸载 MOD。 [命令行手册](mod_cli.md)

「MOD 开发」提供 AI 作者 Skill 和开发包入口。「复制给 AI」可一次复制版本固定的 Skill、SDK、参考源码和 Gitee 发行镜像地址。帮助与支持区域提供北风7P 的 B 站主页，以及「仙剑4研究所」QQ 群邀请链接和二维码。

## 本地打包

先完成 Win32 Release 构建和测试。打包工具需要包含重建台账和已审核参考源码的 `pal4_rewrite` checkout。

标准包预装宽屏与 HUD 1.3.4，其他五项均为 1.3.0。宿主仓库不构建或签发 MOD。六个官方 MOD 的实现、版本、测试和单项签包工具均在 [MOD 仓库](https://gitee.com/betesla/pal4plus-mods/tree/host-v2)。宿主仅消费批准的已签名安装包，标准版会把它们原样装入，纯宿主版不装入。

```powershell
pwsh -NoProfile -File ./scripts/package-mod-host.ps1 -BuildDirectory ./build -GameExe I:/Games/original/PAL4.exe -Destination ./out -ReferenceRoot H:/PAL4/pal4_rewrite -OfficialPackages ./published-mod-packages
```

`mods/official.json` 是标准宿主的推荐套餐锁定清单，不是 MOD 的构建配置。只修 MOD 时在 MOD 仓库发布即可；更新下一版标准安装包预装内容时，再推进锁定版本。

### 维护官方 MOD 目录

官方作者递增单项版本并签名后，先用 MOD 仓库的 Release 发布签名 ZIP，在 `host-v2` 分支更新清单及签名；校验匿名下载、大小和 SHA-256 后再更新官方目录。 [当前官方目录](https://gitee.com/betesla/pal4_inject/raw/mod-catalog/catalog-v2.json) · [发布分支](https://gitee.com/betesla/pal4plus-mods/tree/host-v2)

其他作者可用 `sdk/tools/p4mod.py feed` 为自己的单项 ZIP 生成更新清单。签名包与更新清单使用同一密钥。

| 产物 | 用途 |
| --- | --- |
| `PAL4Plus_Standard_Host_v0.3.8_win32.zip` | 已核验的 RW 1.1 PAL4.exe、管理器、D3D9 代理、运行时、诊断 CLI 和六个官方 MOD |
| `PAL4Plus_Pure_Host_v0.3.8_win32.zip` | 已核验的 RW 1.1 PAL4.exe、独立管理器、D3D9 代理、运行时和诊断 CLI |
| `PAL4Plus_MOD_SDK_v0.3.8.zip` | C ABI、模板、示例、作者 Skill、索引、工具及审核参考源码（`reference/INDEX.md` 和 `reference/source/` 同包） |
| `mods/*.p4mod.zip` | 独立的官方 MOD 包 |
| `PAL4Plus_Host_v0.3.8_win32.zip` | 旧管理器自动更新专用包（不含游戏 EXE，不用于首次安装） |
| `host-update/update.json` | 独立宿主更新清单 |

分发宿主时上传宿主 ZIP 和清单。分发 MOD 时由作者发布单项包与更新清单，原生包还需发布清单签名。作者发布步骤见 [MOD 作者手册](mod_author_guide.md)。建议先在独立目标目录验证包和发行版启动路径，再发布正式版本。

## 运行与兼容

本版本支持 `pal4_rw_11` 游戏程序。标准和纯宿主包均提供经过核验的 32 位 RW 1.1 `PAL4.exe`；玩家原有同一文件可直接使用。完整文件 SHA-256 为 `9b7f7824b47cb6a06893a544323bb4f9692a79321a052aeabb341ce4035f88c3`。管理器按完整指纹识别，启用 MOD 后可直接启动该游戏程序。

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

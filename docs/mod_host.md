# PAL4Plus MOD 宿主

## 安装

以下说明适用于 v0.3.25。首次安装或完整迁移请从 [Gitee](https://gitee.com/betesla/pal4_inject/releases/tag/v0.3.25) 或 [GitHub](https://github.com/betesla/pal4_inject/releases/tag/v0.3.25) 发行页下载 `PAL4Mods_Setup_v0.3.25.exe`。已有兼容宿主、且从游戏目录使用受支持的 `PAL4.exe` 时，可以直接自动更新；自动更新不会创建首次安装的原始备份或卸载器，需要这些功能时使用安装器。

1. 退出游戏，然后运行 `PAL4Mods_Setup_v0.3.25.exe`。检测到的 Steam、方块和 WeGame 会逐行显示，左侧单选平台，右侧是对应目录。长路径中间用 `...` 省略，悬停可看完整路径。也可点「选择目录…」手动指定。两种选择都按同一规则校验 `gamedata` 下的 12 个标准 CPK：标准 CPK 缺失、被修改或读取失败时，列出包名和原因，并提示回所选的 Steam、方块或 WeGame 修复；手选目录则提示回原购买平台修复。弹窗可选「返回修复」或「接受崩溃风险并继续安装」。修复后请重新检查再安装。安装器不修改 CPK；普通额外 CPK 单独列出，不触发风险确认。
2. 安装器检测到冲突的 `d3d9.dll` 或 `mods/modhost.dll` 时，须由玩家确认后才继续。从 [Gitee 独立发行](https://gitee.com/betesla/pal4_originalexe/releases/tag/rw-1.1)下载 RW 1.1 游戏程序，校验下载文件的 SHA-256，再部署为 `PAL4.exe`；即使目录已有同名文件也执行此流程。原始备份保存在 `mods/.pal4mods-setup/original`，请勿删除。
3. 从安装后的游戏目录启动 `PAL4Mods.exe`。管理器只管理自身所在的游戏目录，不再提供目录、程序或检测到的游戏列表；安装目标在安装器中选择。管理器不会自行补装游戏程序。「官方目录」提供宽屏、手柄等独立 MOD；游戏内按 F8 打开 MOD 设置。
4. 退出游戏后，从游戏目录运行 `Uninstall-PAL4Mods.exe` 卸载。保留存档和后来安装的 MOD。

**CPK 校验未通过时，如何修复？**

点「返回修复」会取消本次安装，不会自动打开平台或改动游戏文件。请退出游戏，先备份存档和需要保留的修改，再按原购买平台操作：

- [Steam](https://help.steampowered.com/zh-cn/faqs/view/0C48-FCBD-DA71-93EB)：库 → 右键《仙剑奇侠传四》 → 属性 → 已安装文件 → 验证游戏文件的完整性。
- [方块游戏](https://news.cubejoy.com/html/en/store/gamenewsdetail/detail362.html)：打开《仙剑奇侠传四配音版》主界面 → 右下角「修复文件」，不是「环境修复」。
- [WeGame 通用步骤](https://robotrs.lenovo.com.cn/ZmptY2NtYW5hZ2Vy/p4data/Rdata/Rfiles/Wegamerepair.html)：首页 → 左侧列表右键《仙剑奇侠传四》 →「游戏修复」或[「修复」](https://mydown.yesky.com/news/717361289.html) → 按提示完成检测和修复。该游戏不一定有此菜单；若没有，建议备份存档后从 WeGame 重新安装游戏。

修复后回到安装器点「重新检查」。手选目录会列出以上三条路径；平台只会修复它管理的游戏目录，如果手选的是副本，请核对修复后的目录再安装。

旧版直接装在游戏根目录、没有安装器记录时，升级后管理器会将当前目录与 Steam、方块和 WeGame 登记的安装目录匹配，无需重装。匹配成功显示对应平台，匹配不上显示「未知」。通过新安装器手动选定的目录仍按「未知」显示。

「游戏」页顶部按 12 个标准 CPK 的校验结果显示「原版（平台名）」或「修改版（平台名）」。平台取安装器所选的 Steam、方块或 WeGame；手选目录一律为「未知」，即使路径与检测到的目录相同。缺失、变更或读取失败的包及原因在下方逐项列出，额外 CPK 单列；可以手动复检。

第三方 MOD 可从官方目录安装，或在「MOD 管理 → 其他来源」联网安装、导入已经下载的 ZIP。

安装器直接部署 D3D9 宿主。安装时可勾选「清爽目录」，将非必需文件移入 `mods/rootelse`，卸载时按清单移回。若原位置后来出现同名文件，先移开冲突文件再重试卸载。重复安装不会覆盖首次安装前的备份。

宿主运行库、诊断工具和日志放在游戏目录的 `mods` 下。已安装 MOD 及其设置放在 `mods/packages`。

官方目录同时展示原有条目和已登记作者自行发布的 MOD。入驻后作者可自行新增 MOD 和发布更新，官方不逐项审核；游戏内效果、兼容性和后续维护由作者负责。

新版管理器从 `mod-catalog` 分支读取 `catalog-v3.json`，并同步拉取冲突登记 `conflicts.json`。在「MOD 管理 → 官方目录」即可浏览，也可用 `PAL4Mods.exe --mods-catalog` 直达。从目录安装会自动记录该 MOD 的更新源，已从旧官方目录安装的条目会使用对应的新官方更新源。0.3.10 仍从冻结的 `catalog-v2.json` 读取原有条目，不读取作者目录。 [Gitee 当前官方目录](https://gitee.com/betesla/pal4_inject/raw/mod-catalog/catalog-v3.json) · [单项 MOD 发布仓库](https://gitee.com/betesla/pal4plus-mods/tree/host-v2)

打开官方目录时先显示可用的本地缓存，再联网刷新。作者清单最多同时读取 4 份；已安装 MOD 的更新检查与可见行的大小查询共用 4 个请求位置，相同 ID、地址、公钥的请求只发一次。更新检查在后台进行，检查进度显示在按钮旁。

「官方目录」和「其他来源」按作者显示名分组，标题标明 MOD 数量。多位作者默认折叠，点击标题单独展开或收起，也可全部展开或折叠。刷新时保留各组的展开状态。折叠组不为显示大小而请求单项清单；已安装 MOD 仍正常检查更新。直接读取作者链接会展开对应的组。「官方目录」将「作者主页」放在作者行的「安装全部」旁，折叠时也可打开。优先使用入驻时登记的主页；未登记时，仅在组内有唯一的主页地址时显示。「其他来源」仍按单项显示链接。同名分组不表示共用签名，每个 MOD 仍独立验签。「已安装」保持原加载顺序，便于管理优先级和依赖。

说明栏只显示一行；鼠标悬停在说明文字上可查看全文。

直接点已安装 MOD 版本号旁的更新箭头即可，不需要先取消勾选。单项和批量更新都会检查**新版**的完整依赖：旧依赖优先用已绑定的更新源；缺少的依赖从官方目录查找。同一签名作者的新增依赖会自动下载，其他作者或无签名的新包需确认。已绑定公钥发生变化时停止更新。

管理器先下载、验签并检查依赖和冲突，全部成功后再一起切换。已勾选的 MOD 会一并启用所需依赖；已停用的 MOD 保持停用，新装的依赖也不勾选。保留设置和无关项目的勾选，必要时按依赖约束调整顺序。下载失败或在提交前取消时，本次更新的主包与依赖仍使用原版本。

「已安装」页的「一键更新全部」会在更新检查完成后可用，按各 MOD 已关联的更新源处理有新版的项目，包含已停用的 MOD。它只更新所选项目并补齐其必需依赖，不会安装无关项目。按钮下方显示当前项目和下载进度，可以暂停、跳过当前项或取消后续更新。单项失败不影响其他项；成功的项目保留，失败原因在下方列出，跳过和失败的项目可重试。更新在下次启动游戏时生效。

「官方目录」的「一键安装全部」和作者的「安装全部」只下载并安装，不会启用任何 MOD；确认框会说明安装不等于启用，以及同时启用多个 MOD 可能冲突。安装过程中可暂停（继续时通过 Range 从已下载的字节恢复）、取消；批量安装还可在当前 MOD 上「跳过这个」继续后面的。单个 MOD 的安装同样提供暂停与取消。「已安装」顶部的「一键禁用全部」会二次确认，只取消全部启用状态，不卸载 MOD，也不删除设置和存档。

SteamVR 和 CS 默认关闭。「CS 文本脚本」自带原版 RW 1.1 使用的 37 个文本脚本。勾选后，下次启动会切换到 CS 模式并从该 MOD 的 `gamedata/editData/script/` 读取。停用后重新启动会继续使用游戏原有脚本。 [CS 脚本来源](https://github.com/betesla/pal4_descripts/tree/cbfd97d37eb768715091ccf0abd761cc4422f4bc) · [北风7P 主页](https://space.bilibili.com/109801988)

旧版四人出战由一行琉璃制作，已移出官方目录；新版宿主也不再预装任何 MOD。升级时保留已安装的旧版 MOD。如需移除，退出游戏后在「MOD 管理 → 已安装」单独卸载。 [一行琉璃主页](https://space.bilibili.com/524991397)

ShiZi-OuO 维护的第三方「四人出战」仍可从当前官方目录选择安装，下载和更新由作者提供；不要与旧版同时启用。 [作者仓库](https://github.com/ShiZi-OuO/pal4-mods)

### Windows 7 SP1

从 0.3.8 起，管理器、CLI 和宿主使用兼容 Win7 的 SHA-256 接口，宿主二进制不再依赖单独安装 VC++/UCRT 运行库。已经在 Win7 遇到“找不到 BCryptHash 入口”的旧版不能从管理器内更新，请手动下载最新宿主安装包。

- 系统须安装提供安全 DLL 搜索选项的 Windows 更新（KB2533623 或后续包含该修复的更新）。
- 本地装包、解压和更新建议安装 Windows PowerShell 5.1（WMF 5.1）及 .NET Framework 4.8；ZIP 属性检查至少需要 .NET Framework 4.7.2。
- 从目录下载的原生 MOD 是独立 DLL。管理器、CLI 和宿主自身静态链接 CRT，不依赖单独安装 VC++ 运行库；原生 MOD 仍可能依赖与其构建工具集兼容的 x86 VC++ 运行库：
  - 依赖动态 CRT 的原生 MOD 需要 **Microsoft Visual C++ 2015–2022 Redistributable (x86)**。
  - 用 VS 2022 17.10（MSVC 14.40）及以后工具集构建、且未定义 `_DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR` 的原生 MOD，需要 `msvcp140.dll` 文件版本不低于 14.40.33807.0；旧版运行库（如 2017 年的 14.1x）在首次使用其 `std::mutex` 时会崩溃。
  - 安装器在安装时会检测 x86 `msvcp140.dll` 版本；缺失或低于 14.40 时在界面提示，并提供下载或运行 Microsoft 官方 `vc_redist.x86.exe` 的入口（需用户确认，不自动下载/静默安装）。
  - 宿主在加载原生 MOD 前会检查其是否依赖 `MSVCP140.dll` / `VCRUNTIME140.dll` 以及当前 `msvcp140.dll` 版本。版本不满足时会在 `mods/mod_host.log` 写入 `mod_runtime_warning` 与 `mod_load_error`，跳过该 MOD 并提示安装最新运行库，不会让游戏在第一次对白时崩溃。启动日志里的 `host_runtime msvcp140=...` 记录当前检测到的版本，崩溃报告文本包含 `msvcp140_path` / `msvcp140_version`。
- 检查当前 32 位进程加载的运行库版本（64 位 Windows 上为 SysWOW64，32 位系统为 System32）：

  ```powershell
  (Get-Item "$env:WINDIR\SysWOW64\msvcp140.dll").VersionInfo.FileVersion
  # 低于 14.40（如 2017 年的 14.11.xxxxx）时，请安装最新 Microsoft Visual C++ 2015–2022 Redistributable (x86)
  ```
- 安装器下载游戏程序和管理器在线下载依赖系统 WinHTTP、启用的 TLS 1.2 和受信任的服务器证书。已安装宿主可离线导入从其他设备取得的 MOD ZIP。

## 管理器设置

打开侧栏的「使用说明」可查看首次安装、F8 游戏内设置、MOD 优先级和总开关等操作。也可用 `PAL4Mods.exe --usage` 直接打开。

「游戏」页可设置显示模式、分辨率和垂直同步。选择「显示模式 → 无边框窗口」后，可在「显示器」中选择游戏窗口铺满的屏幕。显示器列表里的桌面分辨率读取 Windows 当前输出的实际像素，并标出 Windows 缩放比例（Windows 8.1 及以上按显示器查询 DPI，Windows 7/8 回退到系统 DPI）。「分辨率」下拉框列出所选显示器支持的分辨率，每项右侧用不同颜色的标签标出画面比例（4:3、16:9、16:10、5:4、3:2、21:9、32:9，其余显示约分比例或「其他」），也可以选「自定义…」输入宽高，自定义项同样显示比例标签。设置在下次启动游戏时生效。

「画面选项」里的「启用高 DPI，兼容 Windows 缩放（实验性）」默认不勾选：普通窗口、无边框窗口和独占全屏都直接写入所选物理分辨率，不按 Windows 缩放比例换算。勾选后管理器会为游戏程序（`PAL4.exe` 及同目录的 `PAL4-LAA.exe`）设置 Windows 兼容性标志「替代高 DPI 缩放行为：应用程序」（当前用户注册表 `AppCompatFlags\Layers` 中的 `HIGHDPIAWARE`，保留其他已有兼容标志），这样 Windows 的显示缩放（如 150%、200%）不会再放大游戏窗口，普通窗口、无边框窗口和独占全屏三种模式写入 `config.cfg` 的都是所选分辨率本身，不会把画面压缩成低分辨率再放大。若把游戏移到其他目录，保存设置或启动游戏时会为新路径重新写入该标志；取消勾选会移除该标志、恢复 Windows 默认缩放行为（高缩放下普通窗口可能超出桌面，此时请把 Windows 缩放设为 100% 或选择较低分辨率）。选项保存在 `mods/display.ini` 的 `dpi_aware`，旧文件缺少该项时默认关闭；已保存的选择会保留。

退出游戏后，在「游戏」页点击「清理目录」。游戏程序、运行库、资源、存档和已列出的游戏日志会保留在根目录，其余顶层项目会移入 `mods/rootelse`。归档中的同名项会自动加后缀。按钮变为「恢复目录」后，再点一次可将这次移动的项目放回原位。若根目录出现同名项，恢复会提示冲突并保留两份文件。

原版在根目录读取 `config.cfg`，并在原位置读写 `pal4.set`。清理时会保留这两项以及现有的 `config.cfg.bak`。

「MOD 管理 → 已安装」的表格显示每项 MOD 的版本。检查发现新版后，版本号旁会出现环形更新按钮，悬停可查看目标版本，点击即可下载安装。更新在下次启动游戏时生效。将鼠标停在 MOD 名称上可查看说明、运行状态和更新说明，右键名称可回滚或编辑更新源。点击带链接的作者名字即可打开作者主页。「操作」列提供卸载，以及 MOD 声明的设置、反馈和赞助入口。退出游戏后确认卸载会移除该 MOD 的安装版本并保留设置。用「优先级」列的上下箭头调整加载顺序；若 MOD 声明依赖，管理器会在启用和相关升级、回滚时校验依赖版本与加载约束，不会自动下载依赖。在「已安装」勾选缺少依赖的 MOD 时，已安装但未启用的依赖会先弹窗确认并一并启用。未安装或版本过低的依赖若能在目录中找到，会弹窗按目录中的名称、ID、版本和作者列出，确认后依次下载安装并自动继续启用目标（下载中可暂停或取消）；尚未确认的作者公钥会列在同一确认框中。目录中找不到下载来源时提示原因并转到「官方目录」。停用或卸载仍被启用 MOD 依赖的项目会被阻止。配置面板使用各 MOD 随包声明的选项，也可在游戏内通过 F8 打开。

拖动「MOD」和「版本」表头之间的分隔线可调整名称列宽度。窗口窄或 Windows 缩放较大时，可通过表格底部的横向滚动条查看右侧操作。

启动游戏时，管理器会把早期版本生成的显示配置转换为原版游戏可读的格式，保留原有分辨率和显示选项，并备份旧配置。

SDL 手柄支持热插拔，并包含镜头俯仰扩展与防翻转保护。探索时左摇杆移动，右摇杆可在扩展的俯仰范围内转镜头，接近垂直方向时会限制镜头以避免翻转。十字键打开人物、物品、装备和仙术页面。战斗时 X 攻击、Y 防御，左摇杆可选择行动轮，按住 LT 后用 X / A / B 切换左 / 中 / 右替补。已安装并开启旧版四人出战时，非战斗队列界面的 Y 用于切换出战人数。

命令行可直接安装、启停、设置、检查更新及卸载 MOD。 [命令行手册](mod_cli.md)

「MOD 开发」提供 AI 作者 Skill 和开发包入口。「复制给 AI」可一次复制版本固定的 Skill、SDK、参考源码和 Gitee 发行镜像地址。「帮助与支持」仅提供「仙剑4研究所」QQ 群的加群链接、群号和二维码。加群前请确认您已经（曾经）购买过正版仙剑4。

## 本地打包

先完成 Win32 Release 构建和测试。宿主打包只需要构建产物，不需要 `PAL4.exe`、官方 MOD 包或参考源码。

```powershell
python sdk/tools/package_setup.py --build-directory ./build --destination ./out
./scripts/package-mod-host.ps1 -BuildDirectory ./build -Destination ./out -Notes ./docs/release_notes_v0.3.25.md
./scripts/release.ps1 -PreparedPackageDirectory ./out -SkipGitHubRelease -SkipGiteeRelease
```

最后一条命令只运行测试及本地发布校验，不上传。安装器中的六个宿主文件必须与自动更新包逐字节一致。对外提供 `out/PAL4Mods_Setup_v0.3.25.exe`，不能直接分发未嵌入宿主文件的 `build/Release/pal4_setup.exe`。旧版自动更新使用的宿主 ZIP 和清单仍由 `scripts/package-mod-host.ps1` 生成。

手动验收：安装器的 `--detect` 输出平台目录；`--check <游戏目录>` 输出逐项 SHA-256 与状态，标准 CPK 异常返回 1。发生此类异常时，`--install <游戏目录>` 必须显式添加 `--accept-cpk-risk` 才会继续。该参数只确认 CPK 崩溃风险，独立于用于同意备份并替换冲突 DLL 的 `--replace-dll`。安装参数 `--tidy` 等价于「清爽目录」。`--uninstall <游戏目录>` 可从外部安装器同步卸载。

端到端回归使用 Python 3.11+ 和可联网的 Windows，在临时目录复制原版 CPK，不修改源游戏。将下例的 `$game` 指向含 12 个原版 CPK 的游戏根目录：

```powershell
python -X utf8 tests/installer_e2e.py --installer ./out/PAL4Mods_Setup_v0.3.25.exe --source $game
```

官方 MOD 独立发布在 [MOD 仓库](https://gitee.com/betesla/pal4plus-mods/tree/host-v2)。需要作者 SDK 时可单独打包：`python sdk/tools/package_release.py --sdk-only --destination ./out-sdk --reference-root H:/PAL4/pal4_rewrite`。宿主 Release 不另附 SDK ZIP。

### 维护官方 MOD 目录

宿主维护者只登记第三方作者的身份、HTTPS 目录直链、MOD ID 前缀及签名公钥。登记前确认申请人控制该目录和私钥，并核对前缀不与其他已登记作者重叠；不逐个录入作者的 MOD。作者发布流程、目录示例和申请入口见[作者指南](mod_author_guide.md#作者入驻与自助发布)。

从 0.3.11 起，`mod-catalog` 分支的 `catalog-v3.json` 使用 `schema: 1`。`authors` 登记 `id`、`name`、`catalog_url`、`prefixes`、`public_key` 和可选的 `homepage`；`entries` 仅保留尚未完成交接的单项。旧版使用的 `catalog-v2.json` 冻结，不随交接删改。

交接时先核对作者清单中的 ID、更新地址、签名公钥与原记录一致，验签并确认公开下载可用。将作者登记与撤下已接管单项放在同一个目录提交里，核对合并前后的 ID 集合、来源和签名身份。缺项、不同公钥或验证失败的条目留在 `entries`，不同公钥不可按显示名批量移除。无需删除原始 ZIP 或更新源。已安装的 MOD 继续从原地址检查更新。

作者目录本身使用 HTTPS，不要求签名；从中安装的内容和原生包均须使用登记的公钥验证单项更新清单和 ZIP。原有条目保持既有规则。 [当前官方目录](https://gitee.com/betesla/pal4_inject/raw/mod-catalog/catalog-v3.json) · [官方 MOD 发布分支](https://gitee.com/betesla/pal4plus-mods/tree/host-v2)

例如由[中央目录](https://gitee.com/betesla/pal4_inject/raw/mod-catalog/catalog-v3.json)登记北风7P 的作者目录地址、前缀和公钥；作者在[北风7P 的作者目录](https://gitee.com/betesla/pal4plus-mods/raw/host-v2/author-catalog.json)维护单项列表。每项建议同时填写 `version` 和 `size`（ZIP 的正整数总字节数），管理器可直接显示版本和大小，不必逐条请求更新清单查询大小。发布新版时同步更新这两个字段；安装时仍验证签名和下载内容。

北风7P 的 MOD 发新版时，先发布 ZIP 并核对下载大小和 SHA-256，更新 `host-v2` 的单项清单与签名，在 MOD 仓库运行 `python tools/author_catalog.py`、`python tools/author_catalog.py --check`，将作者目录和更新清单一起提交。无需修改中央目录。

不能同时启用的 MOD 组合登记在 `mod-catalog` 分支的 [`conflicts.json`](https://gitee.com/betesla/pal4_inject/raw/mod-catalog/conflicts.json)（`schema: 1`）。每项包含 `id`（可选）、`mods`（同组内任意两个 MOD 不能同时启用）与 `reason`；作者可提交「MOD 冲突申报」Issue 或直接向该分支提交 PR，维护者核对后合并。`conflicts.json` 是冲突关系的最终依据；各 MOD 签名清单或更新清单里的 `conflicts` 只作申报线索，不长期有效。管理器在打开「MOD 管理」页、刷新「官方目录」或运行命令行 `catalog` / `conflicts` 时拉取该文件并缓存到 `mods/conflicts.json`；离线或拉取失败时沿用上次缓存。启用、启动加载、安装/更新（默认启用的 MOD）与回滚都会检查登记冲突。在「已安装」启用的 MOD 与已启用的 MOD 冲突时，管理器先弹窗列出将被停用的 MOD 及 `reason`，确认后停用它们并启用目标，同时一并处理启用的依赖或登记冲突（命令行 `enable` 仍直接拒绝并显示原因）；旧状态若已同时启用，启动时只加载排序靠前的一个，「已安装」页把另一个标为「冲突未加载」。

| 产物 | 用途 |
| --- | --- |
| `PAL4Mods_Setup_v0.3.25.exe` | 正式安装器；首次安装或完整迁移 |
| `PAL4Plus_Host_vX.Y.Z_win32.zip` | 宿主更新载荷，只含宿主管理器和工具，不含 `PAL4.exe`、MOD 或游戏资源 |
| `host-update/update.json` | 自动更新用的 JSON 清单，不是第二个 ZIP |

发行页另有宿主 ZIP 和 `update.json` 两个自动更新附件；它们与安装器是不同产物，不用于首次安装。MOD 仍由作者独立发布单项包与签名更新清单。

## 运行与兼容

本版本支持 `pal4_rw_11` 游戏程序。32 位 RW 1.1 `PAL4.exe` 不随宿主打包，由安装器下载并校验后部署。完整文件 SHA-256 为 `9b7f7824b47cb6a06893a544323bb4f9692a79321a052aeabb341ce4035f88c3`。管理器按完整指纹识别，启用 MOD 后可直接启动该游戏程序。

SteamVR 是该 RW 1.1 游戏版本的 VR 功能 MOD。完整 CS 剧情脚本和 SteamVR 头显与多 MOD 渲染组合需在对应场景和设备中验证。

`<游戏目录>/mods/mod_host.log` 记录宿主就绪、MOD 启用及原生 DLL 注册情况。`mod_enabled` 表示选中官方配置，`mod_loaded` 表示原生 DLL 已成功注册。

每个资源补丁作为独立内容 MOD 安装，游戏资源目录树保存在 `mods/packages/<MOD ID>/versions/<版本>/gamedata/`。同一路径由多个已启用 MOD 提供时，采用管理器列表里排序靠前的版本。资源读取日志位于 `mods/loose_file_load.log`。

在「已安装」勾选任一宽屏 MOD，会先弹窗确认并列出将被停用的冲突 MOD（其他宽屏提供者，以及冲突登记中与它冲突的 MOD）及原因，确认后切换到该提供者并停用它们；官方宽屏和第三方宽屏使用同一规则。重启游戏生效。只停用当前宽屏时不会自动选中另一个。

视频内容包可只包含 `gamedata/video/<原名>.bik`。启用后仅替换该视频，禁用或替换打不开时使用原版，无需修改 `VideoA.cpk` 或 `videob.cpk`。

用 `p4mod.py init content` 创建内容包模板。按游戏原有相对路径把资源放进模板的 `files/gamedata/`，填写 `mod.json` 后运行 `p4mod.py pack`。在「MOD 管理 → 其他来源 → 本地导入」导入 ZIP 并启用该 MOD。 [作者指南](mod_author_guide.md)

## 当前接口

- SDK v1 提供帧、键盘、配置和渲染回调。宿主统一注册引擎入口并分发回调。独占标识和原程序修改区间由签名清单声明，管理器会阻止同一游戏版本中的重叠声明。资源覆盖按玩家设置的优先级选择。
- 每个 MOD 使用自己的配置和版本目录。当前游戏会话使用启动时选定的版本，更新或回滚在下一次启动使用。运行中的 F8 面板可立即应用声明为实时的字段。
- 官方 MOD 各自带有签名 DLL。宿主提供引擎入口、共享状态和配置，宽屏规则、SDL 采集和 OpenVR 会话分别由各自的 DLL 提供。已有功能接口下的 MOD 变更，可以单独编译、签名和升级。

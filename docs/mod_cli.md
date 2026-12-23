# PAL4Mods 命令行

在 PowerShell 中运行游戏目录的 `mods/cli.exe`。第一个参数是 `mod`，第二个参数是游戏的 `PAL4.exe` 路径。图形版的 `PAL4Mods.exe --mod-tool` 也使用同一组命令。首次部署或完整迁移时，从 [Gitee](https://gitee.com/betesla/pal4_inject/releases/tag/v0.3.26) 或 [GitHub](https://github.com/betesla/pal4_inject/releases/tag/v0.3.26) 下载 `PAL4Mods_Setup_v0.3.26.exe`，由[安装器](mod_host.md#安装)选择目标；图形管理器不再提供切换游戏目录或程序的入口。安装器的 `--install <游戏目录>` 遇到标准 CPK 异常时，须明确加 `--accept-cpk-risk` 才会继续；该参数独立于冲突 DLL 使用的 `--replace-dll`，不修改 CPK，普通额外包不触发此要求。`install-proxy` 只为已有受支持游戏程序的目录部署宿主，不下载或替换游戏程序。脚本可检查退出码，成功为 0，操作失败为 1，参数错误为 2。读取命令输出 UTF-8 JSON，`list` 默认输出简短文本，可加 `--json`。

```powershell
$game = 'I:\Games\original\PAL4.exe'
$cli = Join-Path (Split-Path -Parent $game) 'mods\cli.exe'
& $cli mod --help
& $cli mod $game inspect '.\demo.p4mod.zip'
& $cli mod $game install '.\demo.p4mod.zip'
& $cli mod $game enable 'example.demo'
& $cli mod $game list --json
& $cli mod $game uninstall 'example.demo'
```

新版宿主不内置 MOD，所有 MOD 独立下载；`provision` 仍识别旧标准包内置的 MOD，已有游戏状态会保留。命令启用 MOD 或导入含默认启用 MOD 的旧套装时，会自动部署 D3D9 宿主。仅安装为停用状态时，后续启用该 MOD 才会部署。若游戏目录已有第三方 `d3d9.dll`，命令会返回失败并保留现有文件，MOD 启用状态不会改变。需要单独部署宿主或进行维护时，可显式运行 `install-proxy`。

普通内容包可以直接导入。首次安装签名包时，先用 `inspect`、`source` 或 `catalog` 查看作者公钥，再用 `--trust-key <公钥>` 确认。后续安装继续校验签名和公钥。卸载前请退出游戏。卸载默认保留设置，`uninstall <ID> --purge` 同时清除设置。改包后可卸载旧包，再装回同一版本测试。

`catalog` 合并原有目录条目和已登记作者的列表。个别作者来源不可用时，其他来源仍可浏览；诊断写入 stderr。若来源提供下载大小，`catalog` 和 `source` 的 JSON 条目会包含可选的 `size` 字段（ZIP 字节数）；缺失不代表大小为零。`catalog` 使用官方目录地址时还会同步刷新冲突登记并缓存到 `mods/conflicts.json`；`conflicts` 单独拉取官方冲突登记并输出各组（`id`、`mods`、`reason`）。`enable` 按该缓存拒绝登记为冲突的组合并显示原因；`list --json` 的 `conflict_issue` 标出已启用但因冲突不会加载的 MOD。

| 用途 | 接在游戏路径后面的命令 |
| --- | --- |
| 查看与安装单项 MOD | `inspect <ZIP>`、`install <ZIP>` |
| 启停与优先级 | `enable <ID>`、`disable <ID>`、`move <ID> up`、`move <ID> down` |
| 配置 MOD | `panel <ID>`、`settings <ID>`、`set-setting <ID> <字段> <JSON 值>`、`set-settings <ID> <JSON 文件>` |
| 官方目录和其他来源 | `catalog [目录链接]`、`conflicts`、`source <作者链接>`、`install-source <作者链接>`、`install-catalog <ID> [目录链接]` |
| 单项更新 | `set-source <ID> <链接或 --clear>`、`check-update <ID>`、`update <ID> [指定版本]`、`rollback <ID>` |
| 资源覆盖 | `resources [路径片段]` |
| 准备、显示与启动 | `provision`、`display`、`monitors`、`set-display <JSON 文件>`、`install-proxy`、`launch [--wait]` |
| 游戏目录 | `directory-status`、`tidy-directory`、`restore-directory` |
| 运行状态 | `boot-status`、`safe-mode on`、`safe-mode off` |
| 更新宿主 | `check-host-update`、`update-host [指定版本]` |
| MOD 开发 | `development` |

兼容旧套装时可用 `inspect-bundle <ZIP>` 和 `import-bundle <ZIP>`。确认套装中的全部作者后，`--trust` 可一次确认签名。

`set-settings` 合并提供的字段。`settings` 读取包含默认值的生效配置。`resources` 显示应用依赖约束后的资源提供者。`list --json` 的 `dependency_issue` 显示未满足的依赖，`conflict_issue` 显示已启用但会因冲突跳过加载的 MOD；有依赖时先安装并启用依赖项，再启用使用者。违反依赖约束的移动、停用和回滚会被拒绝。

更新时无需先停用。命令 update 按新版清单递归补齐依赖，已安装的依赖优先使用各自绑定的更新源，缺失时查询官方目录。新增依赖与主包使用同一签名公钥时自动安装；其他作者或无签名的新依赖须先单独确认安装，或使用管理器交互确认。失败或提交前取消不会切换版本。

`safe-mode on` 对应关闭管理器顶部的「启用 MOD」总开关。`safe-mode off` 重新打开总开关。每个 MOD 的单独勾选保留，两种操作都在下次启动时生效。

游戏退出后可用 `tidy-directory` 将多余根目录项目移至 `mods/rootelse`，再用 `restore-directory` 撤销该次移动。`directory-status` 输出恢复状态及配置路径。原版的 `config.cfg` 和 `pal4.set` 留在游戏根目录。

给 `set-display` 的文件可以只包含想修改的字段。示例把模式改为无边框、把分辨率设为 1080p，并让 Windows 使用主显示器。

```json
{"mode":"borderless","width":1920,"height":1080,"vsync":true,"monitor":""}
```

`mode` 可取 `window`、`borderless` 或 `fullscreen`。`monitors` 输出的 `device` 可直接用于 `monitor`。启动后在 `boot-status` 查看宿主和 MOD 加载结果。`launch --wait` 等待游戏退出并输出退出码。

实验性 4GB 内存支持默认关闭。在 64 位 Windows 上，可通过「游戏 → 启动设置」或 `set-display` 的 `{"laa":true}` 启用。`launch` 每次都会核对原版 RW 1.1 和同目录的 `PAL4-LAA.exe`。副本缺失时自动生成，指纹不符时停止启动并保留文件。CLI 的游戏路径仍传原版 `PAL4.exe`。设为 `{"laa":false}` 后重新启动即可恢复原版，退出游戏后可删除副本。请配套更新管理器、CLI 与 modhost.dll。4 GiB 是虚拟地址空间上限，实际可用量受映射和碎片影响。

`update-host` 下载和校验后由独立安装器切换文件，再启动管理器确认。调用返回的 `queued: true` 表示已交给更新安装器。已有兼容宿主须位于游戏目录并使用受支持的 `PAL4.exe`；更新使用发行页的宿主 ZIP 和 `update.json`，不会创建首次备份或卸载器。

`development` 输出发布与迁移指南、Gitee（`author_enrollment_gitee`）及 GitHub（`author_enrollment`）入驻申请入口、作者 Skill、包含参考源码的合并 SDK、Gitee MOD 示例（含《色关：帐里人》）及支持链接。

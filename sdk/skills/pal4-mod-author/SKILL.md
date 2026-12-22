---
name: pal4-mod-author
description: Develop, verify, sign, publish, troubleshoot, or enroll authors and maintain their delegated catalogs for PAL4Plus MODs. Use for content overlays, Win32 x86 plugins using the public PAL4Mods C ABI, declarative settings panels, dependencies, widescreen providers, Bink videos, and original-game validation.
---

# PAL4Plus MOD 开发、验证与发布

本 Skill 面向第三方 MOD 作者，可单独使用。先判断内容需求，再按这里的步骤组织工程、打包、签名、安装和原版游戏验证。除非在独立 MOD 仓库中维护官方插件，不要依赖宿主的私有实现。

## 宿主与 MOD 的职责

- `PAL4Mods.exe` 和 `mods/cli.exe` 管理游戏目录、MOD 包、签名信任、设置、版本、依赖和顺序。
- `d3d9.dll` 将游戏接入 `mods/modhost.dll`。宿主提供公开 C ABI、游戏事件入口、运行时配置、内容资源覆盖和插件生命周期；第三方原生 MOD 是独立的 Win32 x86 DLL。
- 内容 MOD 不运行 DLL；它把原版游戏相对路径的替换资源放进自己的版本目录。多个 MOD 提供同一资源时，管理器优先级靠前者胜出。
- PAL4Plus 宿主项目维护管理器、CLI、包管理、代理和公共 SDK，不构建官方 MOD。官方 MOD 的源码、测试、单项构建和签名位于 Gitee [`pal4plus-mods` 的 `host-v2` 分支](https://gitee.com/betesla/pal4plus-mods/tree/host-v2)。第三方应只使用 `include/pal4mods/` 公共头文件，不能绑定官方 MOD 的私有桥接。

运行关系可简化为：

```text
PAL4Mods.exe / mods/cli.exe  ->  安装、信任、启停、配置、排序与更新
PAL4.exe -> d3d9.dll -> mods/modhost.dll -> 已启用的原生 MOD DLL
PAL4.exe 资源读取 -> 已启用内容 MOD 的覆盖文件 -> 原版 CPK/散装资源回退
```

MOD 包用 `mod.json` 声明作者、ID、版本、游戏兼容范围、文件和签名。每个 ID 独立保存版本、启用状态与设置；升级/回滚在下次启动生效。原生注册、资源优先级和运行时事件顺序分别遵守依赖关系与玩家管理器顺序，具体见下文。

## 选择 MOD 类型

| 需求 | `kind` | 工程与入口 |
| --- | --- | --- |
| 替换视频、脚本或其他资源 | `content` | 将原游戏相对路径放在 `files/gamedata/`，不含 DLL |
| 帧、输入、渲染或游戏事件 | `native` | Win32 x86 DLL，导出 `pal4_mod_register_v1` |
| 可配置增强 | `native` 或 `content` | 在 `mod.json` 声明 `panel` 与设置；原生插件可订阅实时设置 |
| 官方内置功能 | `official` | 仅官方构建使用；第三方不得占用 `pal4plus.*` ID |

一个 MOD 应只包含玩家能够独立理解、启用、升级和卸载的一组能力。内容替换与原生逻辑可以拆成两个 MOD；确实需要配合时使用显式依赖，不要假定另一个 MOD 一定存在或先加载。

## 建立工程与清单

在作者 SDK 根目录使用 `tools/p4mod.py`。`init` 会复制示例、许可和原生工程骨架：

```powershell
python tools/p4mod.py init content .\my-content
python tools/p4mod.py init native .\my-plugin
python tools/p4mod.py init panel .\my-panel
```

修改模板 `mod.json`：

- `id` 使用作者自己的稳定小写 ID，例如 `author.camera_tools`；不要使用保留的 `pal4plus.*`。
- `version` 使用 `X.Y.Z` 数字版本。每次发布新内容都递增版本；不要用相同版本覆盖不同文件。
- `kind` 选择 `content`、`native` 或受限的官方 `official`；`supports` 声明兼容的游戏 build ID。
- `files` 由打包器根据 payload 生成；`entry` 指向 `bin/` 内的原生 DLL。内容包不声明 DLL 入口。
- 原生包可声明 `claims` 排他能力、`required_hooks` 所需宿主 hook、`panel` 与设置。Hook 名必须来自目标宿主 SDK；声明 hook 不会替代注册事件回调。
- `conflicts` 用于声明不应同时启用的 MOD；需要的基础 MOD 用 `dependencies`，不要用冲突声明模拟依赖。公开的冲突关系以 `mod-catalog` 分支的 `conflicts.json` 为准：管理器会拉取并缓存它，在启用、加载、安装与回滚时拒绝同组 MOD 同时生效。可以通过「MOD 冲突申报」表单或直接 PR 编辑该文件登记；更新清单里的 `conflicts` 不生效，只作为临时的申报线索。
- `homepage`、`update_url`、反馈和赞助链接使用稳定 HTTPS 地址。不要把 token、密码或作者私钥写进清单或包。

### 声明依赖与加载顺序

`dependencies` 是可选数组，每项必须包含依赖 `id` 和含等号的最低 `min_version`；`load_order` 可省略或设为 `before` / `after`：

```json
"dependencies": [
  { "id": "author.base_library", "min_version": "1.2.0" },
  { "id": "author.ui_helpers", "min_version": "2.0.0", "load_order": "before" }
]
```

最低版本是包含该版本的下限：例如 `1.2.0` 接受 `1.2.0` 或更高版本。每个依赖 ID 只能出现一次；不能自依赖，不能用无效 ID。打包器最多接受 128 项。清单检查只验证单个包的字段，无法预知其他包的版本或跨包循环。

普通安装不会自动下载、安装或启用依赖。可以先把 dependent 安装为停用状态；启用前，所有直接和传递依赖都必须已安装、已启用且达到最低版本。管理器会显示未满足原因，`mods/cli.exe mod <PAL4.exe> list --json` 也会为每个条目输出 `dependency_issue`（空字符串表示无依赖问题）。先单独安装缺失依赖，升级过低版本或启用已停用依赖，再启用 dependent。

`load_order` 是相对于该条目所声明的 dependency：

- `before` 表示声明依赖的 MOD 在资源覆盖和运行时回调顺序中排在 dependency 前面。
- `after` 表示它排在 dependency 后面。
- 省略时不添加额外的资源/回调顺序约束，继续遵循玩家在管理器中的优先级。
- 原生 DLL 注册始终先注册依赖、再注册 dependent，与 `load_order` 无关。

停用或卸载某依赖前，先停用所有启用中的 dependent。升级/回滚会重新验证受影响的传递依赖；不满足时操作会失败且不保存新状态。管理器会拒绝违反显式顺序或产生激活依赖循环的启用/移动操作。已停用的包不约束活动 MOD；恢复历史循环状态时可逐个停用阻塞项以解除循环。

## 内容 MOD 与 Bink 视频

内容文件保留游戏读取的相对路径，例如：

```text
my-content/
  mod.json
  files/
    gamedata/
      video/
        END1.bik
```

Bink 替换包使用 `files/gamedata/video/<游戏请求的原文件名>.bik`。只放入要替换的视频，不要重打 `VideoA.cpk` / `videob.cpk`，也不要把 CPK 内的路径误当作 MOD 路径。同名文件按玩家的启用顺序选择；未提供、MOD 停用或替换文件无法打开时回退到原版视频。用实际原版游戏播放完整视频检查画面、时长、声音与返回流程；打包成功不是播放验证。

其他内容包同样按原版资源相对路径放入 `files/gamedata/`。不要覆盖整个 CPK 来替换一个资源。先用 `inspect` 检查包，再在隔离的游戏副本里安装和验证。

若目标宿主包含 Miles 音频覆盖层，配音可按游戏请求的文件名放在
`files/gamedata/PALSound/`，例如 `files/gamedata/PALSound/40858.mp3`；只接受 `.mp3` /
`.wav`。命中时宿主把文件名指向包内文件，游戏目录里的原版 mp3 保持不变，停用 MOD 即恢复
原配音。旧宿主没有这一层，包内 mp3 不会生效。BGM 的虚拟文件名不适用按路径覆盖；音频
也不做内容校验，坏文件只会让对应声音缺失。实机必须逐句听配音，不能用 `inspect` 代替。

部分对白的语音参数为空或不是单个数字，原版不会发声。0.3.23 起，宿主在 `giTalk`
回调里按台词文本查表，命中后把语音号替换为表里的编号，再由上面的音频覆盖层从
`files/gamedata/PALSound/<语音号>.mp3` 播放。内容包把表放在
`files/gamedata/dialogue_voice/` 下任意 `.tsv` 文件，所有已启用 MOD 的表会合并；表为制表符
分隔，`#` 开头和空行为注释，每行五列：`语音号<TAB>文本hex<TAB>前一句hex<TAB>说话人hex<TAB>显示用文本（可省）`，
文本按 GBK 字节写成十六进制并去掉空白和富文本标签。语音号 `0` 表示原文即静默；原本就是
单个纯数字语音号的台词保留原版配音。逐句结果写入 `mods/dialogue_voice_lookup.log`，
完整规则见仓库 `docs/mod_author_guide.md`。

## 原生插件、面板与宽屏

原生 MOD 使用 Win32 x86 工具链。SDK 模板带有 `.def` 导出文件和 CMake 文件；DLL 通过未修饰名称 `pal4_mod_register_v1` 注册。遵守头文件中的 ABI、`struct_size` 检查和回调生命周期：传入回调的数据不应在回调返回后保存；全局表、函数指针与需要跨事件的状态需由 MOD 自己按宿主生命周期管理。多个插件共享 hook / 事件时，不要互相安装同一个底层游戏 hook。

面板字段需使用稳定 ID、可读名称、正确类型、范围、默认值及说明。实时设置只在支持实时回调的字段上声明；验证前置拒绝、后置应用和重启持久化。普通事件按玩家启用 MOD 的顺序分发；同一相位按订阅顺序调用。按键前置回调非零会消费该输入。异常会记录到宿主日志，作者仍需验证插件是否保持正确状态。

第三方宽屏提供者可以是作者自己的签名 `native` MOD，声明：

```json
"feature": "widescreen"
```

并通过 `include/pal4mods/official_features.h` 的 `Pal4WidescreenV1`、`PAL4_FEATURE_WIDESCREEN_V1` 与宿主 `offer_feature` 接口注册完整适配器。注册前检查 `host->struct_size >= PAL4_MOD_HOST_V1_FEATURE_SIZE` 和 `offer_feature` 是否存在；适配表的存储需保持到进程退出，所有必需回调均实现，布局事件版本为 1。布局经 `PAL4_MOD_EVENT_UI_LAYOUT` 订阅。宽屏提供者要统一处理渲染、输入映射、小地图、战斗浮字和字体，不能只拉伸一张背景图。具体接口实现可读 SDK `examples/widescreen/`，但示例不是完整 HUD。

同一时刻只能有一个宽屏 provider 生效。启用另一项会切换当前 provider；停用当前项不会自动选择替代项，重启游戏后生效。第三方 native feature 不因此获得其他官方 feature 的私有 API。

### 原生 MOD 的运行库与 ABI

宿主、管理器和 `modhost.dll` 静态链接 CRT；玩家的 `msvcp140.dll` 却可能仍是旧版（如 2017 年 14.1x），不要假设对方安装过新版 VC++ 运行库。

- 推荐 DLL 静态链接 CRT（SDK CMake 模板已把 `CMAKE_MSVC_RUNTIME_LIBRARY` 设为 `/MT` 对应值），对外只导出 C ABI 的 `pal4_mod_register_v1`。
- 必须动态链接 CRT（`/MD`）时，不要跨模块使用新版 STL 同步对象。MSVC 14.40（VS 2022 17.10）起 `std::mutex` 构造函数为 `constexpr`，静态 mutex 零初始化后直接调用 `_Mtx_lock`；旧运行库会按旧布局解引用空指针崩溃。改用 `SRWLOCK` / `CRITICAL_SECTION`，或定义 `_DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR` 恢复运行期构造。
- 打包前检查导入表：`dumpbin /imports <mod>.dll`。动态依赖 `MSVCP140.dll` 且出现 `_Mtx_lock` 却没有 `_Mtx_init_in_situ`，说明构建产物需要 `msvcp140.dll` ≥ 14.40.33807.0。
- 宿主加载原生 MOD 前会检查动态 CRT 依赖和当前 `msvcp140.dll` 版本；低于 14.40 时不加载该 MOD，并在 `mods/mod_host.log` 写 `mod_runtime_warning` / `mod_load_error`，提示玩家安装最新 Microsoft Visual C++ 2015–2022 Redistributable (x86)。玩家侧检查：`(Get-Item "$env:WINDIR\SysWOW64\msvcp140.dll").VersionInfo.FileVersion`（32 位系统用 `System32`）。

## 构建、签名与更新包

在 SDK 根目录操作。内容包无需编译 DLL；原生示例在 Win32 下构建。以 `init native` 或 `init panel` 生成的项目为例：

```powershell
cmake -S .\my-plugin -B .\my-plugin\build -A Win32
cmake --build .\my-plugin\build --config Release --parallel 4
New-Item -ItemType Directory -Force .\my-plugin\files\bin | Out-Null
Copy-Item .\my-plugin\build\Release\p4mod_panel.dll .\my-plugin\files\bin\
```

此命令对应 `init panel` 模板，其 `mod.json` 的 `entry` 为 `bin/p4mod_panel.dll`。若使用 `init native`，应复制 `p4mod_native.dll` 并使 `entry` 与其一致。

首次为作者生成签名密钥时，把密钥放在工程和 `files/` 之外。先创建父目录；`keygen` 不会替作者创建密钥目录：

```powershell
New-Item -ItemType Directory -Force .\private, .\artifacts | Out-Null
python tools/p4mod.py keygen .\private\author.p4key
```

命令仅在目标文件不存在时创建密钥并打印公钥。同一 MOD 的后续版本沿用原私钥；作者自助目录中的新 MOD 也要使用入驻时登记的密钥。私钥仅用于本机签名，绝不能放入版本库、`files/`、ZIP、Issue、日志或聊天。签名原生包必须有公钥和签名；内容包可以不签名，但一旦签名，后续版本就必须沿用该身份。

打包时把所有运行文件放在 `files/`，并将 ZIP 放在该目录之外：

```powershell
python tools/p4mod.py pack .\my-plugin\mod.json `
  --files .\my-plugin\files `
  --private-key .\private\author.p4key `
  --output .\artifacts\my-plugin-1.0.0.p4mod.zip
python tools/p4mod.py inspect .\artifacts\my-plugin-1.0.0.p4mod.zip
```

仅用于本地导入或其他允许无签名来源的内容包可省略 `--private-key`；作者自助目录内的内容包也必须签名。`inspect` 检查包路径、大小、哈希、文件列表及签名；它不验证游戏内效果。准备 HTTPS 更新时，包和更新清单必须发布到稳定 URL：

```powershell
python tools/p4mod.py feed .\artifacts\my-plugin-1.0.0.p4mod.zip `
  --url https://example.org/releases/my-plugin-1.0.0.p4mod.zip `
  --private-key .\private\author.p4key `
  --output .\artifacts\update.json
```

`--url` 是玩家下载 MOD ZIP 的 HTTPS 直链，不是 `update.json` 地址。命令生成 `update.json`；签名包还会生成 `update.json.sig`。将 ZIP、JSON 和 `.sig`（如有）上传到作者控制的 HTTPS 发行位置，并在清单的 `update_url` 填写 `update.json` 的稳定地址。feed 与签名 ZIP 使用同一作者密钥。通过公开下载地址验证 `inspect`、安装、更新与回滚。不要将宿主仓库自己的凭据用于 MOD 发布。

## 作者自测与目录收录

在独立的测试游戏目录中验证，避免污染玩家游戏、存档或正在运行的 PAL4。游戏目录至少需要目标 RW 1.1 `PAL4.exe` 和原版资源。`PAL4Mods.exe` 的“MOD 管理”支持本地导入；命令行等价操作如下：

```powershell
$game = 'D:\PAL4-test\PAL4.exe'
$cli = Join-Path (Split-Path -Parent $game) 'mods\cli.exe'
& $cli mod $game inspect .\artifacts\my-plugin-1.0.0.p4mod.zip
& $cli mod $game install .\artifacts\my-plugin-1.0.0.p4mod.zip --trust-key '<keygen 输出的公钥>'
& $cli mod $game enable 'author.my_plugin'
& $cli mod $game list --json
& $cli mod $game launch --wait
```

只有首次安装签名包需要确认作者公钥；用 `inspect` 对照公钥后再加 `--trust-key`。无签名内容包省略该参数。测试完毕通过 `disable` / `uninstall` 单独清理测试包，游戏目录和数据仍保持隔离。

每次实机验证都记录：游戏 EXE 指纹、宿主/SDK 版本、MOD ID 与版本、启用/优先级、实际进入的场景或影片、结果和相关日志。检查 `<游戏目录>/mods/mod_host.log` 中宿主和插件注册信息；内容覆盖检查 `mods/loose_file_load.log`；依赖问题可查看管理器提示或 CLI `dependency_issue`。UI、hook 安装或媒体播放需要真实游戏验证，不能用 `pack` / `inspect` 结果替代。

## 作者入驻与自助发布

首次入驻或申请迁移既有 MOD，任选 [Gitee（入驻表单）](https://gitee.com/betesla/pal4_inject/issues/new?template=mod-submission.yml) 或 [GitHub（入驻表单）](https://github.com/betesla/pal4_inject/issues/new?template=mod-submission.yml)，不必重复提交。已经开过入驻 Issue 的作者，可直接在原 Issue 补充迁移名单。

### Gitee 无模板时的填写字段

上方链接直达「MOD 作者入驻」表单。若未加载，可[新建普通 Issue](https://gitee.com/betesla/pal4_inject/issues/new)，标题填 `[MOD 作者入驻] 你的显示名`，正文复制下面的字段并填写；无需转到 GitHub。

```text
作者 ID：
作者显示名：
作者主页：
作者目录 HTTPS 直链：
MOD ID 前缀（以句点结尾）：
签名公钥（完整十六进制）：
要迁移的已收录 MOD（可选，每行一项）：
MOD ID | 原签名公钥 | 当前更新清单 HTTPS 地址
```

仅提交公钥，不要提交私钥。

### 新作者：首次入驻

1. 按上方入口申请入驻一次，登记作者 ID、显示名、主页、作者目录 HTTPS 直链、以句点结尾的 MOD ID 前缀及签名公钥。不得提交私钥。
2. 向已登记的 HTTPS 地址发布 UTF-8 作者目录。格式为 `{"schema":1,"entries":[...]}`；每项填写 `id`、`name`、`description`、`update_url`，建议加 `version` 和 `size`（下载 ZIP 的正整数总字节数，可从 `update.json` 复制），以免管理器逐条查询大小；`homepage` 可选。ID 必须属于登记的前缀，更新地址须是无需登录的 HTTPS 直链；不要在作者目录重复填写作者身份或公钥。目录 JSON 不需要签名。
3. 发布签名 ZIP 和稳定地址上的 `update.json`、`update.json.sig`，三者对应同一个 MOD；原生包、内容包均用登记的作者私钥签名。先自测，再把条目加到自己的目录，后续新 MOD 不用逐项提 Issue。
4. 更新时递增版本，保持 ID、公钥和单项更新地址不变，发布新 ZIP、更新清单及其签名；同时更新作者目录中的 `version` 和 `size`。下架从自己的目录移除条目，不会卸载玩家已安装的 MOD。更换登记目录地址、前缀或公钥时联系目录维护者。

作者目录示例（假设登记的前缀为 `author.`；替换域名、ID、版本号及 ZIP 字节数）：

```json
{
  "schema": 1,
  "entries": [
    {
      "id": "author.my_plugin",
      "name": "我的 MOD",
      "description": "说明功能、用途或兼容限制。",
      "version": "1.0.0",
      "size": 123456,
      "update_url": "https://example.org/pal4/my_plugin/update.json"
    }
  ]
}
```

### 已收录作者：接管既有 MOD

1. 把要接管的 MOD 加入作者目录，沿用原 MOD ID、签名公钥、更新地址及已有签名 ZIP；迁移本身无需重打或重签。可参考[北风7P 的作者目录](https://gitee.com/betesla/pal4plus-mods/raw/host-v2/author-catalog.json)。
2. 任选上方一个入口填写「要迁移的已收录 MOD」；有原入驻 Issue 的直接补充在那里。附上逐项的 MOD ID、公钥和更新清单 URL。同一前缀用了多把公钥时，先接管与入驻公钥匹配的 MOD；其他仍保留为中央单项条目，不要更换已安装 MOD 的旧密钥。
3. PAL4Mods 0.3.11 读取 `mod-catalog` 分支的 [`catalog-v3.json`](https://gitee.com/betesla/pal4_inject/raw/mod-catalog/catalog-v3.json)，格式仍是 `schema: 1`。维护者核对目录、ID、公钥、更新地址及签名前，旧条目仍在 v3 的 `entries`；校验通过才从 v3 移除已接管的条目。冻结的 [`catalog-v2.json`](https://gitee.com/betesla/pal4_inject/raw/mod-catalog/catalog-v2.json) 仅供 0.3.10 及更早版本读取，不随迁移修改。
4. 接管后直接在作者目录新增、升级或下架。发布升级时先发新 ZIP 与签名更新清单，再同步更新条目的 `version` 和 `size`；从作者目录移除条目只会下架，不会卸载已安装的 MOD。

目录收录不代表官方验收。作者自行负责游戏内验证，并在发布页说明支持版本、已知问题以及分发许可。完整示例见[作者指南](https://github.com/betesla/pal4_inject/blob/main/docs/mod_author_guide.md#作者入驻与自助发布)。

## 代码与资源参考

新版作者 SDK 将离线索引与审核源码放在同一个 SDK ZIP 中：`reference/INDEX.md` 和 `reference/source/` 同级。索引说明函数地址、证据状态及对应源文件；先搜索索引，再按链接打开已审核源码。也可从 SDK 根目录运行：

```powershell
python tools/p4mod.py find "输入" --limit 15
python tools/p4mod.py find PAL4_MOD_EVENT_SETTING
```

参考源码用于定位和理解 ABI 边界，不保证可以直接复制；要验证自己的兼容 build、指针生命周期和调用线程。机器索引不替代原版二进制验证。

### 官方剧情 MOD： 《色关：帐里人》0.1.6

《色关：帐里人》的实际 MOD ID 是 `beifeng7p.dream_trial`。其作者工程在 [`pal4plus-mods` 的 `dream-trial-v0.1.6` 分支](https://gitee.com/betesla/pal4plus-mods/tree/dream-trial-v0.1.6/source/content/beifeng7p.dream_trial)，可对照 `build.py`、`briefing.cs.inc`、`scene_entry.cs.inc`、`dream_room.py`、`camera.py`、`deity_boss.py`、`dialogue_audio.py` 和 `scene_music.py` 的职责分层。该固定版本是剧情脚本/资源组织实例，不代表其它版本、地图、启动器或玩家当前安装状态。

第三方 SDK 只提供宿主公开 C ABI；官方目录插件的私有桥接属于官方 MOD 工程，不应作为第三方依赖。有关具体发布目录与当前示例，见 Gitee [`pal4plus-mods` 的 `host-v2` 分支](https://gitee.com/betesla/pal4plus-mods/tree/host-v2)。

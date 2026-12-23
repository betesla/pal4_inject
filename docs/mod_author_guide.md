# PAL4Plus MOD 作者指南

## 选择实现方式

将 SDK 中的 `skills/pal4-mod-author` 文件夹放入 Codex 的用户 Skill 目录后，可用 `$pal4-mod-author` 调用。先把 MOD 工程和解压后的 SDK 路径交给 AI，或设置 `PAL4PLUS_SDK` 指向 SDK 根目录。

在管理器侧栏打开「MOD 开发」，点击「复制给 AI」可一次复制 Skill、SDK 和参考源码的地址。本地验收可以用命令行检查、导入、启用、设置和卸载测试包。 [命令行手册](mod_cli.md)

获取 0.3.8 作者 SDK：[GitHub 发行页](https://github.com/betesla/pal4_inject/releases/tag/v0.3.8) · [Gitee 同版发行页](https://gitee.com/betesla/pal4_inject/releases/tag/v0.3.8)。SDK ZIP 已合并作者 Skill、工具、示例和审核参考源码：`reference/INDEX.md` 与 `reference/source/` 位于同一 SDK 目录，不需另下源码压缩包。官方 MOD 示例实现和单项构建位于[独立 MOD 仓库](https://gitee.com/betesla/pal4plus-mods/tree/host-v2)，例如[《色关：帐里人》v0.1.6 源码](https://gitee.com/betesla/pal4plus-mods/tree/dream-trial-v0.1.6/source/content/beifeng7p.dream_trial)；其中的官方私有桥接不等同于 SDK 对第三方作者提供的公共接口。

| 需求 | 包类型 | 工程入口 |
| --- | --- | --- |
| 资源替换、内容覆盖 | `content` | 按游戏资源路径放进 `files/gamedata/` |
| 帧、输入或渲染事件 | `native` | Win32 x86 DLL 与 `pal4_mod_register_v1` |
| 带菜单配置的增强 | `native` 或 `content` | 在 `mod.json` 声明 `panel`。原生模块可订阅实时设置 |

官方适配器用 `official`，第三方发布使用内容包或原生包。第三方原生包可以声明 `"feature": "widescreen"`，提供与官方宽屏适配器相同的 `Pal4WidescreenV1` 接口；其他官方 feature 仍不对第三方开放。确认管理器显示的游戏版本与 EXE 指纹后，可以在 SDK 的 `reference/INDEX.md` 搜索原版函数，也可以直接查询机器索引：

Manifest 可选声明 `dependencies` 数组，每项含依赖 MOD 的 `id` 与含等号的最低 `min_version`，可选 `load_order: "before" | "after"`。宿主不会在后台自动下载依赖；在启动器勾选缺少依赖的 MOD 时，已安装但未启用的传递依赖会提示一并启用；未安装或版本过低的传递依赖若在目录中有条目，会弹窗列出目录名称、ID、版本和作者，确认后下载安装并自动继续启用（找不到来源时才转到「官方目录」）。启用前仍需满足所有传递依赖的最低版本。`load_order` 只约束资源和回调相对顺序；原生注册总是依赖优先。打包器只检查单包字段格式，宿主在启用时检查活动依赖图、循环和版本状态。

```powershell
python tools/p4mod.py find "输入" --limit 15
python tools/p4mod.py find 0x00401000
python tools/p4mod.py find PAL4_MOD_EVENT_SETTING
```

研究记录提供原版 x86 地址、证据状态、重建符号和已审核源码位置。SDK 条目对应现有公共回调。0.3.8 合并 SDK 中，审核源码位于 `reference/source/`，索引位于同级的 `reference/INDEX.md`。原版地址及重建代码中的类和数据布局不能替代对目标二进制与公共 ABI 的验证。

## 最短工作流

以下命令从解压后的 SDK 根目录运行，需要 Windows Python 3.10+，原生示例另需 CMake 和 MSVC Win32 工具链。

```powershell
python tools/p4mod.py init panel ./my-mod
cmake -S ./my-mod -B ./my-mod/build -A Win32
cmake --build ./my-mod/build --config Release --parallel 4
New-Item -ItemType Directory -Force ./my-mod/files/bin | Out-Null
Copy-Item ./my-mod/build/Release/p4mod_panel.dll ./my-mod/files/bin/
python tools/p4mod.py keygen ./author.p4key
python tools/p4mod.py pack ./my-mod/mod.json --files ./my-mod/files --private-key ./author.p4key --output ./my-mod.p4mod.zip
python tools/p4mod.py inspect ./my-mod.p4mod.zip
```

首次生成密钥后在后续版本复用原私钥。把私钥保存在 MOD 文件目录及版本库之外，发布包只包含公钥和签名。将模板中的 ID、作者、介绍、主页和版本替换成自己的资料。内容包执行 `init content`，整理 `files/gamedata` 后使用同一打包命令。未签名的本地内容包可以省略 `--private-key`。

每个补丁使用自己的 MOD ID 和 `files/gamedata/` 目录树。管理器安装时把包中的 `gamedata/` 解压到对应的 `mods/packages/<MOD ID>/versions/<版本>/`，玩家可逐项启停和排序。

用 PAL4Plus 管理器导入 ZIP、确认作者公钥指纹、启用 MOD，然后通过游戏原入口启动。打开配置面板进行实际验证。修改后提高版本号、重新打包并导入，检查每个 MOD 单独更新和回滚的结果。没有任何官方增强时，也要验证 MOD 可以与纯宿主启动。

### 替换一段 Bink 视频

用 `content` 包，把可在原版播放的 Bink 视频按原名放到 `files/gamedata/video/`，例如 `files/gamedata/video/END1.bik`。这里使用游戏要播放的文件名，不用原 CPK 名，也无需附带或重打 `videob.cpk`。一个包可以替换多段；同名资源按启用 MOD 的优先级选取，未找到或打开失败时继续使用原版。配额按媒体计算。非系统编码路径如无法取得可用的短路径，会回退到原版视频。

### 替换配音

包含 Miles 音频覆盖层的宿主支持用内容包替换配音。把文件按游戏请求的原名放到
`files/gamedata/PALSound/`，例如 `files/gamedata/PALSound/40858.mp3`；只接受 `.mp3`
和 `.wav`，路径规则与其他 `gamedata/` 覆盖相同。命中时宿主把 Miles 的文件名指向包内文件，
游戏目录里的原版 mp3 不会被改写；停用 MOD 后恢复原版配音。旧宿主没有这一层，包内 mp3
不会生效。BGM 使用的虚拟文件名不适用这种按路径覆盖，音乐仍按原版播放。音频不做内容
校验，损坏文件只会让对应声音缺失，不会自动回退。

### 为无语音号的台词补充配音（文本查表）

部分对白的语音参数为空（或不是单个数字），原版播放时没有声音。支持该接口的宿主会在 `giTalk` 回调里按台词文本查表：命中则把语音号换成表里的编号，再由 Miles 音频覆盖层从内容包取 `files/gamedata/PALSound/<语音号>.mp3`；结果逐句写入 `mods/dialogue_voice_lookup.log`（`hit` / `silent` / `miss` / `no_match` / `ambiguous`）。

内容包把表放在 `files/gamedata/dialogue_voice/` 下任意 `.tsv` 文件，所有已启用 MOD 的表都会合并；新增配音包只需放入自己的表与 mp3，不必改宿主。表为制表符分隔，`#` 开头与空行为注释，每行五列：

`语音号<TAB>文本hex<TAB>前一句hex<TAB>说话人hex<TAB>显示用文本（可省）`

- 文本、前一句、说话人都按 GBK 字节写成十六进制；文本和说话人存放前去掉空白与 `<colour ...>`、`<dc0>` 等富文本标签。
- 语音号 `0` 表示原文即静默，宿主不改写语音号、不播放。
- 运行时文本形如 `说话人：台词`。宿主先按台词文本匹配；重复文本先按说话人区分，再按最近出现的「前一句」区分；仍无法区分时保持静默并记录 `no_match` / `ambiguous`。
- 脚本里原本就是单个纯数字语音号的台词保留原版配音，不会被表覆盖；多值（如 `44681; 45692`）或其他非数字语音号视为无效并参与查表。
- 该查表层由 0.3.23 加入。旧宿主没有这一层，表和 mp3 只是随包分发，不会发声；依赖它的配音包请在发布说明标明最低宿主版本 0.3.23。

### 媒体配额

所有资源共用 8.5 GiB 展开总额，不按文件类型分类。压缩包文件本身不超过 8768 MiB。

自 0.3.26 起，大包可在清单中设置 `"min_host_version": "0.3.26"`。旧版管理器不识别该字段，请在作者目录简介中明确提示先升级管理器。下载链接可指向不同于清单站点的 HTTPS Release 资产；上传后先确认匿名下载的字节数与 SHA-256，再更新签名清单。

将原有附属包并入新版时，签名主包可声明 `"replaces": ["author.old_assets"]`。只处理上一版本直接依赖、同签名、内容类型、未被其他已安装 MOD 引用的包。与新版依赖重叠、自引用、重复 ID 均无效。未确认归属或有共享引用的包保留。退出游戏后升级，旧资源随主包归档，回滚时校验并恢复。无需更换主包 ID、作者密钥或更新源。


## 原生和配置接口

### 原生 MOD 的运行库与 ABI

宿主、管理器和 `modhost.dll` 均静态链接 CRT，不要求玩家安装特定 VC++ 运行库；但原生 MOD 是独立 DLL，运行库依赖由作者负责。玩家的 `msvcp140.dll` 可能很旧（例如 2017 年的 14.1x），不要假设对方装过新版运行库。

- 推荐整个 DLL 静态链接 CRT（CMake 设置 `CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"`，即 `/MT`）。SDK 示例默认采用静态 CRT；对外只暴露 `pal4_mod_register_v1` 的 C ABI，不跨 DLL 传递 C++ 对象。
- 若必须动态链接 CRT（`/MD`）：
  - MSVC 14.40（VS 2022 17.10）起 `std::mutex` 构造函数改为 `constexpr`，静态 mutex 直接零初始化并调用 `msvcp140.dll` 的 `_Mtx_lock`；旧运行库按旧布局解释会空指针崩溃。不要跨模块依赖这类新版 STL ABI：优先改用 Win32 `SRWLOCK`（`SRWLOCK_INIT` 静态初始化）或 `CRITICAL_SECTION`，或定义 `_DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR` 恢复运行期构造（导入表会重新出现 `_Mtx_init_in_situ`）。
  - 打包前用 `dumpbin /imports <你的.dll>` 检查：若导入 `MSVCP140.dll` 且能看到 `_Mtx_lock` 却看不到 `_Mtx_init_in_situ`，就是命中了上述新布局；只有玩家 `msvcp140.dll` 版本不低于 14.40.33807.0 时才安全。
- 宿主加载原生 MOD 前会解析其导入表：依赖动态 CRT 且 `msvcp140.dll` 低于 14.40.33807.0 时不加载该 MOD，在 `mods/mod_host.log` 写 `mod_runtime_warning` / `mod_load_error`，并以 `message=install the latest Microsoft Visual C++ 2015-2022 Redistributable (x86)` 提示玩家更新运行库，避免首次对白崩溃。启动时 `host_runtime msvcp140=...` 可用来核对玩家环境，崩溃报告文本包含 `msvcp140_path` / `msvcp140_version`。

### 宽屏实现

签名原生包在清单中声明 `"feature": "widescreen"`，并在注册阶段检查 `host->struct_size >= PAL4_MOD_HOST_V1_FEATURE_SIZE` 和 `host->offer_feature`，通过 `PAL4_FEATURE_WIDESCREEN_V1` 提供 `include/pal4mods/official_features.h` 中完整的 `Pal4WidescreenV1` 表。表及函数须保持到进程退出，所有回调均必填，`layout_event_version` 为 1；布局通过 `PAL4_MOD_EVENT_UI_LAYOUT` 订阅。宿主使用同一适配器处理渲染、鼠标映射、小地图、战斗浮字和字体，因此必须保证这些坐标与自己的布局一致。该能力依赖新宿主，旧宿主不会接受第三方提供者。声明所需 `required_hooks` 并在对应游戏版本实际验证。

SDK 的 `examples/widescreen` 演示独立适配器、鼠标坐标映射和「开始游戏」按钮位置调整。这是接口示例，不是完整的宽屏 HUD。玩家已选择一个宽屏提供者时，安装另一个不会自动切换；在管理器里启用新提供者才会切换。

同一时间只能启用一个宽屏实现；启用另一个时管理器自动关闭当前实现。切换从下次启动生效；停用不会自动选择替代项。旧状态中多个提供者同时启用时，按玩家排序选择首个通过清单筛选的提供者；若其注册失败，不会自动回退。原生 MOD 的签名、作者公钥确认和版本兼容要求不变。

SDK 头文件是 `include/pal4mods/host.h`。Win32 x86 DLL 使用 `__cdecl`，通过 `.def` 导出未修饰的 `pal4_mod_register_v1`，验证 ABI 与结构大小后注册回调。成功返回 1。回调在游戏安全阶段由宿主调用。按键前置回调返回非零表示消费此按键，设置前置回调返回非零表示拒绝，渲染和帧通知仅提供观察时机。消息和设置值都是 UTF-8，回调参数在返回后失效。

宿主在每个事件阶段按「已安装 MOD」列表从上往下调用，同一 MOD 中按订阅顺序调用。按键被前置回调消费时，后续监听与游戏处理停止。设置事件只发给该字段所属的 MOD，前置回调拒绝或抛出异常时保留原值。其他回调异常会写入宿主日志，该 MOD 保持注册，监听顺序继续。玩家调整 MOD 顺序或启停后，下次启动游戏生效。

CS 可用 `giGetVisibleObject("P4M:author.mod_id:query")` 同步向原生 MOD 查询私有布尔值。原生侧订阅 `PAL4_MOD_EVENT_SCRIPT_QUERY`（10）的 `PAL4_MOD_BEFORE`，检查 `event->key`，得到包含 `P4M:` 前缀在内的完整、可打印 ASCII 键。键仅在本次回调中有效。请用本 MOD 的 ID 命名并只响应自己的键；按玩家 MOD 顺序，第一个非零返回值表示真，其余情况为假。普通对象名仍按原版查询。不需要创建对象或占用游戏变量；接口由 0.3.22 加入，目前仅支持宿主识别的 RW 1.1（含同代码的 4 GB 版），旧宿主会拒绝订阅，CS 端应允许查询为假、保留基本功能。

有序阶段包括 `PAL4_MOD_EVENT_BOOTSTRAP` 的 `PAL4_MOD_BEFORE`，在原版游戏启动时派发一次。UI 或输入相关工作可放到 `PAL4_MOD_EVENT_SESSION_READY` 的 `PAL4_MOD_AFTER`，它在游戏线程的第一次输入处理前派发一次。`PAL4_MOD_EVENT_UI_LAYOUT` 的 `BEFORE` 和 `AFTER` 在同一游戏 UI 线程依次执行，每个阶段独立按玩家排序。需要按玩家排序衔接其他布局时，订阅相同阶段。使用 `include/pal4mods/ui_layout.h` 中的事件数据和几何接口，窗口与几何访问限当次回调。读取 `event->payload` 前检查 `event->struct_size >= PAL4_MOD_EVENT_V1_PAYLOAD_SIZE`。接受早期宿主的原有事件时，用 `PAL4_MOD_EVENT_V1_BASE_SIZE` 检查旧字段。

要查询另一 MOD 是否进入本次会话，先检查 `host->struct_size >= PAL4_MOD_HOST_V1_ACTIVE_SIZE` 以及 `host->is_mod_active`，再传入完整 MOD ID。注册期间结果尚未确定，查询返回 0。从启动回调开始，返回 1 表示内容 MOD 已被接纳或原生 MOD 已成功注册。禁用、被冲突排除、版本不兼容、加载或注册失败、安全模式下未加载的 MOD 均返回 0。查询是这一局启动时的快照，管理器后续改动不会改变当前结果。

如原生 MOD 依赖额外的宿主引擎入口，在签名清单的 `required_hooks` 数组中填写宿主钩子名称，例如 `["gi_talk", "audio_system_play_music"]`。管理器会拒绝未知或重复的名称。宿主汇总成功注册 MOD 的声明，再安装相应引擎入口。这个字段只请求宿主现有的入口，事件订阅仍需调用 `subscribe`。使用基础帧、按键、配置或 UI 布局事件时，可以省略此字段。内容包直接使用宿主的资源覆盖。

面板声明支持多个组，每组写 `title` 和 `fields`。字段使用固定的 `id`，并声明 `label`、`type`、`default` 和可选的 `help`。类型包括 `bool`、`int`、`float`、`slider`、`enum`、`text`、`keybind`。滑条用 `min`、`max` 和 `step`，枚举 `options` 由 `value` 与 `label` 组成。可用 `examples/panel/mod.json` 作示例。

在 Windows 管理器的「MOD 管理 → 设置」中，`text` 字段可加 `"file_picker": ["ttf", "ttc", "otf"]` 显示「浏览…」按钮。数组是文件选择器的扩展名筛选，填写不带点号的扩展名，空数组显示所有文件。选择文件后，以 UTF-8 绝对路径填入现有文本框。路径仍受 `max_length` 约束，点击「保存设置」后随现有设置存档。玩家可以手动填入或清空路径，取消文件选择会保留原值。旧版管理器和游戏内设置面板仍以文本框显示此字段。MOD 按原有字段 ID 读取字符串，并自行打开文件。

默认在下次启动时应用设置。标记 `"live": true` 的字段可由运行中的 MOD 接收。先在设置前置回调验证新值，接受后在后置回调应用。字段 ID 是存档式偏好的键，升级时保留同一字段的兼容值。把超出 SDK 能力的修改点反馈给宿主维护方，使用宿主仲裁注册和独占声明，确保与其他 MOD 共存。

## 反馈与赞助入口

在 `mod.json` 顶层按需声明 `feedback` 和 `sponsor`。每个对象可组合使用 `url`（HTTPS 链接）、`description`（说明文字）和 `image`（包内图片）。管理器在「已安装 → 操作」提供入口。两项都配置时，在同一窗口显示反馈和赞助。仅配置赞助时，按钮显示「赞助」。

```json
{
  "feedback": {
    "url": "https://example.org/my-mod/issues",
    "description": "请附上 MOD 版本和复现步骤"
  },
  "sponsor": {
    "description": "扫码支持作者",
    "image": "assets/sponsor.png"
  }
}
```

把图片放在打包目录的 `files/assets/` 中，按包内相对路径填写 `image`。支持 PNG、JPG 和 JPEG，每张最多 2 MiB，宽高各不超过 2048 像素。`pack` 把声明图片的大小和 SHA-256 加入文件清单。管理器在用户打开窗口时从已安装的版本读取并校验图片。用 `mod <PAL4.exe> inspect <ZIP>` 或 `list --json` 检查声明，导入后从「已安装」验证图片和链接展示。

## 更新源、签名与回滚

在需要在线更新的 `mod.json` 写入 `update_url`，指向作者控制的 HTTPS 清单，保留稳定地址。清单地址用直接路径，原生包的签名位于该路径加 `.sig`。原生 ZIP 中 `mod.sig` 是 Windows CNG P-256/SHA-256 产生的 64 字节原始签名，签名覆盖 `mod.json` 的原始字节；清单签名同样覆盖原始 JSON 字节。

```powershell
python tools/p4mod.py feed ./my-mod.p4mod.zip --url "https://example.org/releases/my-mod.p4mod.zip" --private-key ./author.p4key --notes-file ./changes.md --output ./update.json
```

在 GitHub Release、Gitee Release 或自己的服务器上先上传供玩家下载的 ZIP，再公开 `update.json` 及签名包对应的 `update.json.sig`。使用无需登录的 HTTPS 直链，确认清单里的包链接、大小和 SHA-256 与实际下载一致。从「MOD 管理 → 其他来源 → 网络安装」粘贴清单地址，即可测试安装。

管理器检查到新版后由玩家选择何时安装，退出游戏后切换安装版本。回滚从该 MOD 的历史版本中选择，适合确认兼容性问题。替换签名公钥时在管理器重新核对指纹。SPDX 声明和许可文件按源代码来源保留，SDK 新写示例与头文件使用 MIT，参考源码另附其自身许可。

原生包的 `supports` 列出逐一验证过的版本 ID，例如 `["pal4_rw_11"]`。独占能力需要写入已签名清单的 `claims` 并在注册阶段申请，管理器会拒绝同时启用声明相同独占标识的 MOD。公共 ABI 提供回调和仲裁。新的原版入口需要由宿主提供可测试的公共事件或操作。

原生 MOD 若另有直接修改原程序代码的操作，应在已签名清单的 `patch_ranges` 逐项声明覆盖区间。每项填写 `build`（`supports` 中的版本 ID）、`rva`（从 EXE 映像基址起算的偏移，至少 4096）和 `size`（修改字节数，大于 0）。偏移和长度使用 JSON 十进制整数，`rva + size` 至多为 4294967296，每包至多声明 256 项。相同版本的两个 MOD 若声明区间重叠，管理器会提示冲突。仅订阅宿主回调的 MOD 无需填写宿主自身接管的区间。

## 声明与登记 MOD 冲突

两个 MOD 不应同时启用时，需要让管理器和玩家知道。冲突关系**最终以 `mod-catalog` 分支的 [`conflicts.json`](https://gitee.com/betesla/pal4_inject/blob/mod-catalog/conflicts.json) 为准**；写在作者自己 JSON 里的冲突只是申报线索，不长期有效，也不代表官方认定。

### 可用的提交方式

1. **直接编辑官方冲突登记（推荐）。** 向 `mod-catalog` 分支提交 PR，在 [`conflicts.json`](https://gitee.com/betesla/pal4_inject/raw/mod-catalog/conflicts.json) 的 `entries` 中增加或修改一项。每项是一组不能同时启用的 MOD：

   ```json
   {
     "schema": 1,
     "entries": [
       {
         "id": "widescreen",
         "mods": ["pal4plus.widescreen", "aither.widescreen", "aither.widescreen_hd_redrawn"],
         "reason": "同一时间只能启用一个宽屏实现，画面布局与 HUD 处理互斥。"
       }
     ]
   }
   ```

   - `mods`：同组内任意两个 MOD 视为不能同时启用；填写官方目录中各项的 `id`，至少两个且不重复。
   - `reason`：面向玩家的一句话，说明为什么不能同时启用。
   - `id`：可选的稳定标识，便于在 Issue 与提交说明中引用同一项。

2. **提交冲突申报 Issue。** 任选 [Gitee 冲突申报表单](https://gitee.com/betesla/pal4_inject/issues/new?template=mod-conflict.yml) 或 [GitHub 冲突申报表单](https://github.com/betesla/pal4_inject/issues/new?template=mod-conflict.yml)，不必重复提交。请填写相关 MOD 的 `id`、冲突原因与表现（以及可选的环境和证据）；维护者核对后写入 `conflicts.json`。

3. **临时写在自己的 JSON 里。** 可以在签名清单 `mod.json` 的 `conflicts` 数组写入对方 MOD ID，管理器启用时会读取并拒绝冲突组合；也可以在更新清单（如 `update-v2.json`）里临时加 `"conflicts": ["对方 MOD ID"]`，用于帮助 pal4_inject 收录并转入 `conflicts.json`。这种写法**不是永久的**：更新清单里的 `conflicts` 管理器不会读取或拦截，只是给维护者的申报线索，最终仍以 `conflicts.json` 为准；写入 `conflicts.json` 后管理器会拉取并据此拦截。

### 哪些冲突管理器能自己判断

- 声明 `feature: "widescreen"` 的宽屏 MOD 同一时间只启用一个：勾选另一个时会先弹窗确认，再停用当前宽屏 MOD。
- 官方冲突登记 `conflicts.json`：同组任意两个 MOD 不能同时启用。管理器在打开「MOD 管理」页、刷新「官方目录」或运行命令行 `catalog` / `conflicts` 时拉取并缓存到 `mods/conflicts.json`（离线或拉取失败时沿用上次缓存）；启用、启动加载、安装/更新（默认启用的 MOD）与回滚都会检查相关 MOD，提示中包含 `reason`：在启动器勾选与已启用 MOD 冲突的项目时，会先弹窗列出将被停用的冲突 MOD 及原因，确认后切换；命令行 `enable`、安装与回滚则直接拒绝冲突组合。若旧状态中已有一组冲突的 MOD 同时启用，启动时只加载排序靠前的一个，另一个在「已安装」标为「冲突未加载」。
- 签名清单 `mod.json` 的 `conflicts`（任一方向声明即可）、独占 `claims` 有交集、同一游戏版本下重叠的 `patch_ranges`：启用时会被拒绝并给出冲突的 MOD 名称。
- 其余情况（覆盖同一份游戏资源、修改同一段剧情或界面但没有写进登记）管理器无法自动发现，请务必登记到 `conflicts.json`。

修正或移除已有登记：直接在 PR 中修改 `conflicts.json`，或用申报表单说明原因（移除时说明为什么已不再冲突）；维护者确认后生效。

### 骨骼姿势

在 `PAL4_MOD_BEFORE` 订阅 `PAL4_MOD_EVENT_SKELETON_POSE`（8）。读取前检查 `event->struct_size >= PAL4_MOD_EVENT_V1_PAYLOAD_SIZE` 及非空载荷，再校验 [`Pal4SkeletonPoseV1`](../include/pal4mods/skeleton_pose.h) 的 `struct_size`。宿主只接入标准 36 字节 HAnim 插值帧和 2–256 个节点；不处理子插值器或未知格式。

- `instance`、`clip` 是不透明标识，可能复用，不能解引用。`seconds` 是动画局部时间。同一骨架、同一时刻可多次回调，不要重复积分；换片、倒播和时间跳变时请重置自己的状态。
- 只修改 `bones[i].q`（父空间 XYZW 单位四元数）和 `bones[i].t`（父空间三维平移）。父节点在前，根节点的 `parent` 为 -1。后续监听者能看到已应用的结果，宿主在本次矩阵合成后恢复原插值值，不写回 ANM 或 DFF。
- 不保存借用的指针，不在回调内执行阻塞 I/O、UI 或重入动画。先筛选模型与动作；不识别的姿势直接跳过。事件不包含物理或碰撞处理。

### 蒙皮网格

在 `PAL4_MOD_BEFORE` 订阅 `PAL4_MOD_EVENT_SKIN_MESH`（9），见 [`Pal4SkinMeshV1`](../include/pal4mods/skin_mesh.h)。仅处理标准、单形变目标的蒙皮绘制。先检查两个结构大小、实例和顶点数。同一实例可能有多组网格，每帧也可能有多次绘制，不要将绘制次数作为动画时钟。

`positions` 和 `normals` 是绑定空间只读数组，法线可空；输出为同样顶点数的连续 XYZ 浮点数组，不改变索引和拓扑。希望叠加前项时读非空的 `output` / `output_normals`，未命中时保留它们。MOD 持有输出数组，至少保证至同一线程的下一次网格事件有效，不能指向回调栈。宿主仅为当前绘制暂时替换顶点（可选法线），结束后恢复原指针；无有效顶点输出时调用原版绘制。

上述动画接口由 0.3.22 加入，仅在有订阅者时挂接。如果功能依赖这些事件，请在发布说明标明最低宿主版本 0.3.22，并检查 `subscribe` 的返回值；不要把未建立的功能报成已启用。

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

1. **准备作者目录。** 在自己控制的网站或仓库公开一份 UTF-8 JSON 目录。使用不需登录的稳定 HTTPS 直链。先给首个 MOD 选用准备申请的 ID 前缀（例如 `example.` → `example.my-mod`），用同一作者私钥签名 ZIP 与更新清单。发布前通过管理器的「网络安装」验证包，并在原版游戏中实测。
2. **一次性申请入驻。** 填写作者 ID、显示名、主页、作者目录直链、申请的 MOD ID 前缀和签名公钥。维护者登记作者资料，不逐项审核后续 MOD，也不验收游戏内表现。
3. **自行上架。** 先上传单项 MOD 的 ZIP、`update.json` 和 `update.json.sig`，再向自己的目录添加条目。玩家下次获取官方目录时即可看到，不用提交 Issue 或改宿主仓库。发布页应说明功能、使用方法、作者实测过的游戏和宿主版本、已知冲突，以及代码与资源的分发许可。
4. **自行升级或下架。** 升级时保留 MOD ID、签名密钥及单项更新地址，递增版本，上传新 ZIP，再替换更新清单与其签名；同步修改作者目录中的 `version` 和 `size`。下架时从作者目录删除条目即可，不会卸载玩家已经安装的 MOD。要更换作者目录地址、ID 前缀或登记公钥，在原入驻 Issue 联系维护者更新登记。

例如申请 `example.` 前缀后，将这份 `catalog.json` 发布到 `https://example.org/pal4/catalog.json`：

```json
{
  "schema": 1,
  "entries": [
    {
      "id": "example.my-mod",
      "name": "我的 MOD",
      "description": "这里介绍 MOD 的功能，以及玩家需要了解的限制。",
      "version": "1.0.0",
      "size": 123456,
      "homepage": "https://example.org/pal4/my-mod",
      "update_url": "https://example.org/pal4/my-mod/update.json"
    }
  ]
}
```

替换示例数据。目录本身不需要签名；每个 `id` 必须唯一、位于已登记的前缀下，并与单项更新清单及 ZIP 中的 MOD ID 一致。建议填写 `version` 和 `size`：版本取本次发布的版本号，大小取下载 ZIP 的实际字节数（JSON 正整数，可直接从本次 `update.json` 复制）。同时填写可直接展示版本及下载大小，避免管理器逐条查询大小。`homepage` 可省略，默认使用已登记的作者主页。作者身份和校验公钥以官方登记为准，不必在自己的目录中重复填写。即使是内容 MOD，走作者自助目录也必须用登记的密钥签名 ZIP 和更新清单；本地导入或其他来源的既有规则不变。

### 已收录作者：接管既有 MOD

1. **列出要接管的 MOD。** 在自己的作者目录里沿用现有的 MOD ID、更新清单 HTTPS 地址、签名公钥及已发行包。不用重打或重签原来的签名包。可对照[北风7P 的作者目录](https://gitee.com/betesla/pal4plus-mods/raw/host-v2/author-catalog.json)。
2. **提交接管名单。** 任选上方一个入口填写「要迁移的已收录 MOD」；有原入驻 Issue 的直接补充在那里。逐项提供 MOD ID、当前公钥和更新清单 URL。同一前缀有多把公钥时，先迁入驻公钥能覆盖的项目，其余保持中央单项条目，不要为迁移强行更换旧密钥。
3. **等待中央条目交接。** PAL4Mods 0.3.11 读取 `mod-catalog` 分支的 [`catalog-v3.json`](https://gitee.com/betesla/pal4_inject/raw/mod-catalog/catalog-v3.json)，其 JSON 仍使用 `schema: 1`。在维护者核对作者目录、逐项确认 MOD ID、公钥、更新地址及签名有效之前，原条目留在 v3 的 `entries`。校验通过后，维护者仅移除 v3 中已经接管的单项条目。旧版（0.3.10 及更早）仍读取冻结的 [`catalog-v2.json`](https://gitee.com/betesla/pal4_inject/raw/mod-catalog/catalog-v2.json)，不从中删条目，也不向它加入新 MOD。
4. **以后自己管理。** 更新时沿用原 MOD ID、公钥、更新清单地址，发布新 ZIP 及签名更新清单，再同步改作者目录中的 `version` 和 `size`。下架时从作者目录移除条目；这只影响新版目录展示，不会卸载玩家已经安装的 MOD，也不会改动冻结的 v2。

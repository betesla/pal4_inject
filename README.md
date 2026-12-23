# PAL4Plus（P4P）

PAL4Plus 是《仙剑奇侠传四》的 MOD 宿主和管理器。请先通过正版平台安装游戏。

## 安装 PAL4Mods 0.3.26

**[Gitee 下载](https://gitee.com/betesla/pal4_inject/releases/tag/v0.3.26) · [GitHub 下载](https://github.com/betesla/pal4_inject/releases/tag/v0.3.26)** — 首次安装或完整迁移只下载 `PAL4Mods_Setup_v0.3.26.exe`。

1. 退出游戏和管理器，运行安装器。选择 Steam、方块、WeGame 检测结果，或手动选择包含 `gamedata` 的游戏根目录。
2. 查看 CPK 校验结果。如有异常，建议先[按平台修复](docs/mod_host.md#安装)并复检，也可明确接受崩溃风险后继续。安装器不修改 CPK。
3. 确认安装。安装器备份已有程序，联网下载并校验 RW 1.1 的 `PAL4.exe`。安装后从游戏目录运行 `PAL4Mods.exe`，在「官方目录」下载 MOD。
4. 卸载时退出游戏和管理器，运行游戏目录中的 `Uninstall-PAL4Mods.exe`。请保留 `mods/.pal4mods-setup/original` 中的备份。

**已有用户：** 旧版从游戏根目录原地升级后会自动匹配 Steam、方块或 WeGame，无需为识别平台重装。已在游戏目录使用受支持的 `PAL4.exe` 时，可在管理器内更新宿主。自动更新不会补建首次备份和卸载器。需要完整安装流程请使用安装器；宿主 ZIP 和 `update.json` 是自动更新附件。

## 记录 Steam 游戏时长（实验性）

先登录拥有《仙剑四》的 Steam 账号，在游戏目录打开管理器，勾选「游戏 → 启动设置 → 记录 Steam 游戏时长」，点击「启动游戏」。下次会记住选择。取消勾选即可恢复普通启动。此选项与实验性 4GB 内存支持互斥。

管理器直接启动已校验的游戏并加载 MOD，后台等待游戏退出后断开计时。请勿在游戏中强行结束管理器。无需设置 Steam 启动参数、关闭着色器预缓存或安装其他游戏。从 Steam 库启动仍沿用原流程。

仅当当前 Steam 客户端能唯一确认游戏目录时显示此选项。方块、WeGame 和未登记副本会忽略复制来的 Steam 设置。管理器只加载该客户端目录中经 Valve 签名验证的 32 位 steamclient.dll，不随包分发 Steam DLL。此连接方式依赖客户端提供的版本化接口，未来更新可能影响兼容性。连接失败时可取消勾选后直接游戏。

## 文档

- [安装、打包及发行版验收](docs/mod_host.md)
- [MOD 作者手册](docs/mod_author_guide.md) · [作者 Skill](sdk/skills/pal4-mod-author/SKILL.md) · 作者入驻或迁移：[Gitee（入驻表单）](https://gitee.com/betesla/pal4_inject/issues/new?template=mod-submission.yml) / [GitHub（入驻表单）](https://github.com/betesla/pal4_inject/issues/new?template=mod-submission.yml)（任选其一）
- [v0.3.26 发布说明](docs/release_notes_v0.3.26.md)
- [v0.3.25 发布说明](docs/release_notes_v0.3.25.md)
- [v0.3.24 发布说明](docs/release_notes_v0.3.24.md)
- [v0.3.23 发布说明](docs/release_notes_v0.3.23.md)
- [v0.3.22 发布说明](docs/release_notes_v0.3.22.md)
- [v0.3.20 发布说明](docs/release_notes_v0.3.20.md)
- [v0.3.19 发布说明](docs/release_notes_v0.3.19.md)
- [v0.3.18 发布说明](docs/release_notes_v0.3.18.md)
- [v0.3.17 发布说明](docs/release_notes_v0.3.17.md)
- [v0.3.16 发布说明](docs/release_notes_v0.3.16.md)
- [v0.3.15 发布说明](docs/release_notes_v0.3.15.md)
- [v0.3.14 发布说明](docs/release_notes_v0.3.14.md)
- [v0.3.13 发布说明](docs/release_notes_v0.3.13.md)
- [v0.3.12 发布说明](docs/release_notes_v0.3.12.md)
- [v0.3.11 发布说明](docs/release_notes_v0.3.11.md)
- [v0.3.10 发布说明](docs/release_notes_v0.3.10.md)
- [v0.3.9 发布说明](docs/release_notes_v0.3.9.md)
- [v0.3.8 发布说明](docs/release_notes_v0.3.8.md)
- [v0.3.7 发布说明](docs/release_notes_v0.3.7.md)
- [v0.3.6 发布说明](docs/release_notes_v0.3.6.md)
- [v0.3.5 发布说明](docs/release_notes_v0.3.5.md)
- [v0.3.4 发布说明](docs/release_notes_v0.3.4.md)
- [GitHub 仓库](https://github.com/betesla/pal4_inject) · [Gitee 仓库](https://gitee.com/betesla/pal4_inject)

## 0.3.11：已收录的 MOD 如何改为作者维护？

1. 在自己的仓库发布一份可匿名访问的 [作者清单示例](https://gitee.com/betesla/pal4plus-mods/blob/host-v2/author-catalog.json)，列出要接管的 MOD。沿用原 ID、公钥和更新地址，已有签名包不用重打。
2. 新作者和已收录作者均可任选上方 Gitee 或 GitHub 入口，无需重复提交。若 Gitee 模板未加载，直接在 Gitee Issue 粘贴[填写字段](docs/mod_author_guide.md#gitee-无模板时的填写字段)。已开过入驻 Issue 的作者可在原 Issue 补充迁移名单。**不要提交私钥。** 维护者核对通过后，只撤下新版目录里已完成交接的单项记录。未迁移的 MOD 继续展示。
3. 此后发新版，先上传签名 ZIP、更新 `update.json` 和 `update.json.sig`，再同步作者清单的版本和 ZIP 字节数；新增或下架也只需改自己的清单。玩家刷新即可看到。详见[作者指南](docs/mod_author_guide.md#作者入驻与自助发布)。

## Win32 构建

首次配置会下载并校验 SDL3。开发构建默认禁用向游戏目录部署。

```powershell
git submodule update --init third_party/imgui
cmake -S . -B build -A Win32 -DPAL4_INJECT_ENABLE_DEV_PUBLISH=OFF
cmake --build build --config Release --parallel 8
ctest --test-dir build -C Release --output-on-failure
```

`include/pal4mods` 是公共 C ABI，`src/mods` 管理 MOD 包及共享面板，`src/proxy` 负责转发系统 D3D9，`src/runtime` 提供游戏运行时。下文中的开发诊断命令按需使用。 官方 MOD 的源码、测试、构建、打包在 [MOD 仓库](https://gitee.com/betesla/pal4plus-mods/tree/host-v2)；宿主只提供桥接及包管理，不编译 MOD。

## Agent / Debug CLI
- 连接方式：
  - `cli.exe --pipe <named-pipe> <command>`
  - `cli.exe --pid <game-pid> <command>`
- 常用 UI 闭环：

```powershell
I:\PAL4\projects\pal4_inject\build\Debug\cli.exe --pid 1234 snapshot
I:\PAL4\projects\pal4_inject\build\Debug\cli.exe --pid 1234 click e7
I:\PAL4\projects\pal4_inject\build\Debug\cli.exe --pid 1234 press Escape
```

- 常用内存调试：

```powershell
I:\PAL4\projects\pal4_inject\build\Debug\cli.exe --pid 1234 mem-query --ida 0x8C27FC
I:\PAL4\projects\pal4_inject\build\Debug\cli.exe --pid 1234 mem-read --ida 0x8C27FC --size 4
I:\PAL4\projects\pal4_inject\build\Debug\cli.exe --pid 1234 mem-write-scalar --ida 0x8C27FC --type u32 1
```

- `snapshot` 会输出 CEGUI 当前窗口树，并给每个节点分配 `e1/e2/...` 引用。
- `click/fill` 只接受最近一次 `snapshot` 生成的 ref；重新 `snapshot` 后旧 ref 会失效。
- `mem-write-*` 默认允许数据页写入；若目标页可执行，必须显式加 `--unsafe-code-write`。
- `state` 除了原有 runtime 状态，还会导出 `main_module_base`，方便 `IDA EA -> runtime VA` 换算。

## Widescreen UI
- 对 `1280x800`，原 EXE 已有专门的宽屏 renderer 变体，保持原行为。
- 对共享 `CEGUI_Renderer_Constructor_2` 路径上的宽屏分辨率（例如 `1600x900`、`1680x1050`、`1920x1080`）：
  - 注入 runtime 会把 UI 改成按高度等比缩放
  - 计算左右 pillarbox 留白
  - 居中显示 4:3 逻辑 UI，而不是把 UI 横向拉伸铺满整个窗口
  - 标题主界面 `MainWindow/Root`、“旧的回忆”读档页、“前尘忆梦”影片列表、图片列表/查看器、旧版在线信息页、Loading，以及游戏内人物/物品/装备/仙术/锻造/任务/系统菜单使用宽屏布局，不再绘制左右黑边；游戏内菜单只铺宽公共连接条并把左右外框贴边，中央人物、列表、存档和弹窗保持原始尺寸；Loading 只铺宽背景并保持进度组件居中；帮助、制作人员、世界地图等复合贴图界面仍保持 4:3
- 游戏内常驻 HUD 会额外补一层“贴边”修正；项目早期手改的 `ui_ab` 仅作为历史效果参考，不视为官方宽屏资源：
  - `minimap.xml` 可见部件改为靠左下
  - `portrait.xml` 可见部件改为靠右上
  - 标题主界面的左右装饰和按钮分别靠边，中央 Logo 保持居中，只横向扩展上下连接条；背景继续独立铺满宽屏
  - “旧的回忆”读档页只铺宽外围九宫格，中央存档列表和分页控件保持原尺寸居中，关闭按钮随右下框贴近屏幕边缘
  - “前尘忆梦”影片列表的四周边框铺到屏幕边缘，影片缩略图和说明区域保持原尺寸居中，右下关闭按钮继续可点击
  - 图片列表、图片查看器和旧版在线信息页复用同一外框策略：只延展八块外围装饰并移动关闭按钮，图片、文字与查看控件不参与拉伸
  - “前尘忆梦”播放页的左右竖框贴近屏幕边缘，上下横框只沿水平方向拉伸，右下按钮框随右边框移动；视频画面本身不拉伸
  - 战斗页将敌人数贴左，展开底部状态栏并重新分布三名角色状态卡；行动条与由战斗逻辑动态定位的小头像作为一个整体保留原位，避免静态条框和动态头像错位。行动盘、物品/仙术/特技选择窗和战斗结算按各自结构独立定位，结算四块人物属性面板继续由原版入场动画展开，战斗场景和中央内容不拉伸
- 小地图纹理区域也会同步按同一套宽屏 plan 重定位：
  - 不再继续按“居中 4:3 UI 框”的偏移去摆放小地图图片
  - 改成和左下角 HUD 框体对齐，避免图像仍停在屏幕中部

## Crash Capture
- runtime 常规日志：
  - `pal4_inject\\pal4_inject_runtime.log`
- 崩溃文本报告：
  - `pal4_inject\\pal4_inject_crash_pid*_tid*_code*_tick*.txt`
- 崩溃 minidump：
  - `pal4_inject\\pal4_inject_crash_pid*_tid*_code*_tick*.dmp`
- `read_ui_state` 快照会额外暴露：
  - `crash_handler_ready`
  - `last_crash_report_path`
  - `last_crash_dump_path`
  - `last_crash_summary`
  - `borderless_window_enabled / borderless_monitor / borderless_window_applied / borderless_window_summary`
  - `gi_talk_volume / gi_talk_volume_applied / gi_talk_volume_summary`
- launcher 的“反馈 Bug”页会扫描上述最新文本报告，并在本地完成路径和敏感字段脱敏：
  - 游戏安装目录替换为 `<游戏目录>`
  - Windows 用户目录替换为 `<用户目录>`
  - `access_token / authorization / password / api_key / client_secret` 等字段值隐藏
  - 崩溃文本和 runtime log 必须逐项勾选；存在诊断内容时还必须额外确认上传授权
  - `.dmp` 只提示存在，第一版不读取、不复制、不上传

## 测试
- `pal4_inject_tests.exe`
  - 默认跑纯单元测试
  - 若设置 `PAL4_INJECT_RUN_INTEGRATION=1` 且 `PAL4_GAME_ROOT` 指向真实游戏目录，则追加：
    - `snapshot_ui` 看见 `BtnNewGame / BtnExit`
    - `mem-read --ida` 与 `mem-read --va` 一致性
    - 安全数据页写入 + 恢复
    - 代码页无 `unsafe` 写入拒绝
  - 若额外设置 `PAL4_INJECT_RUN_FULL_SCENARIOS=1`，则继续跑 `snapshot -> click` 驱动的 `NewGame` / `Exit` 完整菜单场景

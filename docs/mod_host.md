# PAL4Plus 0.3.1 MOD 宿主

## 安装

1. 将纯宿主包解压到独立目录，启动其中的 `PAL4Plus.exe`。准备玩家现有的 RW 1.1 游戏程序，文件指纹见下方兼容说明。
2. 在「MODs」选择实际游戏程序，点击「安装 D3D9 宿主」。发现不同的同名代理时，管理器会显示冲突并保留原文件。
3. 用游戏原有入口启动，游戏内按 F8 打开 MOD 设置。
4. 可从同一页导入官方推荐套装。开关、配置、排序和更新按 MOD 保存。为暂停外部 MOD，可在页面开启安全模式，再重新启动游戏。

管理器从源码仓库的 `mod-catalog` 分支加载官方目录。打开「MODs → 官方目录」即可浏览，也可用 `PAL4Plus.exe --mods-catalog` 直达，或用 `PAL4Plus.exe --mods` 打开已安装列表。从目录安装后会自动记录该 MOD 的更新源。此前用 ZIP 安装的同签名 MOD 可点击「关联更新源」。[Gitee 官方目录](https://gitee.com/betesla/pal4_inject/tree/mod-catalog) · [单项 MOD 发布仓库](https://gitee.com/betesla/pal4plus-mods)

首次导入会读取 v0.2.8 的既有设置。全新安装的四人出战、SteamVR 和 CS 默认关闭。CS 模式需要与游戏版本对应的完整脚本内容。四人出战由一行琉璃制作，其他首批增强由北风7P 制作。[一行琉璃主页](https://space.bilibili.com/524991397) · [北风7P 主页](https://space.bilibili.com/109801988)

## 管理器设置

「游戏」页保存原版显示模式、分辨率和垂直同步。「MODs → 已安装」的表格显示每项 MOD 的版本。点击带链接的作者名字即可打开作者主页。有配置的 MOD 在表格行末提供「设置」按钮。点击即可打开该 MOD 的独立设置窗口，保存后可直接关闭。这些面板使用各 MOD 随包声明的选项，也可在游戏内通过 F8 打开。

SDL 手柄支持热插拔。探索时左摇杆移动，右摇杆转镜头，十字键打开人物、物品、装备和仙术页面。战斗时 X 攻击、Y 防御，左摇杆可选择行动轮，按住 LT 后用 X / A / B 切换左 / 中 / 右替补。开启四人出战时，非战斗队列界面的 Y 用于切换出战人数。

## 本地打包

先完成 Win32 Release 构建和测试。打包工具需要包含重建台账和已审核参考源码的 `pal4_rewrite` checkout。

官方套装中独立编译的适配器在 `mods/official.json` 声明 `native_output`，按 `pal4mod_<feature>.dll` 命名。本地开发包可把 `-OfficialKey` 设为开发私钥文件路径，或设置环境变量 `PAL4PLUS_OFFICIAL_KEY_FILE`。已发布的 1.1.0 单项官方包沿用原来的签名 ZIP 字节。修改官方 MOD 后需要递增该 MOD 的版本并使用其原作者密钥签名。

```powershell
python -X utf8 ./sdk/tools/p4mod.py keygen "$env:LOCALAPPDATA/PAL4Plus-local-test.p4key"
pwsh -NoProfile -File ./scripts/package-mod-host.ps1 -BuildDirectory ./build -Destination ./out -Version 0.3.1 -ReferenceRoot H:/PAL4/pal4_rewrite -OfficialKey "$env:LOCALAPPDATA/PAL4Plus-local-test.p4key"
```

打包工具检查所有已声明的 DLL 和私钥，把适配器放进对应单项 ZIP 的 `bin/<feature>.dll`，并附上公钥和 P-256 签名。独立适配器首次从宿主兼容实现迁出时需提高单项 MOD 版本。玩家导入含新签名公钥的包时需确认指纹。

### 维护官方 MOD 目录

v0.3.1 推荐套装使用官方目录中已有的 1.1.0 单项签名包。发布这一宿主版本时沿用这些 ZIP 的原始字节，官方目录条目和更新源继续使用原有内容。

官方作者发布后续 MOD 更新时，在单项包版本提升后重新签名，先上传新 ZIP、更新清单及其签名，再验证作者源可下载。清单引用的 ZIP、大小和 SHA-256 应与实际附件一致。[Gitee 官方目录](https://gitee.com/betesla/pal4_inject/tree/mod-catalog) · [单项 MOD 发布仓库](https://gitee.com/betesla/pal4plus-mods)

其他作者可用 `sdk/tools/p4mod.py feed` 为自己的单项 ZIP 生成更新清单。签名包与更新清单使用同一密钥。

| 产物 | 用途 |
| --- | --- |
| `PAL4Plus_Host_v0.3.1_win32.zip` | 管理器、D3D9 代理、运行时和诊断 CLI |
| `PAL4Plus_Recommended_MODs_v0.3.1.zip` | 一键导入的 10 个独立 MOD |
| `PAL4Plus_MOD_SDK_v0.3.1.zip` | C ABI、模板、示例、作者 Skill、函数索引、打包与签名工具 |
| `mods/*.p4mod.zip` | 推荐套装中的单项包 |
| `PAL4Plus-Reference-Source.zip` | 带原有许可的离线重建参考源码 |
| `host-update/update.json` | 独立宿主更新清单 |

分发宿主时上传宿主 ZIP 和清单。分发 MOD 时由作者发布单项包与更新清单，原生包还需发布清单签名。作者发布步骤见 [MOD 作者手册](mod_author_guide.md)。建议先在独立目标目录验证包和发行版启动路径，再发布正式版本。

## 运行与兼容

本版本支持 `pal4_rw_11` 游戏程序，使用玩家现有的 32 位 RW 1.1 `PAL4.exe`。完整文件 SHA-256 为 `9b7f7824b47cb6a06893a544323bb4f9692a79321a052aeabb341ce4035f88c3`。管理器按完整指纹识别，安装 D3D9 宿主后可直接启动该游戏程序。

SteamVR 是该 RW 1.1 游戏版本的 VR 功能 MOD。完整 CS 剧情脚本、四人战斗画面和 Y 键路由，以及 SteamVR 头显与多 MOD 渲染组合需在对应场景和设备中验证。

`<游戏目录>/pal4_inject/mod_host.log` 记录宿主就绪、MOD 启用及原生 DLL 注册情况。`mod_enabled` 表示选中官方配置，`mod_loaded` 表示原生 DLL 已成功注册。

## 当前接口

- SDK v1 提供帧、键盘、配置和渲染回调。宿主统一注册引擎入口并分发回调。独占标识和原程序修改区间由签名清单声明，管理器会阻止同一游戏版本中的重叠声明。资源覆盖按玩家设置的优先级选择。
- 每个 MOD 使用自己的配置和版本目录。当前游戏会话使用启动时选定的版本，更新或回滚在下一次启动使用。运行中的 F8 面板可立即应用声明为实时的字段。
- 十个官方 MOD 各自带有签名 DLL。宿主提供引擎入口、共享状态和配置，宽屏规则、SDL 采集和 OpenVR 会话分别由各自的 DLL 提供。已有功能接口下的 MOD 变更，可以单独编译、签名和升级。

---
name: pal4-mod-author
description: Develop, verify, sign, publish, or prepare catalog submissions for PAL4Plus MODs. Use for PAL4 content overlays, Win32 x86 MODs using the PAL4Plus C ABI, declarative settings panels, and verified original-function research.
---

# PAL4Plus MOD 开发

从作者的需求和游戏安装信息选定 MOD 类型。只改资源时用内容包，需要游戏事件或回调时用原生包。画面配置用宿主的声明式面板。项目应使用作者自己的 ID，沿用现有版本和密钥。

## 推荐工作流

1. 找到已解压的 PAL4Plus 作者 SDK。优先使用当前仓库已有的 SDK 或 `PAL4PLUS_SDK` 指向的目录。缺少 SDK 时从官方发布下载兼容版本。SDK 中的 `docs/mod_author_guide.md` 说明模板、协议和发布步骤，独立参考源码包用于离线查阅。 [GitHub 开发包](https://github.com/betesla/pal4_inject/releases/tag/v0.3.6) · [Gitee 同版开发包](https://gitee.com/betesla/pal4_inject/releases/tag/v0.3.6)
2. 先确认管理器识别的目标 EXE 指纹与宿主 ABI。运行 `python tools/p4mod.py find "关键词或地址"` 查询函数索引。中文名可和模块过滤结合使用。研究记录用于定位证据，公开回调以 `include/pal4mods/host.h` 为准。遇到缺失映射时标明实际证据缺口，再决定是否需要宿主维护者扩充 SDK。
3. 用 `p4mod.py init content|native|panel 输出目录` 创建模板，修改模板的 `mod.json`。内容资源进入 `files/gamedata`，原生插件按 Win32 x86 构建后放到 `files/bin`。所有共享入口由宿主协调，声明互斥资源和 ABI 兼容范围。直接修改原程序的 MOD 用 `patch_ranges` 逐项声明游戏版本 `build`、映像相对偏移 `rva` 和字节数 `size`，再用验证通过的原版样本检查范围。
4. 调整界面时订阅 UI_LAYOUT，同一相位按玩家列表顺序执行。用本轮 UI API 按 XML 控件路径读取实际父宽、位置和尺寸，再写需要的字段。仅与特定 MOD 联动时才用 is_mod_active；不要猜 DLL 名或把逻辑宽固定为 800。反馈和赞助选填，用清单声明 HTTPS、说明和包内图片，详见作者指南。需要面板时参考 `examples/panel/mod.json`，给字段使用稳定 ID、可读名称、合理的默认值和范围。实时字段要验证前置回调拒绝和后置回调生效，其他字段检查重启后生效。
5. 执行 Win32 构建、`pack` 和 `inspect`。用游戏目录的 `mods/cli.exe mod <PAL4.exe> <命令>` 安装、启用、设置和卸载本地测试包，细节见 SDK 中的 `docs/mod_cli.md`。使用单独的游戏测试目录，按目标发行版的原入口启动，记录实际经过的游戏阶段、日志、面板配置和更新结果。
6. 分发时增加 MOD 版本号，已签名的包沿用原作者密钥。运行 `feed` 生成更新清单，把 ZIP 和更新清单发布到作者自己的仓库或站点，复核下载、验签、升级和回滚。完整命令见作者指南。

## 申请官方目录收录

可查阅[独立 MOD 仓库](https://gitee.com/betesla/pal4plus-mods/tree/host-v2)了解官方 MOD 的构建与测试。第三方插件应依赖作者 SDK 的公开接口，不依赖官方 MOD 的私有桥接。

先在作者自己的发布仓库公开 MOD 包和稳定的 HTTPS 更新清单，再用「MOD 投稿」表单提供名称、ID、版本、作者和主页、发布页、更新地址、公钥（签名包）、简介、实测版本和结果，以及资源许可或授权。按作者指南核对清单和签名后准备投稿，由用户授权提交。 [MOD 投稿表单](https://github.com/betesla/pal4_inject/issues/new?template=mod-submission.yml) · [投稿与审核步骤](https://github.com/betesla/pal4_inject/blob/main/docs/mod_author_guide.md#申请收录到官方目录)

维护者审核通过后把条目加进官方目录。之后作者沿用原 MOD ID、更新地址和签名密钥独立发新版，玩家通过管理器更新。更新地址或公钥变更时，在原投稿 Issue 联系维护者。

密钥只在本机打包时使用。MOD 包、测试夹具、日志和发布附件中保留公钥及签名即可。

制作或排查剧情内容包时，参见[仙剑四剧情 MOD Skill](../pal4-story-mod/SKILL.md)，含《帐里人》的脚本覆盖顺序、游戏内演出与实机验收实例。

只替换一段 Bink 视频时，用 `content` 包保留原文件名，放在 `files/gamedata/video/*.bik`，不重打原 CPK。制作独立宽屏时，用作者自己的 `native` MOD ID 和签名，声明 `feature: widescreen`，以 `Pal4WidescreenV1` 注册；启用它会停用其他宽屏提供者。相应宿主、钩子与验证方法见作者指南。

---
name: pal4-mod-author
description: Develop, verify, sign, package, or prepare release files for PAL4Plus MODs. Use for original PAL4 content overlays, Win32 x86 MODs using the PAL4Plus C ABI, declarative MOD configuration panels, and verified original-function research.
---

# PAL4Plus MOD 开发

从作者的需求和游戏安装信息选定 MOD 类型。只改资源时用内容包，需要游戏事件或回调时用原生包。画面配置用宿主的声明式面板。项目应使用作者自己的 ID，沿用现有版本和密钥。

## 推荐工作流

1. 找到已解压的 PAL4Plus 作者 SDK。优先使用当前仓库已有的 SDK 或 `PAL4PLUS_SDK` 指向的目录。缺少 SDK 时从官方发布下载兼容版本。SDK 中的 `docs/mod_author_guide.md` 说明模板、协议和发布步骤，独立参考源码包用于离线查阅。 [官方发布与开发包](https://github.com/betesla/pal4_inject/releases/tag/v0.3.2)
2. 先确认管理器识别的目标 EXE 指纹与宿主 ABI。运行 `python tools/p4mod.py find "关键词或地址"` 查询函数索引。中文名可和模块过滤结合使用。研究记录用于定位证据，公开回调以 `include/pal4mods/host.h` 为准。遇到缺失映射时标明实际证据缺口，再决定是否需要宿主维护者扩充 SDK。
3. 用 `p4mod.py init content|native|panel 输出目录` 创建模板，修改模板的 `mod.json`。内容资源进入 `files/gamedata`，原生插件按 Win32 x86 构建后放到 `files/bin`。所有共享入口由宿主协调，声明互斥资源和 ABI 兼容范围。直接修改原程序的 MOD 用 `patch_ranges` 逐项声明游戏版本 `build`、映像相对偏移 `rva` 和字节数 `size`，再用验证通过的原版样本检查范围。
4. 需要面板时参考 `examples/panel/mod.json`，给字段使用稳定 ID、可读名称、合理的默认值和范围。实时字段要验证前置回调拒绝和后置回调生效，其他字段检查重启后生效。
5. 执行 Win32 构建、`pack` 和 `inspect`。用游戏目录的 `mods/cli.exe mod <PAL4.exe> <命令>` 安装、启用、设置和卸载本地测试包，细节见 SDK 中的 `docs/mod_cli.md`。使用单独的游戏测试目录，按目标发行版的原入口启动，记录实际经过的游戏阶段、日志、面板配置和更新结果。
6. 分发时增加 MOD 版本号，用原作者密钥签名；仅发布到用户授权的仓库或站点。运行 `feed` 生成更新清单，上传包与签名后复核下载地址、文件哈希、升级和回滚。完整命令见作者指南。

密钥只在本机打包时使用。MOD 包、测试夹具、日志和发布附件中保留公钥及签名即可。

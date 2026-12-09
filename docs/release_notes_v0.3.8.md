# PAL4Mods 0.3.8

- **修复 Windows 7 SP1 启动时报找不到 `BCryptHash`。** 管理器、CLI 和游戏宿主改用 Win7 支持的分步 SHA-256 接口；MOD 包的签名格式与校验不变。
- 宿主发行二进制静态链接 VC++ 运行库。标准包里的独立原生 MOD 仍按各自的运行库要求加载。
- Win7 在线下载使用兼容的 WinHTTP 代理模式及 TLS 1.2。缺少解压所需的 PowerShell／.NET 支持时，管理器会给出明确提示。

**Win7 从旧版升级：** 如果旧管理器已无法启动，请手动下载新版，解压到单独目录后重新选择已有游戏目录。不需要从网上找或替换 `bcrypt.dll`。Win7 需安装安全 DLL 加载相关系统更新；安装 MOD 或使用更新包推荐 WMF 5.1 和 .NET Framework 4.8。详见[宿主安装说明](https://gitee.com/betesla/pal4_inject/blob/v0.3.8/docs/mod_host.md#windows-7-sp1)。

**首次安装：** 下载标准宿主或纯宿主安装包。已有可启动的管理器可检查宿主更新；更新包不替换原版 EXE、游戏资源或存档。0.3.7 的依赖排序、按钮旁进度和合并作者 SDK 继续保留。

**MOD 作者：** `PAL4Plus_MOD_SDK_v0.3.8.zip` 同包提供作者 Skill、公开 SDK、工具、示例、函数索引与已审核参考源码。

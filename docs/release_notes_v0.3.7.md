# PAL4Mods 0.3.7

- **安装进度跟着按钮走。** 在线安装、重新安装、更新的进度显示在对应 MOD 的操作下方，不用滚回页面顶部。下载显示百分比和字节数，后续显示校验、解压、安装及最终结果；本地 ZIP 导入状态也在按钮下方。
- **支持 MOD 依赖和加载顺序。** MOD 可声明依赖及最低版本，并约束自己的资源和回调排在依赖之前或之后。管理器显示未满足的依赖，阻止违反约束的排序或会破坏现有依赖的操作。不声明依赖的旧 MOD 仍沿用玩家设置的优先级。
- **作者 SDK 和参考源码合包。** 一个 ZIP 包含作者 Skill、公开头文件、打包工具、模板示例、函数索引及已审核的参考源码。「MOD 开发 → 复制给 AI」同时提供 Gitee 的真实 MOD 示例，包括《色关：帐里人》。

0.3.6 的 MOD 大小列、官方与第三方宽屏二选一、BIK 单文件替换均保留。

**首次安装**选 `PAL4Plus_Standard_Host_v0.3.7_win32.zip`，预装六个可单独管理的官方 MOD；不想预装可选 `PAL4Plus_Pure_Host_v0.3.7_win32.zip`。需要已有的原版 RW 1.1 游戏资源。**已安装**可在管理器检查宿主更新，更新包不替换原版游戏 EXE。

**MOD 作者**下载 `PAL4Plus_MOD_SDK_v0.3.7.zip`，从 `skills/pal4-mod-author/SKILL.md` 开始。参考源码在同包的 `reference/source/`，不用另下载。[Gitee MOD 源码](https://gitee.com/betesla/pal4plus-mods/tree/host-v2) · [《色关：帐里人》](https://gitee.com/betesla/pal4plus-mods/tree/dream-trial-v0.1.6/source/content/beifeng7p.dream_trial)

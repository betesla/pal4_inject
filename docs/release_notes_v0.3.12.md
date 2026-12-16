# PAL4Mods 0.3.12

## 玩家更新

- MOD 设置支持从文件选择器选择本地文件。提供此选项的字体 MOD 可以直接浏览并选择字体，再保存设置。
- 多个 MOD 提供 `Pal4db.db` 时，宿主可合并不同表或不同 ID 的改动。同一表同一 ID 出现冲突时，管理器中排在最前的 MOD 优先。无法合并时，按原有的覆盖顺序加载。
- 新安装下载 `PAL4Plus_Host_v0.3.12_win32.zip`。已有安装可在启动器中检查宿主更新。`update.json` 供启动器自动更新使用。

## MOD 作者

- 设置面板的 `text` 字段可使用 `file_picker` 声明文件扩展名筛选。参见 [MOD 作者指南](https://gitee.com/betesla/pal4_inject/blob/v0.3.12/docs/mod_author_guide.md)。
- 数据库整库 MOD 请以 RW 1.1 原版数据库为基础。合并规则和冲突日志见 [资源覆盖文档](https://gitee.com/betesla/pal4_inject/blob/v0.3.12/docs/loose_file_overlay.md)。

[功能合并记录](https://gitee.com/betesla/pal4_inject/pulls/4)

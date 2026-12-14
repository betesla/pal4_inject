# PAL4Mods 0.3.11

## 玩家更新

- 「官方目录」和「其他来源」按作者折叠，可全部展开或折叠。已安装列表保留加载顺序。
- 先显示缓存，再联网刷新。并行检查更新、复用相同请求，折叠组不再为显示大小逐项联网。
- 可通过管理器更新；首次安装只需下载 `PAL4Plus_Host_v0.3.11_win32.zip`。不含游戏程序、资源或预装 MOD。已有游戏程序、MOD、设置及存档保留；缺少 PAL4.exe 时选择含原版资源的游戏目录补装。`update.json` 供自动更新使用。

## 已收录的 MOD 作者请看这里

1. 在自己的仓库发布 [作者清单](https://gitee.com/betesla/pal4plus-mods/blob/host-v2/author-catalog.json)，沿用原 MOD ID、签名密钥和更新清单地址。已有签名包不必重打。
2. [申请入驻或迁移](https://github.com/betesla/pal4_inject/issues/new?template=mod-submission.yml)，提交作者清单 HTTPS 直链、ID 前缀、公钥及要接管的单项。不要提交私钥。维护者核对通过后才撤下新版目录中对应的单项记录；未迁移的 MOD 继续保留。
3. 以后更新只需递增版本、上传签名 ZIP，更新 `update.json` 和 `update.json.sig`，同步作者清单的版本与 ZIP 字节数。新增、下架无需逐项投稿。下架不会卸载玩家已安装的 MOD。

[作者指南与 JSON 示例](https://gitee.com/betesla/pal4_inject/blob/v0.3.11/docs/mod_author_guide.md) · [GitHub 镜像](https://github.com/betesla/pal4_inject/blob/v0.3.11/docs/mod_author_guide.md)。管理器维护者核对格式与签名，游戏内效果由作者负责。0.3.10 的旧目录保留原有记录；请升级管理器以查看作者新上架的 MOD。

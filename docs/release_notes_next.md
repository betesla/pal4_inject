# PAL4Plus（P4P）下一版本发布说明（草案）

v0.2.6 的正式说明见 [release_notes_v0.2.6.md](release_notes_v0.2.6.md)。后续更新内容从这里继续整理。

## vr 分支

- 添加 SteamVR 第三人称双眼渲染与 6DoF 头部跟踪，保留普通手柄控制。
- 添加透明 HUD、小地图和屏幕效果捕获；菜单、战斗与 Bink 使用虚拟大屏。
- F9 回正、F10 大屏；跟踪丢失、SteamVR 不可用时保留桌面。
- 修正 VR 手柄确认键发往前台其他应用的问题，加入 SteamVR 仪表盘输入隔离。
- 添加数学、配置、D3D 纹理与 Reset 回归及独立头显探测器；包内携带 OpenVR x86 loader 与许可证。
- 当前采用 CPU 显存读回，性能与实测范围见 [VR 文档](vr.md)。

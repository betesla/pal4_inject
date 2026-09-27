# SteamVR 第三人称模式

`vr` 分支支持华为 VR Glass 6DoF 等 SteamVR 头显。探索场景使用真实双眼投影与头部姿态；
角色仍由原有键鼠 / XInput 手柄操作。默认关闭，启动器“视频 → SteamVR 第三人称 VR”启用后重启游戏。

## 安装与操作

1. 安装头显对应的 PC 驱动，连接头显，在 SteamVR 中确认定位正常。
2. 使用本分支构建的启动器和运行库。保持以下布局，尤其不要遗漏 **x86** OpenVR loader：

   ```text
   游戏目录/
     PAL4.exe
     PAL4Plus.exe
     pal4_inject/
       runtime.dll
       cli.exe
       openvr_api.dll
       OPENVR_LICENSE.txt
       vr_probe.exe
   ```

3. 使用窗口模式、32 位色；桌面可保留 1280×720，VR 默认独立使用 4× MSAA。启动器勾选 VR，然后正常加载存档。
4. 戴好头显、面向正前方按 **F9** 回正；按 **F10** 在自动模式与强制虚拟大屏之间切换。
   键盘热键需要 PAL4 窗口收到消息；VR 关闭时不占用这些键。
5. 手柄 A 仍为确认 / 对话下一步，左摇杆移动，右摇杆调整游戏镜头。
   VR 模式下手柄生成的键盘消息定向发给 PAL4，避免系统 `SendInput` 把确认键发往 SteamVR 或桌面。
   SteamVR 仪表盘打开或占用 VR 输入时，游戏暂停接收手柄映射；退出仪表盘并松开按钮、摇杆后恢复。

SteamVR 未就绪时保留桌面画面并每五秒重试初始化。短暂定位丢失时清除旧 VR 画面，恢复定位后继续。
SteamVR 主动要求应用退出时释放 VR 会话，游戏保留桌面模式；重新进入 VR 需重启游戏。
不要与另一个 OpenVR 场景程序同时运行；`vr_probe.exe` 也属于场景程序，检测应在游戏启动前运行。

## 画面策略

| 内容 | 头显显示 |
| --- | --- |
| 探索 / PALIV_SCENE | 左右眼独立渲染，头部旋转、位移叠加到第三人称相机 |
| 小地图、淡入淡出、头像、字幕与 CEGUI | 保持原顺序绘制到透明 HUD；HUD 固定在跟踪空间，F9 回正 |
| 主菜单、其他 PALIV 状态（包括战斗） | 位于回正方向的虚拟大屏，保留原游戏演出与操作 |
| Bink 视频，包括探索中的视频 | 自动使用虚拟大屏 |
| 探索状态中的脚本镜头 | 保持立体；默认锁定剧情开始前的观察位置和朝向，头部跟踪仍有效 |

头部姿态只参与渲染，不改写角色朝向或游戏相机保存的角度。双眼绘制完成后恢复原相机，
再画桌面视图；不会重复整个游戏帧的逻辑、音频或输入更新。
VR 平移有上限，但没有新增头部碰撞检测：靠墙探头仍可能看到模型内部。

## 配置

以下字段位于运行库同目录的 `inject_settings.ini`，也可通过启动器修改。
缺失字段使用默认值，兼容已有 version=11 配置。

| 字段 | 默认值 | 合法范围 / 意义 |
| --- | --- | --- |
| `vr_enabled` | 0 | 0/1，重启生效 |
| `vr_units_per_meter` | 50 | 1–1000；世界单位每米，启动器显示场景大小 = 100 / 此值；默认比首版大两倍 |
| `vr_max_head_translation` | 0.5 | 0–2 米；0 仅保留头部旋转 |
| `vr_panel_distance` | 2.0 | 0.5–5 米 |
| `vr_panel_width` | 2.4 | 0.5–6 米 |
| `vr_render_scale` | 1.0 | 0.5–1.5；SteamVR 推荐每眼宽高的倍率，最高边长 4096 |
| `vr_msaa_samples` | 4 | 0/2/4/8；按设备能力向下选择 |
| `vr_anisotropy` | 16 | 1/2/4/8/16；受设备上限约束，1 为三线性过滤 |
| `vr_lock_story_camera` | 1 | 0/1；剧情固定立体观察位置 |

启动器滑块使用较保守的世界比例 / 探头范围。NaN、无穷大、尾随垃圾及越界数值被拒绝。
面板过大时缩小宽度或加大距离；世界比例根据观看感受调整。每眼使用头显推荐分辨率乘比例，独立于桌面分辨率。增大“场景大小”会减小双眼间距对应的游戏单位，因此世界显得更大；并非已标定的真实米制尺寸。

剧情识别依据玩家控制锁、未完成相机任务和场景对话框可见状态。锁住最近一个探索视点，
连续解除这些状态 600 ms 后恢复跟随；换场景重新建立观察位置。剧情首帧前没有探索视点时，
使用首次有效相机。角色可能走出固定视点，F10 可临时看原版大屏演出。
UI 在探索 / 剧情 / 大屏模式切换或 F9 时重新定位，其他时间不随转头或探头移动。
当前仍使用完整透明 HUD 面板，并非按说话角色附着字幕；淡入淡出效果也保留在该面板上。

MSAA 改善几何边缘，线性 mip 与各向异性过滤改善已有 mip 链的远处纹理采样。
本实现不会为缺少 mip 链的资源自动生成 mip，也不能消除所有透明贴图边缘闪烁。

## 模块与静态证据

- `vr_math`：独立的刚体矩阵、水平回正、平移限幅、RW 坐标转换、非对称 D3D 投影；
  单元测试不依赖头显。
- `vr_comfort`：可测试的剧情相机冻结 / 释放与空间面板锚点。
- `vr_eye_target`：每眼独立分辨率、颜色 / 深度及 MSAA 能力回退；帧内释放，不阻塞 Reset。
- `vr_session`：固定版本 OpenVR DLL 动态装载，头显 DXGI 适配器、坐姿跟踪、事件、双眼提交、
  HUD / 大屏 overlay 与退出。仅从运行库旁加载 DLL，不搜索当前目录或 PATH。
- `vr_texture_bridge`：普通 D3D9 的显存读回转 D3D11，支持 BGRA / XRGB、MSAA resolve，
  保留 HUD 的预乘 alpha。D3D9 DEFAULT 资源在每次调用结束前释放，不阻塞后续 Reset。
- `vr_runtime`：七个可选 hook、逐帧状态、相机恢复、HUD 合成和状态输出。
- `vr_input`：仅向本进程目标窗口投递键盘消息，以及仪表盘关闭后的松键门控；无头显回归验证
  不会向其他窗口投递、不会在仪表盘按键仍按住时恢复游戏动作。
- `gamepad_runtime`：保留原 InputManager 键状态同步；VR 时将 Win32 半边定向发给游戏窗口，
  并依据 SteamVR 输入所有权暂停 / 恢复映射。

地址在 IDA 的 PAL4 `launch.exe`（image base 0x400000）验证，运行时按主模块基址重定位，
安装前检查指纹与 x86 指令边界；七个 hook 中任意一个不可用，VR 不启用，桌面继续。

| Hook / 数据 | 地址 | 作用 |
| --- | --- | --- |
| World draw | 0x519C50 | 重绘世界，避开带逻辑推进的 Game_RenderFrame |
| uiFrameManager_Render | 0x4BF240 | HUD 捕获及桌面合成 |
| ShowGameRaster | 0x408200 | 提交 VR 帧，然后原版呈现 |
| ShutdownRenderSystem | 0x4082C0 | 在渲染线程释放 OpenVR / 图形资源 |
| PalcolorMinimap_Draw | 0x40DF00 | 延迟至 HUD 捕获，避免小地图内容遗漏 |
| PalScreenEffect_Draw | 0x41F950 | 保留小地图 → 屏幕效果 → CEGUI 的原始顺序 |
| RW SetSamplerState | 0x768690 | 双眼期间强制过滤，经原包装函数同步 RenderWare 缓存，桌面绘制前恢复 |
| Actor control / Camera manager globals | 0x8E4174 / 0x90F124 | 控制锁及 active camera[12] 的任务完成状态 |
| dialog_IsVisible | 0x4BB380 | UIFrameManager[109] 的场景对话框可见状态 |
| D3D9 device / scene-active globals | 0x950DE8 / 0x950E18 | 读取设备并与引擎 BeginScene / EndScene 同步 |
| RW camera begin / end | 0x759E20 / 0x759E10 | 重建相机视图与包围裁剪平面 |
| RW SetTransform | 0x7626B0 | BeginUpdate 后应用每眼非对称投影 |
| Bink player global / IsPlaying | 0x93CF40 / 0x65CAD0 | 探索中播放视频时退回大屏 |

RW 原生 right 经引擎视图转换后指向屏幕左侧；OpenVR 基底为
`[-rw.right, rw.up, -rw.at]`。回正只消除水平朝向与位置，不把头部倾斜固化为地平线。
原版 viewOffset 不是标准离轴投影，因此使用包含双眼视锥的对称 RW 裁剪窗口，
在 BeginUpdate 后设置真正的非对称 D3D 投影。

## 构建与回归

```powershell
cmake -S . -B build -A Win32 -DPAL4_INJECT_ENABLE_DEV_PUBLISH=OFF
cmake --build build --config Debug --parallel 6
ctest --test-dir build -C Debug --output-on-failure
.\build\Debug\pal4_vr_tests.exe --graphics
.\build\Debug\vr_probe.exe
```

普通 CTest 不要求 SteamVR。可选 `--graphics` 使用真实 D3D9 / D3D11 设备，验证像素、透明度、
MSAA resolve 和持有 D3D11 纹理时 D3D9 Reset。probe 必须读到有效头部姿态且双眼 Submit 成功才返回 0。

`cli.exe --pid <PID> state` 提供：

- `vr_requested` 配置状态；`vr_active` 真实帧提交状态；
- `vr_mode`：off / waiting / unavailable / third_person / theater / stopped / diagnostic；
- `vr_headset`、`vr_frames`、`vr_stereo_frames`；
- `vr_input_available`、`vr_force_theater`；
- `vr_eye_width/height`、`vr_msaa_applied`、`vr_anisotropy_applied`：实际画质；
- `vr_story_locked`、`vr_world_scale`、`vr_ui_anchor=room`：舒适模式及 UI；
- `vr_transfer_ms` 单帧读回及上传时间，**不是整帧耗时或头显刷新率**；
- `vr_error` 具体初始化、跟踪、投影、传输或提交错误。

Debug 可设置 `PAL4_VR_DIAGNOSTIC=1`，用固定头姿与左右眼间距验证真实游戏渲染：
第八个立体帧输出 `vr-diagnostic/left.bmp`、`right.bmp`、`hud.bmp`。
此模式不连接头显，`vr_active=0`、`vr_diagnostic=1`；Release 忽略环境变量。
检查 HUD 透明度时使用 BMP 原始 alpha 字节，部分查看器会丢弃 BMP alpha。

2026-09-27 已在 VRGlass 上验证真实定位、双眼提交、探索场景；用户确认画面与转头正常。
本机曾因前台是 ChatGPT 导致手柄确认消息发往错误窗口；改为定向窗口消息后，
用户再次确认手柄 A 可正常交互。F9 回正、F10 大屏切换也已通过真实运行库消息路径验证。
Debug / Release 各四组 CTest 全部通过；真实 D3D 纹理测试通过。诊断帧确认小地图内容已进入 HUD，
其 1280×720 纹理有 848,915 个全透明像素；缺失 OpenVR loader 的 Release 进程保持桌面菜单可操作，
并明确报告 unavailable 与 Win32 126，未崩溃。
已验证的性能样本为 1280×720 下 Debug 传输约 10–17 ms，场景、GPU 负载及构建模式会影响结果。
兼容桥仍需 CPU 读回，另有左右眼和桌面三次世界绘制，不能据此声称稳定达到头显原生刷新率。
上述性能是首版样本，不代表新版高分辨率成本。性能不足时先降低 VR 每眼分辨率比例与 VR MSAA；战斗、所有剧情与长时间舒适性仍需逐场景体验验证。

本次画质 / 舒适模式更新的验证：

- Debug / Release 各四组 CTest 通过；真实 D3D 测试增加 1440×1600 独立颜色 / 深度目标、
  MSAA 捕获像素校验、释放后 Reset；相机冻结 / 解除 / 换场景、面板固定 / 回正与配置校验通过。
- 游戏诊断图确认为 1440×1600 双眼和 1280×720 透明 HUD，角色与世界完整显示。
- VRGlass 的实际推荐每眼尺寸为 1960×1960，运行库报告 4× MSAA、16× 各向异性过滤、
  场景大小 2 倍。后山禁地连续提交超过 3,900 个立体帧，无 VR 错误或崩溃记录。
- 原生相机序列已触发；运行状态保持 `third_person` 且 `vr_story_locked=1`。
  这证明剧情识别 / 模式生效，不替代用户对画质、面板可读性和眩晕的体验判断。
- 本机该场景的 Release 纹理传输样本约 30–34 ms，仅传输就已超过 90 Hz 的帧预算。
  如卡顿，先尝试 `vr_render_scale=0.75`（本机为 1470×1470）和 2× MSAA；
  CPU 读回仍是后续性能优化项，本版本不承诺原生刷新率。

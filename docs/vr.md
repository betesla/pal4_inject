# SteamVR 第三人称模式

PAL4Plus v0.2.8 集成了此前发布的 SteamVR 第三人称预览版。探索场景使用真实双眼投影和头部姿态，可用键鼠或 SDL 支持的标准布局手柄操控。默认关闭，在启动器「其他 MOD」勾选「SteamVR 第三人称」后启动游戏。

## 安装与操作

1. 安装头显对应的 PC 驱动，连接头显，在 SteamVR 中确认定位正常。
2. 安装包包含启动器、运行库和 **x86** OpenVR loader，目录布局如下。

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

3. 使用窗口模式、32 位色；桌面可保留 1280×720，VR 默认独立使用 4× MSAA。在「其他 MOD」勾选「SteamVR 第三人称」，然后启动游戏并加载存档。
4. 戴好头显、面向正前方按 **F9** 回正；按 **F11** 在自动模式与强制虚拟大屏之间切换。
   键盘热键需要 PAL4 窗口收到消息；VR 关闭时不占用这些键。
5. 手柄 A 为确认 / 对话下一步，左摇杆移动，右摇杆调整游戏镜头。
   **同时按 L3＋R3 切换场景 UI 显示**：包含字幕、头像、小地图和屏幕效果，头显与桌面镜像同步隐藏。
   两次按压在 150 ms 内组成组合键；按住只切一次，必须双键都松开才重新武装。
   L3 / R3 单独操作仍有效，但为识别组合键延迟最多 150 ms。UI 隐藏不暂停剧情或输入。
   主菜单、战斗、视频及 F11 强制大屏保留完整画面，避免隐藏整张大屏；返回立体场景后沿用隐藏状态。
   重启游戏恢复 UI 显示。
   VR 模式下手柄生成的键盘消息定向发给 PAL4，避免系统 `SendInput` 把确认键发往 SteamVR 或桌面。
   SteamVR 仪表盘打开或占用 VR 输入时，游戏暂停接收手柄映射；退出仪表盘并松开按钮、摇杆后恢复。

SteamVR 初始化失败时保留桌面画面。连接头显后可按 F9 再尝试初始化。短暂定位丢失时清除旧 VR 画面，恢复定位后继续。
SteamVR 主动要求应用退出时释放 VR 会话，游戏保留桌面模式；重新进入 VR 需重启游戏。
不要与另一个 OpenVR 场景程序同时运行；`vr_probe.exe` 也属于场景程序，检测应在游戏启动前运行。

## 画面策略

| 内容 | 头显显示 |
| --- | --- |
| 探索 / PALIV_SCENE | 左右眼独立渲染，头部旋转、位移叠加到第三人称相机 |
| 小地图、淡入淡出、头像、字幕与 CEGUI | 保持原顺序绘制到透明 HUD；HUD 固定在跟踪空间，F9 回正 |
| 主菜单、其他 PALIV 状态（包括战斗） | 位于回正方向的虚拟大屏，保留原游戏演出与操作 |
| Bink 视频，包括探索中的视频 | 自动使用虚拟大屏 |
| 探索状态中的脚本镜头 | 保持立体；默认在每个脚本镜头任务开始时瞬移到该镜头终点，不播放平滑运镜，头部跟踪仍有效 |

头部姿态只参与渲染，不改写角色朝向或游戏相机保存的角度。双眼绘制完成后恢复原相机，
桌面直接镜像右眼，镜像失败才重画桌面世界；不会重复整个游戏帧的逻辑、音频或输入更新。
VR 平移有上限，但没有新增头部碰撞检测：靠墙探头仍可能看到模型内部。

## 配置

启动器提供 VR 开关。下列进阶字段可在 `pal4_inject/inject_settings.ini` 中调整，保存后重启游戏生效。缺失字段采用默认值，兼容已有 version=11 配置。

| 字段 | 默认值 | 合法范围 / 意义 |
| --- | --- | --- |
| `vr_enabled` | 0 | 0/1，重启生效 |
| `vr_units_per_meter` | 50 | 1–1000，游戏内每米对应的世界单位数 |
| `vr_max_head_translation` | 0.5 | 0–2 米；0 仅保留头部旋转 |
| `vr_panel_distance` | 2.0 | 0.5–5 米 |
| `vr_panel_width` | 2.4 | 0.5–6 米 |
| `vr_render_scale` | 1.0 | 0.5–1.5；SteamVR 推荐每眼宽高的倍率，最高边长 4096 |
| `vr_msaa_samples` | 4 | 0/2/4/8；按设备能力向下选择 |
| `vr_anisotropy` | 16 | 1/2/4/8/16；受设备上限约束，1 为三线性过滤 |
| `vr_lock_story_camera` | 1 | 0/1；启用剧情舒适镜头 |
| `vr_snap_story_camera` | 1 | 0/1；舒适模式下，1 瞬移切镜、0 固定观察位置；lock=0 则原版连续运镜 |
| `vr_gpu_transfer` | 1 | 0/1；启用 D3D9On12 双眼 GPU 直传，重启生效；不兼容时可关闭 |

数值校验会拒绝 NaN、无穷大、尾随字符及越界数值。
面板过大时缩小宽度或加大距离；世界比例根据观看感受调整。每眼使用头显推荐分辨率乘比例，独立于桌面分辨率。降低 `vr_units_per_meter` 会减小双眼间距对应的游戏单位，世界看起来会更大。

剧情识别依据玩家控制锁、未完成相机任务和场景对话框可见状态。默认跟随 `.cam` 任务逐镜头切换：
在任务开始时计算终点位置和朝向，一帧跳转到位；忽略原镜头中间的插值画面。原任务的时长、完成条件、
脚本等待、角色演出、对白语音均保持原逻辑。连续解除剧情状态 600 ms 后恢复探索跟随；换场景重建观察位置。
未识别的相机任务保留当前舒适视点，不保证所有非 `.cam` 连续镜头均能提取终点。
可通过配置选择固定观察位置或原版连续运镜。角色离开镜头时，可按 F11 切换到虚拟大屏。
UI 在探索 / 剧情 / 大屏模式切换或 F9 时重新定位，其他时间不随转头或探头移动。
当前仍使用完整透明 HUD 面板，并非按说话角色附着字幕；淡入淡出效果也保留在该面板上。

MSAA 改善几何边缘，线性 mip 与各向异性过滤改善已有 mip 链的远处纹理采样。
本实现不会为缺少 mip 链的资源自动生成 mip，也不能消除所有透明贴图边缘闪烁。

## 模块与静态证据

- `vr_math`：独立的刚体矩阵、水平回正、平移限幅、RW 坐标转换、非对称 D3D 投影；
  单元测试不依赖头显。
- `vr_comfort`：可测试的剧情相机切镜 / 冻结 / 释放与空间面板锚点。
- `vr_story_camera`：读取原生相机任务终点，用本地矩阵重建瞬移镜头，不改写原生任务。
- `vr_eye_target`：每眼独立分辨率、颜色 / 深度及 MSAA 能力回退；跨帧复用，原生设备 Reset 前释放。
- `vr_session`：固定版本 OpenVR DLL 动态装载，头显 DXGI 适配器、坐姿跟踪、事件、双眼提交、
  HUD / 大屏 overlay 与退出。仅从运行库旁加载 DLL，不搜索当前目录或 PATH。
- `vr_texture_bridge`：普通 D3D9 的显存读回转 D3D11，支持 BGRA / XRGB、MSAA resolve，
  保留 HUD 的预乘 alpha。复用 resolve / SYSTEMMEM 暂存，直接从锁定表面上传，不再逐帧分配和拷贝大数组。
  DEFAULT 资源由 pre-Reset seam 释放；D3D11 提交纹理保留。
- `vr_gpu_bridge`：VR 启动时将 Direct3DCreate9 IAT 切到 D3D9On12 工厂，保留普通 D3D9 语义和 MANAGED 资源。
  每眼在 GPU resolve，通过 Unwrap / Return 与 fence 交还原生资源，复制到三组双眼 D3D12 纹理，
  直接以 OpenVR DirectX12 提交；分配器和纹理仅在 fence 完成后复用。HUD / 大屏仍走较小的 D3D11 兼容桥。
  工厂缺失、interop / capture / Submit 失败时报告原因并退回兼容传输；D3D9On12 本身遇到兼容问题时，将 `vr_gpu_transfer` 设为 0 再重启。
- `vr_frame_pacing`：仅重定向 update_game_frame 的 1/60 秒比较操作数；真实 SteamVR 定位有效时比较阈值为 0，
  由 WaitGetPoses 控制帧节奏。定位丢失、退出或诊断模式使用原生门槛；累计时间与传入游戏逻辑的 delta 不变。
- `vr_runtime`：九个可选 hook、逐帧状态、相机恢复、HUD 合成和状态输出。
- `vr_input`：仅向本进程目标窗口投递键盘消息，以及仪表盘关闭后的松键门控；无头显回归验证
  不会向其他窗口投递、不会在仪表盘按键仍按住时恢复游戏动作。
- `gamepad_runtime`：保留原 InputManager 键状态同步；VR 时将 Win32 半边定向发给游戏窗口，
  并依据 SteamVR 输入所有权暂停 / 恢复映射。`vr_input` 中的纯状态机处理 L3＋R3、单键延迟及断线 / 仪表盘重置。
  X 的路标操作走内部 UI seam，避免窗口层 V key-up 切换对白语音。

地址在 IDA 的 PAL4 `launch.exe`（image base 0x400000）验证，运行时按主模块基址重定位，
安装前检查指纹与 x86 指令边界；九个 hook 中任意一个不可用，VR 不启用，桌面继续。

| Hook / 数据 | 地址 | 作用 |
| --- | --- | --- |
| World draw | 0x519C50 | 重绘世界，避开带逻辑推进的 Game_RenderFrame |
| uiFrameManager_Render | 0x4BF240 | HUD 捕获及桌面合成 |
| ShowGameRaster | 0x408200 | 提交 VR 帧，然后原版呈现 |
| ShutdownRenderSystem | 0x4082C0 | 在渲染线程释放 OpenVR / 图形资源 |
| PalcolorMinimap_Draw | 0x40DF00 | 延迟至 HUD 捕获，避免小地图内容遗漏 |
| PalScreenEffect_Draw | 0x41F950 | 保留小地图 → 屏幕效果 → CEGUI 的原始顺序 |
| RW SetSamplerState | 0x768690 | 双眼期间强制过滤，经原包装函数同步 RenderWare 缓存，桌面绘制前恢复 |
| CameraTask_InitFromCameraRecord | 0x592680 | 原任务初始化后提取终点并排队切镜，thiscall |
| VideoMemoryRasterListRelease | 0x76D100 | 原生 Reset 前释放缓存的 D3D9 资源，cdecl |
| Direct3DCreate9 IAT | 0x84180C | 核对导入指针后替换工厂，仅在 VR GPU 传输启用时 |
| frame threshold fcomp / constant | 0x40939B / 0x841988 | 核对 D8 1D 与原操作数后重定向门槛 |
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
.\build\Debug\pal4_vr_tests.exe --gpu
.\build\Debug\vr_probe.exe
```

普通 CTest 不要求 SteamVR。可选 `--graphics` 使用真实 D3D9 / D3D11 设备，验证像素、透明度、
MSAA resolve 和持有 D3D11 纹理时 D3D9 Reset。`--gpu` 要求 Windows D3D9On12，验证 MANAGED 纹理、
两眼不同像素、三组纹理循环复用、尺寸变化、MSAA resolve 和保留 D3D12 提交纹理时的 D3D9 Reset。
普通测试还校验帧门槛补丁的指纹拒绝、只改操作数及模式恢复。probe 必须读到有效头部姿态且双眼 Submit 成功才返回 0。

`cli.exe --pid <PID> state` 提供：

- `vr_requested` 配置状态；`vr_active` 真实帧提交状态；
- `vr_mode`：off / waiting / unavailable / third_person / theater / stopped / diagnostic；
- `vr_headset`、`vr_frames`、`vr_stereo_frames`；
- `vr_input_available`、`vr_force_theater`；
- `vr_eye_width/height`、`vr_msaa_applied`、`vr_anisotropy_applied`：实际画质；
- `vr_story_locked`、`vr_world_scale`、`vr_ui_anchor=room`：舒适模式及 UI；
- `vr_transfer_path`：d3d9on12_gpu / d3d9_readback_d3d11，`vr_gpu_error` 解释兼容回退；
- `vr_ui_visible`、`vr_story_camera`、`vr_story_cuts`：UI 开关、镜头模式、已应用的切镜数；
- `vr_transfer_ms`、`vr_readback_ms`、`vr_upload_ms`：CPU 侧传输调用耗时；GPU 路径仅 HUD / 大屏有读回；
- `vr_world_cpu_ms`、`vr_desktop_cpu_ms`、`vr_frame_work_ms`：世界绘制及 WaitGetPoses 之后到提交的 CPU 耗时；
- `vr_desktop_mirrored`、`vr_buffer_allocations`（兼容桥）、`vr_device_resets`：缓存 / 镜像状态；
- `vr_frame_pacing`、`vr_display_hz`、`vr_compositor_interval_ms`、`vr_compositor_gpu_ms`、
  `vr_reprojection_flags`、`vr_motion_smoothing`：帧调度及 SteamVR 上一帧指标。
  **局部 CPU 工作耗时不是完整帧间隔，D3D12 compositor GPU 时间也不覆盖全部 D3D9On12 工作**；
- `vr_error` 具体初始化、跟踪、投影、传输或提交错误。

Debug 可设置 `PAL4_VR_DIAGNOSTIC=1`，用固定头姿与左右眼间距验证真实游戏渲染：
第八个立体帧输出 `vr-diagnostic/left.bmp`、`right.bmp`、`hud.bmp`。
此模式不连接头显，`vr_active=0`、`vr_diagnostic=1`；Release 忽略环境变量。
检查 HUD 透明度时使用 BMP 原始 alpha 字节，部分查看器会丢弃 BMP alpha。

## v0.2.7 预览版实机记录

2026-09-27～28 在 VRGlass 上确认定位、双眼提交、探索和剧情。用户已确认：

- 手柄 A 可以正常对话；UI 固定在空间中；抗锯齿和场景大小改善。
- GPU 直传版本双眼正常，L3＋R3 可以隐藏并再次恢复 UI，快速转镜头的残影有所减轻。
- 对白无声时，确认原生语音开关为 0；恢复后 43100 / 43101 等配音创建成功，用户确认可听到。
  原生窗口过程在 V key-up 切换此开关，与音量倍率独立，背景音乐 / 音效不受它影响。

在 1960×1960 / 眼、4× MSAA、16× AF 下，旧版兼容传输约 30–34 ms；
复用资源及桌面镜像后传输约 16 ms、渲染工作约 21 ms。GPU 直传隐藏 UI 的有效采样为
渲染工作中位数 3.3 ms、最大 8.16 ms，双眼 CPU 读回为 0；该轮仍受原生 60 Hz 门槛限制，实际约 59 次提交/秒。
取消原生门槛后的另一轮剧情 / UI 显示采样为工作中位数 5.09 ms、最大 13.24 ms，实际约 76 次提交/秒；
SteamVR 仍报告运动平滑。因此不能宣称已稳定达到 90 Hz，也不能宣称残影完全消除。
后台暂停时状态保留最后一帧，采样必须同时确认 `vr_frames` 增长，避免将陈旧状态当作新结果。
不同剧情 / UI、GPU 负载、SteamVR 补帧策略都会影响结果；性能不足时可降低每眼分辨率比例与 MSAA。
本版本没有 TAA 或人为残影叠加；运动平滑会在物体遮挡边缘产生伪影，但还需结合具体场景判断所有残影来源。

Debug / Release 各四组 CTest 全部通过；Release 原生图形与 GPU 图形测试均通过。
测试覆盖数学、相机端点切换、空间 HUD、组合键、配置、原生 D3D9 / D3D11 与 D3D9On12 图像像素和 Reset。
实机已运行多次剧情切镜，尚未穷尽所有剧情、战斗和长时间舒适性。原安装与原存档不由测试程序修改。

V 配音冲突静态证据：原生 WndProc 在 0x40A5FC 判断内部键码 86 / 118，在 0x40A689～0x40A71F 切换 palGlobalData+20。内部 UI seam 的 V 按压已验证不会改变这个开关。

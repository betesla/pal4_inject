# PAL4Plus（P4P）Hook Inventory

## Scope
这份清单只记录 `inject/` 当前消费的 IDA-backed 地址与 patch metadata。

## Active v1 Hooks
- `PackageResourceManager_OpenFile @ 0x66E820`
  - original IDA name: `ScriptManager_LoadScriptFile_2`
  - mode: `replace_with_fallback`
  - patch span: `7`
  - bootstrap order: `5`（最早安装，但失败不阻断其他 hook）
  - reason: 按完整的 `gamedata` 相对路径查询已启用 MOD 的资源索引。命中时把只读文件映射装入原 CPK manager 的空闲句柄槽。未命中或 `.csb` 长度头校验失败时由原函数读取 CPK。
  - diagnostics: 资源请求结果写入 `mods/loose_file_load.log`
  - lifecycle: 继续使用原版 `Package_ReadData / Package_Seek / sub_793C10(close)`，不另建平行流接口
- `cs_TextScriptInterpreter_Initialize @ 0x7E0DA0`
  - mode: 跟随 `loose_file_overlay` 的统一 UI / HookMode
  - calling convention: `bool __thiscall(void *self, const char *file_name, int unused_arg)`
  - patch span: `5`
  - bootstrap order: `6`（紧随 CPK seam 安装，失败不阻断其他 hook）
  - reason: 文本解释器直接读取脚本。宿主查询已启用 MOD，把传到该入口的 `Music.csb` 和 `worldMap.csb` 改查同名 `.cs`。未找到覆盖资源时保留原版读取行为。
  - diagnostics: 与 CPK 资源共用 JSON Lines 日志，脚本覆盖结果标记为 `loader=text_script`
- `ProcessUIEvent @ 0x411900`
  - mode: `replace_with_fallback`
  - patch span: `8`
  - reason: 最小可替换 UI seam，最适合先打通菜单自动化
- `HandleUIMessageAndProcess @ 0x4BF0E0`
  - mode: `replace_with_fallback`
  - patch span: `8`
- `SimulateKeyPressAndRelease @ 0x4BFD70`
  - mode: `observe_only`
  - patch span: `6`
- `ProcessInputs @ 0x4080B0`
  - mode: `observe_only`
  - patch span: `7`
- `UpdateInputDeviceState @ 0x407910`
  - mode: `observe_only`
  - patch span: `5`
- `InitializeDirectInput @ 0x407640`
  - mode: `observe_only`
  - patch span: `5`
- `giTalk script callback @ 0x5DFB10`
  - mode: `replace_with_fallback`
  - patch span: `8`
  - reason: `0x5D8DA0 giTalk` 是注册壳；真正吃对白文本参数的是已注册回调 `ProxyClass_Vtable12 @ 0x5DFB10`
- `DialogueTextShow @ 0x4B7E00`
  - mode: `observe_only`
  - patch span: `8`
  - reason: 对白框文本写入入口，giTalk 回调（0x5DFB10）与 `giRandTalk`（0x5DFEE0）都会调用；随机路人 NPC 对白只走 giRandTalk，不经过 giTalk，因此在这里补查配音表并用 `AudioSystem_PlaySample` 播放 `gamedata\PALSound\<id>.mp3`。giTalk 调用路径通过 `IsGiTalkVoiceRequestActive()` 跳过，避免与 giTalk 自身配音重复。
- `AudioSystem_PlaySample @ 0x658E90`
  - persisted hook id: `audio_system_play_music`（为兼容既有配置保留）
  - mode: `observe_only`
  - patch span: `7`
  - reason: IDA 已确认该函数创建 `AudioSample` 并返回对象 ID；runtime 只在同步的 `giTalk` 请求范围内，从 `AudioSystem+0x34/+0x38` 的活动列表定位该对象，把 `AudioSample+20` 的对象级音量倍率改为 launcher 配置值，再调用 vtable `+44` 的 `SetVolume`
  - isolation: 最终配音音量仍是原游戏全局音效音量乘以对象倍率，背景音乐和其他音效不变
- `CEGUI_Renderer_Constructor_2 @ 0x413580`
  - mode: `replace_with_fallback`
  - patch span: `8`
  - reason: 对共享 renderer ctor 路径上的宽屏分辨率补上“按高度等比缩放 + 左右 pillarbox + 居中”的 UI 渲染语义，避免 16:9 直接横向拉伸 UI
  - black bars: 在原版 4:3 UI 白名单界面渲染队列前追加左右纯黑 quad；不移动或拉伸资源，不引入宽屏 UI Root 支持
- `LoadFontFile @ 0x4BD3B0`
  - mode: `replace_with_fallback`
  - patch span: `7`
  - reason: 只在已知 dynamic UI 字体 `system / systemBold / dialog_simsun` 创建成功后，按中央有效 UI 区域尺寸重发 `setAutoScalingEnabled(true) / setNativeResolution(800,600) / notifyScreenResolution(...)`
  - note:
    - 当前把它当作“实验性、可选 bootstrap hook”放在稳定链之后安装
    - 原因是这条 seam 的 prologue 更容易受编译器生成的 SEH 立即数字节影响
    - 已在当前 PAL4 二进制中确认起始字节：
      - `6A FF 68 99 37 82 00 64 A1 00 00 00 00 50 64 89`
- `SetupMinimapTexture @ 0x40DE10`
  - mode: `observe_only`
  - patch span: `8`
  - reason: 小地图纹理区域原本仍按整屏宽度缩放与定位；宽屏下需要和左下角 HUD 锚点保持一致，避免内容仍停在居中的 UI 框附近
- `SetProperties_4C2550 @ 0x4C2550`
  - mode: `replace_with_fallback`
  - patch span: `8`
  - reason: 纯透传兼容 hook；不再作为宽屏坐标改写入口
  - note: `player_hp_delta / combat_message_* / combat_console_image_* / 胜利图标` 这批对象的统一投影已下移到共享 render sink
- `RenderTextAndImage @ 0x4C26A0`
  - mode: `replace_with_fallback`
  - patch span: `13`
  - reason: 战斗数字、战斗图标、胜利图标等程序控制元素绕过普通 CEGUI 窗口树 renderer；当前只在共享 sink 上把 battle overlay 的旧 fullscreen logical 坐标固定投到 1080p battle overlay target，不再额外加 centered UI origin
- `ui_showCombatHint @ 0x54A1F0`
  - mode: `replace_with_fallback`
  - patch span: `7`
  - reason: 浮动战斗提示窗在原始 `setPosition + 居中` 后仍停留在旧 4:3 逻辑坐标；宽屏下需要整体右移到中央 UI 框
- `ui_showCombatHint2 @ 0x54A960`
  - mode: `replace_with_fallback`
  - patch span: `7`
  - reason: 第二套战斗提示窗与上一条同类，也需要在宽屏时补中央 UI 偏移
- `Camera_UpdateMatrix @ 0x5EA190`
  - mode: `replace_with_fallback`
  - patch span: `7`
  - reason: 在矩阵重建前统一夹紧最终 second angle 到安全区 `[0,89] U [271,360)`，避免 second angle 穿过 `90` 度后的视角翻面
- `D3D9SetPresentParameters @ 0x75F710`
  - mode: `replace_with_fallback`
  - patch span: `10`
  - reason: 复用原始 D3D9 多重采样探测逻辑，在设备创建 / reset 前写入记忆下来的 `MSAA` 请求值
- `BinkPlayer_UpdateAndRender @ 0x65D170`
  - mode: `replace_with_fallback`
  - patch span: `7`
  - reason: PAL4 原始链路在这一层把 Bink 纹理直接按整屏矩形提交，宽屏下会把 4:3 视频拉伸；当前 hook 支持居中 `aspect-fit` 与“按宽度铺满 + 上下裁剪”两种保持比例的矩形
- `PlayerControlUpdate @ 0x427660`
  - mode: `replace_with_fallback`
  - patch span: `6`
  - reason: 这是两套原版移动输入分支之前的共同入口。连接手柄并启用现代控制时，左摇杆直接调用 `MovePlayerInDirection @ 0x427E70`，以活动相机的前向/右向量形成连续方向；走路沿用原版 `0.4x`，跑到快跑阈值间把位移从 `1.0x` 连续插值到 `1.5x`、动画从 `1.0x` 连续插值到原版快跑的 `1.4x`。由于任意方向函数没有原版前进分支中的 `UpdateGridDisplay @ 0x40E210`，Hook 会在移动后补回小地图标记更新。无有效摇杆输入时回退原逻辑。

- `update_object_movement / main camera tail-follow @ 0x424440`
  - current mode: `replace_with_fallback`
  - patch span: `8`
  - reason: 该函数是原版主循环尾部 yaw 自动回正的插值阶段，会在随后调用 `PalActorControl_FlushMainCameraTailYaw` 前直接重建相机矩阵。现代操作已经跟踪当前活动相机时，只屏蔽来自 `0x42498A/0x424A45` 的两次主循环调用，并把插值状态按原版完成路径清零，避免先渲染一帧角色背后角度再恢复；其他调用继续执行原版逻辑。

- `PalActorControl_FlushMainCameraTailYaw @ 0x423FF0`
  - current mode: `replace_with_fallback`
  - reason: 原版主循环会在未检测到鼠标横向输入时从 `0x42499F/0x424A5A` 调用该函数，把主相机尾部 yaw 重新拉回角色背后。现代操作不进入原生鼠标状态，因此在可操作场景相机已被跟踪后屏蔽这两个自动回正调用；初始化、切换模式和 `giFlushTailYAngle` 的显式调用继续执行原版逻辑。剧情相机入口会清除旧跟踪状态，返回可操作场景后再继承新的当前角度。
- `SetCameraMode script callback @ 0x5BC650`
  - mode: `replace_with_fallback`
  - patch span: `6`
  - reason: 保留原脚本调用和附带状态更新；仅在用户启用实验选项时，通过 `CameraManager_SetMode @ 0x5EB960` 恢复脚本切换前的模式，阻止小场景固定镜头覆盖自由镜头。
## Reserved Hooks
- `HandlePlayerInputEvents @ 0x4283B0`
  - mode: reserved
  - patch span: `9`

## Helper Calls Used By `ProcessUIEvent`
- `MapVirtualKeyToUIKey @ 0x412130`
- `EnableMouseCapture @ 0x4120D0`
- `DisableMouseCapture @ 0x4120E0`
- `uiFrameManager_SetCursor @ 0x4BBB70`
  - 3D 场景 `WM_SETCURSOR` 会调用该函数，并在内部执行 Win32 `SetCursor`
  - 手柄光标隐藏期间由注入层在入口直接拦截，避免原生箭头短暂显示
- `PALGameIV_GetInstance @ 0x5B5AF0`
- `UIFrameManager_GetInstance @ 0x4BB650`

## Native Helpers Used By Gamepad Control
- `MovePlayerInDirection @ 0x427E70`
- `SetPlayerMovementMode @ 0x428190`
- `Camera_SetScalarAndUpdateMatrix @ 0x5E9CC0`（R3 跟随距离循环；基准来自当前 CameraManager 模式记录 `+8`，原函数仍负责最终安全钳制）

## Evidence Notes
- 所有地址均已在 IDA 中重新确认。
- 这里的 prologue 指纹用于 runtime 安装前校验；若校验失败，Hook 必须拒绝安装。
- `inject/` 只消费这些常量，不把 `rebuild/src` 当实现依赖。

## VR hooks（可选）

| ID | 地址 | patch span | order |
| --- | --- | --- | --- |
| vr_world_draw | 0x519C50 | 5 | 200 |
| vr_ui_draw | 0x4BF240 | 9 | 201 |
| vr_show_raster | 0x408200 | 5 | 202 |
| vr_shutdown | 0x4082C0 | 5 | 203 |
| vr_minimap_draw | 0x40DF00 | 5 | 204 |
| vr_screen_effect_draw | 0x41F950 | 6 | 205 |
| vr_sampler_state | 0x768690 | 5 | 206 |
| vr_camera_task_init | 0x592680 | 6 | 207 |
| vr_device_release | 0x76D100 | 6 | 208 |

默认 replace_with_fallback，任意安装失败不阻断普通游戏启动，但 VR 要求全部可用。世界、UI、小地图、屏幕效果和相机任务为 thiscall；呈现、退出、sampler setter 和设备释放为 cdecl。
另有启用 VR 时的帧门槛操作数补丁（0x40939B）和启用 GPU 传输时的 Direct3DCreate9 IAT 替换（0x84180C），均核对原值；详见 VR 文档。设置关闭时透传原函数，VR 证据和生命周期见 [VR 文档](vr.md)。

# 配音/音乐覆盖：为什么内容 MOD 做不到，宿主要怎么改

> 结论先说：这是**宿主能力缺口**，不是 MOD 写法问题。内容 MOD 能放的文件只有
> `gamedata/` 下的东西，而宿主认 `gamedata/` 的地方只有资源管理器那一处 seam；
> 音频根本不经过它。要解决只能改宿主 —— 已经在 `src/runtime/miles_audio_overlay.cpp` 实现。

## 1. 为什么内容 MOD 无解

内容 MOD 的全部能力 = 把文件按相对路径放进包里，宿主在某个 seam 上把它顶替掉。
宿主现有的 seam 有三处：

| seam | 覆盖什么 | 音频走不走 |
|---|---|---|
| `OpenPackageResourceFile` / `PackageResourceFileExists` | `.csb` `.db` `ui/**` `EditData/**` | ❌ |
| `BinkPlayer::OpenFile`（0.3.6+） | `gamedata/video/*.bik` | ❌ |
| `AudioSystem_PlaySample` | 只按 `PALSOUND/*.mp3` **算音量倍率**，不碰路径 | 调用它时文件早就读进内存了 |

音频的链路是：

```text
giTalk / BGM 请求
  → 拼出 "gamedata\PALSound\40002.mp3"
  → AIL_file_read(path)        ← Mss32.dll 内部 CreateFileA 打开
  → AIL_set_sample_file(内存镜像)
  → AIL_start_sample
```

`AIL_set_sample_file` 收的是**已经读进内存的字节**，不是路径。所以就算宿主想管，
在 `PlaySample` 上也没有可改写的东西。而 `AIL_file_read` 的调用发生在游戏代码里，
不经过任何 package seam。这就是为什么 `loose_file_load.log` 里 23,974 行记录中，
`PALSound` 和 `.mp3` 命中都是 0。

## 2. 证据链

1. `Mss32.dll` 的导入表里有 `KERNEL32.dll → CreateFileA / ReadFile / FindFirstFileA`
   —— Miles 自己开文件，不走游戏的资源管理器。
2. `launch.exe` 从 `mss32.dll` 导入了 56 个函数，其中**接收文件名**的只有三个：

   | 导出 | 原型 | 用途 |
   |---|---|---|
   | `_AIL_file_read@8` | `void *AIL_file_read(const char*, void* dest)` | 整段读进内存（对白语音） |
   | `_AIL_file_size@4` | `S32 AIL_file_size(const char*)` | 探测存在性/大小 |
   | `_AIL_open_stream@12` | `HAUDIO AIL_open_stream(HDIGDRIVER, const char*, S32)` | 流式打开（BGM） |

   `AIL_set_named_sample_file`（也收文件名）**没有**被导入，所以不用管。
3. `launch.exe` 里存在字符串 `gamedata\PALSound\`、`gamedata\palSound\`、`.mp3`，
   说明路径是运行时拼出来的相对路径。

## 3. 实现：在三个导出上做 IAT 重定向

`src/runtime/miles_audio_overlay.cpp`：

```text
AIL_file_read(name, dest)
  → EffectiveAudioPath(name)
      · 非 MOD 会话 / 松散覆盖开关关闭 → 原样返回
      · 剥掉游戏目录前缀（游戏传绝对路径时）
      · NormalizeLooseResourcePath → 必须 gamedata\... 且扩展名 .mp3/.wav
      · ResolveModResource → 命中 MOD 包内文件就用它的绝对路径
      · MediaAnsiPath → ANSI 全名；转不出就用 8.3 名；再不行回退原版
  → 原 AIL_file_read(生效路径, dest)
```

为什么选 IAT 而不是打代码补丁：

- 不需要 IDA 找 RVA，不需要校验函数序言字节（不受 Mss32 版本影响）；
- 没有 rel32 距离、没有 trampoline 分配失败的问题；
- 只改 `.idata` 一个槽位，出问题就是「不生效」而不是「崩在别人代码里」。

开关复用现有的 `HookId::loose_file_overlay` 模式 —— 语义一致：
**MOD 覆盖游戏文件生效时，音频也一起生效**；只有 `observe_only` 下不接管。

安装时机在 `bootstrap.cpp`，`InstallBootstrapHooks` 之后。注意 `DllMain` 起的
bootstrap 线程与加载器是并发的，`launch.exe` 的导入表可能还没绑定完：槽位可能是
0，也可能还是 hint/name 表的 RVA。这两种值都小于主模块映像大小，安装器会等待
最多 2 秒（200 × 10ms），不把竞态当成失败。写入槽位后会回读校验；任何一步失败，
都已经写入的槽位会按原值复原，不会留下「read 换了、size 没换」的半安装状态。

## 4. 日志与验证

每次真正重定向都会往 `mods/loose_file_load.log` 写一行 `loader="miles"`（和脚本、贴图的
覆盖记录同一套格式，只有 `loader` 不同）：

```json
{"event":"override","loader":"miles","mode":"replace_with_fallback",
 "resource":"gamedata/PALSound/40858.mp3",
 "file":"...\\versions\\0.7.0\\gamedata/PALSound/40858.mp3",
 "reason":"mod_audio_file@ail_file_read","size":112940,"fallback_source":"game_file","fallback_opened":false}
```

`resource` 是游戏请求的相对路径，`file` 是实际交给 Miles 的绝对路径 —— 一行里同时有
「请求了什么」和「换成了什么」，不需要额外的探针。`reason` 中 `@` 后面是命中的 seam
（`ail_file_read` / `ail_file_size` / `ail_open_stream`）。

命中但文件读不到时是 `event="audio_fallback"`，`reason` 为 `mod_file_missing@…` 或
`unrepresentable_path@…`。**没命中就不写日志**（否则每句对白都会留一条噪音）。

启动时在 `mods/pal4_inject_runtime.log` 里应能看到：

```text
hook=miles_audio_overlay media=audio event=installed seams=3 patched=3
```

真机验证（2026-12-15，0.3.11 宿主，实测通过）：同一轮里 40857 / 40858 都命中，
并且磁盘上的两个文件确实不同 ——

| 位置 | sha256 前缀 |
|---|---|
| 游戏目录 `gamedata\PALSound\40857.mp3` | `0594723d…`（= 中文原版备份） |
| 包内 `...\0.7.0\gamedata\PALSound\40857.mp3` | `1f590036…`（英文） |

即：磁盘没被替换，播放的却是包内英文；关掉 MOD 立刻回到中文。

两条旁证，说明边界在哪：

- 音效 `.wav`（`gamedata\palSound\wa01.wav`、`WF011.wav`）包里没有 → 正常回退，不写日志。
- BGM 也走 `ail_open_stream`，但传的是虚拟名 `\\2152,2976704.mp3`（不是真实文件），
  `NormalizeLooseResourcePath` 直接拒绝。**这是预期行为，不要去覆盖它。**

换游戏版本后重跑：

1. `mods/pal4_inject_runtime.log` 应有
   `hook=miles_audio_overlay media=audio event=installed seams=3 patched=3`。
   若出现 `event=installed_shared note=sibling_module_owns_seam`，说明同进程里另有一份宿主
   （`runtime.dll` 与 `modhost.dll` 并存）先接管了，本副本让位，功能仍然有效。
2. 触发一句有配音的对白，`grep '"loader":"miles"' mods/loose_file_load.log` 应有对应的
   `override` 行。
3. 一行都没有，先确认这三个导出还静态存在：
   `dumpbin /imports launch.exe | findstr AIL_` 应看到 `_AIL_file_read@8`、
   `_AIL_file_size@4`、`_AIL_open_stream@12`。若游戏改成自己 `CreateFileA`
   再把内存塞给 `AIL_set_sample_file`，这三个导出会消失，此时退到 §5。

## 5. 方案 B（如果 A 不成立）

直接 hook `kernel32!CreateFileA`（Miles 和游戏都用它），只接 `gamedata\PALSound\*.mp3`
和 `gamedata\Music\*.mp3` 两种情况，命中就换成 MOD 内路径。代价：

- 这是进程级热路径，必须极快，且不能有异常逃逸；
- 要区分「游戏自己要写这个文件」的情形（日志、存档），只能靠 `dwDesiredAccess` 过滤；
- 比 A 危险得多，只在 A 被证伪后才做。

## 6. 这件事的意义

一旦验证通过，内容 MOD 的「可覆盖范围」就从 `gamedata/` 里的资源扩展到**配音与音乐**，
而且带来两个直接收益：

- 包内 1.1GB 的 mp3 不再是「只能随包分发、用户还得手动铺」的死重，装完即生效；
- 游戏目录可以保持原版（中文配音在盘上），MOD 开着的时候听英文，关掉立刻回到中文，
  不需要再跑 `_pal4_work/switch_palsound.py`。

上游 0.3.11 没有这一层（它只加了 BIK 的 `BinkPlayer::OpenFile`）。做成通用能力还缺两处配套，
不在本改动范围内：

- 媒体配额已经覆盖 `gamedata/PALSound/*.mp3` / `*.wav`（独立额度现为 8 GiB），不用改；
- 需要改的是作者文档和 `p4mod.py inspect` 的提示语，告诉作者这些文件从这一版起会被自动读到。

## 7. 已知限制与隐患

按「会不会崩、会不会静默失效」排序，都是有意接受的取舍：

1. **依赖 `launch.exe` 静态导入的三个具名符号。** `_AIL_file_read@8`、`_AIL_file_size@4`、
   `_AIL_open_stream@12` 一旦改成动态 `GetProcAddress` 或按序号导入，这里就找不到槽位 ——
   表现是**静默不生效**，不是崩溃（`PatchImportSlot` 返回 `unresolved`）。
   游戏换版本后按 §4 第 3 步确认一次。

2. **只改游戏主模块的导入表。** 如果有第三方模块自己 `LoadLibrary("mss32")` 再直接调用，
   绕开主模块的 IAT，这里管不到。实测 Path 4 的对白与 BGM 都走主模块，够用。

3. **返回的指针指向本次调用的 `std::string`。** 这一条已经用当前 `Mss32.dll` 反汇编查实：
   `file_read` / `file_size` 在入口调用内部打开函数并立即读取；`open_stream` 在入口用文件名
   打开句柄，随后只把句柄和文件位置保存在流对象里，`0x2111CE00` 及后续格式解析不再访问
   传入的文件名指针。因此当前版本不存在跨调用保存指针的问题。换 Mss32 版本后若出现
   「播放几句后随机崩」，仍需重新确认这一点，临时对策是改用 `thread_local` 缓冲。

4. **音频线程上做文件系统调用。** `EffectiveAudioPath` 里有 `file_size`、`generic_string`、
   `WideCharToMultiByte`，极端情况下还有 `GetShortPathNameW`。单次很轻（对白一句一次），
   但没有缓存 —— 如果哪天出现音频卡顿，先怀疑这里，加一层 `path → 结果` 的缓存。

5. **不做内容校验。** MOD 里放一个坏 mp3，Miles 打不开就是打不开，宿主不会回退原版
   （现有 `ValidateLoosePackageFile` 只校验 `.csb` 的头部长度）。这是刻意的：音频格式
   千差万别，宿主不该猜。代价是坏包表现为「这句没声音」。

6. **异常一律吞掉。** 钩子外面套了 `catch (...)`，任何失败都退回原路径。好处是绝不会
   把「覆盖失败」升级成「进程死」；坏处是出问题时不报错，只能在 `loose_file_load.log`
   里看不到 `override` 行来反推。

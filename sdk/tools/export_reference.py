#!/usr/bin/env python3
"""Export the reviewed original-function inventory and GPL source excerpts."""
# SPDX-License-Identifier: MIT
import argparse
import json
from pathlib import Path
import re
import subprocess

ANALYSIS = "https://github.com/betesla/PAL4Source/blob/main/manifest.json"
ORIGINAL_SHA256 = "9b7f7824b47cb6a06893a544323bb4f9692a79321a052aeabb341ce4035f88c3"
IMAGE_BASE = 0x400000

# Source exports are limited to explicitly reviewed project-owned source pairs.
# Keep names tied to the exact address and confirmed ledger symbol.
REVIEWED_SOURCES = {
    0x401000: ("game/core/base/status_check_handler", "StatusCheckHandler::HandleStatusCheck"),
    0x401030: ("game/core/events/callback_state_initializer", "CallbackState::Initialize"),
    0x401050: ("game/core/events/callback_object_lifecycle", "CallbackObjectLifecycle::DestroyThunk"),
    0x401060: ("game/core/events/callback_object_lifecycle", "CallbackObjectLifecycle::Destroy"),
    0x4078E0: ("game/core/session/input_manager", "InputManager::ReleaseKeyboardDevice"),
    0x409E00: ("game/core/session/game_render_system", "GameRenderSystem::ResizeRenderScreen"),
    0x7DE2C0: ("game/core/scripting/script_interpreter_base", "ScriptInterpreterBase::Initialize"),
    0x7E0FA0: ("game/core/scripting/script_binary_interpreter", "ScriptBinaryInterpreter::GetBuffer"),
}

KEYWORDS = (
    ("战斗 换人 队列 技能", r"combat|battle|atb|monster|skill|roster"),
    ("相机 视角", r"camera|perspective|viewport"),
    ("输入与手柄", r"input|gamepad|mouse|keyboard"),
    ("界面 菜单 字体", r"gui|interface|menu|dialog|font|portrait|minimap|(?:^|_|::)ui"),
    ("音频与配音", r"sound|talk|voice|music|audio"),
    ("脚本", r"script|interpreter|bytecode|csb"),
    ("资源", r"resource|pack|cpk|archive"),
    ("渲染", r"render|texture|d3d|raster"),
    ("角色", r"role|actor|clump|player|npc"),
    ("动画", r"animation|pose|motion"),
    ("存档", r"save|loadgame|archive"),
    ("道具 装备 商店", r"inventory|item|artifact|equipment|shop"),
)

SDK_ENTRIES = (
    ("PAL4_MOD_EVENT_SCRIPT_QUERY", "脚本", "从 CS 向原生 MOD 同步查询私有布尔状态", "script query giGetVisibleObject P4M 私有查询"),
    ("PAL4_MOD_EVENT_SKIN_MESH", "动画", "绘制前替换绑定空间顶点与法线", "skin dynamic mesh 顶点"),
    ("PAL4_MOD_EVENT_SKELETON_POSE", "动画", "插值完成后、构建骨骼矩阵前的局部姿势", "skeleton pose 弹簧骨 骨骼 HAnim"),
    ("PAL4_MOD_EVENT_FRAME", "输入与手柄", "游戏线程的帧回调", "frame 游戏帧 update"),
    ("PAL4_MOD_EVENT_KEY", "输入与手柄", "游戏按键处理", "key 键盘 快捷键 按键"),
    ("PAL4_MOD_EVENT_SETTING", "配置", "声明式 MOD 面板设置变更", "setting 参数 实时配置"),
    ("PAL4_MOD_EVENT_RENDER", "渲染", "渲染通知", "render 图形 绘制"),
    ("PAL4_MOD_EVENT_BOOTSTRAP", "启动", "游戏启动时的一次性回调", "bootstrap 启动 初始化"),
    ("PAL4_MOD_EVENT_SESSION_READY", "启动", "输入线程上的首次就绪通知", "ready 会话 游戏线程 首帧"),
    ("PAL4_MOD_EVENT_UI_LAYOUT", "界面", "游戏线程上的 UI 布局读写回调", "ui layout 布局 坐标 宽屏 HUD"),
    ("Pal4ModHostV1.is_mod_active", "兼容", "查询进入本次会话的 MOD ID", "active mod 查询 模组 共存 加载"),
)


def git(root, *args):
    return subprocess.run(["git", "-C", str(root), *args], check=True, stdout=subprocess.PIPE).stdout


def read_pinned(root, commit, path):
    return git(root, "show", f"{commit}:{path}")


def host_hooks(host):
    constants = (host / "include/pal4inject/ida_addresses.h").read_text(encoding="utf-8")
    addresses = {
        name: int(address, 16)
        for name, address in re.findall(r"(k[A-Za-z0-9_]+)\s*=\s*(0x[0-9A-Fa-f]+)", constants)
    }
    inventory = (host / "src/common/hook_inventory.cpp").read_text(encoding="utf-8")
    return {
        addresses[name]: (hook, convention)
        for hook, name, convention in re.findall(
            r"HookId::(\w+)\s*,\s*ida::(\w+)\s*,\s*CallingConvention::(\w+)", inventory
        )
        if name in addresses
    }


def make_reference(rewrite_root, host_root, output, build_id=None):
    build_id = build_id or "pal4_rw_11"
    commit = git(rewrite_root, "rev-parse", "--verify", "HEAD^{commit}").decode().strip()
    ida = json.loads(read_pinned(rewrite_root, commit, "tools/reconstruction/ida_function_inventory.json"))
    if int(ida["image_base"], 16) != IMAGE_BASE:
        raise ValueError("The reference inventory does not match the PAL4 RW 1.1 image base.")
    ledger = json.loads(read_pinned(rewrite_root, commit, "docs/research/ownership_reviews.json"))
    reviews = {int(row["address"], 16): row for row in ledger["functions"]}
    hooks = host_hooks(host_root)
    source_mappings = {}
    source_root = output / "source"
    source_root.mkdir(parents=True, exist_ok=True)
    assets = {}
    for path in ("LICENSE", "docs/LICENSING.md", "docs/THIRD_PARTY_NOTICES.md"):
        assets[path] = read_pinned(rewrite_root, commit, path)
    for address, (path, symbol) in REVIEWED_SOURCES.items():
        review = reviews.get(address, {})
        if review.get("status") != "game_rewritten" or review.get("ownership") != "game":
            continue
        if symbol not in review.get("implementation_or_api", ""):
            continue
        cpp_path = path + ".cpp"
        code = read_pinned(rewrite_root, commit, cpp_path)
        lines = code.decode("utf-8-sig").splitlines()
        match = re.compile(r"\b" + re.escape(symbol) + r"\s*\(")
        at = next((n for n, line in enumerate(lines, 1) if match.search(line)), None)
        if at is None:
            continue
        header = path + ".h"
        source_mappings[address] = {"commit": commit, "path": cpp_path, "line": at}
        assets[cpp_path], assets[header] = code, read_pinned(rewrite_root, commit, header)
    for path, original in sorted(assets.items()):
        target = source_root / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(original)
    (source_root / "README.md").write_text(
        f"# PAL4Plus 重建源码参考\n\n来源提交 `{commit}`。跟随仓库原有 GPL-3.0-or-later 声明。\n\n"
        "此目录提供已审核的参考片段。查看 SDK 的索引对应行和源码。\n", encoding="utf-8")

    rows = [
        {"name": name, "module": module, "meaning": meaning, "aliases": aliases,
         "sdk_entry": name, "kind": "sdk", "status": "sdk_available", "build": build_id}
        for name, module, meaning, aliases in SDK_ENTRIES
    ]
    unique = set()
    for item in ida["functions"]:
        address = int(item["address"], 16)
        if address in unique:
            raise ValueError(f"Duplicate IDA start 0x{address:08X}.")
        unique.add(address)
        history = reviews.get(address, {})
        hook, convention = hooks.get(address, ("", ""))
        implementation = history.get("implementation_or_api", "")
        aliases = " ".join(label for label, pattern in KEYWORDS
                           if re.search(pattern, f"{item['name']} {implementation} {hook}", re.I))
        reviewed = address in source_mappings
        rows.append({
            "kind": "research",
            "build": build_id,
            "exe_sha256": ORIGINAL_SHA256,
            "address": f"0x{address:08X}",
            "rva": f"0x{address - IMAGE_BASE:08X}",
            "name": item["name"],
            "module": aliases.split(" ")[0] if aliases else "待分类",
            "aliases": aliases,
            "meaning": history.get("treatment", ""),
            "implementation": implementation,
            "status": history.get("status", "pending"),
            "evidence": history.get("evidence_document", ""),
            "calling_convention": convention or None,
            "host_hook": hook or None,
            "sdk_entry": None,
            "source": source_mappings[address] if reviewed else None,
        })
    if len(unique) != ida["function_count"]:
        raise ValueError("IDA inventory size mismatch.")
    index = output / "functions.jsonl"
    with index.open("w", encoding="utf-8", newline="\n") as file:
        for row in rows:
            file.write(json.dumps(row, ensure_ascii=False) + "\n")

    title = [
        "# PAL4Plus 函数索引", "",
        f"- 重建源码提交 `{commit}`",
        f"- IDA 原版样本 SHA-256 `{ORIGINAL_SHA256}`",
        f"- 原版样本与 IDA [来源清单]({ANALYSIS})",
        f"- 收录 {len(unique):,} 个原版函数起点。地址来自 x86 原版样本。",
        "- 已审核参考源码位于 [source/](source/)，与本索引同包提供。", "",
        "### SDK 调用入口", "",
    ]
    for name, module, meaning, _ in SDK_ENTRIES:
        title.append(f"- `{name}` · {module} · {meaning}")
    title.extend(["", "### 原版函数与研究记录", "",
        "纪要中的模块名称用于检索。待确认的调用约定标为“待验证”。",
        "有宿主内部采样点的条目依然属于研究记录，公开 ABI 以 SDK 头文件为准。", ""])

    pages = output / "pages"
    pages.mkdir(exist_ok=True)
    native = rows[len(SDK_ENTRIES):]
    for start in range(0, len(native), 1000):
        chunk = native[start:start + 1000]
        filename = f"{start + 1:05}-{start + len(chunk):05}.md"
        title.append(f"- [{chunk[0]['address']}–{chunk[-1]['address']}](pages/{filename})")
        body = [
            "# 原版函数与研究记录", "",
            "[返回索引](../INDEX.md)", "",
            "| 地址 | 原符号 | 调用约定 | 状态 | 重建符号 / 参考源码 |",
            "| --- | --- | --- | --- | --- |",
        ]
        for row in chunk:
            source = row["source"]
            location = f"[源码 L{source['line']}](../source/{source['path']}#L{source['line']})" if source else ""
            fields = (
                row["address"], row["name"], row["calling_convention"] or "待验证",
                row["status"], (row["implementation"] + " " + location).strip(),
            )
            body.append("| " + " | ".join(str(value).replace("|", "&#124;").replace("\n", " ") for value in fields) + " |")
        (pages / filename).write_text("\n".join(body) + "\n", encoding="utf-8")
    (output / "INDEX.md").write_text("\n".join(title) + "\n", encoding="utf-8")
    return len(unique), len(source_mappings)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rewrite-root", type=Path, required=True)
    parser.add_argument("--host-root", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--build-id")
    options = parser.parse_args()
    functions, sources = make_reference(options.rewrite_root, options.host_root, options.output, options.build_id)
    print(f"{functions} function entries; {sources} audited source mappings.")

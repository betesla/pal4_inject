#!/usr/bin/env python3
"""Build PAL4Plus host packages, individual official MODs, and the author SDK."""
# SPDX-License-Identifier: MIT
import argparse
import ctypes
import hashlib
from ctypes import wintypes
import json
import os
from pathlib import Path
import re
import shutil
import sys
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile

sys.dont_write_bytecode = True
from export_reference import ORIGINAL_SHA256, make_reference
from p4mod import (
    CS_SCRIPT_DIRECTORY, VERSION, create_package, inspect_package, json_bytes, public_key_from_private, sha256_file,
    signature_for, validate_manifest, validate_x86_dll, verify_signature,
)


HOST_BINARIES = {
    "d3d9.dll": "d3d9.dll",
    "PAL4Mods.exe": "PAL4Mods.exe",
    "mods/modhost.dll": "modhost.dll",
    "mods/cli.exe": "cli.exe",
}
NOTICE_FILES = (
    ("Dear ImGui", "third_party/imgui/LICENSE.txt"),
    ("nlohmann/json", "third_party/nlohmann/LICENSE.MIT"),
    ("SDL", "third_party/sdl/LICENSE.txt"),
)
CS_GAME_SCRIPTS = tuple(
    [f"M{number:02d}.cs" for number in range(1, 21)] +
    [f"Q{number:02d}.cs" for number in range(1, 15)] +
    ["Music.cs", "script.cs", "worldMap.cs"]
)


def embed_official_mods(root, launcher, official_mods, directory):
    approvals = []
    for package in official_mods:
        manifest = inspect_package(package)
        approvals.append({"id": manifest["id"], "public_key": manifest["public_key"]})
    bundle = directory / "official-mods.zip"
    pack_default_bundle(bundle, official_mods)

    definitions = (root / "src/launcher/launcher_resources.h").read_text(encoding="utf-8")
    ids = {name: int(value) for name, value in re.findall(r"#define (IDR_DEFAULT_MOD_\w+) (\d+)", definitions)}
    api = ctypes.WinDLL("kernel32", use_last_error=True)
    begin = api.BeginUpdateResourceW
    begin.argtypes = (wintypes.LPCWSTR, wintypes.BOOL)
    begin.restype = wintypes.HANDLE
    update = api.UpdateResourceW
    update.argtypes = (wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p, wintypes.WORD,
                       ctypes.c_void_p, wintypes.DWORD)
    update.restype = wintypes.BOOL
    end = api.EndUpdateResourceW
    end.argtypes = (wintypes.HANDLE, wintypes.BOOL)
    end.restype = wintypes.BOOL
    handle = begin(str(launcher), False)
    if not handle:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        for name, data in [("IDR_DEFAULT_MOD_BUNDLE", bundle.read_bytes()),
                           ("IDR_DEFAULT_MOD_APPROVALS", json_bytes(approvals))]:
            content = ctypes.create_string_buffer(data)
            if not update(handle, 10, ids[name], 0, content, len(data)):  # RT_RCDATA
                raise ctypes.WinError(ctypes.get_last_error())
    except BaseException:
        end(handle, True)
        raise
    if not end(handle, False):
        raise ctypes.WinError(ctypes.get_last_error())


def verified_game_executable(path):
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != ORIGINAL_SHA256:
        raise ValueError("The supplied game executable is not the supported PAL4 RW 1.1 build.")
    return data


def build_host(root, binaries, destination, version, notes, game_exe, official_mods=None, *, pure_variant=False):
    variant = "Pure_Host" if pure_variant else "Standard_Host"
    package = destination / f"PAL4Plus_{variant}_v{version}_win32.zip"
    with TemporaryDirectory(prefix="pal4mod-host-") as stage:
        stage_path = Path(stage)
        notices = stage_path / "THIRD_PARTY_NOTICES.txt"
        notices.write_text("\n\n".join(
            title + "\n" + (root / path).read_text(encoding="utf-8-sig")
            for title, path in NOTICE_FILES), encoding="utf-8")
        files = {relative: binaries / source for relative, source in HOST_BINARIES.items()}
        if official_mods is not None:
            launcher = stage_path / "PAL4Mods.exe"
            shutil.copyfile(files["PAL4Mods.exe"], launcher)
            embed_official_mods(root, launcher, official_mods, stage_path)
            files["PAL4Mods.exe"] = launcher
        files["mods/THIRD_PARTY_NOTICES.txt"] = notices
        owner = stage_path / "proxy-owner"
        owner.write_bytes((sha256_file(files["d3d9.dll"]) + "\n").encode("ascii"))
        files["mods/proxy-owner"] = owner
        if pure_variant:
            opt_out = stage_path / "skip-official-mods"
            opt_out.touch()
            files["mods/skip-official-mods"] = opt_out
        with ZipFile(package, "w", ZIP_DEFLATED) as archive:
            for path, source in files.items():
                archive.write(source, path)
            archive.writestr("PAL4.exe", game_exe)
        if not pure_variant:
            # 0.3.3 accepts this exact filename and rejects PAL4.exe in host
            # updates. New installs get the complete archive above; updates
            # reuse the exact manager bytes and never replace the player's EXE.
            upgrade = destination / f"PAL4Plus_Host_v{version}_win32.zip"
            with ZipFile(upgrade, "w", ZIP_DEFLATED) as archive:
                for path, source in files.items():
                    archive.write(source, path)
            spec = {
                "schema_version": 2, "version": version, "channel": "stable",
                "platform": "win32", "notes": notes, "remove": [],
                "files": [{"path": path, "size": source.stat().st_size, "sha256": sha256_file(source)}
                          for path, source in files.items()],
                "package": {"name": upgrade.name, "size": upgrade.stat().st_size, "sha256": sha256_file(upgrade)},
            }
            update = destination / "host-update"
            update.mkdir(exist_ok=True)
            (update / "update.json").write_bytes(json_bytes(spec))
    return package


def official_manifests(root):
    definition = json.loads((root / "mods/official.json").read_text(encoding="utf-8"))
    if definition.get("schema") != 1:
        raise ValueError("Unsupported official MOD catalog schema.")
    updates = definition["update_base_url"]
    ids = set()
    for item in definition["mods"]:
        manifest = {
            "schema": 1, "kind": "official", "author": "北风7P", "homepage": "https://space.bilibili.com/109801988",
            "supports": ["pal4_rw_11"], "conflicts": [], **item,
        }
        if manifest["kind"] != "official":
            raise ValueError(f"Recommended catalog entry must be official: {manifest['id']}")
        feature = manifest.get("feature", "")
        from_build = manifest.pop("native_output", None)
        if from_build != f"pal4mod_{feature}.dll":
            raise ValueError(f"{manifest['id']} must use native_output pal4mod_{feature}.dll.")
        manifest["entry"] = f"bin/{feature}.dll"
        validate_manifest(manifest)
        mod_id = manifest["id"]
        manifest["update_url"] = f"{updates}{mod_id}/update.json"
        if mod_id in ids:
            raise ValueError(f"Repeated official MOD: {mod_id}")
        ids.add(mod_id)
        yield manifest, from_build


def check_cs_script_archive(manifest, source_archive):
    source = manifest["script_source"]
    if source_archive is None or not source_archive.is_file():
        raise ValueError("Supply --cs-scripts-archive with the pinned archive from " +
                         f"{source['repository']}/archive/{source['revision']}.zip")
    if sha256_file(source_archive) != source["archive_sha256"]:
        raise ValueError("CS script archive SHA-256 does not match mods/official.json.")


def stage_cs_scripts(manifest, source_archive, payload):
    check_cs_script_archive(manifest, source_archive)
    prefix = f"pal4_descripts-{manifest['script_source']['revision']}/script/"
    destination = payload / CS_SCRIPT_DIRECTORY
    destination.mkdir(parents=True)
    with ZipFile(source_archive) as archive:
        for name in CS_GAME_SCRIPTS:
            with archive.open(prefix + name) as source, (destination / name).open("wb") as script:
                shutil.copyfileobj(source, script)


def prepare_official_mods(root, binaries, private_key, cs_scripts_archive=None):
    if not private_key:
        raise ValueError("Official adapters require --official-key or PAL4PLUS_OFFICIAL_KEY_FILE.")
    mods = []
    for manifest, from_build in official_manifests(root):
        native_binary = binaries / from_build
        if not native_binary.is_file():
            raise ValueError(f"Configured official adapter DLL is missing: {native_binary}")
        if manifest["feature"] == "cs_scripts":
            check_cs_script_archive(manifest, cs_scripts_archive)
        validate_x86_dll(native_binary)
        mods.append((manifest, native_binary))
    probe = b"PAL4Plus official release key preflight"
    signing_key = public_key_from_private(private_key).hex()
    verify_signature(probe, signature_for(probe, private_key), signing_key)
    return mods


def pack_default_bundle(package, packages):
    with ZipFile(package, "w", ZIP_DEFLATED) as archive:
        archive.writestr("bundle.json", json_bytes({"schema": 1, "packages": [p.name for p in packages]}))
        for path in packages:
            archive.write(path, path.name)


def build_official_packages(root, destination, mods, private_key, cs_scripts_archive=None):
    independent = destination / "mods"
    independent.mkdir(exist_ok=True)
    packages = []
    for manifest, native_binary in mods:
        mod_id = manifest["id"]
        path = independent / f"{mod_id}-{manifest['version']}.p4mod.zip"
        with TemporaryDirectory(prefix="pal4mod-payload-") as stage:
            stage_path = Path(stage)
            binary_dir = stage_path / "bin"
            binary_dir.mkdir()
            shutil.copyfile(native_binary, stage_path / manifest["entry"])
            if manifest["feature"] == "cs_scripts":
                stage_cs_scripts(manifest, cs_scripts_archive, stage_path)
            elif manifest["feature"] == "steamvr":
                shutil.copyfile(root / "third_party/openvr/bin/win32/openvr_api.dll",
                                binary_dir / "openvr_api.dll")
                shutil.copyfile(root / "third_party/openvr/LICENSE", binary_dir / "OPENVR_LICENSE.txt")
            create_package(manifest, stage_path, path, private_key)
        packages.append(path)
    return packages


def reuse_official_packages(root, source, destination):
    independent = destination / "mods"
    independent.mkdir(exist_ok=True)
    packages = []
    for manifest, _ in official_manifests(root):
        mod_id = manifest["id"]
        filename = f"{mod_id}-{manifest['version']}.p4mod.zip"
        original = source / mod_id / filename
        if not original.is_file():
            original = source / filename
        actual = inspect_package(original)
        if any(actual.get(key) != value for key, value in manifest.items()):
            raise ValueError(f"The published package does not match the official MOD definition: {filename}")
        if manifest["feature"] == "cs_scripts":
            packaged_files = {file["path"] for file in actual["files"]}
            if not all(CS_SCRIPT_DIRECTORY + name in packaged_files for name in CS_GAME_SCRIPTS):
                raise ValueError(f"The published CS package is missing bundled scripts: {filename}")
        target = independent / filename
        if original.resolve() != target.resolve():
            shutil.copyfile(original, target)
        packages.append(target)
    return packages


def eligible_sdk_file(path):
    source_formats = {".cpp", ".def", ".h", ".json", ".md", ".py", ".tsv", ".txt"}
    return path.is_file() and not any(
        folder in {"__pycache__", ".git", "build"} for folder in path.parts
    ) and (path.suffix.lower() in source_formats or path.name == "LICENSE")


def build_sdk(root, rewrite, destination, version, build_id):
    package = destination / f"PAL4Plus_MOD_SDK_v{version}.zip"
    with TemporaryDirectory(prefix="pal4mod-reference-") as stage:
        stage_path = Path(stage)
        functions, sources = make_reference(rewrite, root, stage_path, build_id)
        if functions == 0 or sources == 0:
            raise ValueError("The SDK release requires a verified reference index and reference source.")
        reference_name = "PAL4Plus-Reference-Source.zip"
        shutil.copyfile(stage_path / reference_name, destination / reference_name)
        with ZipFile(package, "w", ZIP_DEFLATED) as archive:
            for path in sorted((root / "sdk").rglob("*")):
                if eligible_sdk_file(path):
                    archive.write(path, path.relative_to(root / "sdk").as_posix())
            for path in sorted((root / "include/pal4mods").glob("*.h")):
                archive.write(path, f"include/pal4mods/{path.name}")
            docs = root / "docs"
            for path in sorted([*docs.glob("mod_author*.md"), docs / "mod_cli.md"]):
                archive.write(path, f"docs/{path.name}")
            for path in sorted(stage_path.rglob("*")):
                if path.is_file() and path.name != reference_name:
                    archive.write(path, "reference/" + path.relative_to(stage_path).as_posix())
    return package


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-directory", type=Path, required=True)
    parser.add_argument("--configuration", default="Release")
    parser.add_argument("--version")
    parser.add_argument("--game-exe", required=True, type=Path, help="Verified RW 1.1 executable to include in both installers")
    parser.add_argument("--destination", type=Path, required=True)
    parser.add_argument("--reference-root", type=Path, required=True)
    parser.add_argument("--build-id")
    parser.add_argument("--notes", type=Path)
    parser.add_argument("--official-key", type=Path, default=os.environ.get("PAL4PLUS_OFFICIAL_KEY_FILE"),
                        help="Local private P-256 key file for configured official adapter DLLs")
    parser.add_argument("--official-packages", type=Path,
                        help="Directory of previously published official packages to reuse byte for byte")
    parser.add_argument("--cs-scripts-archive", type=Path,
                        help="Pinned pal4_descripts source ZIP for building new official packages")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    version = args.version
    if not version:
        version_line = re.search(r"project\(\s*pal4_inject\s+VERSION\s+(\d+\.\d+\.\d+)",
                                 (root / "CMakeLists.txt").read_text(encoding="utf-8"), re.I)
        if not version_line:
            parser.error("CMake project version not detected. Specify --version.")
        version = version_line.group(1)
    version = version.removeprefix("v")
    if not VERSION.fullmatch(version):
        parser.error("Version must use X.Y.Z.")
    binaries = args.build_directory.resolve()
    if (binaries / args.configuration).is_dir():
        binaries = binaries / args.configuration
    missing = [path for path in HOST_BINARIES.values() if not (binaries / path).is_file()]
    if missing:
        parser.error("Build the host before packaging. Missing: " + ", ".join(missing))
    try:
        game_exe = verified_game_executable(args.game_exe)
        if not args.official_packages:
            private_key = args.official_key.read_bytes() if args.official_key else None
            official_mods = prepare_official_mods(root, binaries, private_key, args.cs_scripts_archive)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    destination = args.destination.resolve()
    destination.mkdir(parents=True, exist_ok=True)
    notes = args.notes.read_text(encoding="utf-8-sig") if args.notes else ""
    try:
        if args.official_packages:
            packages = reuse_official_packages(root, args.official_packages, destination)
        else:
            packages = build_official_packages(root, destination, official_mods, private_key, args.cs_scripts_archive)
        print(build_host(root, binaries, destination, version, notes, game_exe, packages))
        print(build_host(root, binaries, destination, version, notes, game_exe, pure_variant=True))
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(build_sdk(root, args.reference_root.resolve(), destination, version, args.build_id))


if __name__ == "__main__":
    main()

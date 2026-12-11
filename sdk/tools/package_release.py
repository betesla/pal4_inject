#!/usr/bin/env python3
"""Build the PAL4Plus host release or the standalone author SDK."""
# SPDX-License-Identifier: MIT
import argparse
import ctypes
from ctypes import wintypes
import hashlib
import json
from pathlib import Path
import re
import sys
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile

sys.dont_write_bytecode = True
from export_reference import ORIGINAL_SHA256, make_reference
from p4mod import VERSION, json_bytes, sha256_file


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


def verified_game_executable(path):
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != ORIGINAL_SHA256:
        raise ValueError("The supplied game executable is not the supported PAL4 RW 1.1 build.")
    return data


def require_unbundled_launcher(root, path):
    definitions = (root / "src/launcher/launcher_resources.h").read_text(encoding="utf-8")
    resources = re.findall(r"^#define IDR_DEFAULT_MOD_\w+ (\d+)$", definitions, re.MULTILINE)
    if not resources:
        raise ValueError("Could not identify the legacy MOD bundle resources.")

    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.LoadLibraryExW.argtypes = (wintypes.LPCWSTR, wintypes.HANDLE, wintypes.DWORD)
    kernel.LoadLibraryExW.restype = wintypes.HMODULE
    kernel.FindResourceW.argtypes = (wintypes.HMODULE, ctypes.c_void_p, ctypes.c_void_p)
    kernel.FindResourceW.restype = wintypes.HRSRC
    kernel.FreeLibrary.argtypes = (wintypes.HMODULE,)

    # Inspect PE resources as data, never execute the launcher.
    handle = kernel.LoadLibraryExW(str(path), None, 0x02 | 0x20)  # AS_DATAFILE | AS_IMAGE_RESOURCE
    if not handle:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        if any(kernel.FindResourceW(handle, int(resource), 10) for resource in resources):  # RT_RCDATA
            raise ValueError("PAL4Mods.exe contains an embedded official MOD bundle; use the build output.")
    finally:
        kernel.FreeLibrary(handle)


def build_host(root, binaries, destination, version, notes, game_exe):
    data = verified_game_executable(game_exe)
    require_unbundled_launcher(root, binaries / HOST_BINARIES["PAL4Mods.exe"])
    package = destination / f"PAL4Plus_Host_v{version}_win32.zip"
    with TemporaryDirectory(prefix=".pal4mod-host-", dir=destination) as stage:
        stage_path = Path(stage)
        notices = stage_path / "THIRD_PARTY_NOTICES.txt"
        notices.write_text("\n\n".join(
            title + "\n" + (root / path).read_text(encoding="utf-8-sig")
            for title, path in NOTICE_FILES), encoding="utf-8")
        files = {relative: binaries / source for relative, source in HOST_BINARIES.items()}
        files["mods/THIRD_PARTY_NOTICES.txt"] = notices
        owner = stage_path / "proxy-owner"
        owner.write_bytes((sha256_file(files["d3d9.dll"]) + "\n").encode("ascii"))
        files["mods/proxy-owner"] = owner
        prepared_package = stage_path / package.name
        with ZipFile(prepared_package, "w", ZIP_DEFLATED) as archive:
            for path, source in files.items():
                archive.write(source, path)
            archive.writestr("PAL4.exe", data)

        # The updater verifies the entire installer, but never writes PAL4.exe.
        spec = {
            "schema_version": 3, "version": version, "channel": "stable",
            "platform": "win32", "notes": notes, "remove": [],
            "game_exe": {"size": len(data), "sha256": ORIGINAL_SHA256},
            "files": [{"path": path, "size": source.stat().st_size, "sha256": sha256_file(source)}
                      for path, source in files.items()],
            "package": {"name": package.name, "size": prepared_package.stat().st_size,
                        "sha256": sha256_file(prepared_package)},
        }
        prepared_manifest = stage_path / "update.json"
        prepared_manifest.write_bytes(json_bytes(spec))
        update = destination / "host-update"
        update.mkdir(exist_ok=True)
        prepared_package.replace(package)
        prepared_manifest.replace(update / "update.json")
    return package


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
        with ZipFile(package, "w", ZIP_DEFLATED) as archive:
            for path in sorted((root / "sdk").rglob("*")):
                if eligible_sdk_file(path):
                    archive.write(path, path.relative_to(root / "sdk").as_posix())
            for path in sorted((root / "include/pal4mods").glob("*.h")):
                archive.write(path, f"include/pal4mods/{path.name}")
            docs = root / "docs"
            for path in sorted([
                *docs.glob("mod_author*.md"), docs / "mod_cli.md", docs / "mod_host.md", docs / "auto_update.md",
            ]):
                archive.write(path, f"docs/{path.name}")
            for path in sorted(stage_path.rglob("*")):
                if path.is_file():
                    archive.write(path, "reference/" + path.relative_to(stage_path).as_posix())
    return package


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--destination", type=Path, required=True)
    parser.add_argument("--version")
    parser.add_argument("--build-directory", type=Path)
    parser.add_argument("--configuration", default="Release")
    parser.add_argument("--game-exe", type=Path, help="Verified RW 1.1 executable to include in the installer")
    parser.add_argument("--notes", type=Path)
    parser.add_argument("--sdk-only", action="store_true", help="Build the author SDK independently")
    parser.add_argument("--reference-root", type=Path, help="Reference checkout for --sdk-only")
    parser.add_argument("--build-id")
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
    destination = args.destination.resolve()
    try:
        if args.sdk_only:
            if args.reference_root is None:
                parser.error("--sdk-only requires --reference-root.")
            destination.mkdir(parents=True, exist_ok=True)
            print(build_sdk(root, args.reference_root.resolve(), destination, version, args.build_id))
            return

        if args.build_directory is None or args.game_exe is None:
            parser.error("Host packaging requires --build-directory and --game-exe.")
        binaries = args.build_directory.resolve()
        if (binaries / args.configuration).is_dir():
            binaries = binaries / args.configuration
        missing = [path for path in HOST_BINARIES.values() if not (binaries / path).is_file()]
        if missing:
            parser.error("Build the host before packaging. Missing: " + ", ".join(missing))
        notes = args.notes.read_text(encoding="utf-8-sig") if args.notes else ""
        destination.mkdir(parents=True, exist_ok=True)
        print(build_host(root, binaries, destination, version, notes, args.game_exe))
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()

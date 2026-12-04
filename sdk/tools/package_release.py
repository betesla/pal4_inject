#!/usr/bin/env python3
"""Build the independent PAL4Plus host, recommended MOD and author packages."""
# SPDX-License-Identifier: MIT
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import sys
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile

sys.dont_write_bytecode = True
from export_reference import make_reference
from p4mod import (
    VERSION, create_package, inspect_package, json_bytes, public_key_from_private, sha256_file,
    signature_for, validate_manifest, validate_x86_dll, verify_signature,
)


HOST_BINARIES = {
    "d3d9.dll": "d3d9.dll",
    "PAL4Plus.exe": "PAL4Plus.exe",
    "pal4_inject/modhost.dll": "modhost.dll",
    "pal4_inject/cli.exe": "cli.exe",
}
NOTICE_FILES = (
    ("Dear ImGui", "third_party/imgui/LICENSE.txt"),
    ("nlohmann/json", "third_party/nlohmann/LICENSE.MIT"),
    ("SDL", "third_party/sdl/LICENSE.txt"),
)


def build_host(root, binaries, destination, version, notes):
    package = destination / f"PAL4Plus_Host_v{version}_win32.zip"
    with TemporaryDirectory(prefix="pal4mod-host-") as stage:
        stage_path = Path(stage)
        notices = stage_path / "THIRD_PARTY_NOTICES.txt"
        notices.write_text("\n\n".join(
            title + "\n" + (root / path).read_text(encoding="utf-8-sig")
            for title, path in NOTICE_FILES), encoding="utf-8")
        files = {relative: binaries / source for relative, source in HOST_BINARIES.items()}
        files["pal4_inject/THIRD_PARTY_NOTICES.txt"] = notices
        owner = stage_path / "proxy-owner"
        owner.write_bytes((sha256_file(files["d3d9.dll"]) + "\n").encode("ascii"))
        files["pal4_inject/proxy-owner"] = owner
        spec = {
            "schema_version": 2,
            "version": version, "channel": "stable", "platform": "win32", "notes": notes,
            "files": [{"path": path, "size": source.stat().st_size, "sha256": sha256_file(source)}
                      for path, source in files.items()],
            "remove": [],
        }
        with ZipFile(package, "w", ZIP_DEFLATED) as archive:
            for path, source in files.items():
                archive.write(source, path)
        spec["package"] = {"name": package.name, "size": package.stat().st_size, "sha256": sha256_file(package)}
        update = destination / "host-update"
        update.mkdir(exist_ok=True)
        (update / "update.json").write_bytes(json_bytes(spec))
    return package


def official_manifests(root):
    definition = json.loads((root / "mods/official.json").read_text(encoding="utf-8"))
    if definition.get("schema") != 1:
        raise ValueError("Unsupported official MOD catalog schema.")
    ids = set()
    for item in definition["mods"]:
        manifest = {
            "schema": 1, "kind": "official", "author": "北风7P", "homepage": "https://space.bilibili.com/109801988",
            "supports": ["pal4_rw_11"], "conflicts": [], **item,
        }
        validate_manifest(manifest)
        if manifest["kind"] != "official":
            raise ValueError(f"Recommended catalog entry must be official: {manifest['id']}")
        mod_id = manifest["id"]
        if mod_id in ids:
            raise ValueError(f"Repeated official MOD: {mod_id}")
        ids.add(mod_id)
        from_build = manifest.pop("native_output", None)
        if from_build is not None:
            feature = manifest["feature"]
            if from_build != f"pal4mod_{feature}.dll":
                raise ValueError(f"{mod_id} must use native_output pal4mod_{feature}.dll.")
            manifest["entry"] = f"bin/{feature}.dll"
        elif manifest.get("entry"):
            raise ValueError(f"{mod_id} declares an entry but has no native_output.")
        yield manifest, from_build


def prepare_official_mods(root, binaries, private_key):
    mods = []
    for manifest, from_build in official_manifests(root):
        native_binary = None
        if from_build is not None:
            native_binary = binaries / from_build
            if not native_binary.is_file():
                raise ValueError(f"Configured official adapter DLL is missing: {native_binary}")
            if not private_key:
                raise ValueError(f"{manifest['id']} requires --official-key or PAL4PLUS_OFFICIAL_KEY_FILE.")
            validate_x86_dll(native_binary)
        mods.append((manifest, native_binary))
    if any(native_binary for _, native_binary in mods):
        probe = b"PAL4Plus official release key preflight"
        signing_key = public_key_from_private(private_key).hex()
        verify_signature(probe, signature_for(probe, private_key), signing_key)
    return mods


def pack_recommended_bundle(destination, version, packages):
    package = destination / f"PAL4Plus_Recommended_MODs_v{version}.zip"
    with ZipFile(package, "w", ZIP_DEFLATED) as archive:
        archive.writestr("bundle.json", json_bytes({"schema": 1, "packages": [p.name for p in packages]}))
        for path in packages:
            archive.write(path, path.name)
    return package


def build_recommended(root, destination, version, mods, private_key):
    independent = destination / "mods"
    independent.mkdir(exist_ok=True)
    packages = []
    for manifest, native_binary in mods:
        mod_id = manifest["id"]
        path = independent / f"{mod_id}-{manifest['version']}.p4mod.zip"
        steamvr = manifest["feature"] == "steamvr"
        if native_binary or steamvr:
            with TemporaryDirectory(prefix="pal4mod-payload-") as stage:
                stage_path = Path(stage)
                binary_dir = stage_path / "bin"
                binary_dir.mkdir()
                if native_binary:
                    shutil.copyfile(native_binary, stage_path / manifest["entry"])
                if steamvr:
                    shutil.copyfile(root / "third_party/openvr/bin/win32/openvr_api.dll",
                                    binary_dir / "openvr_api.dll")
                    shutil.copyfile(root / "third_party/openvr/LICENSE", binary_dir / "OPENVR_LICENSE.txt")
                create_package(manifest, stage_path, path, private_key if native_binary else None)
        else:
            create_package(manifest, None, path)
        packages.append(path)
    return pack_recommended_bundle(destination, version, packages)


def reuse_official_packages(root, source, destination, version):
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
        target = independent / filename
        if original.resolve() != target.resolve():
            shutil.copyfile(original, target)
        packages.append(target)
    return pack_recommended_bundle(destination, version, packages)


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
            for path in sorted((root / "docs").glob("mod_author*.md")):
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
    parser.add_argument("--destination", type=Path, required=True)
    parser.add_argument("--reference-root", type=Path, required=True)
    parser.add_argument("--build-id")
    parser.add_argument("--notes", type=Path)
    parser.add_argument("--official-key", type=Path, default=os.environ.get("PAL4PLUS_OFFICIAL_KEY_FILE"),
                        help="Local private P-256 key file for configured official adapter DLLs")
    parser.add_argument("--official-packages", type=Path,
                        help="Directory of previously published official packages to reuse byte for byte")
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
        if not args.official_packages:
            private_key = args.official_key.read_bytes() if args.official_key else None
            official_mods = prepare_official_mods(root, binaries, private_key)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    destination = args.destination.resolve()
    destination.mkdir(parents=True, exist_ok=True)
    notes = args.notes.read_text(encoding="utf-8-sig") if args.notes else ""
    print(build_host(root, binaries, destination, version, notes))
    try:
        if args.official_packages:
            print(reuse_official_packages(root, args.official_packages, destination, version))
        else:
            print(build_recommended(root, destination, version, official_mods, private_key))
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(build_sdk(root, args.reference_root.resolve(), destination, version, args.build_id))


if __name__ == "__main__":
    main()

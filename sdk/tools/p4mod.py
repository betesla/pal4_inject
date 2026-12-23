#!/usr/bin/env python3
"""Package and inspect PAL4Plus MODs, using Windows CNG for P-256 signatures."""
# SPDX-License-Identifier: MIT
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import struct
import sys
from urllib.parse import urlsplit
from zipfile import BadZipFile, ZIP_DEFLATED, ZipFile

MOD_ID = re.compile(r"[a-z0-9][a-z0-9_.-]{0,95}\Z")
VERSION = re.compile(r"(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\Z")
PRIVATE_MAGIC = b"ECS2"
PUBLIC_MAGIC = b"ECS1"
# The archive may be stored, slightly larger than its payload plus ZIP headers
# and the manifest/signature entries.
MAX_EXPANDED = 8704 * 1024 * 1024
MAX_PACKAGE = MAX_EXPANDED + 64 * 1024 * 1024
MAX_ENTRIES = 10_000
MAX_SUPPORT_IMAGE = 2 * 1024 * 1024
OFFICIAL_FEATURES = {
    "widescreen", "graphics", "gamepad", "dialogue_volume",
    "cs_scripts", "steamvr", "four_party",
}
STEAMVR_SUPPORT = {"bin/openvr_api.dll", "bin/OPENVR_LICENSE.txt", "bin/vr_probe.exe"}
CS_SCRIPT_DIRECTORY = "gamedata/editData/script/"


def json_bytes(value):
    return (json.dumps(value, ensure_ascii=False, indent=2) + "\n").encode("utf-8")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def sha256_file(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def require(condition, detail):
    if not condition:
        raise ValueError(detail)


def https_url(value):
    url = urlsplit(value)
    return url.scheme == "https" and bool(url.hostname) and not url.username and not url.password


def safe_path(value):
    require(isinstance(value, str) and value.isprintable() and len(value.encode("utf-8")) <= 800,
            f"Invalid payload path: {value!r}")
    parts = value.split("/")
    names = re.compile(r"^(?:con|prn|aux|nul|conin\$|conout\$|com[1-9¹²³]|lpt[1-9¹²³])$", re.I)
    require(not any(not part or part in (".", "..") or part.endswith((".", " ")) or
                    names.fullmatch(part.split(".")[0]) or any(c in part for c in '\\:*?"<>|')
                    for part in parts), f"Invalid payload path: {value!r}")
    return PurePosixPath(value)

def support_images(manifest):
    return {support["image"] for field in ("feedback", "sponsor")
            if (support := manifest.get(field)) and support.get("image")}

def validate_support(support):
    require(isinstance(support, dict), "Feedback and sponsorship must be objects.")
    limits = {"url": 2048, "description": 2048, "image": 800}
    for field, limit in limits.items():
        value = support.get(field, "")
        require(isinstance(value, str) and "\0" not in value and len(value.encode("utf-8")) <= limit,
                f"Invalid feedback or sponsorship field: {field}.")
    require(any(support.get(field) for field in limits),
            "Feedback or sponsorship requires a URL, description, or image.")
    if (url := support.get("url")):
        require(url.startswith("https://") and "\\" not in url and
                not any(ord(c) <= 0x20 or ord(c) == 0x7f for c in url) and https_url(url),
                "Feedback and sponsorship links must be HTTPS URLs.")
    if (image := support.get("image")):
        path = safe_path(image)
        require(image.startswith("assets/") and path.suffix.lower() in (".png", ".jpg", ".jpeg"),
                "Feedback and sponsorship images must be PNG or JPEG files inside assets/.")


def validate_manifest(manifest):
    require(isinstance(manifest, dict) and manifest.get("schema") == 1, "A schema=1 MOD manifest is required.")
    mod_id = manifest.get("id", "")
    require(isinstance(mod_id, str) and MOD_ID.fullmatch(mod_id) and
            ".." not in mod_id and not mod_id.endswith("."),
            "MOD id must be lowercase ASCII with dots, hyphens or underscores.")
    safe_path(mod_id)
    version = manifest.get("version")
    require(isinstance(version, str) and VERSION.fullmatch(version), "Use a numeric version such as 1.2.3.")
    require(manifest.get("kind") in ("content", "native", "official"), "Unsupported MOD kind.")
    dependencies = manifest.get("dependencies", [])
    require(isinstance(dependencies, list) and len(dependencies) <= 128, "Invalid MOD dependency list.")
    required = set()
    for dependency in dependencies:
        require(isinstance(dependency, dict), "Each MOD dependency must be an object.")
        dependency_id, minimum = dependency.get("id"), dependency.get("min_version")
        require(isinstance(dependency_id, str) and MOD_ID.fullmatch(dependency_id) and
                dependency_id[-1].isalnum() and ".." not in dependency_id and
                dependency_id != mod_id and dependency_id not in required,
                "Invalid, duplicate, or self-referencing MOD dependency ID.")
        safe_path(dependency_id)
        require(isinstance(minimum, str) and len(minimum) <= 40 and VERSION.fullmatch(minimum) and
                all(int(part) <= 0xffffffff for part in minimum.split(".")),
                "A MOD dependency requires a numeric minimum version.")
        require("load_order" not in dependency or dependency["load_order"] in ("before", "after"),
                "Dependency load_order must be before or after.")
        required.add(dependency_id)
    for field in ("name", "author", "description"):
        require(isinstance(manifest.get(field), str) and manifest[field].strip(), f"{field} is required.")
    if "min_host_version" in manifest:
        minimum = manifest["min_host_version"]
        require(isinstance(minimum, str) and len(minimum) <= 40 and VERSION.fullmatch(minimum) and
                all(int(part) <= 0xffffffff for part in minimum.split(".")), "Invalid minimum host version.")
    replaces = manifest.get("replaces", [])
    require(isinstance(replaces, list) and len(replaces) <= 128, "Invalid MOD replacement list.")
    seen = set()
    for child in replaces:
        require(isinstance(child, str) and MOD_ID.fullmatch(child) and child[-1].isalnum() and
                ".." not in child and child != mod_id and child not in required and child not in seen,
                "Invalid, duplicate or required replacement ID.")
        safe_path(child)
        seen.add(child)
    for field in ("homepage", "update_url"):
        value = manifest.get(field)
        if value:
            require(isinstance(value, str) and https_url(value), f"{field} must be an HTTPS URL.")
            if field == "update_url":
                require(not urlsplit(value).query and not urlsplit(value).fragment,
                        "The update URL must have a stable path without a query or fragment.")
    for field in ("feedback", "sponsor"):
        if field in manifest:
            validate_support(manifest[field])
    kind = manifest["kind"]
    profiles = manifest.get("supports")
    require(isinstance(profiles, list) and 0 < len(profiles) <= 128 and
            all(isinstance(profile, str) and
                ((profile == "*" and kind == "content") or
                 (bool(MOD_ID.fullmatch(profile)) and ".." not in profile))
                for profile in profiles),
            "Declare supported game builds in supports, for example pal4_rw_11.")
    claims = manifest.get("claims", [])
    require(isinstance(claims, list) and len(claims) <= 128 and (kind == "native" or not claims) and
            all(isinstance(claim, str) and MOD_ID.fullmatch(claim) and ".." not in claim
                for claim in claims) and len(set(claims)) == len(claims),
            "Declare distinct exclusive capability IDs in claims for a native MOD.")
    if "required_hooks" in manifest:
        hooks = manifest["required_hooks"]
        require(kind != "content" and isinstance(hooks, list) and len(hooks) <= 128 and
                all(isinstance(hook, str) and re.fullmatch(r"[a-z][a-z0-9_]{0,95}", hook)
                    for hook in hooks) and len(set(hooks)) == len(hooks),
                "Native and official MODs may declare distinct host hook names in required_hooks.")
    patch_ranges = manifest.get("patch_ranges", [])
    require(isinstance(patch_ranges, list) and len(patch_ranges) <= 256 and
            (kind in ("native", "official") or "patch_ranges" not in manifest),
            "Only native and official MODs may declare up to 256 patch ranges.")
    for patch_range in patch_ranges:
        require(isinstance(patch_range, dict), "A patch range must specify build, rva, and size.")
        build, rva, size = (patch_range.get(field) for field in ("build", "rva", "size"))
        require(build in profiles and type(rva) is int and type(size) is int and
                rva >= 0x1000 and size > 0 and rva + size <= 0x100000000,
                "A patch range requires a supported build and a valid 32-bit RVA and byte size.")
    entry = manifest.get("entry", "")
    feature = manifest.get("feature", "")
    require(isinstance(entry, str) and isinstance(feature, str), "entry and feature must be strings.")
    if kind == "native":
        entry = safe_path(entry)
        require(entry.parts[0] == "bin" and entry.suffix.lower() == ".dll",
                "A native entry DLL is required under bin/.")
        require(feature in ("", "widescreen"), "The only public native feature is widescreen.")
    elif kind == "official":
        require(feature in OFFICIAL_FEATURES and mod_id == "pal4plus." + feature,
                "Official id must match a registered feature.")
        require(entry == f"bin/{feature}.dll",
                "An official MOD requires an entry DLL named bin/<feature>.dll.")
    if kind != "official":
        require(not mod_id.startswith("pal4plus."), "Only official MODs may use official IDs.")
    if kind == "content":
        require(not entry and not feature, "Content MODs cannot declare an entry DLL or feature.")


def validate_payload(manifest, sizes):
    paths = set(sizes)
    entry = manifest.get("entry", "")
    if entry:
        require(entry in paths, "The entry DLL is missing from the payload.")
    images = support_images(manifest)
    require(images <= paths, "A feedback or sponsorship image is missing from the payload.")
    require(all(type(sizes[path]) is int and 0 < sizes[path] <= MAX_SUPPORT_IMAGE for path in images),
            "Feedback and sponsorship images must be within 2 MiB.")
    require(all(not path.startswith("assets/") or path in images for path in paths),
            "Only declared feedback and sponsorship images may be stored in assets/.")
    if manifest["kind"] == "official":
        allowed = {entry, *images}
        if manifest["feature"] == "steamvr":
            allowed.update(STEAMVR_SUPPORT)
        if manifest["feature"] == "cs_scripts":
            allowed.update(path for path in paths if is_cs_script(path))
        require(paths <= allowed, "Official package contains files outside the locations allowed for its feature.")


def is_cs_script(path):
    if not path.startswith(CS_SCRIPT_DIRECTORY):
        return False
    name = path[len(CS_SCRIPT_DIRECTORY):]
    return len(name) > 3 and "/" not in name and name.lower().endswith(".cs")


def validate_x86_dll(path):
    with path.open("rb") as f:
        header = f.read(64)
        require(len(header) >= 64 and header[:2] == b"MZ", f"Entry is not a PE DLL: {path}.")
        f.seek(struct.unpack_from("<I", header, 60)[0])
        pe_header = f.read(24)
        require(len(pe_header) == 24 and pe_header[:6] == b"PE\0\0\x4c\x01" and
                struct.unpack_from("<H", pe_header, 22)[0] & 0x2000,
                f"Entry must be a Win32 x86 DLL: {path}.")


def public_key_from_private(blob):
    require(len(blob) == 104 and blob[:8] == PRIVATE_MAGIC + struct.pack("<I", 32),
            "Expected an ECDSA P-256 CNG key. Generate it with the keygen command.")
    return blob[8:72]


class CngP256:
    """Wrap system SHA-256 ECDSA sign/verify primitives with explicit handle ownership."""

    def __init__(self):
        if os.name != "nt":
            raise ValueError("Native MOD signing and verification require Windows.")
        self.api = ctypes.WinDLL("bcrypt")
        self.provider = ctypes.c_void_p()
        self.key = ctypes.c_void_p()
        self.call("BCryptOpenAlgorithmProvider", ctypes.byref(self.provider),
                  ctypes.c_wchar_p("ECDSA_P256"), None, 0)

    def call(self, name, *args):
        status = getattr(self.api, name)(*args)
        if status < 0:
            raise OSError(f"{name} returned NTSTATUS 0x{status & 0xffffffff:08x}.")

    def __enter__(self):
        return self

    def __exit__(self, *_):
        if self.key:
            self.api.BCryptDestroyKey(self.key)
        if self.provider:
            self.api.BCryptCloseAlgorithmProvider(self.provider, 0)

    def generate(self):
        self.call("BCryptGenerateKeyPair", self.provider, ctypes.byref(self.key), 256, 0)
        self.call("BCryptFinalizeKeyPair", self.key, 0)
        size = ctypes.c_uint32()
        kind = ctypes.c_wchar_p("ECCPRIVATEBLOB")
        self.call("BCryptExportKey", self.key, None, kind, None, 0, ctypes.byref(size), 0)
        blob = ctypes.create_string_buffer(size.value)
        self.call("BCryptExportKey", self.key, None, kind, blob, len(blob), ctypes.byref(size), 0)
        return blob.raw[:size.value]

    def import_key(self, blob, public):
        kind = ctypes.c_wchar_p("ECCPUBLICBLOB" if public else "ECCPRIVATEBLOB")
        self.call("BCryptImportKeyPair", self.provider, None, kind, ctypes.byref(self.key),
                  ctypes.c_char_p(blob), len(blob), 0)

    def sign(self, data):
        hashed = hashlib.sha256(data).digest()
        size = ctypes.c_uint32()
        signature = ctypes.create_string_buffer(64)
        self.call("BCryptSignHash", self.key, None, ctypes.c_char_p(hashed), len(hashed),
                  signature, len(signature), ctypes.byref(size), 0)
        require(size.value == 64, "Unexpected CNG signature size.")
        return signature.raw

    def verify(self, data, signature):
        require(len(signature) == 64, "Invalid P-256 signature size.")
        hashed = hashlib.sha256(data).digest()
        self.call("BCryptVerifySignature", self.key, None, ctypes.c_char_p(hashed), len(hashed),
                  ctypes.c_char_p(signature), len(signature), 0)


def signature_for(data, private_key):
    public_key_from_private(private_key)
    with CngP256() as key:
        key.import_key(private_key, public=False)
        return key.sign(data)


def verify_signature(data, signature, public_hex):
    public = bytes.fromhex(public_hex)
    require(len(public) == 64, "P-256 public key must contain two 32-byte coordinates.")
    with CngP256() as key:
        key.import_key(PUBLIC_MAGIC + struct.pack("<I", 32) + public, public=True)
        key.verify(data, signature)


def collect_payload(root, kind):
    files = {}
    if not root:
        return files
    require(root.is_dir(), f"Payload directory not found: {root}")
    folded = set()
    size_total = 0
    for path in sorted(root.rglob("*")):
        info = path.lstat()
        require(not path.is_symlink() and not
                (getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT),
                f"Symbolic links and junctions cannot be packaged: {path}")
        if path.is_dir():
            continue
        relative = path.relative_to(root).as_posix()
        parts = safe_path(relative).parts
        directory = parts[0]
        require(len(parts) > 1 and (directory in ("gamedata", "assets") or
                                   (kind in ("native", "official") and directory == "bin")),
                f"Unexpected payload location: {relative}")
        require(relative.lower() not in folded, f"Duplicate Windows path: {relative}")
        size_total += info.st_size
        require(size_total <= MAX_EXPANDED, "MOD payload is too large.")
        folded.add(relative.lower())
        files[relative] = path
    return files


def create_package(manifest, payload_root, output, private_key=None):
    manifest = dict(manifest)
    validate_manifest(manifest)
    kind = manifest["kind"]
    paths = collect_payload(payload_root, kind)
    sizes = {name: path.stat().st_size for name, path in paths.items()}
    validate_payload(manifest, sizes)
    if kind in ("native", "official"):
        require(private_key is not None, "A MOD containing an entry DLL requires a signing key.")
        validate_x86_dll(paths[manifest["entry"]])
    manifest["files"] = [
        {"path": name, "size": sizes[name], "sha256": sha256_file(path)} for name, path in paths.items()
    ]
    require(not manifest.get("replaces") or private_key, "MOD replacements must be signed.")
    manifest.pop("public_key", None)
    if private_key:
        manifest["public_key"] = public_key_from_private(private_key).hex()
    encoded = json_bytes(manifest)
    signature = signature_for(encoded, private_key) if private_key else None
    require(len(paths) + (2 if signature else 1) <= MAX_ENTRIES, "Too many MOD payload files.")
    output.parent.mkdir(parents=True, exist_ok=True)
    temp = output.with_suffix(output.suffix + ".tmp")
    try:
        with ZipFile(temp, "w", ZIP_DEFLATED) as archive:
            archive.writestr("mod.json", encoded)
            if signature:
                archive.writestr("mod.sig", signature)
            for name, path in paths.items():
                archive.write(path, name)
        inspect_package(temp)
        temp.replace(output)
    finally:
        temp.unlink(missing_ok=True)
    return manifest


def inspect_package(path):
    require(path.stat().st_size <= MAX_PACKAGE,
            f"MOD archive exceeds {MAX_PACKAGE // (1024 * 1024)} MiB.")
    with ZipFile(path) as archive:
        entries = archive.infolist()
        require(len(entries) <= MAX_ENTRIES, "Too many MOD archive entries.")
        names = set()
        expanded = 0
        for entry in entries:
            safe_path(entry.filename)
            canonical = entry.filename.lower()
            expanded += entry.file_size
            require(expanded <= MAX_EXPANDED, "ZIP payload is too large.")
            require(canonical not in names and not entry.is_dir(), f"Duplicate or directory ZIP entry: {entry.filename}")
            names.add(canonical)
        require(archive.getinfo("mod.json").file_size <= 1024 * 1024, "Manifest is too large.")
        raw = archive.read("mod.json")
        manifest = json.loads(raw)
        validate_manifest(manifest)
        key = manifest.get("public_key")
        validate_payload(manifest, {entry["path"]: entry["size"] for entry in manifest["files"]})
        require(key or manifest["kind"] == "content", "ZIP contains an unsigned entry DLL.")
        if key:
            require(archive.getinfo("mod.sig").file_size == 64, "Invalid P-256 signature size.")
            verify_signature(raw, archive.read("mod.sig"), key)
        expected = {"mod.json", "mod.sig"} if key else {"mod.json"}
        for entry in manifest["files"]:
            path = entry["path"]
            safe_path(path)
            require(path.lower() not in expected, f"Duplicate manifest file: {path}.")
            info = archive.getinfo(path)
            require(info.file_size == entry["size"], f"Size mismatch: {path}.")
            size = hashlib.sha256()
            with archive.open(info) as stream:
                for block in iter(lambda: stream.read(1024 * 1024), b""):
                    size.update(block)
            require(size.hexdigest() == entry["sha256"].lower(), f"SHA-256 mismatch: {path}.")
            expected.add(path.lower())
        require(expected == names, "ZIP contains undeclared files.")
        return manifest


def publish_feed(package, url, output, notes, private_key):
    require(https_url(url), "Package URL must use HTTPS.")
    manifest = inspect_package(package)
    key = manifest.get("public_key")
    require(not key or private_key and public_key_from_private(private_key).hex() == key,
            "Update feed signing key must match the archive signing key.")
    require(key or not private_key, "Sign the MOD package itself before signing its feed.")
    data = json_bytes({
        "schema": 1, "id": manifest["id"], "version": manifest["version"],
        "name": manifest["name"], "author": manifest["author"],
        "description": manifest["description"], "homepage": manifest.get("homepage", ""),
        "public_key": key or "",
        "url": url, "size": package.stat().st_size, "sha256": sha256_file(package), "notes": notes,
    })
    output.parent.mkdir(parents=True, exist_ok=True)
    if private_key:
        output.with_suffix(output.suffix + ".sig").write_bytes(signature_for(data, private_key))
    output.write_bytes(data)


def reference_query_terms(query):
    wanted = []
    for word in query.split():
        token = word.casefold()
        if re.fullmatch(r"0x[0-9a-f]{1,8}", token):
            token = f"0x{int(token, 16):08x}"
        wanted.append(token)
    return wanted


def find_functions(index, query, module, build, limit):
    wanted = reference_query_terms(query)
    hits = []
    with index.open(encoding="utf-8") as f:
        for line in f:
            row = json.loads(line)
            if module and module.casefold() not in row.get("module", "").casefold():
                continue
            if build and build.casefold() not in str(row.get("build", "")).casefold():
                continue
            haystack = " ".join(str(row.get(k, "")) for k in (
                "address", "name", "module", "meaning", "implementation", "sdk_entry", "aliases"
            )).casefold()
            if all(term in haystack for term in wanted):
                hits.append(row)
                if len(hits) >= limit:
                    break
    return hits


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    cmd = parser.add_subparsers(dest="command", required=True)
    new = cmd.add_parser("init", help="Copy an editable example into a new directory")
    new.add_argument("kind", choices=("content", "native", "panel"))
    new.add_argument("output", type=Path)
    keygen = cmd.add_parser("keygen", help="Create a private P-256 signing key and print its public key")
    keygen.add_argument("private_key", type=Path)
    pack = cmd.add_parser("pack", help="Validate and assemble a MOD archive")
    pack.add_argument("manifest", type=Path)
    pack.add_argument("--files", type=Path)
    pack.add_argument("--private-key", type=Path)
    pack.add_argument("--output", type=Path, required=True)
    inspect = cmd.add_parser("inspect", help="Verify archive contents and signature")
    inspect.add_argument("archive", type=Path)
    feed = cmd.add_parser("feed", help="Generate the HTTPS release metadata and its detached signature")
    feed.add_argument("archive", type=Path)
    feed.add_argument("--url", required=True)
    feed.add_argument("--notes-file", type=Path)
    feed.add_argument("--private-key", type=Path)
    feed.add_argument("--output", type=Path, required=True)
    find = cmd.add_parser("find", help="Query the function index by address, name, or Chinese description")
    find.add_argument("query")
    find.add_argument("--index", type=Path, default=Path(__file__).resolve().parents[1] / "reference" / "functions.jsonl")
    find.add_argument("--module")
    find.add_argument("--build")
    find.add_argument("--limit", type=int, default=20)
    args = parser.parse_args()
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    if args.command == "init":
        sdk = Path(__file__).resolve().parents[1]
        shutil.copytree(sdk / "examples" / args.kind, args.output)
        shutil.copyfile(sdk / "LICENSE", args.output / "LICENSE")
        if args.kind != "content":
            sdk_header = sdk / "include" / "pal4mods" / "host.h"
            if not sdk_header.is_file():
                sdk_header = Path(__file__).resolve().parents[2] / "include" / "pal4mods" / "host.h"
            target = args.output / "include" / "pal4mods"
            target.mkdir(parents=True)
            shutil.copyfile(sdk_header, target / "host.h")
            example = "native" if args.kind == "native" else "panel"
            (args.output / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\n"
                "project(MyPal4Mod LANGUAGES CXX)\n"
                "if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)\n"
                "    message(FATAL_ERROR \"Build with -A Win32.\")\n"
                "endif()\n"
                f"add_library(p4mod_{example} SHARED entry.cpp exports.def)\n"
                f"target_include_directories(p4mod_{example} PRIVATE include)\n",
                encoding="utf-8")
        print(args.output.resolve())
    elif args.command == "keygen":
        with CngP256() as key:
            blob = key.generate()
        with args.private_key.open("xb") as output:
            output.write(blob)
        print(public_key_from_private(blob).hex())
    elif args.command == "pack":
        private_key = args.private_key.read_bytes() if args.private_key else None
        if args.private_key and args.files:
            require(not args.private_key.resolve().is_relative_to(args.files.resolve()),
                    "Store the private key outside the packaged files directory.")
        if args.files:
            require(not args.output.resolve().is_relative_to(args.files.resolve()),
                    "Store the ZIP outside the packaged files directory.")
        create_package(json.loads(args.manifest.read_text(encoding="utf-8-sig")),
                       args.files, args.output, private_key)
        print(args.output.resolve())
    elif args.command == "inspect":
        print(json_bytes(inspect_package(args.archive)).decode("utf-8"), end="")
    elif args.command == "feed":
        notes = args.notes_file.read_text(encoding="utf-8-sig") if args.notes_file else ""
        private_key = args.private_key.read_bytes() if args.private_key else None
        publish_feed(args.archive, args.url, args.output, notes, private_key)
        print(args.output.resolve())
    else:
        require(args.limit > 0, "Query limit must be positive.")
        results = find_functions(args.index, args.query, args.module, args.build, args.limit)
        for row in results:
            print(json.dumps(row, ensure_ascii=False))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, KeyError, BadZipFile) as error:
        sys.exit(f"p4mod: {error}")

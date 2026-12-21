#!/usr/bin/env python3
"""Create a native, single-file PAL4Mods installer from a Win32 build."""
# SPDX-License-Identifier: MIT
import argparse
import json
import ctypes
from ctypes import wintypes as w
from pathlib import Path
import re
import shutil
import sys
from tempfile import TemporaryDirectory
from zipfile import ZipFile

sys.dont_write_bytecode = True
from package_release import build_host, HOST_BINARIES


def embed(executable, blobs):
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    begin = kernel.BeginUpdateResourceW
    begin.argtypes, begin.restype = (w.LPCWSTR, w.BOOL), w.HANDLE
    add = kernel.UpdateResourceW
    add.argtypes = (w.HANDLE, w.LPVOID, w.LPVOID, w.WORD, w.LPVOID, w.DWORD)
    end = kernel.EndUpdateResourceW
    end.argtypes = (w.HANDLE, w.BOOL)
    handle = begin(str(executable), False)
    if not handle:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        for index, blob in enumerate(blobs, 200):
            if not add(handle, 10, index, 0, blob, len(blob)):  # RT_RCDATA
                raise ctypes.WinError(ctypes.get_last_error())
    except BaseException:
        end(handle, True)
        raise
    if not end(handle, False):
        raise ctypes.WinError(ctypes.get_last_error())


# Fixed resource IDs mirror kTargets in setup_engine.cpp.
HOST_PATHS = [*HOST_BINARIES, "mods/THIRD_PARTY_NOTICES.txt", "mods/proxy-owner"]


def verify_setup(executable, package, manifest):
    """Compare the embedded resources with the exact files offered to existing users."""
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    load = kernel.LoadLibraryExW
    load.argtypes, load.restype = (w.LPCWSTR, w.HANDLE, w.DWORD), w.HMODULE
    find = kernel.FindResourceW
    find.argtypes, find.restype = (w.HMODULE, w.LPVOID, w.LPVOID), w.HANDLE
    size = kernel.SizeofResource
    size.argtypes, size.restype = (w.HMODULE, w.HANDLE), w.DWORD
    resource = kernel.LoadResource
    resource.argtypes, resource.restype = (w.HMODULE, w.HANDLE), w.HANDLE
    lock = kernel.LockResource
    lock.argtypes, lock.restype = (w.HANDLE,), w.LPVOID
    kernel.FreeLibrary.argtypes = (w.HMODULE,)
    module = load(str(executable), None, 2)  # LOAD_LIBRARY_AS_DATAFILE; never execute the installer.
    if not module:
        raise ctypes.WinError(ctypes.get_last_error())

    def read(index):
        entry = find(module, index, 10)
        data = entry and resource(module, entry)
        address = data and lock(data)
        if not address:
            raise ValueError(f"Missing installer resource {index}")
        return ctypes.string_at(address, size(module, entry))

    try:
        embedded = json.loads(read(200))
        for field in ("version", "files", "platform", "channel", "schema_version"):
            if embedded[field] != manifest[field]:
                raise ValueError(f"Installer and update manifest differ: {field}")
        with ZipFile(package) as archive:
            for index, path in enumerate(HOST_PATHS, 201):
                if read(index) != archive.read(path):
                    raise ValueError(f"Installer and update ZIP differ: {path}")
    finally:
        kernel.FreeLibrary(module)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-directory", type=Path, default=Path("build"))
    parser.add_argument("--configuration", default="Release")
    parser.add_argument("--destination", type=Path, required=True)
    parser.add_argument("--verify", action="store_true", help="check the installer against the prepared update")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    version = re.search(r"project\(pal4_inject VERSION ([0-9.]+)",
                        (root / "CMakeLists.txt").read_text("utf-8")).group(1)
    binaries = args.build_directory.resolve()
    if (binaries / args.configuration).is_dir():
        binaries /= args.configuration
    dest = args.destination.resolve()
    dest.mkdir(parents=True, exist_ok=True)
    output = dest / f"PAL4Mods_Setup_v{version}.exe"
    if args.verify:
        manifest = json.loads((dest / "host-update/update.json").read_bytes())
        verify_setup(output, dest / f"PAL4Plus_Host_v{version}_win32.zip", manifest)
        return
    with TemporaryDirectory(dir=dest) as stage:
        tmp = Path(stage)
        package = build_host(root, binaries, tmp, version, "")
        setup = tmp / output.name
        shutil.copyfile(binaries / "pal4_setup.exe", setup)
        with ZipFile(package) as archive:
            if set(HOST_PATHS) != set(archive.namelist()):
                raise ValueError("Unexpected host package entries")
            embed(setup, [(tmp / "host-update/update.json").read_bytes(),
                          *(archive.read(path) for path in HOST_PATHS)])
        setup.replace(output)
    print(output)


if __name__ == "__main__":
    main()

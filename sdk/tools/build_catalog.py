#!/usr/bin/env python3
"""Stage the official PAL4Plus catalog and its independently hosted MOD feeds."""
# SPDX-License-Identifier: MIT
import argparse
import json
import os
from pathlib import Path
import shutil
import sys
from tempfile import TemporaryDirectory
from urllib.parse import urljoin, urlsplit
from zipfile import BadZipFile

sys.dont_write_bytecode = True
from p4mod import (
    https_url, inspect_package, json_bytes, public_key_from_private,
    publish_feed, require, sha256_file, verify_signature,
)
from package_release import official_manifests


def raw_url(value):
    require(https_url(value) and not urlsplit(value).query and not urlsplit(value).fragment and
            len(value) <= 2048, "Use a stable HTTPS raw file URL without a query or fragment.")
    return value


def official_packages(directory, public_key):
    require(directory.is_dir(), f"MOD package directory does not exist: {directory}")
    root = Path(__file__).resolve().parents[2]
    expected_features = {manifest["feature"] for manifest, _ in official_manifests(root)}
    packages = []
    features = set()
    for package in sorted(directory.glob("*.p4mod.zip")):
        manifest = inspect_package(package)
        feature = manifest.get("feature", "")
        require(manifest["kind"] == "official" and feature in expected_features and feature not in features and
                manifest.get("entry") == f"bin/{feature}.dll",
                f"Each official feature must have one signed adapter ZIP: {package.name}")
        require(manifest["public_key"] == public_key,
                f"The publishing key does not match {package.name}.")
        require(package.name == f"{manifest['id']}-{manifest['version']}.p4mod.zip",
                f"The ZIP filename must contain its MOD ID and version: {package.name}")
        features.add(feature)
        packages.append((package, manifest))
    require(features == expected_features,
            f"The package directory must contain all {len(expected_features)} official MODs. Missing: " +
            ", ".join(sorted(expected_features - features)))
    return packages


def verify_feed(staged, original, path, signature_path, entry, package_url):
    raw = path.read_bytes()
    verify_signature(raw, signature_path.read_bytes(), entry["public_key"])
    feed = json.loads(raw)
    size = staged.stat().st_size
    sha256 = sha256_file(staged)
    require(feed["schema"] == 1 and all(feed[field] == entry[field] for field in (
                "id", "version", "name", "author", "description", "homepage", "public_key")) and
            feed["url"] == package_url and feed["size"] == original.stat().st_size == size and
            feed["sha256"] == sha256_file(original) == sha256,
            f"Published feed and the original package do not match: {entry['id']}")


def stage_catalog(root, packages, base_url, catalog_url, notes, private_key):
    artifact_root = root / "artifacts"
    catalog_root = root / "catalog"
    catalog_root.mkdir()
    entries = []
    downloads = []
    for original, manifest in packages:
        mod_id = manifest["id"]
        relative_package = Path("packages") / mod_id / original.name
        relative_feed = Path("feeds") / mod_id / "update.json"
        package_url = raw_url(urljoin(base_url, relative_package.as_posix()))
        update_url = raw_url(urljoin(base_url, relative_feed.as_posix()))
        raw_url(update_url + ".sig")
        staged = artifact_root / relative_package
        staged.parent.mkdir(parents=True)
        shutil.copyfile(original, staged)
        feed = artifact_root / relative_feed
        publish_feed(staged, package_url, feed, notes, private_key)
        entry = {field: manifest.get(field, "") for field in (
            "id", "version", "name", "author", "description", "homepage", "public_key",
        )}
        entry["update_url"] = update_url
        verify_feed(staged, original, feed, feed.with_suffix(".json.sig"), entry, package_url)
        entries.append(entry)
        downloads.append(f"- [{entry['name']} {entry['version']}]({package_url}) · {entry['author']}")

    (catalog_root / "catalog.json").write_bytes(json_bytes({"schema": 1, "entries": entries}))
    (catalog_root / "README.md").write_text(
        "# PAL4Plus 官方 MOD 目录\n\n"
        "在 PAL4Plus 管理器的「MODs」页打开官方目录并选择安装。"
        f"也可手动添加 [目录地址]({catalog_url})。\n\n"
        "每个目录条目列出一项 MOD 的作者、公钥和独立更新源。管理器会验证下载内容与签名。\n",
        encoding="utf-8", newline="\n",
    )
    (artifact_root / "README.md").write_text(
        "# PAL4Plus 官方 MOD\n\n"
        f"从 PAL4Plus 管理器的「MODs」页打开 [官方目录]({catalog_url})，或下载单项 ZIP 后本地导入。\n\n"
        + "\n".join(downloads) + "\n\n"
        "`packages/` 按 MOD ID 保存独立版本，`feeds/` 保存各 MOD 的更新清单和签名。"
        "发布新版时新增 ZIP，并更新对应清单，保留此前发布的 ZIP。\n",
        encoding="utf-8", newline="\n",
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--packages-directory", type=Path, required=True)
    parser.add_argument("--destination", type=Path, required=True)
    parser.add_argument("--base-url", required=True, help="HTTPS raw root of the MOD artifacts repository")
    parser.add_argument("--catalog-url", required=True, help="HTTPS raw URL of the separately hosted catalog.json")
    parser.add_argument("--private-key", type=Path, default=os.environ.get("PAL4PLUS_OFFICIAL_KEY_FILE"))
    parser.add_argument("--notes-file", type=Path)
    args = parser.parse_args()
    try:
        require(args.private_key is not None, "Specify --private-key or PAL4PLUS_OFFICIAL_KEY_FILE.")
        base_url = raw_url(args.base_url.rstrip("/") + "/")
        catalog_url = raw_url(args.catalog_url)
        destination = args.destination.absolute()
        require(not destination.exists() and not destination.is_symlink(),
                "The staging directory must be a new path.")
        notes = args.notes_file.read_text(encoding="utf-8-sig") if args.notes_file else ""
        require(len(notes.encode("utf-8")) <= 8192 and "\0" not in notes, "Update notes exceed the feed limit.")
        private_key = args.private_key.read_bytes()
        packages = official_packages(args.packages_directory, public_key_from_private(private_key).hex())
        destination.parent.mkdir(parents=True, exist_ok=True)
        with TemporaryDirectory(prefix="pal4mod-catalog-", dir=destination.parent) as temporary:
            stage = Path(temporary)
            stage_catalog(stage, packages, base_url, catalog_url, notes, private_key)
            stage.rename(destination)
        print(destination / "catalog")
        print(destination / "artifacts")
    except (BadZipFile, KeyError, OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()

"""Isolated, byte-for-byte PAL4Mods installer QA. Never writes to the source game."""
import argparse
import hashlib
import shutil
import stat
import subprocess
import tempfile
from pathlib import Path


QA = Path(tempfile.gettempdir()).resolve()


def expect(ok, message):
    if not ok:
        raise RuntimeError(message)


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def reparse(path):
    return bool(getattr(path.lstat(), "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT)


def put(root, relative, data):
    path = root / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def snapshot(root):
    result = {}
    for entry in sorted(root.rglob("*")):
        relative = entry.relative_to(root).as_posix()
        expect(not reparse(entry), f"Reparse point in QA tree: {relative}")
        result[relative] = "/" if entry.is_dir() else sha256(entry)
    return result


def check_tree(root, expected, scenario):
    actual = snapshot(root)
    missing = sorted(expected.keys() - actual.keys())
    extra = sorted(actual.keys() - expected.keys())
    changed = sorted(path for path in expected.keys() & actual.keys() if expected[path] != actual[path])
    expect(actual == expected, f"{scenario}: missing={missing}, extra={extra}, changed={changed}")


def copy_game(source, root):
    data = source / "gamedata"
    expect(data.is_dir() and not reparse(data), f"Missing real gamedata directory: {data}")
    cpks = sorted(data.glob("*.cpk"))
    expect(len(cpks) >= 12, f"Expected at least 12 top-level CPKs, found {len(cpks)}")
    for cpk in cpks:
        expect(not reparse(cpk) and cpk.resolve().is_relative_to(data.resolve()), f"Unsafe CPK path: {cpk}")
        target = root / cpk.relative_to(source)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(cpk, target)
    return [root / path.relative_to(source) for path in cpks]


def flip_first_byte(path):
    with path.open("r+b") as stream:
        original = stream.read(1)
        expect(bool(original), f"Empty CPK fixture: {path}")
        stream.seek(0)
        stream.write(bytes([original[0] ^ 1]))


def run_checked(command, *, succeeds, label):
    result = subprocess.run(command, cwd=QA, capture_output=True, encoding="utf-8",
                            errors="replace", timeout=240, check=False)
    print(f"[{label}] exit={result.returncode}", flush=True)
    if result.stdout:
        print(result.stdout, end="", flush=True)
    if result.stderr:
        print(result.stderr, end="", flush=True)
    expect((result.returncode == 0) == succeeds,
           f"{label}: expected {'success' if succeeds else 'rejection'}, got {result.returncode}")
    return result.stdout


def parse_json(output, label):
    import json
    try:
        return json.loads(output)
    except ValueError as error:
        raise RuntimeError(f"{label}: invalid JSON: {output}") from error


def wait_for_removal(path):
    import time
    deadline = time.monotonic() + 20
    # The worker moves the running uninstaller out of the way before retiring the snapshot.
    state = path.parent / "mods/.pal4mods-setup"
    while (path.exists() or state.exists()) and time.monotonic() < deadline:
        time.sleep(0.1)
    expect(not path.exists() and not state.exists(), f"Standalone uninstall did not finish: {path}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--installer", required=True, type=Path)
    parser.add_argument("--source", type=Path, required=True,
                        help="Retail PAL4 game directory used read-only (only top-level CPKs copied)")
    args = parser.parse_args()
    source = args.source.resolve(strict=True)
    installer = args.installer.resolve(strict=True)
    expect(not QA.is_relative_to(source),
           "The real source and the QA workspace must be disjoint")
    run_root = Path(tempfile.mkdtemp(prefix="run-", dir=QA)).resolve()
    game = run_root / "手选 游戏"
    game.mkdir()
    print(f"source_read_only={source}\nqa_run={run_root}", flush=True)

    def invoke(action, root=None, *flags, succeeds=True, label=None):
        if root is not None:
            canonical = root.resolve(strict=True)
            expect(canonical != run_root and canonical.is_relative_to(run_root) and not reparse(root),
                   f"Installer target is not a fresh isolated fixture: {root}")
        command = [str(installer), action]
        if root is not None:
            command.append(str(root))
        command.extend(flags)
        return run_checked(command, succeeds=succeeds, label=label or action)

    detections = parse_json(invoke("--detect"), "detect")
    expect(isinstance(detections, list) and all(isinstance(item.get("platform"), str) and
           isinstance(item.get("directory"), str) for item in detections), "Unexpected detection report")
    empty = run_root / "empty-manual-root"
    empty.mkdir()
    invoke("--check", empty, succeeds=False, label="manual directory without gamedata")
    invoke("--install", empty, succeeds=False, label="refuse empty manual directory")
    check_tree(empty, {}, "invalid manual root left untouched")

    marker = game / "mods/.pal4mods-setup/original/platform"
    cpk_files = copy_game(source, game)
    verification = parse_json(invoke("--check", game, label="valid manual CPK root"), "check")
    originals = [row for row in verification["cpks"] if row["status"] == "original"]
    expect(Path(verification["directory"]).resolve() == game and isinstance(verification["platform"], str)
           and len(originals) == 12, "Manual root did not pass exactly 12 original CPK checks")
    cpk_by_name = {path.name.casefold(): path for path in cpk_files}
    chosen = cpk_by_name[Path(originals[0]["name"]).name.casefold()]
    baseline_cpk_hash = sha256(chosen)
    flip_first_byte(chosen)
    try:
        invalid = parse_json(invoke("--check", game, succeeds=False, label="modified CPK"), "modified check")
        affected = [row for row in invalid["cpks"] if row["name"] == originals[0]["name"]]
        expect(len(affected) == 1 and affected[0]["status"] == "modified" and
               affected[0]["actual_sha256"] != affected[0]["expected_sha256"], "Modified CPK was not identified")
        before_modified = snapshot(game)
        invoke("--install", game, "--replace-dll", succeeds=False,
               label="DLL consent is not acceptance of CPK crash risk")
        check_tree(game, before_modified, "declining CPK risk must not change the game")
        invoke("--install", game, "--accept-cpk-risk", label="allow modified CPK without altering it")
        expect(marker.read_bytes() == b"manual", "Explicit directory did not retain manual provenance")
        manual = parse_json(invoke("--check", game, succeeds=False, label="manual edition"), "manual")
        expect(manual["edition"] == "未知" and any(
            row["name"] == originals[0]["name"] and row["status"] == "modified" for row in manual["cpks"]),
            "A manual installation lost its unknown edition or its modified CPK detail")
        # Simulate a platform row selection in this isolated copy only.
        marker.write_bytes(b"wegame")
        tagged = parse_json(invoke("--check", game, succeeds=False, label="modified platform edition"), "tagged")
        expect(tagged["edition"] == "修改版 (WeGame)", "Incorrect edition for modified platform game")
        expect(sha256(chosen) == before_modified[chosen.relative_to(game).as_posix()], "CPK changed on install")
        expect(sha256(game / "PAL4.exe") == "9b7f7824b47cb6a06893a544323bb4f9692a79321a052aeabb341ce4035f88c3",
               "Unexpected downloaded program")
        invoke("--uninstall", game, label="uninstall with modified CPK")
        check_tree(game, before_modified, "modified CPK round trip")
    finally:
        flip_first_byte(chosen)
    expect(sha256(chosen) == baseline_cpk_hash, "Temporary CPK mutation was not reverted")

    foreign_exe = put(game, "Pal4.exe", b"QA original executable placeholder\r\n")
    foreign_dll = put(game, "d3d9.dll", b"QA foreign proxy DLL\r\n")
    loose_doc = put(game, "qa-original-readme.txt", b"QA original root item\r\n")
    put(game, "save/qa-before.sav", b"original player save\r\n")
    before_install = snapshot(game)
    invoke("--install", game, "--tidy", "--accept-cpk-risk", succeeds=False, label="CPK consent does not authorize DLL replacement")
    check_tree(game, before_install, "unconfirmed DLL conflict")
    invoke("--install", game, "--tidy", "--replace-dll", label="install with confirmed DLL replacement")
    expect((game / "PAL4Mods.exe").is_file() and (game / "Uninstall-PAL4Mods.exe").is_file(),
           "Install did not create launcher and standalone uninstaller")
    expect(sha256(foreign_exe) != before_install["Pal4.exe"] and sha256(foreign_dll) != before_install["d3d9.dll"],
           "Install did not replace original EXE and conflicting DLL")
    archive = game / "mods/rootelse"
    moved = [path for path in archive.rglob(loose_doc.name) if path.is_file()]
    expect(not loose_doc.exists() and len(moved) == 1 and sha256(moved[0]) == before_install[loose_doc.name],
           "Tidy install did not preserve the loose root file in mods/rootelse")
    marker.write_bytes(b"steam")
    tagged = parse_json(invoke("--check", game, label="original platform edition"), "tagged")
    expect(tagged["edition"] == "原版 (Steam)", "Platform installation not recognized")
    invoke("--install", game, "--tidy", label="repeat install without replacing the original backup")
    expect(marker.read_bytes() == b"manual", "Manual reinstall retained an earlier platform label")

    additions = {
        "save/qa-new.sav": b"player save after installation\r\n",
        "mods/packages/qa.user/versions/1.0.0/mod.json": b'{"schema":1,"id":"qa.user","version":"1.0.0","name":"QA user MOD","author":"QA","kind":"content","supports":["pal4_rw_11"],"files":[]}\n',
        "mods/packages/qa.user/settings.json": b'{"volume":42}\n',
    }
    put(game, "save/qa-before.sav", b"player updated the original save\r\n")
    expected = dict(before_install)
    expected["save/qa-before.sav"] = sha256(game / "save/qa-before.sav")
    for relative, data in additions.items():
        path = put(game, relative, data)
        expected[relative] = sha256(path)
        for parent in Path(relative).parents:
            if parent != Path("."):
                expected.setdefault(parent.as_posix(), "/")
    # Neither corrupted backups nor a file newly created at a tidy destination
    # should trigger a destructive partial uninstall.
    backup = game / "mods/.pal4mods-setup/original/old.6"
    flip_first_byte(backup)
    try:
        invoke("--uninstall", game, succeeds=False, label="reject damaged original backup")
        expect(archive.exists() and not loose_doc.exists(), "Backup error altered tidy state")
    finally:
        flip_first_byte(backup)
    loose_doc.write_bytes(b"new file")
    invoke("--uninstall", game, succeeds=False, label="preserve tidy conflict")
    expect(loose_doc.read_bytes() == b"new file" and moved[0].exists(), "Tidy conflict lost data")
    loose_doc.unlink()
    (game / "PAL4.exe").unlink()
    invoke("--uninstall", game, label="recover even when installed executable is gone")
    check_tree(game, expected, "original backup and user files after uninstall")

    foreign_exe.unlink()
    foreign_dll.unlink()
    plain_baseline = snapshot(game)
    invoke("--install", game, label="plain install without prior EXE/DLL")
    expect(loose_doc.is_file() and not (game / "mods/rootelse").exists(), "Plain install unexpectedly tidied the root")
    standalone = game / "Uninstall-PAL4Mods.exe"
    expect(standalone.is_file() and not reparse(standalone), "Missing standalone uninstaller")
    run_checked([str(standalone), "--silent"], succeeds=True, label="silent standalone uninstall")
    wait_for_removal(standalone)
    check_tree(game, plain_baseline, "plain reinstall and silent standalone uninstall")
    print("PASS: verified install, repeated install and both uninstall paths", flush=True)
    if run_root.parent == QA and run_root.name.startswith("run-") and not reparse(run_root):
        shutil.rmtree(run_root)


if __name__ == "__main__":
    main()

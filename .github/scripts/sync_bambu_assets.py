#!/usr/bin/env python3

import os
from pathlib import Path, PurePosixPath
import shutil
import subprocess
import sys


SOURCE_ROOT = PurePosixPath("bambu-control/assets")
TARGET_ROOT = PurePosixPath("bambu-control-5/assets")


def _git(repo_root, *args, input_bytes=None):
    return subprocess.check_output(
        ["git", *args],
        cwd=repo_root,
        input=input_bytes,
        stderr=subprocess.STDOUT,
    )


def _relative_asset_path(path):
    if path.is_absolute() or path.parts[:len(SOURCE_ROOT.parts)] != SOURCE_ROOT.parts:
        raise ValueError(f"Unexpected changed path outside {SOURCE_ROOT}: {path}")
    parts = path.parts[len(SOURCE_ROOT.parts):]
    if not parts or any(part in ("", ".", "..") for part in parts):
        raise ValueError(f"Invalid asset path: {path}")
    return PurePosixPath(*parts)


def _safe_asset_path(asset_root, relative_path):
    if asset_root.is_symlink():
        raise ValueError(f"Asset root must not be a symlink: {asset_root}")

    candidate = asset_root
    for part in relative_path.parts:
        candidate = candidate / part
        if candidate.is_symlink():
            raise ValueError(f"Asset path must not contain symlinks: {candidate}")

    resolved_root = asset_root.resolve()
    resolved_candidate = candidate.resolve(strict=False)
    if os.path.commonpath((str(resolved_root), str(resolved_candidate))) != str(resolved_root):
        raise ValueError(f"Asset path escapes its root: {candidate}")
    return candidate


def _changed_assets(repo_root, before, after):
    if before and set(before) == {"0"}:
        before = _git(
            repo_root,
            "hash-object",
            "-t",
            "tree",
            "-w",
            "--stdin",
            input_bytes=b"",
        ).decode("ascii").strip()

    output = _git(
        repo_root,
        "diff",
        "--name-status",
        "-z",
        "--no-renames",
        before,
        after,
        "--",
        SOURCE_ROOT.as_posix(),
    )
    fields = output.split(b"\0")
    if fields and fields[-1] == b"":
        fields.pop()
    if len(fields) % 2:
        raise RuntimeError("Unexpected git diff output while listing changed assets")

    changes = []
    for index in range(0, len(fields), 2):
        status = fields[index].decode("ascii")
        git_path = PurePosixPath(os.fsdecode(fields[index + 1]))
        relative_path = _relative_asset_path(git_path)
        if status not in ("A", "M", "D", "T"):
            raise RuntimeError(f"Unsupported asset change status: {status}")
        changes.append((status, relative_path))
    return changes


def sync_assets(repo_root, before, after):
    repo_root = Path(repo_root).resolve()
    source_root = repo_root.joinpath(*SOURCE_ROOT.parts)
    target_root = repo_root.joinpath(*TARGET_ROOT.parts)
    if not source_root.is_dir():
        raise FileNotFoundError(f"Source asset directory not found: {source_root}")
    if target_root.is_symlink():
        raise ValueError(f"Target asset root must not be a symlink: {target_root}")
    target_root.mkdir(parents=True, exist_ok=True)

    applied = []
    for status, relative_path in _changed_assets(repo_root, before, after):
        source = _safe_asset_path(source_root, relative_path)
        target = _safe_asset_path(target_root, relative_path)

        if status == "D":
            if target.exists():
                if not target.is_file():
                    raise ValueError(f"Refusing to remove non-file asset: {target}")
                target.unlink()
                parent = target.parent
                while parent != target_root:
                    try:
                        parent.rmdir()
                    except OSError:
                        break
                    parent = parent.parent
        else:
            if not source.is_file():
                raise FileNotFoundError(f"Changed source asset is not a file: {source}")
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, target)
        applied.append(relative_path.as_posix())
    return applied


def main():
    if len(sys.argv) != 3:
        raise SystemExit("Usage: sync_bambu_assets.py <before-sha> <after-sha>")
    changed = sync_assets(Path(__file__).resolve().parents[2], sys.argv[1], sys.argv[2])
    print(f"Applied {len(changed)} source asset change(s).")


if __name__ == "__main__":
    main()

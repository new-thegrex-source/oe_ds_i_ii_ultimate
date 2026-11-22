#!/usr/bin/env python3
"""Pack a user-owned Doom RPG resource ZIP into the client's doomrpg PK3.

Usage: python tools/package_doomrpg.py <DoomRPG.zip> <doomrpg-game-folder>
The client reads the extracted ZIP entry names through its normal fs_game search path.
No game resources are included in this repository.
"""
from __future__ import annotations
import argparse
from pathlib import Path, PurePosixPath
from zipfile import ZIP_DEFLATED, ZipFile


def safe_member(name: str) -> bool:
    path = PurePosixPath(name.replace("\\", "/"))
    return bool(name) and not path.is_absolute() and all(part not in ("", ".", "..") for part in path.parts) and ":" not in name


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("archive", type=Path, help="user-owned DoomRPG.zip")
    ap.add_argument("game_folder", type=Path, help="the fs_game doomrpg directory")
    args = ap.parse_args()
    if not args.archive.is_file():
        ap.error(f"archive not found: {args.archive}")
    args.game_folder.mkdir(parents=True, exist_ok=True)
    target = args.game_folder / "DoomRPG.pk3"
    with ZipFile(args.archive, "r") as src, ZipFile(target, "w", compression=ZIP_DEFLATED, compresslevel=6) as dst:
        count = 0
        for info in src.infolist():
            if info.is_dir():
                continue
            if not safe_member(info.filename):
                raise SystemExit(f"refusing unsafe ZIP member: {info.filename!r}")
            dst.writestr(info.filename, src.read(info.filename))
            count += 1
    print(f"Wrote {target} with {count} files")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

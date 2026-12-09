import argparse
import shutil
import struct
import zipfile
from pathlib import Path

from extract_game_textures import bar_entries, lz10, nitrofs_files


def u16(data, offset):
    return struct.unpack_from("<H", data, offset)[0]


def u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def events(data, game):
    oe1 = game == "oe"
    node = 39 if oe1 else 25
    if data[0] != (10 if game == "oe2" else 7):
        raise ValueError("unexpected map version")
    line = node + 2 + u16(data, node) * 10
    sprites = line + 2 + u16(data, line) * (9 if oe1 else 10)
    pos = sprites + 4 + u16(data, sprites) * (6 if game == "oeds" else 5) + u16(data, sprites + 2) * 7
    if game == "oeds":
        pos += 4 + 8 * u32(data, pos)
    start = pos
    pos += 2 + u16(data, pos) * (4 if oe1 else 6)
    pos += 2 + 9 * u16(data, pos)
    if oe1:
        count = u16(data, pos)
        pos += 2
        for _ in range(count):
            pos += 2 + u16(data, pos)
    if pos > len(data):
        raise ValueError("truncated event section")
    return data[start:pos]


def collect(install, game):
    directory = install / game
    result = {}
    if game == "oeds":
        entries = {path.lower(): lz10(blob) if path.lower().endswith(".lz") else blob
                   for path, blob in nitrofs_files(directory / "rom.nds").items()
                   if path.lower().startswith(("maps/", "strings/english/map_"))}
        maps = {path.removesuffix(".lz"): blob for path, blob in entries.items()
                if path.endswith((".bsp", ".bsp.lz")) and path.startswith("maps/map_")}
        for path, blob in maps.items():
            stem = Path(path).stem
            name = f"dialogs/oeds_{stem}"
            result[name + ".events"] = events(blob, game)
            string = f"strings/english/{stem}.bin"
            data = entries.get(string, entries.get(string + ".lz"))
            if data:
                result[name + ".strings"] = data if data.endswith(b"\0") else data + b"\0"
    else:
        bar = directory / ("orcsandelves.bar" if game == "oe" else "orcsandelves2.bar")
        entries = {rid: (name, data) for _, rid, name, data in bar_entries(bar.read_bytes())}
        resources = range(6000, 6010) if game == "oe" else range(2000, 2014)
        prefix = "oe1" if game == "oe" else "oe2"
        for rid in resources:
            if rid not in entries or not entries[rid][0].endswith(".bsp"):
                continue
            name = f"dialogs/{prefix}_{rid}"
            result[name + ".events"] = events(entries[rid][1], game)
            if game == "oe2":
                group = rid - 1996
                strings = entries[1002][1]
                begin = 4 + u32(strings, 4 + group * 4)
                end = 4 + u32(strings, 8 + group * 4)
                if not 0 < begin <= end <= len(strings):
                    raise ValueError(f"invalid text group {group}")
                data = strings[begin:end]
                if data:
                    result[name + ".strings"] = data if data.endswith(b"\0") else data + b"\0"
    if not result:
        raise RuntimeError(f"No script data found for {game}")
    return result


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("install", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    for game in ("oe", "oe2", "oeds"):
        archive = f"{game}pak0.pk3"
        original = args.install / game / archive
        target = args.output / archive
        result = collect(args.install, game)
        with zipfile.ZipFile(original) as pack:
            overlap = set(pack.namelist()) & result.keys()
            if overlap:
                raise ValueError(f"{original} already contains {len(overlap)} dialogue files")
        shutil.copyfile(original, target)
        with zipfile.ZipFile(target, "a", zipfile.ZIP_DEFLATED, compresslevel=8) as pack:
            for name, content in result.items():
                pack.writestr(name, content)
        with zipfile.ZipFile(target) as pack:
            for name, content in result.items():
                if pack.read(name) != content:
                    raise RuntimeError(f"Verification failed for {name}")
        print(f"{archive}: {sum(n.endswith('.events') for n in result)} maps, {len(result)} script and text files", flush=True)


if __name__ == "__main__":
    main()

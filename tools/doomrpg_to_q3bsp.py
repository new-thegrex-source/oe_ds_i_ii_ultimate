#!/usr/bin/env python3
"""Convert the Doom RPG BREW/Java-style 2.5D map lumps to render-only IBSP v46.

Usage: python tools/doomrpg_to_q3bsp.py DoomRPG.pk3 doomrpg/pak0.pk3
The source archive is supplied by the user. Generated BSPs preserve the source
wall segments and 32x32 floor/ceiling texture grids; scripts, collision,
animated doors and actors remain owned by the Doom RPG game module.
"""
from __future__ import annotations

import argparse
import struct
import zipfile
from pathlib import Path

from PIL import Image

from oe_q3map_common import tri, write_bsp


MAPS = ["intro", *(f"level{i:02d}" for i in range(1, 8)), "junction",
        "junction_destroyed", "items", "reactor", "endgame", "menu"]


def u16(d: bytes, p: int) -> int:
    return struct.unpack_from("<H", d, p)[0]


def read_map(data: bytes):
    if len(data) < 33 + 2 + 2 + 2048:
        raise ValueError("map lump is too short")
    p = 16
    floor_color = tuple(data[p:p + 3]); p += 3
    ceil_color = tuple(data[p:p + 3]); p += 3
    floor_tex, ceil_tex = data[p], data[p + 1]; p += 2
    p += 3  # intro colour
    p += 1  # load map id
    spawn_index = u16(data, p); p += 2
    spawn_angle = data[p]; p += 1
    p += 2  # camera spawn
    nodes = u16(data, p); p += 2 + nodes * 10
    lines = u16(data, p); p += 2
    out_lines = []
    for _ in range(lines):
        x1, y1, x2, y2 = data[p:p + 4]
        tex = u16(data, p + 4)
        flags = struct.unpack_from("<I", data, p + 6)[0]
        p += 10
        x1 *= 8; y1 *= 8; x2 *= 8; y2 *= 8
        length = max(abs(x2 - x1), abs(y2 - y1))
        if flags & 32768:
            z1, z2 = length, 0
        else:
            z1, z2 = 0, length
        if flags & 512:
            if flags & 8: x1 += 3; x2 += 3
            elif flags & 16: x1 -= 3; x2 -= 3
        elif flags & 256:
            if flags & 8: y1 += 3; y2 += 3
            elif flags & 16: y1 -= 3; y2 -= 3
        out_lines.append((x1, y1, x2, y2, tex, z1, z2, flags))
    planes = data[-2048:]
    floor = list(planes[:1024]); ceiling = list(planes[1024:])
    return out_lines, floor, ceiling, floor_tex, ceil_tex, spawn_index, spawn_angle, floor_color, ceil_color


def decode_assets(z: zipfile.ZipFile):
    maps = z.read("mappings.bin")
    texel_count, shape_count, texture_count, sprite_count = struct.unpack_from("<4i", maps)
    p = 16
    offsets = list(struct.unpack_from(f"<{texel_count * 2}i", maps, p)); p += texel_count * 8
    p += shape_count * 8
    texture_ids = list(struct.unpack_from(f"<{texture_count}h", maps, p))
    wdata = z.read("wtexels.bin")
    raw_texels = wdata[4:]
    pdata = z.read("palettes.bin")
    palettes = struct.unpack_from(f"<{struct.unpack_from('<i', pdata)[0] // 2}H", pdata, 4)
    cache = {}

    def get_image(media):
        if media in cache:
            return cache[media]
        if media < 0 or media * 2 + 1 >= len(offsets):
            raise ValueError(f"texture id outside mappings: {media}")
        off, po = offsets[media * 2:media * 2 + 2]
        off >>= 1  # mappings store wall texel offsets in nibble units
        if off < 0 or off + 2048 > len(raw_texels) or po < 0 or po + 16 > len(palettes):
            raise ValueError(f"invalid texture offset in mappings: {media}")
        pal = palettes[po:po + 16]
        rgba = bytearray(64 * 64 * 4)
        for i in range(4096):
            packed = raw_texels[off + (i >> 1)]
            idx = (packed >> (4 if i & 1 else 0)) & 15
            c = pal[idx]
            r = ((c >> 11) & 31) * 255 // 31
            g = ((c >> 5) & 63) * 255 // 63
            b = (c & 31) * 255 // 31
            j = i * 4
            rgba[j:j + 4] = bytes((r, g, b, 255))
        img = Image.frombytes("RGBA", (64, 64), bytes(rgba))
        cache[media] = img
        return img

    return texture_ids, get_image


def tex_for(texture_ids, high_id, variant=0):
    if high_id >= len(texture_ids):
        high_id = len(texture_ids) - 1
    return texture_ids[high_id] + variant


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("source", type=Path, help="user-owned Doom RPG resource PK3/ZIP")
    ap.add_argument("output", type=Path, help="output pak0.pk3")
    args = ap.parse_args()
    if not args.source.is_file():
        ap.error(f"source archive not found: {args.source}")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(args.source) as src:
        texture_ids, get_image = decode_assets(src)
        with zipfile.ZipFile(args.output, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as dst:
            all_media = set()
            for name in MAPS:
                entry = f"{name}.bsp"
                try:
                    data = src.read(entry)
                except KeyError:
                    continue
                lines, floor, ceiling, floor_tex, ceil_tex, spawn_index, spawn_angle, floor_rgb, ceil_rgb = read_map(data)
                tris = []
                materials = {}

                def material(media):
                    all_media.add(media)
                    key = media
                    materials[key] = f"textures/doomrpg/tex_{media:04d}"
                    return key

                white = (255, 255, 255)
                for x1, y1, x2, y2, high_tex, z1, z2, flags in lines:
                    frame = 0
                    media = tex_for(texture_ids, high_tex, frame)
                    key = material(media)
                    length = max(abs(x2 - x1), abs(y2 - y1))
                    if not length:
                        continue
                    # Two-sided wall surface, matching the wall segment's height.
                    a = ((x1, -y1, z1), (0.0, 0.0), white)
                    b = ((x2, -y2, z2), (length / 64.0, 0.0), white)
                    c = ((x2, -y2, z2 + 64), (length / 64.0, 1.0), white)
                    d = ((x1, -y1, z1 + 64), (0.0, 1.0), white)
                    tris.extend((tri(key, a, b, c), tri(key, a, c, d)))
                # Preserve the source's per-cell plane texture IDs.
                for i, high_tex in enumerate(floor):
                    media = tex_for(texture_ids, high_tex)
                    key = material(media)
                    x, y = (i & 31) * 64, (i >> 5) * 64
                    verts = [((x, -y, 0), (0, 0), white), ((x + 64, -y, 0), (1, 0), white),
                             ((x + 64, -(y + 64), 0), (1, 1), white), ((x, -(y + 64), 0), (0, 1), white)]
                    tris.extend((tri(key, verts[0], verts[1], verts[2]), tri(key, verts[0], verts[2], verts[3])))
                for i, high_tex in enumerate(ceiling):
                    media = tex_for(texture_ids, high_tex)
                    key = material(media)
                    x, y = (i & 31) * 64, (i >> 5) * 64
                    verts = [((x, -y, 64), (0, 0), white), ((x + 64, -y, 64), (1, 0), white),
                             ((x + 64, -(y + 64), 64), (1, 1), white), ((x, -(y + 64), 64), (0, 1), white)]
                    tris.extend((tri(key, verts[0], verts[2], verts[1]), tri(key, verts[0], verts[3], verts[2])))
                sx, sy = (spawn_index & 31) * 64 + 32, (spawn_index >> 5) * 64 + 32
                q3map = args.output.parent / f".doomrpg_convert_{name}.bsp"
                # Keep the exact native game coordinates. The engine maps game Y
                # to Q3 -Y once; spawn is at the same tile center and camera eye
                # height (10 + CL_Q3PlayoverView's 26 = original z=36).
                write_bsp(q3map, tris, materials, (sx, -sy, 10), f"Doom RPG: {name}",
                          spawn_angle=spawn_angle * (360.0 / 256.0))
                dst.writestr(f"maps/{name}.bsp", q3map.read_bytes())
                q3map.unlink()
                print(f"{name}: {len(lines)} walls, {len(tris)} triangles")
            for media in sorted(all_media):
                img = get_image(media)
                import io
                buf = io.BytesIO(); img.save(buf, format="PNG", optimize=True)
                dst.writestr(f"textures/doomrpg/tex_{media:04d}.png", buf.getvalue())
            dst.writestr("scripts/doomrpg.shader", "\n".join(
                f"textures/doomrpg/tex_{m:04d}\n{{\n  {{ map textures/doomrpg/tex_{m:04d}.png }}\n}}\n"
                for m in sorted(all_media)))
    print(f"Wrote {args.output} with {len(MAPS)} possible maps and {len(all_media)} textures")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

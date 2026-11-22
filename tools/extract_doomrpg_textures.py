#!/usr/bin/env python3
"""Extract image assets and indexed wall textures from a Doom RPG resource PK3.

The mobile game's 64x64 world textures are palette-indexed 4bpp data in
wtexels.bin. mappings.bin supplies their nibble offsets and palette offsets;
palettes.bin stores BGR565 colors. Original image files are copied unchanged.
"""
from __future__ import annotations

import argparse
import json
import struct
from pathlib import Path, PurePosixPath
from zipfile import ZipFile

from PIL import Image, ImageDraw


def read_i32(data: bytes, offset: int) -> tuple[int, int]:
    return struct.unpack_from("<i", data, offset)[0], offset + 4


def bgr565_to_rgb(color: int) -> tuple[int, int, int]:
    r = color & 31
    g = (color >> 5) & 63
    b = (color >> 11) & 31
    return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))


def safe_name(name: str) -> bool:
    p = PurePosixPath(name.replace("\\", "/"))
    return not p.is_absolute() and all(part not in ("", ".", "..") for part in p.parts) and ":" not in name


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("archive", type=Path, help="DoomRPG.pk3 or source resource ZIP")
    ap.add_argument("output", type=Path, help="output folder, e.g. C:/DoomExtracted")
    args = ap.parse_args()
    if not args.archive.is_file():
        ap.error(f"archive not found: {args.archive}")
    args.output.mkdir(parents=True, exist_ok=True)
    original_dir = args.output / "original_images"
    raw_dir = args.output / "raw_resources"
    tex_dir = args.output / "world_textures"
    sprite_dir = args.output / "sprites"
    original_dir.mkdir(exist_ok=True)
    raw_dir.mkdir(exist_ok=True)
    tex_dir.mkdir(exist_ok=True)
    sprite_dir.mkdir(exist_ok=True)

    with ZipFile(args.archive) as zf:
        names = {info.filename.replace("\\", "/"): info for info in zf.infolist() if not info.is_dir()}
        required = ("mappings.bin", "palettes.bin", "wtexels.bin")
        missing = [name for name in required if name not in names]
        if missing:
            raise SystemExit("Missing Doom RPG texture resources: " + ", ".join(missing))

        # Preserve original bitmap/image assets without recompression or conversion.
        image_exts = {".bmp", ".png", ".jpg", ".jpeg", ".gif", ".tga"}
        copied_images = 0
        for name, info in names.items():
            if PurePosixPath(name).suffix.lower() not in image_exts:
                continue
            if not safe_name(name):
                continue
            target = original_dir.joinpath(*PurePosixPath(name).parts)
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(zf.read(info))
            copied_images += 1

        # Save the source tables so the extracted PNGs can be reproduced.
        for name in ("mappings.bin", "palettes.bin", "wtexels.bin", "stexels.bin", "bitshapes.bin"):
            if name in names:
                (raw_dir / name).write_bytes(zf.read(names[name]))

        mappings = zf.read("mappings.bin")
        pos = 0
        texel_count, pos = read_i32(mappings, pos)
        shape_count, pos = read_i32(mappings, pos)
        texel_count *= 2
        shape_count *= 2
        texture_slots, pos = read_i32(mappings, pos)
        sprite_slots, pos = read_i32(mappings, pos)
        texel_offsets = struct.unpack_from(f"<{texel_count}i", mappings, pos)
        pos += texel_count * 4
        shape_offsets = struct.unpack_from(f"<{shape_count}i", mappings, pos)
        pos += shape_count * 4
        texture_ids = struct.unpack_from(f"<{texture_slots}h", mappings, pos)
        pos += texture_slots * 2
        sprite_ids = struct.unpack_from(f"<{sprite_slots}h", mappings, pos)
        shape_entry_count = shape_count // 2

        palette_data = zf.read("palettes.bin")
        palette_bytes = struct.unpack_from("<i", palette_data)[0]
        palette_words = struct.unpack_from(f"<{palette_bytes // 2}H", palette_data, 4)
        texel_data = zf.read("wtexels.bin")
        payload_size = struct.unpack_from("<i", texel_data)[0]
        texel_payload = texel_data[4:4 + payload_size]
        shape_data = zf.read("bitshapes.bin")[4:]
        sprite_texel_file = zf.read("stexels.bin")
        sprite_payload_size = struct.unpack_from("<i", sprite_texel_file)[0]
        sprite_payload = sprite_texel_file[4:4 + sprite_payload_size]
        sprite_nibble_count = len(sprite_payload) * 2
        exported = []
        exported_sprites = []

        # Each descriptor points to a 64*64 nibble-indexed image and a 16-color palette.
        for media_id in range(texel_count // 2):
            nibble_offset = texel_offsets[media_id * 2]
            palette_offset = texel_offsets[media_id * 2 + 1]
            byte_offset = nibble_offset // 2
            if nibble_offset < 0 or nibble_offset & 1 or byte_offset + 2048 > len(texel_payload):
                continue
            if palette_offset < 0 or palette_offset + 16 > len(palette_words):
                continue
            block = texel_payload[byte_offset:byte_offset + 2048]
            # Native data is a linear column-major 64x64 plane; write it as a
            # conventional row-major PNG in the same orientation used by the port.
            pixels = bytearray(64 * 64)
            for i in range(64 * 64):
                x, y = divmod(i, 64)
                nibble = (block[i // 2] >> ((i & 1) * 4)) & 0x0F
                pixels[y * 64 + x] = nibble
            palette = [bgr565_to_rgb(c) for c in palette_words[palette_offset:palette_offset + 16]]
            rgb = Image.new("RGB", (64, 64))
            rgb.putdata([palette[index] for index in pixels])
            out_name = f"media_texture_{media_id:03d}_pal_{palette_offset // 16:03d}.png"
            rgb.save(tex_dir / out_name, optimize=True)
            exported.append({"media_id": media_id, "nibble_offset": nibble_offset,
                             "palette_word_offset": palette_offset, "file": f"world_textures/{out_name}"})

        # Sprite shapes are 1-bit column masks; their opaque pixel colors are
        # packed 4bpp in stexels.bin. Shape offsets address the combined
        # wtexels + stexels payload in nibbles, with no file headers.
        sprite_stream_start = payload_size * 2
        for media_id in range(shape_entry_count):
            shape_offset = shape_offsets[media_id * 2]
            palette_offset = shape_offsets[media_id * 2 + 1]
            if shape_offset < 0 or shape_offset + 12 > len(shape_data):
                continue
            record = shape_data[shape_offset:]
            first_pixel = struct.unpack_from("<I", record, 0)[0]
            sprite_offset = first_pixel - sprite_stream_start
            left, right, top, bottom = record[8:12]
            width, height = right - left + 1, bottom - top + 1
            if not (left <= right < 88 and top <= bottom < 88):
                raise ValueError(f"Sprite {media_id}: invalid bounds")
            if palette_offset < 0 or palette_offset + 16 > len(palette_words):
                continue
            pitch = (height + 7) // 8
            if len(record) < 12 + width * pitch or not 0 <= sprite_offset < sprite_nibble_count:
                raise ValueError(f"Sprite {media_id}: invalid mask or texel offset")
            mask = bytearray(88 * 88)
            color_indices = bytearray(88 * 88)
            stream_pixel = 0
            for column in range(width):
                bits = record[12 + column * pitch:12 + (column + 1) * pitch]
                row = 0
                while row < height:
                    while row < height and not (bits[row // 8] & (1 << (row & 7))):
                        row += 1
                    if row >= height:
                        break
                    run_start = row
                    while row < height and bits[row // 8] & (1 << (row & 7)):
                        row += 1
                    for run_row in range(run_start, row):
                        nibble_pos = sprite_offset + stream_pixel
                        if nibble_pos >= sprite_nibble_count:
                            raise ValueError(f"Sprite {media_id}: truncated texels")
                        packed = sprite_payload[nibble_pos // 2]
                        color_indices[(top + run_row) * 88 + left + column] = (packed >> ((nibble_pos & 1) * 4)) & 15
                        mask[(top + run_row) * 88 + left + column] = 255
                        stream_pixel += 1
            palette = [bgr565_to_rgb(c) for c in palette_words[palette_offset:palette_offset + 16]]
            rgba = Image.new("RGBA", (88, 88), (0, 0, 0, 0))
            rgba_pixels = []
            for i, color_index in enumerate(color_indices):
                if mask[i]:
                    rgba_pixels.append((*palette[color_index], 255))
                else:
                    rgba_pixels.append((0, 0, 0, 0))
            rgba.putdata(rgba_pixels)
            out_name = f"media_sprite_{media_id:03d}_pal_{palette_offset // 16:03d}.png"
            rgba.save(sprite_dir / out_name, optimize=True)
            exported_sprites.append({"media_id": media_id, "shape_byte_offset": shape_offset,
                                     "source_nibble_offset": first_pixel,
                                     "stexels_nibble_offset": sprite_offset,
                                     "palette_word_offset": palette_offset,
                                     "file": f"sprites/{out_name}"})

        texture_map = []
        for slot, media_id in enumerate(texture_ids):
            texture_map.append({"texture_slot": slot, "media_id": media_id,
                                 "palette_word_offset": texel_offsets[media_id * 2 + 1]
                                 if 0 <= media_id < texel_count // 2 else None})
        sprite_map = [{"sprite_slot": slot, "media_id": media_id}
                      for slot, media_id in enumerate(sprite_ids)]
        (args.output / "texture_index.json").write_text(
            json.dumps({"archive": str(args.archive), "texture_slots": texture_map,
                        "sprite_slots": sprite_map, "exported_media_descriptors": exported,
                        "exported_sprite_descriptors": exported_sprites},
                       indent=2), encoding="utf-8")

    preview = Image.new("RGB", (8 * 112, 8 * 108), (44, 44, 44))
    labels = ImageDraw.Draw(preview)
    for i, entry in enumerate(exported_sprites[:64]):
        x, y = i % 8 * 112, i // 8 * 108
        with Image.open(args.output / entry["file"]) as sprite:
            preview.paste(sprite, (x + 12, y), sprite.getchannel("A"))
        labels.text((x + 12, y + 89), f"Sprite {entry['media_id']:03d}", fill="white")
    preview.save(args.output / "sprites_preview.png")

    readme = (
        "Doom RPG texture extraction\n"
        "===========================\n"
        f"Source archive: {args.archive}\n"
        f"Copied original image files: {copied_images}\n"
        f"Decoded indexed world texture descriptors: {len(exported)}\n\n"
        f"Decoded transparent sprite descriptors: {len(exported_sprites)}\n\n"
        "world_textures/ contains palette-decoded 64x64 world textures.\n"
        "sprites/ contains palette-decoded 88x88 sprite frames with transparency.\n"
        "original_images/ contains the archive's original image files (including BMP UI/sprite sheets).\n"
        "raw_resources/ contains the original texture tables and encoded texel data.\n"
        "texture_index.json maps game texture slots to decoded media descriptors.\n"
        "The archive has no source names for these indexed media entries, so stable numeric IDs are used.\n"
    )
    (args.output / "README.txt").write_text(readme, encoding="utf-8")
    print(f"Extracted {copied_images} original images, {len(exported)} world texture descriptors, "
          f"and {len(exported_sprites)} sprite descriptors to {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

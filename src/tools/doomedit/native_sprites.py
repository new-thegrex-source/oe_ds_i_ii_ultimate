"""Read and emit the native map sprite section, preserving game/script indices."""
from dataclasses import dataclass
import struct


@dataclass(frozen=True)
class Sprite:
    x: int
    y: int
    z: int
    tile: int
    frame: int
    flags: int  # native flag bits, including opaque DS bits
    standing: bool


def layout(game, standing):
    if game == "oeds":
        return struct.Struct("<BBI" if standing else "<BBBI")
    if game in ("oe", "oe2"):
        return struct.Struct("<BBBH" if standing else "<BBBBBH")
    raise ValueError(f"Unknown map format: {game}")


def read_section(data, offset, game):
    standing_count, placed_count = struct.unpack_from("<HH", data, offset)
    offset += 4
    sprites = []
    for standing, count in ((True, standing_count), (False, placed_count)):
        record = layout(game, standing)
        for _ in range(count):
            x, y, *fields = record.unpack_from(data, offset)
            offset += record.size
            z = 32 if standing else fields.pop(0) - (0 if game == "oe" else 32)
            if game == "oeds":
                info, = fields
                tile, frame, flags = info & 255, (info >> 8) & 15, info >> 12
            else:
                tile, flags = fields[0], fields[-1]
                frame = 0 if standing else fields[1]
            sprites.append(Sprite(x * 8, y * 8, z, tile, frame, flags, standing))
    return sprites, offset


def write_section(sprites, game):
    standing_count = sum(s.standing for s in sprites)
    data = bytearray(struct.pack("<HH", standing_count, len(sprites) - standing_count))
    for index, s in enumerate(sprites):
        if s.standing != (index < standing_count):
            raise ValueError("Standing sprites must precede placed sprites")
        if s.x % 8 or s.y % 8 or (s.standing and s.z != 32):
            raise ValueError("Sprite position cannot be represented in native coordinates")
        fields = [s.x // 8, s.y // 8]
        if not s.standing:
            fields.append(s.z + (0 if game == "oe" else 32))
        if game == "oeds":
            if not (0 <= s.tile <= 255 and 0 <= s.frame <= 15):
                raise ValueError("Invalid DS tile or frame")
            fields.append(s.tile | s.frame << 8 | s.flags << 12)
        else:
            fields.append(s.tile)
            if not s.standing:
                fields.append(s.frame)
            elif s.frame:
                raise ValueError("Standing BREW sprites have no frame field")
            fields.append(s.flags)
        data.extend(layout(game, s.standing).pack(*fields))
    return bytes(data)

"""Build the standalone OE2 monster pack from the installed HD sprite pages."""
import argparse
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile

from PIL import Image
from build import export_models
import brutes
import woodland
import undead

# Ranges include attacks, hits, the corpse and variant sprites.
MONSTERS = (
    (74, 82, brutes.raider),
    (82, 89, woodland.wraith),
    (89, 98, woodland.treant),
    (98, 108, undead.cerberus),
    (108, 113, brutes.troll),
    (113, 120, brutes.fighter),
    (120, 127, undead.skeleton),
)


def build(game, output):
    def sprite(index):
        with Image.open(game / "STEXELS_HD" / f"SPRITE{index}.png") as image:
            return image.convert("RGBA")

    output.parent.mkdir(exist_ok=True, parents=True)
    with TemporaryDirectory(dir=output.parent) as tmp:
        stage = Path(tmp) / "pak"
        export_models([lambda fn=fn: fn(sprite) for _, _, fn in MONSTERS], stage, "oe2_bestiary")
        bindings = "".join(f"SPRITE{i}=models/oe2hd/{fn.__name__}/model.md3\n"
                           for first, end, fn in MONSTERS for i in range(first, end))
        (stage / "sprite2model.txt").write_text(bindings, encoding="ascii")
        archive = Path(tmp) / "oe2_bestiary.pk3"
        with ZipFile(archive, "w", ZIP_DEFLATED) as z:
            for src in sorted(stage.rglob("*")):
                if src.is_file():
                    z.write(src, src.relative_to(stage).as_posix())
        with ZipFile(archive) as z:
            if z.testzip() or any(line.split("=")[1] not in z.namelist() for line in bindings.splitlines()):
                raise ValueError("Invalid OE2 bestiary package")
        archive.replace(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path, help="OE2 directory with STEXELS_HD")
    parser.add_argument("output", type=Path, help="Path to oe2_bestiary.pk3")
    args = parser.parse_args()
    build(args.game, args.output)

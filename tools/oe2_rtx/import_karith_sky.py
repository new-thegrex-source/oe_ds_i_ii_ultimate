"""Install the Karith sky and OE2 surface bindings into an existing RTX PK3."""

import argparse
from io import BytesIO
import os
from pathlib import Path
from tempfile import NamedTemporaryFile
from zipfile import ZIP_DEFLATED, ZipFile
from zlib import crc32

from PIL import Image


def sky_files(source, licenses):
    directory = "env/karith/snowy"
    faces = ("rt", "lf", "bk", "ft", "up", "dn")
    files = {}
    with ZipFile(source) as karith:
        files[f"{directory}/karith.txt"] = karith.read("karith.txt")
        atlas = None
        for i, face in enumerate(faces):
            name = f"{directory}/snowy_{face}.jpg"
            files[name] = karith.read(name)
            with Image.open(BytesIO(files[name])) as image:
                w, h = image.size
                if w != h:
                    raise ValueError(f"{name} must be square")
                if atlas is None:
                    atlas = Image.new("RGB", (3 * w, 2 * h))
                if atlas.size != (3 * w, 2 * h):
                    raise ValueError(f"{name} size differs from the other faces")
                atlas.paste(image.convert("RGB"), (i % 3 * w, i // 3 * h))
    for name in ("CC", "COPYING"):
        files[f"{directory}/{name}.txt"] = (licenses / name).read_bytes()
    encoded = BytesIO()
    atlas.save(encoded, format="PNG")
    files[f"{directory}/oe2_cube.png"] = encoded.getvalue()
    files["materials/oe2_sky.mtr"] = (Path(__file__).parent / "materials/karith_sky.mtr").read_bytes()
    return files


def install(pack, files):
    # Stage beside the destination so replacement is atomic even on another drive.
    with NamedTemporaryFile(dir=pack.parent, suffix=".tmp", delete=False) as handle:
        staged = Path(handle.name)
    try:
        with ZipFile(pack) as old:
            expected = {entry.filename: entry.CRC for entry in old.infolist()}
            if all(expected.get(name) == crc32(data) for name, data in files.items()):
                return
            with ZipFile(staged, "w", compression=ZIP_DEFLATED) as new:
                new.comment = old.comment
                for entry in old.infolist():
                    if entry.filename not in files:
                        new.writestr(entry, old.read(entry))
                for name, data in sorted(files.items()):
                    new.writestr(name, data)
                    expected[name] = crc32(data)
        with ZipFile(staged) as check:
            actual = {entry.filename: entry.CRC for entry in check.infolist()}
            if expected != actual or len(actual) != len(check.infolist()) or check.testzip():
                raise ValueError("RTX pack verification failed")
        try:
            os.replace(staged, pack)
        except PermissionError:
            if os.name != "nt":
                raise
            # Windows also supports replacing the contents while retaining the
            # destination's access control and metadata. Keep installation atomic.
            import ctypes
            replace = ctypes.WinDLL("kernel32", use_last_error=True).ReplaceFileW
            replace.argtypes = [ctypes.c_wchar_p, ctypes.c_wchar_p, ctypes.c_wchar_p,
                                ctypes.c_uint32, ctypes.c_void_p, ctypes.c_void_p]
            replace.restype = ctypes.c_int
            if not replace(str(pack), str(staged), None, 0, None, None):
                raise ctypes.WinError(ctypes.get_last_error())
    finally:
        staged.unlink(missing_ok=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("karith_pk3", type=Path)
    parser.add_argument("rtx_pk3", type=Path)
    parser.add_argument("--licenses", type=Path, help="directory with the Tremulous CC and COPYING files")
    args = parser.parse_args()
    install(args.rtx_pk3, sky_files(args.karith_pk3, args.licenses or args.karith_pk3.parent.parent))

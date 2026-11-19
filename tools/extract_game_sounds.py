#!/usr/bin/env python3
"""Export Orcs & Elves BAR sounds as WAV and preserve the DS sound banks.

The CMF/QCELP-to-WAV decoder is built from the port's own QCELP decoder and
tools/decode_cmf_wav.c. A MinGW GCC or compatible C compiler must be installed.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

from extract_game_textures import bar_entries, nitrofs_files


def decoder(repo: Path, cc: str | None) -> Path:
    out = Path(tempfile.gettempdir()) / f"oe_decode_cmf_wav_{os.getpid()}.exe"
    compiler = cc or shutil.which("gcc") or shutil.which("cc")
    if compiler:
        cmd = [compiler, "-O2", "-Isrc/oe", "tools/decode_cmf_wav.c", "src/oe/oe_qcelp.c", "-lm", "-o", str(out)]
        try:
            subprocess.run(cmd, cwd=repo, check=True, capture_output=True)
            return out
        except subprocess.CalledProcessError:
            if cc:
                raise
    if os.name == "nt":
        vswhere = Path(r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe")
        if vswhere.exists():
            install = subprocess.check_output([str(vswhere), "-latest", "-property", "installationPath"], text=True).strip()
            vcvars = Path(install) / "VC/Auxiliary/Build/vcvars64.bat"
            if vcvars.exists():
                msvc = Path(install) / "VC/Tools/MSVC"
                version = max(p.name for p in msvc.iterdir() if p.is_dir())
                cl = msvc / version / "bin/Hostx64/x64/cl.exe"
                with tempfile.NamedTemporaryFile("w", suffix=".bat", encoding="ascii", delete=False) as batch:
                    batch.write(f'@call "{vcvars}" >nul\r\n')
                    batch.write(f'@"{cl}" /nologo /O2 /Isrc/oe tools/decode_cmf_wav.c src/oe/oe_qcelp.c /Fe:"{out}"\r\n')
                    batch_path = Path(batch.name)
                try:
                    subprocess.run(["cmd.exe", "/d", "/c", str(batch_path)], cwd=repo, check=True, capture_output=True)
                finally:
                    batch_path.unlink(missing_ok=True)
                return out
    raise RuntimeError("Could not build the CMF decoder (install MinGW GCC or Visual Studio C++ tools)")


def safe_name(name: str, rid: int) -> str:
    if name:
        stem = Path(name).stem
        stem = re.sub(r"[^A-Za-z0-9_.-]+", "_", stem).strip("._")
        if stem:
            return stem + ".wav"
    return f"resource_{rid:04d}.wav"


def export_brew(repo: Path, bar_path: Path, out: Path, tool: Path) -> dict:
    entries = list(bar_entries(bar_path.read_bytes()))
    sounds = []
    overrides = ["// BREW CMF sounds converted to 8 kHz mono PCM WAV."]
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="oe-cmf-") as td:
        for _kind, rid, name, data in entries:
            if not data.startswith(b"cmid"):
                continue
            filename = safe_name(name, rid)
            # O&E I has unnamed sound resources whose IDs can overlap table IDs;
            # keep the numeric ID in every file name for unambiguous overrides.
            if not name:
                filename = f"resource_{rid:04d}.wav"
            source = Path(td) / f"{rid}.cmf"
            dest = out / filename
            source.write_bytes(data)
            with dest.open("wb") as wav:
                subprocess.run([str(tool), str(source)], stdout=wav, check=True)
            rel = f"sound/{filename}"
            overrides.append(f"{rid}={rel}")
            sounds.append({"id": rid, "source_name": name, "file": filename, "format": "wav", "bytes": dest.stat().st_size})
    (out / "overrides.txt").write_text("\n".join(overrides) + "\n", encoding="ascii")
    return {"source": str(bar_path), "sounds": sounds}


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--repo", type=Path, default=Path(__file__).resolve().parents[1])
    ap.add_argument("--oe", type=Path, default=Path(r"C:\OE_ClientTest\oe\orcsandelves.bar"))
    ap.add_argument("--oe2", type=Path, default=Path(r"C:\OE_ClientTest\oe2\orcsandelves2.bar"))
    ap.add_argument("--nds", type=Path, default=Path(r"C:\OE_ClientTest\oeds\rom.nds"))
    ap.add_argument("--output", type=Path, default=None)
    ap.add_argument("--cc", help="C compiler executable")
    a = ap.parse_args()
    root = a.output or a.repo
    tool = decoder(a.repo, a.cc)
    manifests = {}
    for game, bar in (("oe", a.oe), ("oe2", a.oe2), ("oeds", a.oe)):
        manifests[game] = export_brew(a.repo, bar, root / game / "sound", tool)
    ds = nitrofs_files(a.nds)
    dsout = root / "oeds" / "sound"
    for path in ("sounds/headers.bin", "sounds/data.bin"):
        target = dsout / Path(path).name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(ds[path])
    manifests["oeds"]["ds_sound_bank"] = ["headers.bin", "data.bin"]
    for game, manifest in manifests.items():
        dest = root / game / "sound" / "manifest.json"
        dest.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
        print(f"{game}: {len(manifest['sounds'])} BREW WAV files" + (" + DS banks" if game == "oeds" else ""))


if __name__ == "__main__":
    main()

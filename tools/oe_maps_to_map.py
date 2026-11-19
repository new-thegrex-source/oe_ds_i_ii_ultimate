"""Export every recovered OE1, OE2 and DS map to editable NetRadiant .map files."""
import argparse
import shutil
import struct
import zipfile
from pathlib import Path
from xml.sax.saxutils import escape

from PIL import Image

from extract_localization import bar_entries
from oe_q3map_common import add_floor_ceiling, brew_lz_triangles, obj_triangles, write_map


def overrides_from(path):
    result = {}
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if "=" not in line or line.lstrip().startswith(("#", ";", "//")):
            continue
        key, value = line.split("=", 1)
        key = key.strip().upper()
        if key.startswith("WALL"):
            try:
                result[int(key[4:])] = value.strip()
            except ValueError:
                pass
    return result


def copy_brew_textures(folder, output, prefix):
    src = folder / "_q3map_work" / "textures" / prefix
    if src.exists():
        for image in src.glob("*.tga"):
            dest = output / "base" / "textures" / prefix / image.name
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(image, dest)


def export_brew(release, output, game, archive_name, map_prefix, resource_prefix, floor_offset, ceiling_offset, spawn_tile_offset, yaw_offset, floor_texture):
    folder = release / game
    archive = folder / archive_name
    records = list(bar_entries(next(folder.glob("*.bar")).read_bytes()))
    mapdata = {rid: data for _, rid, name, data in records if name.lower().endswith(".bsp")}
    result = []
    material_names = {}
    with zipfile.ZipFile(archive) as z:
        srcmap = z.read("dsbrew/sources.bin")
        candidates = sorted(n for n in z.namelist() if n.startswith("maps/map_brew") and n.endswith(".bsp"))
        for bsp_name in candidates:
            rid = int(bsp_name.rsplit("brew", 1)[1][:-4])
            lz_name = bsp_name[:-4] + ".lz"
            if rid not in mapdata or lz_name not in z.namelist():
                continue
            raw = mapdata[rid]
            tile = struct.unpack_from("<H", raw, spawn_tile_offset)[0]
            yaw = raw[yaw_offset] * 360.0 / 256.0
            spawn = ((tile % 32)*64+32, -((tile // 32)*64+32), raw[floor_offset]+32)
            tris = brew_lz_triangles(z.read(lz_name), srcmap)
            to_q3 = lambda vert: ((vert[0][0], -vert[0][1], vert[0][2]), vert[1], vert[2])
            # BREW Y is reflected for Quake coordinates; reverse exactly once to preserve face normals.
            tris = [(t[0], to_q3(t[1]), to_q3(t[3]), to_q3(t[2])) for t in tris]
            # brew_lz_triangles already maps each texture shader id to its wall id.
            # Applying sources.bin a second time aliases ids and silently drops walls.
            used_walls = sorted({t[0] for t in tris})
            wall_overrides = overrides_from(folder / "WTEXELS.txt")
            for wall in used_walls:
                shader = f"textures/{'oe1' if game == 'oe' else 'oe2'}/wall_{wall}"
                material_names[wall] = shader
                src_image = folder / wall_overrides[wall] if wall in wall_overrides else None
                if src_image and src_image.exists():
                    target = output / "base" / Path(*shader.split("/"))
                    target = target.with_suffix(".tga")
                    target.parent.mkdir(parents=True, exist_ok=True)
                    if not target.exists():
                        Image.open(src_image).convert("RGBA").save(target)
            flat_key = "__brew_flat"
            flat_shader = f"textures/{'oe1' if game == 'oe' else 'oe2'}/flat_floor"
            material_names[flat_key] = flat_shader
            flat_src = folder / floor_texture
            if flat_src.exists():
                flat_dest = output / "base" / Path(*flat_shader.split("/"))
                flat_dest = flat_dest.with_suffix(".tga")
                flat_dest.parent.mkdir(parents=True, exist_ok=True)
                if not flat_dest.exists():
                    Image.open(flat_src).convert("RGBA").save(flat_dest)
            add_floor_ceiling(tris, material_names, flat_key, raw[floor_offset], raw[ceiling_offset])
            # Skip geometry whose source material or texture was not recoverable.
            tris = [t for t in tris if t[0] == flat_key or
                    (t[0] in material_names and (output / "base" / Path(*material_names[t[0]].split("/"))).with_suffix(".tga").exists())]
            filename = f"{resource_prefix}_{rid}.map"
            map_path = output / "base" / "maps" / filename
            patches = write_map(map_path, tris, material_names, f"Orcs & Elves {'I' if game == 'oe' else 'II'} map {rid}", spawn)
            result.append({"map": filename, "patches": patches, "resource": rid,
                           "floor_z": raw[floor_offset], "ceiling_z": raw[ceiling_offset]})
    copy_brew_textures(folder, output, "oe1" if game == "oe" else "oe2")
    return result


def export_ds(export, data, output):
    result = []
    for obj in sorted(export.glob("map_*/*.obj")):
        name = obj.stem
        tris, materials = obj_triangles(obj, f"textures/oeds/{name}")
        converted = []
        for material, a, b, c in tris:
            def convert(v):
                return ((v[0][0], v[0][2], v[0][1]), (v[1][0], 1.0-v[1][1]), v[2])
            converted.append((material, convert(a), convert(c), convert(b)))
        source = data / "maps" / f"{name}.bsp"
        raw = source.read_bytes() if source.exists() else b""
        if len(raw) >= 25:
            tile = struct.unpack_from("<H", raw, 17)[0]
            spawn = ((tile % 32)*64+32, -((tile // 32)*64+32), struct.unpack_from("<b", raw, 22)[0]+32)
        else:
            spawn = (0, 0, 32)
        shader_names = {}
        for key, shader in materials.items():
            renamed = f"textures/oeds/{name}/{key}"
            shader_names[key] = renamed
        dest_tex = output / "base" / "textures" / "oeds" / name
        dest_tex.mkdir(parents=True, exist_ok=True)
        for tex in (obj.parent / "tex").glob("*.png"):
            shutil.copy2(tex, dest_tex / tex.name)
        map_path = output / "base" / "maps" / f"oeds_{name}.map"
        patches = write_map(map_path, converted, shader_names, f"Orcs & Elves DS {name}", spawn)
        result.append({"map": map_path.name, "patches": patches, "source": name})
    return result


def write_profile(output, game_id, name):
    radiant = output.parent.parent / "NetRadiant" / "netradiant-custom-20260114"
    gamepack = radiant / "gamepacks" / "games" / f"{game_id}.game"
    gamepack.parent.mkdir(parents=True, exist_ok=True)
    root = output.as_posix().replace("\\", "/")
    safe_name = escape(name, {'"': '&quot;'})
    text = f'''<?xml version="1.0"?>
<game
  type="q3"
  index="1"
  name="{safe_name}"
  enginepath_win32="{root}/"
  enginepath_linux="{root}/"
  enginepath_macos="{root}/"
  prefix=".orcs_{game_id}"
  basegame="base"
  basegamename="{safe_name}"
  unknowngamename="{safe_name}"
  shaderpath="scripts"
  archivetypes="pk3"
  texturetypes="tga jpg png pcx bmp"
  modeltypes="md3 ase lwo obj 3ds picoterrain"
  maptypes="mapq3"
  shaders="quake3"
  entityclass="quake3"
  entityclasstype="def xml"
  entities="quake3"
  brushtypes="quake3"
  patchtypes="quake3"
  default_scale="0.5"
  q3map2_type="quake3"
  no_patch="0"
  common_shaders_name="Common"
  common_shaders_dir="common/"
  shader_trigger="textures/common/trigger"
/>
'''
    gamepack.write_text(text, encoding="utf-8", newline="\n")
    support = radiant / "gamepacks" / f"{game_id}.game"
    (support / "base").mkdir(parents=True, exist_ok=True)
    trem = radiant / "gamepacks" / "trem.game"
    for rel in (Path("default_build_menu.xml"), Path("base/entities.def"), Path("base/default_shaderlist.txt")):
        source = trem / rel
        if source.exists():
            shutil.copy2(source, support / rel)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--release", type=Path, default=Path(r"C:/Experements/OE_Release"))
    ap.add_argument("--ds-export", type=Path, default=Path(r"C:/Experements/OE_NDS_RE/export"))
    ap.add_argument("--ds-data", type=Path, default=Path(r"C:/Experements/OE_NDS_RE/usa/data"))
    ap.add_argument("--out", type=Path, default=Path(r"C:/OrcsSDK"))
    a = ap.parse_args()
    a.out.mkdir(parents=True, exist_ok=True)
    oe = export_brew(a.release, a.out / "oe", "oe", "oepak1.pk3", "oe1", "oe1", 36, 37, 31, 33, Path("Textures/FTEXELS/FLAT1.png"))
    oe2 = export_brew(a.release, a.out / "oe2", "oe2", "oe2pak1.pk3", "oe2", "oe2", 22, 23, 17, 19, Path("flat_floor.png"))
    ds = export_ds(a.ds_export, a.ds_data, a.out / "oeds")
    for game, maps in (("oe", oe), ("oe2", oe2), ("oeds", ds)):
        base = a.out / game / "base"
        shaders = sorted({line.split()[0] for p in (base / "maps").glob("*.map")
                          for line in p.read_text(encoding="utf-8", errors="replace").splitlines()
                          if line.startswith(("oe1/", "oe2/", "oeds/"))})
        script = []
        for shader in shaders:
            script.extend([shader, "{"])
            # Source exports are thin render surfaces. Two-sided preview avoids
            # making whole wall runs disappear when viewed from the reverse side.
            script.append("  cull disable")
            script.extend(["  {", f"    map textures/{shader}", "    rgbGen identity", "  }", "}", ""])
        (base / "scripts").mkdir(parents=True, exist_ok=True)
        (base / "scripts" / "oe_sdk.shader").write_text("\n".join(script), encoding="ascii", newline="\n")
        (base / "scripts" / "shaderlist.txt").write_text("oe_sdk\n", encoding="ascii", newline="\n")
    for game_id, label in (("oe", "Orcs & Elves I (BREW)"), ("oe2", "Orcs & Elves II (BREW)"), ("oeds", "Orcs & Elves (Nintendo DS)")):
        write_profile(a.out / game_id, game_id, label)
    (a.out / "README.md").write_text(
        "# Orcs & Elves NetRadiant SDK\n\n"
        "Open one of the three Orcs profiles in NetRadiant-custom 20260114. The editable maps are in each profile's `base/maps/`.\n\n"
        "The `.map` files contain render geometry exported as flat `patchDef2` triangles; they are source-derived visual meshes. Original collision, gameplay, doors, scripts and moving actors are not represented by these files.\n\n"
        "Each map is rebased so its original player start is at the world origin, making the room visible when NetRadiant opens it. All imported surfaces use two-sided editor shaders so backface culling cannot hide wall runs.\n\n"
        "Floors and ceilings in BREW maps use the source floor/ceiling heights. Their patch winding faces into the room (floor +Z, ceiling -Z). DS maps use recovered OBJ geometry.\n",
        encoding="utf-8", newline="\n")
    print(f"OE1 {len(oe)} maps / {sum(x['patches'] for x in oe):,} patches")
    print(f"OE2 {len(oe2)} maps / {sum(x['patches'] for x in oe2):,} patches")
    print(f"DS  {len(ds)} maps / {sum(x['patches'] for x in ds):,} patches")
    for game, maps in (("oe", oe), ("oe2", oe2), ("oeds", ds)):
        report = a.out / game / "conversion-report.json"
        report.write_text(__import__("json").dumps(maps, indent=2), encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()

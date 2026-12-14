"""Build the OE2 model set from the installed HD sprite pages into a PK3 staging directory."""
import argparse
from pathlib import Path
from zipfile import ZipFile
from PIL import Image
import characters, props, viewmodels, walls, trees


def export_models(builders, out, stem):
    shaders=[];materials=[]
    for build in builders:
        model=build();model.save(out)
        for mat in sorted(set(k for k,_ in model.meshes if "/" not in k)):
            path=model.prefix+mat
            diffuse=model.prefix+("skin" if mat=="undercoat" else mat)+".png"
            cut=mat in ("hair","groom","leaves","canopy","spray");fire=mat in ("fire","eyes") or model.name.startswith("orb_")
            surface="    cull none\n" if cut else ""
            stage=("alphaFunc GE128\n        depthWrite\n        " if cut else "")+("rgbGen identity" if fire else "rgbGen lightingDiffuse")
            shaders.append(f"{path}\n{{\n{surface}    {{\n        map {diffuse}\n        {stage}\n    }}\n}}\n")
            maps=[f"diffusemap {diffuse}"]
            if mat in ("skin","undercoat"):
                maps.extend(f"{k}map {model.prefix}{file}.png" for k,file in [("roughness","roughness"),("metallic","metallic"),("occlusion","ao"),("specular","specular")])
            if mat in ("bark","spray"):
                maps.extend(f"{k}map {path}_{file}.png" for k,file in (
                    ("bump","normal"),("height","height"),("roughness","roughness"),
                    ("metallic","metallic"),("occlusion","ao"),("specular","specular")))
            if cut:maps.extend(["twosided","alphaTest 0.42"])
            if mat=="undercoat":maps.extend(["furSheen","bumpmap "+model.prefix+"undercoat_normal.png"])
            if mat in ("hair","groom"):maps.extend(["furSheen","furCoverageMap "+path+"_coverage.png"])
            if fire:maps.append(f"emissivemap {path}.png")
            materials.append(path+"\n{\n    "+"\n    ".join(maps)+"\n}\n")
    for name,data in [(f"scripts/{stem}.shader",shaders),(f"materials/{stem}.mtr",materials)]:
        dest=out/name;dest.parent.mkdir(exist_ok=True,parents=True);dest.write_text("\n".join(data),encoding="ascii")


def main():
    p=argparse.ArgumentParser()
    p.add_argument("game",type=Path,help="OE2 game directory containing STEXELS_HD and oe2pak1.pk3")
    p.add_argument("output",type=Path)
    args=p.parse_args();out=args.output;out.mkdir(parents=True,exist_ok=True)
    def sprite(i):
        return Image.open(args.game/"STEXELS_HD"/("SPRITE%d.png"%i)).convert("RGBA")
    with ZipFile(args.game/"oe2pak1.pk3") as z:
        original=z.read("models/weapons/oe2_staff/view.md3")
    builders=[lambda:characters.rat("rat",sprite(57),sprite(65)),
              lambda:characters.rat("rat_mid",sprite(57),sprite(65),("#171321","#a392ab")),
              lambda:characters.rat("rat_blue",sprite(66),sprite(65)),
              lambda:characters.humanoid("dwarf",sprite(136),dwarf=True),
              lambda:characters.humanoid("dwarf_green",sprite(140),dwarf=True),
              lambda:characters.humanoid("elf_royal",sprite(141)),
              lambda:characters.humanoid("elf_scout",sprite(142),blond=True),
              lambda:props.chest("chest",sprite(67),False),lambda:props.chest("mimic",sprite(67),True),
              lambda:props.barrel(sprite(145)),lambda:props.sconce(sprite(197)),
              trees.crown,trees.trunk,lambda:props.tent(sprite(193)),
              lambda:viewmodels.weapon(sprite(7)),lambda:viewmodels.weapon(sprite(26),True),
              lambda:viewmodels.spellhands(sprite(33)),lambda:viewmodels.staff(sprite(5),original),
              lambda:viewmodels.lantern(Image.open(args.game/"STEXELS_HD"/"lantern_hand.png").convert("RGBA")),
              lambda:viewmodels.orb("orb_red",sprite(35)),lambda:viewmodels.orb("orb_green",sprite(39)),
              lambda:viewmodels.orb("orb_ice",sprite(42))]
    export_models(builders,out,"oe2_actors")
    bindings={}
    for ids,name in [(range(57,67),"rat"),(range(67,74),"chest"),(range(136,141),"dwarf"),
                     ([141],"elf_royal"),(range(142,145),"elf_scout"),([145],"cask"),([193,194],"tent"),
                     (range(197,201),"sconce"),([235],"tree"),([236],"hollow")]:
        bindings.update({f"SPRITE{i}":f"models/oe2hd/{name}/model.md3" for i in ids})
    # Keep overrides supplied by the existing game and by other installed models.
    existing={}
    for filename in ("oe2pak0.pk3","oe2pak1.pk3"):
        with ZipFile(args.game/filename) as z:
            if "sprite2model.txt" not in z.namelist():continue
            for line in z.read("sprite2model.txt").decode("utf-8-sig").splitlines():
                if "=" in line:
                    k,v=line.split("=",1);existing[k.strip()]=v.strip()
    existing.update(bindings)
    (out/"sprite2model.txt").write_text("".join(f"{k}={v}\n" for k,v in existing.items()),encoding="utf-8")
    walls.build(out)

if __name__=="__main__":main()

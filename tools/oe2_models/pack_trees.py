"""Rebuild just the OE2 tree overrides, without repacking the original client data."""
from argparse import ArgumentParser
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED
from build import export_models
import trees


def main():
    parser=ArgumentParser()
    parser.add_argument("output",type=Path,help="Path to oe2trees.pk3")
    args=parser.parse_args()
    args.output.parent.mkdir(exist_ok=True,parents=True)
    with TemporaryDirectory(dir=args.output.parent) as tmp:
        root=Path(tmp)/"data"
        export_models([trees.crown,trees.trunk],root,"oe2_trees")
        target=Path(tmp)/"trees.pk3"
        with ZipFile(target,"w") as archive:
            for path in sorted(root.rglob("*")):
                if path.is_file():
                    archive.writestr(ZipInfo(path.relative_to(root).as_posix()),path.read_bytes(),ZIP_DEFLATED)
        target.replace(args.output)


if __name__=="__main__":
    main()

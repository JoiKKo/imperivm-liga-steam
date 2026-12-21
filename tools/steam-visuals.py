# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the optional background pack from a complete community installation."""
import argparse
import hashlib
from pathlib import Path
import zipfile


def pack(root, output, name, files):
    dest = output / ("liga-" + name + ".zip")
    with zipfile.ZipFile(dest, "x") as archive:
        for rel in files:
            data = (root / rel).read_bytes()
            if not data:
                raise ValueError(rel)
            entry = zipfile.ZipInfo(rel.as_posix())
            entry.create_system = 0
            archive.writestr(entry, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=6)
    print(dest.name, dest.stat().st_size, hashlib.sha256(dest.read_bytes()).hexdigest())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path, help="directory containing imperivm-liga-steam")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    root = args.game / "imperivm-liga-steam"
    if not root.exists():
        root = args.game / "imperivm-resurrected"  # Installation predating the directory migration.
    files = sorted(p.relative_to(root) for p in (root / "brand/scenes").glob("*.jpg"))
    if len(files) != 21:
        raise ValueError("Expected 21 scene backgrounds")
    args.output.mkdir(parents=True, exist_ok=True)
    pack(root, args.output, "fondos", files + [Path("currentlang/menubackground.bmp")])

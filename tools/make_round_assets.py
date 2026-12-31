#!/usr/bin/env python3
"""Generate the gabbro (260x260 round) asset set from the emery (200x228) art.

On the round layout the time crosses the disc near its widest point and the
weekday has the bottom cap to itself, so both are larger than on emery. The
tracking art shrinks slightly. Everything else fits at emery size, so gabbro uses
the emery files for it.

Source:  resources/images/{glyphs,Tracking}
Output:  resources/images/round/{glyphs,Tracking}

Also registers everything in package.json for gabbro. Safe to re-run.

Run from the project root:  python3 tools/make_round_assets.py
"""
import json
import os
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC_BASE = os.path.join(ROOT, "resources", "images")
DST_BASE = os.path.join(SRC_BASE, "round")

# (subdirectory, filename prefix, scale); art not listed is shared with emery.
RESCALED = [
    ("glyphs", "BW_", 1.20),    # time
    ("glyphs", "MR_", 1.15),    # weekday
    ("glyphs", "MW_", 0.90),    # tracking values
    ("Tracking", "", 0.90),
]


def resize(img, scale):
    w, h = img.size
    size = (max(1, round(w * scale)), max(1, round(h * scale)))
    # Resize premultiplied so transparent pixels don't bleed into the edges.
    return img.convert("RGBA").convert("RGBa").resize(size, Image.LANCZOS).convert("RGBA")


def make_images():
    for sub, prefix, scale in RESCALED:
        src_dir = os.path.join(SRC_BASE, sub)
        dst_dir = os.path.join(DST_BASE, sub)
        os.makedirs(dst_dir, exist_ok=True)
        names = [n for n in sorted(os.listdir(src_dir))
                 if n.startswith(prefix) and n.lower().endswith(".png")]
        for name in names:
            resize(Image.open(os.path.join(src_dir, name)), scale).save(os.path.join(dst_dir, name))
        print(f"  {sub}/{prefix}*: {len(names)} files")


def register():
    path = os.path.join(ROOT, "package.json")
    with open(path) as f:
        pkg = json.load(f)
    res = pkg["pebble"]["resources"]
    media = []
    for m in res["media"]:
        platforms = m.get("targetPlatforms", [])
        if platforms == ["gabbro"]:
            continue
        media.append(m)
        if "emery" not in platforms:
            continue
        round_file = m["file"].replace("images/", "images/round/", 1)
        if os.path.exists(os.path.join(ROOT, "resources", round_file)):
            m["targetPlatforms"] = ["emery"]
            media.append({**m, "file": round_file, "targetPlatforms": ["gabbro"]})
        else:
            m["targetPlatforms"] = ["emery", "gabbro"]
    res["media"] = media
    if "gabbro" not in pkg["pebble"]["targetPlatforms"]:
        pkg["pebble"]["targetPlatforms"].append("gabbro")
    with open(path, "w") as f:
        json.dump(pkg, f, indent=2, ensure_ascii=False)
        f.write("\n")


if __name__ == "__main__":
    make_images()
    register()

#!/usr/bin/env python3
"""Stone Relief's textures for R2, as VanaStore's Downloads page fetches them (VanaCore unpacks them as the game starts:
src/core/relief_pack.hpp). A texture pack folder (<hash>_<w>x<h>.dds, .n.dds, .h.dds, .uv, kerbs_<zone>.*) into <out>:

  stone-relief-<sha256, first 12>.zip   parts under --max MB, a texture's files in one part; named by their hash, so a new
                                        pack has new names and a player downloads only the parts that changed
  manifest.json                         { schema, version, files: [ { name, size, sha256 } ] }

Same folder in, same bytes out (fixed dates, sorted). Upload both to the bucket's stone-relief/ (manifest.json last).

  python3 tools/stone_relief_zips.py <pack folder> <out folder> [--version 2026.11.28] [--max 40]
"""
import argparse
import datetime
import hashlib
import io
import json
import re
import zipfile
import zlib
from pathlib import Path

FIXED_DATE = (2020, 1, 1, 0, 0, 0)
NAME = re.compile(r"^(?:[0-9a-f]{16}_\d+x\d+(?:\.n|\.h)?\.(?:dds|uv)|kerbs_\d+(?:\.n|\.h)?\.(?:bin|dds))$")


def packed_size(p):
    return len(zlib.compress(p.read_bytes(), 9))


def zip_of(paths):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for p in paths:
            info = zipfile.ZipInfo(p.name, FIXED_DATE)
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, p.read_bytes())
    return buf.getvalue()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("pack", type=Path)
    ap.add_argument("out", type=Path)
    ap.add_argument("--version", default=datetime.date.today().strftime("%Y.%m.%d"))
    ap.add_argument("--max", type=float, default=40.0, help="MB a part may hold, packed")
    a = ap.parse_args()
    files = sorted(p for p in a.pack.iterdir() if p.is_file() and NAME.match(p.name))
    skipped = sorted(p.name for p in a.pack.iterdir() if p.is_file() and not NAME.match(p.name))
    if skipped:
        print(f"not a pack's file, left out: {', '.join(skipped)}")
    groups = {}
    for p in files:
        groups.setdefault(p.name.split(".")[0], []).append(p)
    limit = int(a.max * 1024 * 1024)
    parts, part, packed = [], [], 0
    for key in sorted(groups):
        size = sum(packed_size(p) for p in groups[key])
        if part and packed + size > limit:
            parts.append(part)
            part, packed = [], 0
        part += groups[key]
        packed += size
    if part:
        parts.append(part)
    a.out.mkdir(parents=True, exist_ok=True)
    manifest = {"schema": 1, "version": a.version, "files": []}
    for paths in parts:
        data = zip_of(paths)
        sha = hashlib.sha256(data).hexdigest()
        name = f"stone-relief-{sha[:12]}.zip"
        (a.out / name).write_bytes(data)
        manifest["files"].append({"name": name, "size": len(data), "sha256": sha})
        print(f"{name}: {len(paths)} files, {len(data) / 1048576:.1f} MB")
    (a.out / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"manifest.json: version {a.version}, {sum(f['size'] for f in manifest['files']) / 1048576:.1f} MB in {len(parts)} parts")


if __name__ == "__main__":
    main()

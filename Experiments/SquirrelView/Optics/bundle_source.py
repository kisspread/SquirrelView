"""Rebuild the small MIT-licensed source subset used by the UE optics pass.

Only offline conversion from the original repository needs OpenEXR. Never
copy film frames or beauty passes. The shadow map is a single depth channel.
"""
from __future__ import annotations

import argparse
from pathlib import Path
import shutil
import numpy as np

HERE = Path(__file__).resolve().parent
DEFAULT_REPO = Path("../squirrel-view-opus-5-6")


def make_post(text):
    # Keep the original computation; remove the EXR frame reader, source CLI
    # and setup for files the Unreal-only playback never consumes.
    header = '''"""Adapted from Zambrini's Squirrel View, 2026. MIT, see ../LICENSE.
The caller supplies linear RGB and radial distance for a UE capture. Original
temporal, scattering, glare, pupil, eyelid, AgX and grain functions follow.
"""
import os, numpy as np, cv2, numba as nb, scipy.fft as fft
'''
    text = header + text[text.index("HERE = "):text.index("\ndef job(a):")] + "\n"
    text = text[:text.index("STORE = {}")] + '''def load(d, i):
    raise RuntimeError("Provide UE plates through Optics/finish.py")

''' + text[text.index("# ------------------------------------------------------------------ temporal"):]
    text = text[:text.index("def sunmap():")] + '''def sunmap():
    return SUN['depth']
''' + text[text.index("SMAP = sunmap()"):]
    return text.replace("@nb.njit(fastmath=True)", "@nb.njit(fastmath=True, cache=True)")


def subset(src, target, keys):
    with np.load(src, allow_pickle=False) as data:
        np.savez_compressed(target, **{k: data[k] for k in keys})


def main():
    import OpenEXR

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=DEFAULT_REPO)
    parser.add_argument("--output", type=Path, default=HERE / "Source")
    args = parser.parse_args()
    repo, bundle = args.source.resolve(), args.output.resolve()
    if repo == bundle or bundle.is_relative_to(repo):
        raise ValueError("The source repository must stay read-only")
    src, assets = bundle / "src", bundle / "build"
    src.mkdir(parents=True, exist_ok=True)
    (assets / "geo").mkdir(parents=True, exist_ok=True)
    shutil.copyfile(repo / "LICENSE", bundle / "LICENSE")
    for name in ("pawpose.py", "audio.py"):
        shutil.copyfile(repo / "src" / name, src / name)
    original = (repo / "src/post.py").read_text(encoding="utf-8")
    (src / "post.py").write_text(make_post(original), encoding="utf-8", newline="\n")
    build = repo / "build"
    shutil.copyfile(build / "audio.wav", assets / "audio.wav")
    keys = "eye R foc fst ev lid seg tau slow ac steps".split()
    keys += [prefix+side for side in "LR" for prefix in ("w", "R", "e", "f", "s", "h")]
    subset(build / "track.npz", assets / "track.npz", keys)
    subset(build / "geo/paw.npz", assets / "geo/paw.npz", ("T", "H", "PAR"))
    subset(build / "agx.npz", assets / "agx.npz", ("mhc",))
    mist = OpenEXR.File(str(build / "sunmap.exr"))
    layer = next(part for part in mist.parts if "Mist" in part.name())
    depth = np.asarray(next(iter(layer.channels.values())).pixels, np.float32) * 250.
    with np.load(build / "sunmap_axes.npz", allow_pickle=False) as axes:
        if depth.shape != (int(axes["res"]),)*2 or not np.all(np.isfinite(depth)):
            raise ValueError("Sunmap must contain a single square distance field")
        np.savez_compressed(assets / "sunmap_axes.npz", depth=depth, **dict(axes))
    for path in sorted(bundle.rglob("*")):
        if path.is_file():
            print(f"{path.relative_to(bundle)} {path.stat().st_size:,} bytes")


if __name__ == "__main__":
    main()

"""Finish UE Squirrel View perspective HDR captures at 1920x1080, 30 fps.

Example:
    python -B finish.py --input RawUE --frames 600 --gain 1 --motion 0 --dof 0
    python -B finish.py --input RawUE --motion 0 --dof 0 --workers 5 --video

The project is the renderer. No Blender beauty images are consumed. The source
repository provides the original track, tone curve, orthographic shadow depth,
procedural ambience and post functions from Zambrini's Squirrel View, MIT.
"""
from __future__ import annotations

import argparse
from collections import deque
from concurrent.futures import ProcessPoolExecutor
from contextlib import contextmanager
import importlib.util
import json
import math
import multiprocessing as mp
import os
from pathlib import Path
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
DEFAULT_OUT = HERE.parents[2] / "Saved/Experiments/SquirrelView/Optics"
DEFAULT_SOURCE = HERE / "Source"
sys.dont_write_bytecode = True
os.environ["PYTHONDONTWRITEBYTECODE"] = "1"
os.environ["NUMBA_CACHE_DIR"] = str(DEFAULT_OUT / "Numba")
for name in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS", "NUMBA_NUM_THREADS"):
    os.environ[name] = "1"

import cv2
import numpy as np

FPS, N, W, H = 30, 900, 1920, 1080


def frame_numbers(value):
    try:
        frames = []
        for s in value.replace("+", ",").split(","):
            lo, dash, hi = s.strip().partition("-")
            frames.extend(range(int(lo), int(hi)+1) if dash else [int(lo)])
    except ValueError as exc:
        raise argparse.ArgumentTypeError("Use e.g. 600 or 75+130-150+600") from exc
    if not frames or len(set(frames)) != len(frames) or min(frames) < 0 or max(frames) >= N:
        raise argparse.ArgumentTypeError("Use distinct frames in 0-899")
    return frames


def parse_args(argv):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--input", type=Path, nargs="+", required=True, metavar="DIR",
                        help="directory of f0000.rgba16f... or several real shutter samples in time order")
    parser.add_argument("--frames", type=frame_numbers, default="0-899", metavar="RANGE",
                        help="frame list or inclusive range (default 0-899)")
    parser.add_argument("--video", type=Path, nargs="?", const=DEFAULT_OUT / "SquirrelView_UE.mp4",
                        help="stream contiguous frames to MP4 with sample-accurate WAV trim")
    parser.add_argument("--output", "--out", type=Path, default=DEFAULT_OUT / "Frames", metavar="DIR",
                        help="directory for p0000.png etc.; not used with --video")
    parser.add_argument("--source", type=Path, default=DEFAULT_SOURCE,
                        help="source tree containing src/post.py, build/track.npz, agx.npz and audio.wav")
    parser.add_argument("--workers", type=int, default=1)
    parser.add_argument("--hfov", type=float, default=112., help="UE horizontal perspective FOV in degrees")
    parser.add_argument("--gain", type=float, default=1., help="multiply UE linear scene light before exposure")
    parser.add_argument("--balance", nargs=3, type=float, default=[1., 1., 1.], metavar=("R", "G", "B"))
    parser.add_argument("--dof", type=float, default=0., help="0 (default) for native UE DOF, 1 for offline spherical focus")
    parser.add_argument("--motion", type=float, default=0.,
                        help="0 (default) for native shutter, 1 for a single plate's estimated 0.42-frame shutter")
    parser.add_argument("--native-aperture", type=float, help="UE capture aperture multiplier for atmosphere only (default 1 or 0 with offline DOF)")
    parser.add_argument("--native-shutter", type=float, help="UE shutter duration in frames for atmosphere only (default .42 or 0 with offline/split shutter)")
    parser.add_argument("--temporal", action="store_true", help="run original depth-aware adjacent-frame denoiser")
    parser.add_argument("--haze", type=float, default=1., help="aerial extinction multiplier")
    parser.add_argument("--sun", type=float, default=1., help="visible solar disc multiplier")
    parser.add_argument("--sky-distance", type=float, default=200., help="distance to classify as sky in metres")
    parser.add_argument("--no-haze", dest="haze", action="store_const", const=0.)
    parser.add_argument("--no-sun", dest="sun", action="store_const", const=0.)
    parser.add_argument("--no-beam", action="store_true", help="disable hollow beam computed from the source sunmap")
    parser.add_argument("--no-dust", action="store_true", help="disable procedural airborne particles")
    parser.add_argument("--no-glare", action="store_true", help="disable source glare and bloom")
    parser.add_argument("--crf", type=int, default=16)
    parser.add_argument("--preset", default="slow", help="libx264 preset")
    a = parser.parse_args(argv)
    if a.native_aperture is None:
        a.native_aperture = 0. if a.dof > 0. else 1.
    if a.native_shutter is None:
        a.native_shutter = 0. if a.motion > 0. or len(a.input) > 1 else .42
    values = [a.native_aperture, a.native_shutter, a.hfov, a.gain, a.sky_distance, a.haze, a.sun, a.motion, a.dof, *a.balance]
    if (a.workers < 1 or a.gain <= 0. or a.sky_distance <= 0. or
            any(not math.isfinite(v) or v < 0 for v in values)):
        parser.error("Use finite non-negative parameters, positive gain, workers and sky distance")
    if a.video and any(j-i != 1 for i, j in zip(a.frames, a.frames[1:])):
        parser.error("--video requires contiguous frames in ascending order")
    if a.video and a.video.suffix.lower() != ".mp4":
        parser.error("--video expects an .mp4 file")
    a.source = a.source.resolve()
    a.input = [d.resolve() for d in a.input]
    if len(a.input) > 1:
        a.motion = 0.  # Real temporal samples must not be blurred a second time.
    return a


def check_inputs(a):
    from lens import input_size

    required = ["src/post.py", "build/track.npz", "build/agx.npz"]
    if not a.no_beam or not a.no_dust:
        required.append("build/sunmap_axes.npz")
    if a.video:
        required.append("build/audio.wav")
    if a.motion:
        required.extend(["src/pawpose.py", "build/geo/paw.npz"])
    for name in required:
        if not (a.source / name).is_file():
            raise FileNotFoundError(a.source / name)
    with np.load(a.source / "build/track.npz") as tr:
        lid = tr["lid"][:, 1]
    size = None
    for d in a.input:
        if not d.is_dir():
            raise NotADirectoryError(d)
        for i in a.frames:
            if lid[i] >= .999:
                continue  # Eyelids alone create the deliberately closed frames.
            path = d / f"f{i:04d}.rgba16f"
            if not path.is_file():
                raise FileNotFoundError(path)
            if size is None:
                size = input_size(path)
            elif input_size(path) != size:
                raise ValueError(f"Resolution changed at {path}")
    return size or (W, H)


class Processor:
    def __init__(self, a, size):
        import lens

        cv2.setNumThreads(1)
        self.a = a
        self.size = size
        self.grid = lens.uv_grid(*size, a.hfov)
        self.gain = np.asarray(a.balance, np.float64) * a.gain
        sys.path.insert(0, str(a.source / "src"))
        spec = importlib.util.spec_from_file_location("squirrel_post", a.source / "src/post.py")
        self.p = p = importlib.util.module_from_spec(spec)
        sys.modules[spec.name] = p
        spec.loader.exec_module(p)
        if (p.W, p.H, p.FPS, len(p.LID)) != (W, H, FPS, N):
            raise ValueError("The source timeline must be 900 frames at 1920x1080 / 30fps")
        self.native = None
        if (a.native_aperture or a.native_shutter) and (a.haze or a.sun):
            from atmosphere import NativeAir
            self.native = NativeAir(size, self.grid, a.hfov, a.native_aperture, a.native_shutter, p.TR)
        self.parts = []
        if a.temporal:
            self.parts.append("tf")
        if not a.no_beam:
            self.parts.append("beam")
        if not a.no_dust:
            self.parts.append("dust")
        if not a.no_glare:
            self.parts.append("glare")
        self.shutter = None
        if a.motion:
            from motion import Exposure
            self.shutter = Exposure(p.TR, a.source)
        self.store = {}
        # Only replace the loader in the local module instance. This guarantees
        # that temporal cleanup, too, only ever sees UE-generated image data.
        p.load = self.load
        count = len(a.input)
        self.offsets = ((np.arange(count)+.5)/count - .5) * .42

    def load(self, unused, i):
        import lens

        if i in self.store:
            return self.store[i]
        p, a = self.p, self.a
        paths = [folder / f"f{i:04d}.rgba16f" for folder in a.input]
        if p.LID[i] >= .999 or not all(path.is_file() for path in paths):
            return None
        summed = None
        middle = len(paths) // 2
        for j, path in enumerate(paths):
            rotation = p.ROT[i, 1]
            offset = self.offsets[j]
            if offset:
                other = p.ROT[i, 2 if offset > 0 else 0]
                v = rotation + abs(offset)*4.*(other - rotation)
                u, _, vt = np.linalg.svd(v)
                rotation = u @ vt
            c, depth = lens.read_plate(path, self.size, self.grid, p.CAM, rotation,
                                       self.gain, a.haze, a.sun, a.sky_distance, self.native, i)
            if j == middle:
                central_depth = depth
            c = lens.defocus(c, depth, p.TR["foc"][i, 1], p.TR["fst"][i, 1], a.dof)
            if self.shutter is not None:
                c = self.shutter.apply(p.CAM, c, depth, i, a.motion)
            if summed is None:
                summed = c
            else:
                summed += c
        summed *= np.float32((2.**p.EV[i]) / len(paths))
        item = (summed, central_depth)
        if a.temporal:
            self.store[i] = item
            while len(self.store) > 9:
                del self.store[next(iter(self.store))]
        return item

    def frame(self, i):
        rgb, _ = self.p.finish("", i, parts=self.parts)
        if self.a.video:
            return rgb
        path = self.a.output / f"p{i:04d}.png"
        pending = path.with_suffix(".tmp.png")
        if not cv2.imwrite(str(pending), rgb[..., ::-1], [cv2.IMWRITE_PNG_COMPRESSION, 2]):
            raise OSError(f"Cannot write {path}")
        os.replace(pending, path)
        return None


def init_worker(a, size):
    global worker
    worker = Processor(a, size)


def process_chunk(indices):
    return [(i, worker.frame(i)) for i in indices]


def render_frames(a, size):
    if a.workers == 1 or len(a.frames) == 1:
        engine = Processor(a, size)
        for i in a.frames:
            yield i, engine.frame(i)
        return
    # Limit outstanding raw images to a small window. A complete sequence
    # never lives in RAM or on disk as temporary PNGs when encoding a movie.
    workers = min(a.workers, len(a.frames))
    chunk = 4 if a.temporal else 1
    with ProcessPoolExecutor(max_workers=workers, mp_context=mp.get_context("spawn"),
                             initializer=init_worker, initargs=(a, size)) as pool:
        pending = deque()
        for j in range(0, len(a.frames), chunk):
            pending.append(pool.submit(process_chunk, a.frames[j:j+chunk]))
            if len(pending) >= workers*2:
                yield from pending.popleft().result()
        for item in pending:
            yield from item.result()


def probe_movie(path, count):
    probe = subprocess.check_output([
        "ffprobe", "-v", "error", "-show_entries",
        "stream=codec_type,width,height,nb_frames,r_frame_rate,duration,sample_rate,channels",
        "-of", "json", str(path)])
    info = {s["codec_type"]: s for s in json.loads(probe)["streams"]}
    v, a = info["video"], info["audio"]
    if ((v["width"], v["height"], int(v["nb_frames"]), v["r_frame_rate"]) != (W, H, count, "30/1")
            or int(a["sample_rate"]) != 48000 or a["channels"] != 2
            or abs(float(a["duration"]) - count/FPS) > .002
            or abs(float(v["duration"]) - count/FPS) > .002):
        raise ValueError(f"Output does not match the requested timeline: {info}")
    print(f"Verified {count} frames at 30 fps, audio {a['duration']} s at 48 kHz stereo", flush=True)


@contextmanager
def encoder(a):
    if not a.video:
        a.output.mkdir(exist_ok=True, parents=True)
        yield None
        return
    a.video.parent.mkdir(exist_ok=True, parents=True)
    pending = a.video.with_suffix(f".{os.getpid()}.part.mp4")
    # 48 kHz gives exactly 1600 stereo sample pairs for each output frame.
    first = a.frames[0] * 1600
    stop = (a.frames[-1]+1) * 1600
    args = [
        "ffmpeg", "-hide_banner", "-loglevel", "error", "-nostdin", "-y",
        "-f", "rawvideo", "-pixel_format", "rgb24", "-video_size", f"{W}x{H}",
        "-framerate", str(FPS), "-i", "pipe:0", "-i", str(a.source / "build/audio.wav"),
        "-filter:a", f"atrim=start_sample={first}:end_sample={stop},asetpts=PTS-STARTPTS",
        "-filter:v", "scale=out_color_matrix=bt709:out_range=tv,format=yuv420p,setsar=1",
        "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709",
        "-color_range", "tv", "-c:v", "libx264", "-crf", str(a.crf), "-preset", a.preset,
        "-profile:v", "high", "-level", "4.2", "-c:a", "aac", "-b:a", "320k",
        "-movflags", "+faststart", str(pending),
    ]
    try:
        with subprocess.Popen(args, stdin=subprocess.PIPE) as proc:
            try:
                yield proc.stdin
            finally:
                proc.stdin.close()
            if proc.wait() != 0:
                raise subprocess.CalledProcessError(proc.returncode, args)
        probe_movie(pending, len(a.frames))
        os.replace(pending, a.video)
    finally:
        pending.unlink(missing_ok=True)


def main(argv=None):
    a = parse_args(argv)
    size = check_inputs(a)
    print(f"UE {size[0]}x{size[1]} fov={a.hfov:g} samples={len(a.input)} "
          f"gain={a.gain:g} dof={a.dof:g} motion={a.motion:g} "
          f"-> {a.video or a.output}", flush=True)
    started = time.monotonic()
    with encoder(a) as pipe:
        for n, (i, image) in enumerate(render_frames(a, size), 1):
            if pipe is not None:
                pipe.write(memoryview(np.ascontiguousarray(image)))
            if n == len(a.frames) or n <= 6 or n % 20 == 0:
                print(f"Frame {i:04d}  {n}/{len(a.frames)}  {time.monotonic()-started:.1f}s", flush=True)


if __name__ == "__main__":
    main()

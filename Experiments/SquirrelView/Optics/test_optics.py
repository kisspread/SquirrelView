"""Repeatable synthetic optical checks; writes only to a disposable Saved subdirectory.

No game or source frames are used for calibration. Run with the same Python as
finish.py. Add --encode to exercise two-worker streaming and sample-accurate
audio trimming. Include --source for a non-default Squirrel View location.
"""
from __future__ import annotations

from pathlib import Path
import argparse
import tempfile
import time

import finish
import lens
import motion
import cv2
import numpy as np


def pattern(size):
    # A coordinate ramp and a checker patch projected onto a z=1 m plane.
    w, h = size
    x = np.arange(w, dtype=np.float32)[None] + .5
    y = np.arange(h, dtype=np.float32)[:, None] + .5
    a = np.empty((h, w, 4), dtype="<f2")
    a[..., 0] = x/w
    a[..., 1] = y/h
    a[..., 2] = .05 + .32*((x//20+y//20) % 2)
    a[..., 3] = 100.
    return a


def test_camera(directory, source):
    for size in [(1920, 1080), (2880, 1620)]:
        w, h = size
        path = directory / "f0600.rgba16f"
        pattern(size).tofile(path)
        a = finish.parse_args(["--input", str(directory), "--frames", "600", "--source", str(source),
                               "--motion", "0", "--dof", "0"])
        assert finish.check_inputs(a) == size
        proc = finish.Processor(a, size)
        cam = proc.p.CAM
        c, m = lens.read_plate(path, size, proc.grid, cam, np.eye(3), [1., 1., 1.])
        # Independent ray generation using the pinhole formula.
        slope = np.tan(np.radians(a.hfov*.5)) * 2.
        expected_x = .5 - cam[..., 0] / (cam[..., 2] * slope)
        expected_y = .5 + cam[..., 1] * lens.ASPECT / (cam[..., 2] * slope)
        assert np.all((expected_x >= 0.) & (expected_x <= 1.))
        assert np.all((expected_y >= 0.) & (expected_y <= 1.))
        assert np.max(abs(m + 1./cam[..., 2])) < 2e-6
        # With haze disabled the LUT should reproduce the ramp within the
        # precision of half floats plus subpixel quadrature.
        c, _ = lens.read_plate(path, size, proc.grid, cam, np.eye(3), [1., 1., 1.], haze=0.)
        delta = max(np.abs(c[..., 0] - expected_x).max(), np.abs(c[..., 1] - expected_y).max())
        assert delta < 0.0004, delta
        print(f"{w}x{h} projection/depth pass (max half-float UV error {delta:.6g})", flush=True)
    return proc


def test_blur(proc):
    # The analytic disk should agree with a 256-spp Cycles probe. Blender's
    # focus=0.10 m, f/10, point at 1 m gives 25.2 px radius at 1080p.
    pts = np.zeros((192, 192, 3), dtype=np.float32)
    pts[96, 96, :] = 1.
    depth = np.ones(pts.shape[:2], dtype=np.float32)
    c = lens.defocus(pts, depth, .10, 10., 1.)[..., 0]
    y, x = np.mgrid[:192, :192]
    radius = np.sqrt(2.*(c*((x-96)**2 + (y-96)**2)).sum()/c.sum())
    assert abs(radius - 25.2) < .25, radius
    assert abs(c.sum()-1.) < .003
    assert np.array_equal(pts, lens.defocus(pts, depth, 1., 10., 1.))
    assert lens.defocus(pts, depth, .10, 10., 0.) is pts
    flat = np.full_like(pts, .45)
    moving = np.full((*depth.shape, 2), .0, np.float32)
    moving[..., 0] = 60.
    diff = np.max(np.abs(motion._integrate(flat, moving)-flat))
    assert diff < 1e-5, diff
    assert np.max(np.abs(motion._integrate(pts, moving)[96, 50:144].sum(axis=0)-1)) < 1e-5
    print(f"Aperture and shutter pass, radius {radius:.3f}, unit DC error {diff:g}", flush=True)
    # Run real eye and arm motion on a synthetic nearby plate.
    import sys
    sys.path.insert(0, str(proc.a.source / "src"))
    shutter = motion.Exposure(proc.p.TR, proc.a.source)
    d = np.full((1080, 1920), .072, np.float32)
    flat = np.full((*d.shape, 3), .40, np.float32)
    rgb = shutter.apply(proc.p.CAM, flat, d, 140, 1.)
    assert np.all(np.isfinite(rgb)) and abs(rgb-.40).max() < 1e-4
    print("Arm and camera sweep pass", flush=True)


def test_appearance(proc):
    # Background sky receives a solar disc, geometry at 1 m masks it.
    size = proc.size
    w, h = size
    path = proc.a.input[0] / "f0600.rgba16f"
    p = np.zeros((h, w, 4), dtype="<f2")
    p[..., 3] = 65504.
    p.tofile(path)
    z = -lens.SUN
    x = np.cross([0., 0., 1.], z)
    x /= np.linalg.norm(x)
    r = np.column_stack((x, np.cross(z, x), z))
    cam = proc.p.CAM
    rgb, m = lens.read_plate(path, size, proc.grid, cam, r, [1., 1., 1.])
    assert rgb[..., 0].max() > 1199. and m.min() == 250.
    p[..., 3] = 100.
    p.tofile(path)
    rgb, m = lens.read_plate(path, size, proc.grid, cam, r, [1., 1., 1.])
    assert rgb[..., 0].max() < .02
    print("Solar occlusion and haze pass", flush=True)


def test_native_air(proc):
    from atmosphere import NativeAir

    w, h = (1920, 1080)
    grid = lens.uv_grid(w, h, 112.)
    sun = np.array([0., 0., -1.])
    up = np.array([0., 1., 0.])
    angles = np.radians([-2., 0., 2.])
    rotations = np.array([[[np.cos(a), 0., np.sin(a)], [0., 1., 0.],
                           [-np.sin(a), 0., np.cos(a)]] for a in angles])
    track = dict(R=rotations[None], eye=np.zeros((1, 3, 3)),
                 foc=np.full((1, 3), .066), fst=np.full((1, 3), 19.2))
    air = NativeAir((w, h), grid, 112., 1., .42, track)
    plate = np.zeros((h, w, 4), np.float32)
    y, x = np.ogrid[:h, :w]
    energy = []
    for count in (0, w//2, w):
        plate[..., 3] = 65504.
        plate[:, :count, 3] = 40.
        color = np.zeros((h, w, 3), np.float32)
        air.apply(0, plate, color, proc.p.CAM, sun, up, 0., 1., 200.)
        light = color[..., 0]/1200.
        energy.append(float(light.sum()))
        if count == 0:
            # The point-spread function includes horizontal shutter movement
            # and an aperture footprint without changing total light energy.
            sx = np.sqrt((light*(x+.5-w*.5)**2).sum()/energy[-1])
            sy = np.sqrt((light*(y+.5-h*.5)**2).sum()/energy[-1])
            assert sx > sy*1.5 and sy > 8., (sx, sy)
    expected = np.pi * (1120.*.00465)**2
    assert abs(energy[0]/expected - 1.) < .04, energy
    assert abs(energy[1]/energy[0] - .5) < .02 and energy[2] == 0., energy
    # Synthetic defocused boundary, with a sharply patterned foreground.
    # Depth jumps between 1 and 35 metres but only the atmosphere may blur.
    plate[:, :w//2, 3] = 100.
    plate[:, w//2:, 3] = 3500.
    plate[250:400, 900:1100, 3] = 6.6
    checker = ((x+y)%2) * .1
    color = np.repeat(checker[..., None], 3, axis=2).astype(np.float32)
    sharp = color.copy()
    air.apply(0, plate, color, proc.p.CAM, sun, up, 1., 0., 200.)
    assert np.array_equal(color[170:240, 940:1000], sharp[170:240, 940:1000])
    # Same parity samples suppress the test pattern when measuring the edge.
    row = color[540, 850:1070:2, 0]
    assert np.max(np.abs(np.diff(row))) < .015 and row[-1]-row[0] > .10
    print(f"Native optical coverage pass, disc energy {energy}, sigma {sx:.2f} x {sy:.2f}", flush=True)


def test_output(directory, source, encode):
    args = ["--source", str(source), "--input", str(directory)]
    plate = pattern((960, 540))
    for i in [598, 599, 600, 601]:
        plate[..., 3] = 6.6 + i%4
        plate.tofile(directory / f"f{i:04d}.rgba16f")
    finish.main(args + ["--frames", "0+600+899", "--dof", "1", "--motion", "1", "--output", str(directory)])
    rgb = cv2.imread(str(directory / "p0600.png"))
    assert rgb.shape == (1080, 1920, 3) and rgb.std() > 5.
    assert not cv2.imread(str(directory / "p0899.png")).any()
    print("Linear input, exposure, eyelids, grade and PNG pass", flush=True)
    if encode:
        finish.main(args + ["--frames", "598-601", "--workers", "2",
                            "--video", str(directory / "test.mp4"),
                            "--preset", "veryfast"])
        print("Two-worker streaming, 30 fps, AAC trim and container pass", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=finish.DEFAULT_SOURCE)
    parser.add_argument("--encode", action="store_true")
    args = parser.parse_args()
    finish.DEFAULT_OUT.mkdir(exist_ok=True, parents=True)
    t = time.monotonic()
    with tempfile.TemporaryDirectory(dir=finish.DEFAULT_OUT, prefix="eye-") as tmp:
        engine = test_camera(Path(tmp), args.source)
        test_blur(engine)
        test_appearance(engine)
        test_native_air(engine)
        test_output(Path(tmp), args.source, args.encode)
    print(f"OK in {time.monotonic()-t:.2f}s")

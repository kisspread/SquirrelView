"""Validate the runtime binding layout, live pose references and an optional UE log.

Uses Python + NumPy. All calculations are off-engine and the JSON output
separates reconstructed values from optional measurements in the supplied log.
"""
import argparse
import json
import re
import sys
from pathlib import Path

import numpy as np

sys.dont_write_bytecode = True
from verify_animal import HERE, MAGIC, N, parse


def pose_bounds(arm, width, step):
    boxes = []
    for bone in range(18):
        valid = np.any((arm.bones == bone) & (arm.weights > 0), axis=1)
        if not valid.any():
            continue
        p = arm.v[valid]
        corners = np.where(np.arange(8)[:, None] & np.array([1, 2, 4]), p.min(0), p.max(0)).astype(float)
        m = arm.transforms[:, bone].astype(float)
        moved = corners[None] @ m[:, :, :3].transpose(0, 2, 1) + m[:, None, :, 3]
        boxes.append([moved.min((0, 1)), moved.max((0, 1))])
    pad = .02 + np.linalg.norm(arm.offsets, axis=-1).max() + arm.radii.max()*width*np.sqrt(step)
    return np.min(boxes, axis=0)[0]-pad, np.max(boxes, axis=0)[1]+pad


def local_acorn(objects, optics, sample):
    name = ('camera_open.csv', 'camera.csv', 'camera_close.csv')[sample % 3]
    camera = np.loadtxt(optics/name, delimiter=',', skiprows=1)
    assert camera.shape == (N//3, 15)
    assert np.array_equal(camera[:, 0], np.arange(N//3)) and np.isfinite(camera).all()
    eye = camera[sample//3, 1:4]
    nut = objects['acorn_n']['keys'][sample, :3]
    # Inverse rotation by the authored body orientation. Ignore camera gaze.
    q = objects['body']['keys'][sample, 3:].astype(float)
    v = nut-eye
    return v+2*np.cross(q[:3], np.cross(q[:3], v)-q[3]*v)


def verify(args):
    arms, curves, objects, _, _ = parse(args.file)
    names = list(objects)
    assert names[:4] == ['acorn_n', 'acorn_c', 'acorn_s', 'body']
    assert all(name.startswith('hawk_') for name in names[4:9])
    assert names[9:] == [f'fall_{i:02d}' for i in range(74)]
    for part in names[1:3]:
        assert np.array_equal(objects[part]['keys'], objects['acorn_n']['keys'])
    assert 1 <= args.step <= 64 and .1 <= args.width <= 5
    assert len(arms[0].v) == len(arms[1].v) <= 31784
    count = sum(len(a.ti[::args.step]) for a in arms)
    loose = sum(len(o['p'][::args.step])*o['p'].shape[1] for o in curves.values())
    total = sum(len(a.v) for a in arms) + 8*count + 2*loose
    height = 3*((total+1023)//1024)
    # The local vertex factory stores UV components as half floats.
    vertex = np.arange(total)
    u = (vertex & 1023).astype('f2').astype(int)
    v = (vertex >> 10).astype('f2').astype(int)
    assert np.array_equal(v*1024+u, vertex) and 3*v[-1]+2 < height
    spans = []
    for a in arms:
        lo, hi = pose_bounds(a, args.width, args.step)
        for i in [144, 315, 396, 561, 600, 786, 838]:
            k = i*3+1
            _, fur = a.pose(k)
            local = fur[::args.step] - a.origin[k]
            assert np.all(local >= lo) and np.all(local <= hi)
        spans.append((hi-lo).round(4).tolist())
    grip = local_acorn(objects, args.optics, 561*3+1)
    held = local_acorn(objects, args.optics, 600*3+1)
    assert np.allclose(grip, [12.4, 0., -6.7], atol=.12)
    assert np.allclose(held, [6., 0., -2.55], atol=.12)
    result = dict(format=MAGIC.decode(), bytes=args.file.stat().st_size, step=args.step, width=args.width,
                  forelimb_strands=count, vertices=total, atlas=[1024, height], bounds_cm=spans,
                  grip_cm=grip.round(4).tolist(), held_cm=held.round(4).tolist())
    if args.log:
        log = args.log.read_text(encoding='utf-8', errors='replace')
        assert f'SQUIRREL_GPU_READY vertices={total} atlas=1024x{height} poseBytes=2016' in log
        assert f'Fur stride {args.step}, width {args.width:.2f}' in log
        assert 'SQUIRREL_GPU_FAILED' not in log and 'SQUIRREL_GPU_FALLBACK' not in log
        bounds = re.findall(r'SQUIRREL_GPU_BOUNDS arm=\d size_cm=X=([\d.]+) Y=([\d.]+) Z=([\d.]+)', log)
        assert len(bounds) >= 2 and np.allclose(np.array(bounds[:2], float), spans, atol=.002)
        result['runtime_log'] = args.log.name
    return result


if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('--file', type=Path, default=HERE/'Animal.bin')
    p.add_argument('--optics', type=Path, default=HERE.parent/'Optics')
    p.add_argument('--step', type=int, default=3)
    p.add_argument('--width', type=float, default=.96)
    p.add_argument('--log', type=Path)
    print(json.dumps(verify(p.parse_args()), indent=2))

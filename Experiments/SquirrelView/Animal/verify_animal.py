"""Independent read-back and sampled numeric comparison to the original paw rig.

Run with the source checkout's NumPy Python. No Unreal or Blender process required.
"""
from pathlib import Path
import argparse
import json
import sys
import numpy as np

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
CM = np.array([100., -100., 100.])
H = np.sign(CM)
N = 2700
MAGIC = b'SVPAW005'


class Stream:
    def __init__(self, path):
        self.data = path.read_bytes()
        self.offset = 0

    def raw(self, size):
        start = self.offset
        self.offset += size
        return self.data[start:self.offset]

    def block(self, *shape, dtype='<f4'):
        length = int(np.prod(shape))
        block = np.frombuffer(self.data, dtype, length, self.offset).reshape(shape)
        self.offset += block.nbytes
        if block.dtype.kind == 'f':
            assert np.isfinite(block).all()
        return block

    def ints(self, size):
        return self.block(size, dtype='<i4')

    def colors(self, *shape):
        return self.block(*shape, 4, dtype='u1')


def normalize(a, epsilon):
    return a / (np.linalg.norm(a, axis=-1, keepdims=True)+epsilon)


class Arm:
    def __init__(self, data):
        nv, ni, nh = data.ints(3)
        self.v = data.block(nv, 3)
        self.colors = data.colors(nv)
        self.bones = data.block(nv, 5, dtype='u1')
        self.weights = data.block(nv, 5)
        self.faces = data.ints(ni).reshape(-1, 3)
        self.ti = data.ints(nh)
        self.ba = data.block(nh, 3)
        self.offsets = data.block(nh, 3, 3)
        self.radii = data.block(nh)
        self.fur = data.colors(nh, 4)
        self.origin = data.block(N, 3)
        self.transforms = data.block(N, 18, 3, 4)
        assert self.ti.min() >= 0 and self.ti.max() < len(self.faces)
        assert self.faces.min() >= 0 and self.faces.max() < nv
        assert self.bones.max() < 18 and np.allclose(self.weights.sum(1), 1)
        assert np.allclose(self.ba.sum(1), 1)
        assert (self.radii > 0).all() and nh == 98000

    def pose(self, sample):
        # As in the UE code, use doubles for the root basis, float32 local tips.
        v = np.zeros_like(self.v, dtype=float)
        for j in range(5):
            m = self.transforms[sample, self.bones[:, j]].astype(float)
            v += self.weights[:, j:j+1] * (np.einsum('nrc,nc->nr', m[:, :, :3], self.v.astype(float))+m[:, :, 3])
        v += self.origin[sample]*(self.weights.astype(float).sum(1, keepdims=True)-1)
        a, b, c = v[self.faces[self.ti]].transpose(1, 0, 2)
        x = normalize(b-a, 1e-10)
        z = normalize(np.cross(c-a, b-a), 1e-8)
        y = np.cross(z, x)
        root = a*self.ba[:, 0:1] + b*self.ba[:, 1:2] + c*self.ba[:, 2:3]
        root += self.origin[sample]*(self.ba.astype(float).sum(1, keepdims=True)-1)
        hair = root[:, None]+np.matmul(self.offsets.astype(float), np.stack([x, y, z], 1))
        tips = np.concatenate([root[:, None], hair], 1)
        assert np.max(np.abs(tips)) < 25, f'Unexpected wrist-relative strand size at sample {sample}'
        return v.astype('f4').astype(float)+self.origin[sample], tips.astype('f4').astype(float)+self.origin[sample]


def parse(path):
    data = Stream(path)
    if data.data.startswith(b'version https://git-lfs'):
        raise ValueError(f'{path} is a Git LFS pointer. Fetch Animal.bin before running this check.')
    if data.raw(len(MAGIC)) != MAGIC:
        raise ValueError(f'{path} requires a reader matching the runtime schema. Expected {MAGIC!r}.')
    assert tuple(data.ints(2)) == (N, 83)
    arms = [Arm(data), Arm(data)]
    curves = {}
    for name in ['tail', 'bodyfur']:
        n, k = data.ints(2)
        curves[name] = dict(p=data.block(n, k, 3), radius=data.block(n, k),
                            rgba=data.colors(n, k), keys=data.block(N, 7))
    objects = {}
    for _ in range(83):
        name = data.raw(32).split(b'\0')[0].decode()
        kind, nv, ni = data.ints(3)
        obj = dict(kind=int(kind), v=data.block(nv, 3), n=data.block(nv, 3),
                   uv=data.block(nv, 2), rgb=data.colors(nv), f=data.ints(ni).reshape(-1, 3),
                   keys=data.block(N, 7))
        assert obj['f'].min() >= 0 and obj['f'].max() < nv
        objects[name] = obj
    for obj in [*objects.values(), *curves.values()]:
        assert np.allclose(np.linalg.norm(obj['keys'][:, 3:], axis=1), 1, atol=1e-5)
    mouth, bib = data.block(7), data.block(900, 7)
    assert data.raw(len(MAGIC)) == MAGIC and data.offset == len(data.data)
    assert abs(mouth[-1]-.085)<1e-6 and abs(bib[:, -1].max()-.036)<1e-6
    return arms, curves, objects, mouth, bib


def verify(path, source, all_frames=False):
    sys.path.insert(0, str(source/'src'))
    from pawpose import Paw
    arms, curves, objects, mouth, bib = parse(path)
    tr = dict(np.load(source/'build/track.npz'))
    frames = list(range(900)) if all_frames else [0, 20, 75, 112, 140, 210, 289, 315, 366, 393,
                                                   463, 525, 555, 565, 568, 580, 597, 600, 636,
                                                   641, 686, 713, 754, 809, 823, 848, 880, 899]
    results = {'format': MAGIC.decode()}
    for side, label in enumerate(['L', 'R']):
        arm = arms[side]
        p = Paw(source/'build/geo/paw.npz', 1-2*side)
        assert np.array_equal(arm.faces[arm.ti], p.F[p.ti])
        assert np.allclose(arm.ba, p.ba)
        def pose(k):
            return tuple(tr[a+label][k//3, k%3] for a in ['w', 'R', 'e', 'f', 's', 'h'])

        # Check every shutter sample's skeleton, including the arm's axial stretch.
        worst = 0.
        for k in range(N):
            A, t = p.bones(*pose(k))
            assert np.allclose(arm.transforms[k, :, :, :3], H[:, None]*A*H[None, :], atol=2e-6)
            error = np.abs(arm.transforms[k, :, :, 3].astype(float)+arm.origin[k]-t*CM).max()
            worst = max(worst, error)
        assert worst < 1e-4
        summary = dict(keys=N, arm_vertices=len(p.V), claw_vertices=len(p.CV), hair=len(p.ti),
                       skin_and_claw_triangles=len(arm.faces),
                       frames=len(frames), max_bone_error_microns=float(worst*1e4))
        dist = np.zeros(4)
        for i in frames:
            if all_frames and i%100 == 0:
                print(f'{label} {i}/{len(frames)}', file=sys.stderr, flush=True)
            k = 3*i+1
            v, hair = arm.pose(k)
            skin, claw, ref = p.pose(*pose(k))
            d = np.linalg.norm(v-np.vstack([skin, claw])*CM, axis=-1)
            h = np.linalg.norm(hair-ref*CM, axis=-1)
            dist = np.maximum(dist, [d[:len(skin)].max(), d[len(skin):].max(), h[:, 0].max(), h.max()])
        summary.update(dict(zip(['max_skin_um', 'max_claw_um', 'max_root_um', 'max_hair_um'], (dist*1e4).tolist())))
        results[label] = summary
        print(label, summary, file=sys.stderr, flush=True)
        assert dist[:3].max() < .0004 and dist[3] < .005
    results.update(rigid_objects=len(objects), rigid_triangles=sum(len(q['f']) for q in objects.values()),
                   tail_curves=len(curves['tail']['p']), shadow_curves=len(curves['bodyfur']['p']),
                   mouth_lumens=float(mouth[-1]), bib_range=np.flatnonzero(bib[:, -1] > 0)[[0, -1]].tolist(),
                   acorn_at_600_cm=objects['acorn_n']['keys'][1801, :3].tolist(), bytes=path.stat().st_size)
    return results


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('checkout', type=Path)
    parser.add_argument('--file', type=Path, default=HERE/'Animal.bin')
    parser.add_argument('--all-frames', action='store_true')
    args = parser.parse_args()
    print(json.dumps(verify(args.file, args.checkout, args.all_frames), indent=2))

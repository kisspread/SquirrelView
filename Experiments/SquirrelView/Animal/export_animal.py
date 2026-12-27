"""Export the original squirrel performance for FSquirrelAnimal.

Run using Blender in background with -- <squirrel-view checkout> [output.bin].
No Blender settings, actions or files in the checkout are changed. See README.md.
"""
from pathlib import Path
import struct
import sys
import numpy as np

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
args = sys.argv[sys.argv.index('--')+1:]
source = Path(args[0]).resolve()
output = Path(args[1]).resolve() if len(args) > 1 else HERE/'Animal.bin'
sys.path[:0] = [str(HERE), str(HERE.parent/'Forest'), str(source/'src')]

import scene as scene
import extras
from pawpose import Paw
import animal_colors as color
from forest_colors import vertex_rgba

H = np.array([1., -1., 1.])  # Original right-handed metres -> Unreal left-handed centimetres.
CM = 100*H
N = len(scene.F3)
assert N == 2700
MAGIC = b'SVPAW005'


def put(out, *arrays):
    for a in arrays:
        a = np.asarray(a)
        if a.dtype.kind == 'f':
            assert np.isfinite(a).all()
            a = a.astype('<f4', copy=False)
        elif a.dtype != np.uint8:
            a = a.astype('<i4', copy=False)
        out.write(a.tobytes(order='C'))


def attr(data, field='value', components=1):
    dst = np.empty(len(data)*components, np.float32 if field != 'vertices' else np.int32)
    data.foreach_get(field, dst)
    return dst.reshape(-1, components) if components > 1 else dst


# Scene.drive normally writes f-curves. Retain the unrounded per-shutter samples.
tracks = {}


def capture(obj, samples, loc, quat, scale=None):
    assert np.array_equal(samples, scene.F3) and scale is None
    tracks[obj.name] = pack_rigid(loc, quat)


def pack_rigid(loc, q):
    # Quaternion transforms under the axis reflection as an axial vector.
    q = np.asarray(q, float)
    return np.column_stack([np.asarray(loc)*CM, q[:, 1:]*(-H), q[:, 0]])


def limb(out, side):
    p = Paw(scene.GEO+'paw.npz', side)
    label = 'L' if side > 0 else 'R'
    positions = np.vstack([p.V, p.CV]) * CM
    # Marching cubes produced coincident points and a few slivers smaller than
    # 0.01 square micrometres. Omit only unbound faces, without welding the skin
    # or changing its per-vertex weights, and remap all of the original hair IDs.
    a, b, c = positions[p.F].transpose(1, 0, 2)
    keep = np.linalg.norm(np.cross(b-a, c-a), axis=-1) >= 2e-10
    keep[p.ti] = True
    roots = (np.cumsum(keep)-1)[p.ti]
    triangles = np.vstack([p.F[keep], p.CF[:, [0, 1, 2]]+len(p.V), p.CF[:, [0, 2, 3]]+len(p.V)])
    assert np.array_equal(triangles[roots], p.F[p.ti])
    vertex_colors = np.vstack([color.skin(p.V), color.claw(p.CC)])
    # Store all nonzero weights. A fifth influence occurs at the palm.
    bone = np.argsort(-p.W, axis=1)[:, :5]
    w = np.take_along_axis(p.W, bone, axis=1)
    assert np.allclose(w.sum(1), 1)
    bone = np.vstack([bone, np.tile(p.CB[:, None], (1, 5))]).astype('u1')
    w = np.vstack([w, np.tile([1., 0, 0, 0, 0], (len(p.CV), 1))])
    coat, radius = color.coat(p)
    # The UE face frame uses E = B-A and N = (C-A) cross (B-A). Its
    # bitangent N cross E has the opposite sign to the original after reflection.
    offsets = p.loc[:, 1:] * np.array([100., -100., 100.])
    assert np.max(np.abs(p.loc[:, 0])) < 1e-8
    put(out, [len(positions), triangles.size, len(p.ti)], positions, vertex_colors,
        bone, w, triangles, roots, p.ba, offsets, radius*100., coat)
    affine = np.zeros((N, 18, 3, 4))
    wrist = []
    for k in range(N):
        pose = scene.pose(label, k//3, k%3)
        A, t = p.bones(*pose)
        wrist.append(pose[0])
        affine[k, :, :, :3] = H[:, None] * A * H[None, :]
        affine[k, :, :, 3] = (t-pose[0])*CM
    put(out, np.asarray(wrist)*CM, affine)
    print(label, len(positions), 'skin and claw vertices,', len(p.ti), 'rooted curves', flush=True)


def mesh_arrays(obj):
    me = obj.data
    me.calc_loop_triangles()
    v = attr(me.vertices, 'co', 3)
    f = attr(me.loop_triangles, 'vertices', 3)
    n = attr(me.vertices, 'normal', 3)
    uv = np.zeros((len(v), 2), np.float32)
    if me.uv_layers:
        i = np.empty(len(me.loops), np.int32)
        me.loops.foreach_get('vertex_index', i)
        uv[i] = attr(me.uv_layers.active.uv, 'vector', 2)
    c = attr(me.attributes['c'].data) if 'c' in me.attributes else np.zeros(len(v))
    return v, f, n, uv, c


def rigid(out, name, kind, v, f, n, uv, rgba, track):
    # All meshes are generated in right-handed coordinates. Mirroring Y
    # accounts for the clockwise winding convention in ProceduralMeshComponent.
    assert len(name.encode('ascii')) < 32 and track.shape == (N, 7)
    assert len(f) and f.min() >= 0 and f.max() < len(v)
    out.write(struct.pack('<32s', name.encode('ascii')))
    put(out, [kind, len(v), f.size], v*CM, n*H, uv*[1., -1.]+[0., 1.], rgba, f, track)


def rigid_objects(out, objects):
    for obj in objects:
        v, f, n, uv, c = mesh_arrays(obj)
        if obj.name == 'body':
            kind, rgb = 0, color.rgba(np.tile([.03, .015, .008], (len(v), 1)), .6)
        elif obj.name.startswith('hawk_'):
            kind = 1
            rgb = color.hawk(v, uv, c, attr(obj.data.attributes['k'].data))
        else:
            kind = 2 if obj.name == 'acorn_n' else 3
            rgb = vertex_rgba('Nut' if kind == 2 else 'Cup', v, uv, c)
            if kind == 2:
                # The source nut shell is inside-out. Keep lighting on its exterior.
                f, n = f[:, ::-1], -n
        rigid(out, obj.name, kind, v, f, n, uv, rgb, tracks[obj.name])
        print(obj.name, len(v), 'vertices,', len(f), 'triangles', flush=True)


def flying_leaves(out, leaves):
    v, f, n, uv, c = mesh_arrays(leaves.o)
    # Evaluate the author's actual function on a unit basis per leaf so we
    # capture all independent transforms instead of storing gigabytes of vertices.
    source_v, owner = leaves.V, leaves.own
    leaves.V = np.tile(np.vstack([np.zeros(3), np.eye(3)]), (leaves.n, 1))
    leaves.own = np.repeat(np.arange(leaves.n), 4)
    try:
        basis = np.asarray([leaves.at(t) for t in scene.TAU.ravel()]).reshape(N, leaves.n, 4, 3)
    finally:
        leaves.V, leaves.own = source_v, owner
    for j in range(leaves.n):
        a = basis[:, j]
        q = scene.quats((a[:, 1:]-a[:, :1]).transpose(0, 2, 1))
        loc = a[:, 0]
        ix = np.flatnonzero(owner == j)
        assert ix[-1]-ix[0]+1 == len(ix)
        tri = f[owner[f[:, 0]] == j]-ix[0]
        rgb = vertex_rgba('Leaf', v[ix], uv[ix], c[ix])
        rigid(out, f'fall_{j:02}', 4, v[ix], tri, n[ix], uv[ix], rgb, pack_rigid(loc, q))
    print(leaves.n, 'loose leaves,', len(v), 'vertices,', len(f), 'triangles', flush=True)


def free_hair(out, obj, shadow):
    cu = obj.data
    centers = attr(cu.attributes['position'].data, 'vector', 3)
    radii = attr(cu.attributes['radius'].data)
    hue = attr(cu.attributes['hue'].data)
    k = len(centers)//len(hue)
    if shadow:
        rgba = color.rgba(np.tile([.03, .015, .008], (len(centers), 1)), .6)
    else:
        rgba = color.tail(hue, k)
    put(out, [len(hue), k], centers*CM, radii*100., rgba, tracks[obj.name])
    print(obj.name, len(hue), 'curves of', k, 'points', flush=True)


def fill_lights(out):
    mouth = extras.hollow_light()
    bib = extras.belly()

    def light(o):
        mat = np.asarray(o.matrix_world)
        return [*(mat[:3, 3]*CM), *(-mat[:3, 2]*H), o.data.energy]

    put(out, np.asarray(light(mouth), dtype=float))
    samples = []
    for i in range(scene.NF):
        bib.at(i)
        samples.append(light(bib.o))
    put(out, np.asarray(samples))


def export():
    print('Exporting', output, flush=True)
    scene.drive = extras.drive = capture
    acorn = scene.acorn_at(scene.acorn_rest())
    scene.drive_acorn(acorn)
    tail = extras.tail()
    body, shadow_hair = extras.body()
    objects = [*acorn, body, *extras.hawk()]
    leaves = scene.Leaves()
    assert len(objects) == 9 and leaves.n == 74
    with output.with_suffix('.part').open('wb') as out:
        out.write(MAGIC)
        put(out, [N, len(objects)+leaves.n])
        for side in (1, -1):
            limb(out, side)
        free_hair(out, tail, False)
        free_hair(out, shadow_hair, True)
        rigid_objects(out, objects)
        flying_leaves(out, leaves)
        fill_lights(out)
        out.write(MAGIC)
    output.with_suffix('.part').replace(output)
    print(output.stat().st_size, 'bytes', flush=True)


if __name__ == '__main__':
    export()

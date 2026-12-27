"""Read back UE tracks against Blender's own f-curve evaluation and Leaves.at().

Run in a fresh Blender background process with -- <squirrel-view checkout>.
"""
from pathlib import Path
import sys
import json
import bpy
import numpy as np
from mathutils import Quaternion

sys.dont_write_bytecode = True
if not bpy.app.background:
    raise RuntimeError('Run in a clean --background --factory-startup process')
HERE = Path(__file__).resolve().parent
SOURCE = Path(sys.argv[sys.argv.index('--')+1]).resolve()
sys.path[:0] = [str(HERE), str(SOURCE/'src')]

import scene
import extras
from verify_animal import parse, CM, H


def rotation(key):
    return np.array(Quaternion((key[6], *key[3:6])).to_matrix())


def verify():
    _, curves, objects, _, _ = parse(HERE/'Animal.bin')
    acorn = scene.acorn_at(scene.acorn_rest())
    scene.drive_acorn(acorn)
    actors = acorn + [extras.tail(), *extras.body(), *extras.hawk()]
    leaves = scene.Leaves()
    tracks = curves | objects
    for obj in actors:
        packed = tracks[obj.name]
        if obj.type == 'MESH':
            v = np.empty(len(obj.data.vertices)*3, np.float32)
            obj.data.vertices.foreach_get('co', v)
            expected = packed['v']
        else:
            positions = obj.data.attributes['position'].data
            v = np.empty(len(positions)*3, np.float32)
            positions.foreach_get('vector', v)
            expected = packed['p'].reshape(-1, 3)
        assert np.allclose(expected, v.reshape(-1, 3)*CM, atol=1e-6), obj.name

    leaf_indices = np.stack([np.flatnonzero(leaves.own == j) for j in range(leaves.n)])
    leaf_v = np.stack([objects[f'fall_{j:02}']['v'] for j in range(leaves.n)])
    leaf_keys = np.stack([objects[f'fall_{j:02}']['keys'] for j in range(leaves.n)])
    position_um = {o.name: 0. for o in actors}
    leaf_um, rotation_error = 0., 0.
    for k, t in enumerate(scene.F3):
        frame = int(np.floor(t))
        bpy.context.scene.frame_set(frame, subframe=float(t-frame))
        for obj in actors:
            pose = tracks[obj.name]['keys'][k]
            ref = np.asarray(obj.matrix_world)
            rot = rotation(pose)
            error = np.max(np.abs(ref[:3, 3]*CM-pose[:3]))
            position_um[obj.name] = max(position_um[obj.name], float(error)*1e4)
            rotation_error = max(rotation_error, float(np.max(np.abs(rot-ref[:3, :3]*H[:, None]*H[None, :]))))
        if k%3 == 1:
            ref = leaves.at(scene.TAU[k//3, 1])[leaf_indices]*CM
            sample = leaf_keys[:, k]
            rot = np.stack([rotation(q) for q in sample])
            reconstructed = leaf_v@rot.transpose(0, 2, 1) + sample[:, None, :3]
            active = sample[:, 2] > -1000.
            if active.any():
                error = np.max(np.abs(ref[active]-reconstructed[active]))
                leaf_um = max(leaf_um, float(error)*1e4)
    print(json.dumps(dict(shutter_samples=len(scene.F3), origin_max_component_um=position_um,
                          max_rotation_component=rotation_error, visible_leaf_max_component_um=leaf_um), indent=2))
    assert max(position_um.values()) < 10
    assert rotation_error < 1e-4 and leaf_um < 10


if __name__ == '__main__':
    verify()

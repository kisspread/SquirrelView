"""Optional independent reference for validate_forest.py.

Evaluate the original scene at frame 100 in a clean background Blender. The
depsgraph exposes actual Geometry Nodes output, not the points read by the exporter.
"""
import argparse
from collections import defaultdict
from pathlib import Path
import sys

import bpy
import numpy as np


def opposing_normals(me):
    xyz = np.empty((len(me.vertices),3), np.float32)
    normals = np.empty_like(xyz)
    faces = np.empty((len(me.loop_triangles),3),np.int32)
    me.vertices.foreach_get('co',xyz.ravel())
    me.vertices.foreach_get('normal',normals.ravel())
    me.loop_triangles.foreach_get('vertices',faces.ravel())
    xyz *= 100
    normals /= np.maximum(1e-12,np.linalg.norm(normals,axis=1,keepdims=True))
    count = 0
    for j in range(0,len(faces),125_000):
        t = faces[j:j+125_000]
        a,b,c = xyz[t].transpose(1,0,2)
        area = np.cross(b-a,c-a)
        count += int((np.einsum('ij,ij->i',area,normals[t].mean(1))<0).sum())
    return count


def evaluate(source,out):
    sys.dont_write_bytecode = True
    sys.path.insert(0,str(source/'src'))
    import scene
    film = scene.Film()
    film.set(100)
    bpy.context.view_layer.update()
    data = defaultdict(list)
    checks = {}
    gn = 0
    for ref in bpy.context.evaluated_depsgraph_get().object_instances:
        ob = ref.object
        if ob.type != 'MESH' or not ob.data.polygons: continue
        if not ref.is_instance and ob.name.startswith(('acorn_', 'airleaves','body','hawk_','claw','paw','fur_','tail')):
            continue
        name = ob.data.name.split('.')[0]
        if ref.is_instance: gn += 1
        data[name].append(np.array(ref.matrix_world))
        if name not in checks:
            checks[name] = (len(ob.data.loop_triangles),opposing_normals(ob.data))
    out.parent.mkdir(parents=True,exist_ok=True)
    np.savez(out, **data, **{'check_'+name:val for name,val in checks.items()}, gn_count=gn)
    print('Reference:',len(data),'prototypes',sum(len(v) for v in data.values()),'instances',gn,'GN',flush=True)


if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('--source', type=Path,default=Path('../squirrel-view-opus-5-6'))
    p.add_argument('--out',type=Path,default=Path(__file__).resolve().parents[3]/
                   'Saved/Experiments/SquirrelView/Forest/reference_forest.npz')
    args = p.parse_args(sys.argv[sys.argv.index('--')+1:] if '--' in sys.argv else [])
    evaluate(args.source,args.out)

"""Export the existing Squirrel View set via Blender, preserving authored instances.

blender -b --factory-startup --python-exit-code 1 -P export_forest.py -- --source ../squirrel-view-opus-5-6

Writes only the intermediate Saved/Experiments/SquirrelView/Forest. The source
repository must already contain its generated build/{tex,geo,track.npz} files.
"""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
import sys

import bpy
from mathutils import Euler, Matrix
import numpy as np

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
DEFAULT_OUT = HERE.parents[2] / 'Saved/Experiments/SquirrelView/Forest'
sys.path.insert(0, str(HERE))
from forest_colors import vertex_rgba

VERTEX = np.dtype([('pos', '<3f4'), ('n', '<3f4'), ('uv', '<2f4'), ('rgba', '<4u1')])
assert VERTEX.itemsize == 36
XYZ = np.array([1, -1, 1], np.float32)
FRAMES = 900
IGNORE = ('acorn_', 'airleaves', 'body', 'hawk_', 'claw', 'paw', 'fur_', 'tail')
FOLIAGE = {'Leaf', 'Moss', 'Fern', 'Sorrel', 'Grass', 'Strand', 'Mygill', 'Agill'}


def read(attr, name, n, dtype=np.float32):
    result = np.empty((len(attr),n), dtype=dtype)
    attr.foreach_get(name, result.reshape(-1))
    return result


def cm_transform(matrix):
    p,q,s = matrix.decompose()
    return (100*p.x, -100*p.y, 100*p.z, -q.x, q.y, -q.z, q.w, s.x,s.y,s.z)


def track(obj):
    """Read the author's linear animation channels without evaluating 900 full scenes."""
    ad = obj.animation_data
    bag = S.anim_utils.action_ensure_channelbag_for_slot(ad.action, ad.action_slot)
    p = np.tile(np.array(obj.location), (FRAMES,1))
    q = np.tile(np.array(obj.rotation_quaternion), (FRAMES,1))
    scale = np.tile(np.array(obj.scale), (FRAMES,1))
    for fc in bag.fcurves:
        a = read(fc.keyframe_points, 'co', 2)
        values = np.interp(np.arange(FRAMES), a[:,0], a[:,1])
        {'rotation_quaternion':q, 'location':p, 'scale':scale}[fc.data_path][:,fc.array_index] = values
    q /= np.linalg.norm(q, axis=1, keepdims=True)
    return np.column_stack([p*XYZ*100, -q[:,1:]*XYZ, q[:,0], scale]).astype('<f4')


def scatter_meshes(obj):
    """Read the unreduced GN points and the collection wired to Instance on Points."""
    mod = obj.modifiers[0]
    socket = mod.node_group.interface.items_tree['Set'].identifier
    group = getattr(mod.properties.inputs, socket).value if hasattr(mod, 'properties') else mod[socket]
    members = list(sorted(group.objects, key=lambda o:o.name))
    points = obj.data
    coords = read(points.vertices, 'co', 3)
    eul = read(points.attributes['rot'].data, 'vector', 3)
    scales = read(points.attributes['scl'].data, 'vector', 3)
    ix = read(points.attributes['idx'].data, 'value', 1, np.int32).ravel()
    assert len(ix) and ix.min() >= 0 and ix.max() < len(members)
    tr = np.empty((len(ix),10), '<f4')
    tr[:, :3] = coords*XYZ*100
    # Euler XYZ, with reflection of Y in the target coordinate system.
    q = np.array([tuple(Euler(row).to_quaternion()) for row in eul], np.float32)
    tr[:,3:6], tr[:,6], tr[:,7:] = -q[:,1:]*XYZ, q[:,0], scales
    for i, sub in enumerate(members):
        sel = ix == i
        if obj.name == 'specks' and sel[752]:
            # The single grain brushed aside when picking up the acorn.
            one = tr[752:753]
            frames = np.tile(one,(FRAMES,1,1))
            frames[555:566,0,2] -= 900
            yield sub.data, one, frames, 'Brushed'
            sel[752] = False
        if sel.any():
            yield sub.data, tr[sel], None, ''


def group_scene(film):
    # Use the close branch profiles throughout, avoiding LOD switches in mirror rays.
    film.set(100)
    bpy.context.view_layer.update()
    groups = {}
    def add(me, transforms, anim=None, suffix='', rigid=False, source=''):
        base = me.name.split('.')[0]
        name = base + ('_'+suffix if suffix else '')
        if name not in groups:
            groups[name] = dict(me=me, static=[], anim=[], rigid=rigid, sources=Counter(), base=base)
        data = groups[name]
        assert len(data['me'].vertices) == len(me.vertices)
        assert len(data['me'].polygons) == len(me.polygons)
        assert data['me'].materials[0] == me.materials[0]
        assert data['rigid'] == rigid
        data['static'].append(transforms)
        data['sources'][source] += len(transforms)
        if anim is not None: data['anim'].append(anim)
    tracks = {}
    for ob in sorted(film.sc.objects, key=lambda ob:ob.name):
        if ob.type != 'MESH' or ob.name.startswith(IGNORE): continue
        if ob.animation_data:
            tracks[ob.name] = frames = track(ob)
        else:
            frames = None
        if ob.modifiers:
            assert ob.modifiers[0].type == 'NODES' and len(ob.modifiers)==1
            rigid = frames is not None
            if rigid:
                assert ob.name == 'moss_land'
                assert np.allclose(frames[0], [0,0,0,0,0,0,1,1,1,1],atol=.0002)
            else:
                assert np.allclose(np.array(ob.matrix_world),np.eye(4))
            for me, tr, anim, tag in scatter_meshes(ob):
                if rigid:
                    add(me,tr,frames[:,None], 'Bend',True,ob.name)
                else:
                    add(me,tr,anim,tag,False,ob.name)
        elif frames is not None:
            add(ob.data,frames[:1],frames[:,None],'Move',False,ob.name)
        else:
            add(ob.data,np.asarray([cm_transform(ob.matrix_world)],'<f4'),source=ob.name)
    # Sample all animation types at both endpoints, during the run and on touchdown.
    peak = 0.
    for frame in (0, 83, 149, 360, 368, 372, 389, 687, 899):
        film.sc.frame_set(frame)
        for name, values in tracks.items():
            a = np.array(cm_transform(bpy.data.objects[name].matrix_world))
            if a[3:7] @ values[frame,3:7] < 0: a[3:7] *= -1
            err = float(np.max(np.abs(a-values[frame])))
            peak = max(peak, err)
            if err > .001: raise ValueError((name, frame, err))
    print(f'Validated {len(tracks)} Blender rigid tracks, peak error {peak:g} cm',flush=True)
    return groups


def geometry(me, material):
    """Triangles, point normals and repaired UV seams from the actual Blender mesh."""
    xyz = read(me.vertices,'co',3)
    normals = read(me.vertices,'normal',3)
    c = read(me.attributes['c'].data,'value',1).ravel()
    loop_vid = read(me.loops,'vertex_index',1,np.int32).ravel()
    luv = read(me.uv_layers.active.uv,'vector',2)
    uv = np.zeros((len(xyz),2),np.float32)
    uv[loop_vid] = luv
    # Duplicate the few seam vertices whose UVs differ on alternate corners.
    seam = np.flatnonzero((uv[loop_vid]!=luv).any(axis=1))
    if len(seam):
        key = np.column_stack([loop_vid[seam],luv[seam].view(np.int32)])
        unique, first, remap = np.unique(key,axis=0,return_index=True,return_inverse=True)
        loop_vid[seam] = len(xyz)+remap
        dup = unique[:,0]
        xyz, normals, c, uv = (np.concatenate([attr,attr[dup]]) for attr in (xyz,normals,c,uv))
        uv[-len(dup):] = luv[seam[first]]
    tris = loop_vid[read(me.loop_triangles,'loops',3,np.int32)]
    # These lathed profiles were wound inward. Mirror Y for UE only after repair.
    if material in ('Nut','Mycap','Bcap','Acap','Awart'):
        tris = tris[:,::-1].copy()
        normals *= -1
    keep = np.empty(len(tris),bool)
    for start in range(0,len(tris),200_000):
        a,b,d = xyz[tris[start:start+200_000]].transpose(1,0,2)
        cross = np.cross(b-a,d-a)
        keep[start:start+len(a)] = np.einsum('ij,ij->i',cross,cross) > 1e-32
    dropped = int(np.sum(~keep))
    tris = tris[keep]
    mask = np.zeros(len(xyz),bool)
    mask[tris] = True
    if not mask.all():
        tris = (np.cumsum(mask,dtype=np.int32)-1)[tris]
        xyz, normals, c, uv = (attr[mask] for attr in (xyz,normals,c,uv))
    lengths = np.linalg.norm(normals,axis=1)
    bad = lengths < 1e-5
    if bad.any():
        # A few collapsed source tips have no averaged normal. Use an adjoining face.
        marked = tris[bad[tris].any(1)]
        a,b,d = xyz[marked].transpose(1,0,2)
        face = np.cross(b-a,d-a)
        face /= np.linalg.norm(face,axis=1,keepdims=True)
        for k in range(3):
            sel = bad[marked[:,k]]
            normals[marked[sel,k]] = face[sel]
    normals /= np.linalg.norm(normals,axis=1,keepdims=True)
    vertex = np.empty(len(xyz),VERTEX)
    vertex['pos'] = xyz*XYZ*100
    vertex['n'] = normals*XYZ
    vertex['uv'] = uv
    vertex['uv'][:,1] = 1-uv[:,1]
    vertex['rgba'] = vertex_rgba(material,xyz,uv,c)
    assert np.all(np.isfinite(vertex.view(np.float32).reshape(-1,9)[:,:8]))
    assert len(tris) and 0 <= tris.min() and tris.max() < len(vertex)
    return vertex,tris.astype('<u4'),dropped


def write(groups,out):
    models = []
    stats = Counter()
    with (out/'forest.bin.part').open('wb') as dest:
        for name, data in sorted(groups.items()):
            me = data['me']
            material = ''.join(x.capitalize() for x in me.materials[0].name.split('_'))
            v,tri,dropped = geometry(me,material)
            placements = np.concatenate(data['static'])
            animated = bool(data['anim'])
            rigid = data['rigid']
            record = dict(name=name,material=material,offset=dest.tell(),vertices=len(v),
                          indices=tri.size,instances=len(placements),animated=animated,rigid=rigid,
                          prototype=data['base'],preserve_area=material in FOLIAGE,
                          nanite=(len(tri)>=2000 or len(tri)*len(placements)>=80000),
                          cull_cm=0,source_groups=dict(data['sources']))
            if not re.fullmatch('[A-Za-z0-9_]+',name): raise ValueError(name)
            v.tofile(dest)
            tri.tofile(dest)
            placements.tofile(dest)
            if animated:
                tracks = np.concatenate(data['anim'],axis=1)
                assert tracks.shape == (FRAMES,1 if rigid else len(placements),10)
                tracks.tofile(dest)
            stats.update(vertices=len(v),triangles=len(tri),instances=len(placements),
                         expanded=len(tri)*len(placements),degenerates_removed=dropped)
            models.append(record)
            print(f'{name:24} {material:10} {len(tri):9} triangles x{len(placements)}',flush=True)
        stats['bytes'] = dest.tell()
    (out/'forest.bin.part').replace(out/'forest.bin')
    print(stats,flush=True)
    manifest = {'version':1,'frames':FRAMES,'stats':dict(stats),'meshes':models}
    (out/'forest.json.part').write_text(json.dumps(manifest,indent=2),encoding='utf-8')
    (out/'forest.json.part').replace(out/'forest.json')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--source',type=Path,default=Path('../squirrel-view-opus-5-6'))
    parser.add_argument('--out',type=Path,default=DEFAULT_OUT)
    args = parser.parse_args(sys.argv[sys.argv.index('--')+1:] if '--' in sys.argv else [])
    args.out.mkdir(parents=True,exist_ok=True)
    sys.path.insert(0,str(args.source/'src'))
    import scene as S
    film = S.Film()
    write(group_scene(film), args.out)

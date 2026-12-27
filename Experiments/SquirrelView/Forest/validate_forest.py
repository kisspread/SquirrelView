"""Independent read-back of the UE woodland stream.

Use the original project's Python 3.13 with numpy + scipy. Optional --reference
checks every GN instance against actual Blender depsgraph output at frame 100.
Can be run after the UE build with --assets to check every material and mesh shard.
"""
from collections import Counter, defaultdict
from pathlib import Path
import argparse
import json
import numpy as np
from scipy.spatial import cKDTree
from scipy.spatial.transform import Rotation

PROJECT = Path(__file__).resolve().parents[3]
DEFAULT_DIR = PROJECT / 'Saved/Experiments/SquirrelView/Forest'
CONTENT = PROJECT / 'Content/Experiments/SquirrelView'
DTYPE = np.dtype([('pos','<3f4'), ('normal','<3f4'), ('uv','<2f4'), ('rgba','<4u1')])


def stream(folder):
    spec = json.loads((folder/'forest.json').read_text(encoding='utf-8'))
    assert spec['version'] == 1 and spec['frames'] == 900
    with (folder/'forest.bin').open('rb') as f:
        for key in spec['meshes']:
            assert key['offset'] == f.tell(), key['name']
            v = np.fromfile(f, DTYPE, key['vertices'])
            tr = np.fromfile(f, '<u4',key['indices']).reshape(-1,3)
            inst = np.fromfile(f,'<10f4',key['instances'])
            channels = 1 if key['rigid'] else len(inst)
            anim = (np.fromfile(f,'<10f4',900*channels).reshape(900,channels,10)
                    if key['animated'] else None)
            yield key,v,tr,inst,anim
        assert f.tell() == spec['stats']['bytes'] and not f.read(1)


def world(poses):
    m = np.broadcast_to(np.eye(4), (len(poses),4,4)).copy()
    m[:,:3,3] = poses[:,:3]
    m[:,:3,:3] = Rotation.from_quat(poses[:,3:7]).as_matrix()*poses[:,None,7:]
    return m


def check_reference(reference, scene, stats):
    src = np.load(reference)
    n, worst_p, worst_m = 0,0.,0.
    assert set(scene) == {k for k in src.files if k != 'gn_count' and not k.startswith('check_')}
    for proto in scene:
        mats = src[proto]
        exported = np.concatenate(scene[proto])
        assert len(mats) == len(exported), (proto,len(mats),len(exported))
        target = np.diag([100,-100,100,1]) @ mats @ np.diag([.01,-.01,.01,1])
        dist,idx = cKDTree(exported[:,:3,3]).query(target[:,:3,3])
        # An instance must match BOTH location and the entire basis,
        # including the tiny, non-uniform scales on soil grains.
        match = exported[idx]
        rel = np.max(abs(target[:,:3,:3]-match[:,:3,:3]),axis=(1,2))
        rel /= np.linalg.norm(target[:,:3,0],axis=1)
        assert len(set(idx)) == len(mats) and dist.max()<.004 and rel.max()<2e-5, (
            proto,len(mats),len(set(idx)),dist.max(),rel.max())
        n += len(mats)
        worst_p = max(worst_p,float(dist.max()))
        worst_m = max(worst_m,float(rel.max()))
    for key, batch in stats['batches'].items():
        tri, flipped = src['check_'+batch['prototype']]
        assert tri == batch['triangles'], (key, tri, batch['triangles'])
        assert flipped == batch['opposed_smooth_normals'], (key,flipped,batch['opposed_smooth_normals'])
    stats['blender_reference'] = dict(compared=n,geometry_nodes=int(src['gn_count']),max_position_error_cm=worst_p,
                                          max_scaled_basis_error=worst_m)


def check(folder,reference=None,assets=False):
    scene = defaultdict(list)
    totals = Counter()
    proto_sizes = {}
    stats = {'batches':{}}
    for key,v,tr,inst,anim in stream(folder):
        name,proto = key['name'],key['prototype']
        assert name not in stats['batches']
        assert key['instances'] == len(inst) == sum(key['source_groups'].values())
        assert np.isfinite(v.view('<f4').reshape(-1,9)[:,:8]).all()
        assert np.max(abs(np.linalg.norm(v['normal'],axis=1)-1)) < 2e-5
        assert tr.max() < len(v) and not ((tr==np.roll(tr,1,axis=1)).any())
        assert np.isfinite(inst).all() and inst[:,7:].min() > 0
        assert np.max(abs(np.linalg.norm(inst[:,3:7],axis=1)-1)) < 2e-5
        assert proto_sizes.setdefault(proto,len(tr)) == len(tr)
        poses = world(inst)
        if anim is not None:
            assert np.isfinite(anim).all() and anim[:,:,7:].min() > 0
            assert np.max(abs(np.linalg.norm(anim[:,:,3:7],axis=2)-1)) < 2e-5
            poses = world(anim[100]) @ poses if key['rigid'] else world(anim[100])
            totals['motion_channels'] += anim.shape[1]
            if name.endswith('_Brushed'):
                assert np.array_equal(np.flatnonzero(anim[:,0,2] < -500),np.arange(555,566))
        scene[proto].append(poses)
        # Check normals against UE's reversed cross-product convention.
        zero,opposed = 0,0
        for j in range(0,len(tr),125_000):
            t = tr[j:j+125_000]
            a,b,c = v['pos'][t].transpose(1,0,2)
            area = np.cross(c-a,b-a)
            zero += int((np.linalg.norm(area,axis=1) == 0).sum())
            opposed += int((np.einsum('ij,ij->i',area,v['normal'][t].mean(1))<0).sum())
        # Blender's coarsest curled leaf cards and fungus tips have strongly bent quads.
        # Reject a reversed mesh globally, then compare every exact count in reference mode.
        assert zero == 0 and opposed < len(tr)/2, (name,zero,opposed)
        stats['batches'][name] = dict(prototype=proto,vertices=len(v),triangles=len(tr),instances=len(inst),
            material=key['material'],size_cm=np.ptp(v['pos'],axis=0).tolist(),
            min_uv=v['uv'].min(0).tolist(),max_uv=v['uv'].max(0).tolist(),
            mean_rgba=v['rgba'].mean(0).tolist(),opposed_smooth_normals=opposed)
        totals.update(vertices=len(v),triangles=len(tr),instances=len(inst),
                      expanded=len(tr)*len(inst),opposed_smooth_normals=opposed)
        if assets:
            assert (CONTENT/'Forest'/('MI_'+key['material']+'.uasset')).stat().st_size>0
            for shard in range((len(tr)+359999)//360000):
                assert (CONTENT/'Wood'/f'SM_{proto}_{shard:02}.uasset').stat().st_size>0
    stats['totals'] = dict(totals,unique_prototypes=len(proto_sizes),
                           unique_triangles=sum(proto_sizes.values()),batches=len(stats['batches']))
    if reference:
        check_reference(reference,scene,stats)
        print('Reference',stats['blender_reference'])
    print('Totals',stats['totals'])
    (folder/'validation.json').write_text(json.dumps(stats,indent=2),encoding='utf-8')


if __name__=='__main__':
    p = argparse.ArgumentParser()
    p.add_argument('--folder',type=Path,default=DEFAULT_DIR)
    p.add_argument('--reference',type=Path)
    p.add_argument('--assets',action='store_true')
    opt = p.parse_args()
    check(opt.folder,opt.reference,opt.assets)

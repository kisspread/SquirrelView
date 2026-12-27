"""Derive a compact contact scene from the authored geometry, in UE world cm.

Run after Forest/export_forest.py with the source checkout's NumPy/SciPy Python.
Render triangles are left untouched. Only their navigable envelopes and near
surfaces are brought into this collision stream.
"""
import argparse
import json
from pathlib import Path
import struct

import numpy as np
from scipy.spatial.transform import Rotation
from scipy.ndimage import gaussian_filter1d, gaussian_filter, maximum_filter
from scipy.interpolate import RegularGridInterpolator

HERE = Path(__file__).resolve().parent
DEFAULT = HERE.parents[2]/'Saved/Experiments/SquirrelView/Forest'
CM = np.array([100.,-100.,100.])
HOME_ANGLES = 160


def indices(n, stride, closed=False):
    ids = np.arange(0,n,stride)
    return ids if closed or ids[-1]==n-1 else np.append(ids,n-1)


def put(f, values, dtype='<f4'):
    a = np.ascontiguousarray(values,dtype=dtype)
    f.write(struct.pack('<I',len(a)))
    a.tofile(f)


def grid(f, points, stride):
    points = points*CM
    g = points[indices(len(points),stride)][:,indices(points.shape[1],stride)]
    g = g[:,::-1]
    assert (np.diff(g[:,0,0])>0).all() and (np.diff(g[0,:,1])>0).all()
    put(f,g[:,0,0])
    put(f,g[0,:,1])
    put(f,g[...,2].ravel())



def leaf_contact(f,folder,poses,ground,fine):
    """A yielding bed under the feet. Use the actual scattered ground foliage
    and reject overhanging fronds, which the animal passes underneath."""
    x,y = np.arange(-125,1176), np.arange(-405,176)
    coord = np.stack(np.meshgrid(x,y,indexing='ij'),axis=-1)
    top = np.zeros(coord.shape[:2],np.float32)
    base = None
    for layer in (ground['far_v'].reshape(381,381,3),ground['near_v'].reshape(891,800,3),fine):
        g = layer*CM
        height = RegularGridInterpolator((g[:,0,0],g[0,:,1]),g[...,2],
            bounds_error=False,fill_value=np.nan)(coord)
        base = height if base is None else np.where(np.isfinite(height),height,base)
    meta = json.loads((folder/'forest.json').read_text(encoding='utf-8'))
    with (folder/'forest.bin').open('rb') as stream:
        for k in meta['meshes']:
            name = k['name']
            if not name.startswith(('litter_','carpet_')): continue
            stream.seek(k['offset'])
            v = np.fromfile(stream,'<9f4',k['vertices'])[:,:3]
            centers = poses[name]
            keep = ((centers[:,0]>x[0]-150)&(centers[:,0]<x[-1]+150)&
                    (centers[:,1]>y[0]-150)&(centers[:,1]<y[-1]+150))
            centers=centers[keep]
            if not len(centers): continue
            rot=Rotation.from_quat(centers[:,3:7]).as_matrix().astype(np.float32)*centers[:,None,7:]
            batch=max(1,512000//len(v))
            for j in range(0,len(centers),batch):
                q=(v[None]@rot[j:j+batch].transpose(0,2,1)+centers[j:j+batch,None,:3]).reshape(-1,3)
                a,b=np.rint(q[:,:2]-[x[0],y[0]]).astype(int).T
                use=(a>=0)&(a<len(x))&(b>=0)&(b<len(y))
                ind=(a[use],b[use])
                np.maximum.at(top,ind,q[use,2]-base[ind])
    # Smooth over a body-length support footprint. Keep the original pick-up
    # height inside the small clearing where the leaves are already pushed aside.
    compressed=np.clip(gaussian_filter(maximum_filter(top,15),5)-7.15,0,7.8)
    edge=np.minimum.reduce([coord[...,0]-x[0],x[-1]-coord[...,0],coord[...,1]-y[0],y[-1]-coord[...,1]])
    compressed*=np.clip(edge/30,0,1)
    compressed*=np.clip((np.hypot(x[:,None]-278,y+192)-15.)/16.,0,1)
    compressed*=np.clip((np.hypot(x[:,None],y)-57.)/40.,0,1)
    ix,iy=indices(len(x),3),indices(len(y),3)
    put(f,x[ix])
    put(f,y[iy])
    put(f,compressed[ix][:,iy].ravel())


def transform(xyz, pose):
    return (xyz*pose[7:]) @ Rotation.from_quat(pose[3:7]).as_matrix().T + pose[:3]


def forest(folder):
    meta = json.loads((folder/'forest.json').read_text(encoding='utf-8'))
    poses = {}
    with (folder/'forest.bin').open('rb') as f:
        for k in meta['meshes']:
            f.seek(k['offset'])
            if k['name']=='ground_fine':
                fine = np.fromfile(f,'<9f4',k['vertices'])[:,:3].reshape(577,577,3)/CM
            pos = k['offset']+36*k['vertices']+4*k['indices']
            f.seek(pos)
            poses[k['name']] = np.fromfile(f,'<10f4',k['instances'])
    return poses,fine


class Geometry:
    def __init__(self):
        self.vertices = []
        self.faces = []
        self.n = 0

    def add(self,v,t):
        v = v.reshape(-1,3)
        t = t.reshape(-1,3)
        self.vertices.append(v)
        self.faces.append(t+self.n)
        self.n += len(v)

    def tube(self,v,step,around,home=False):
        nh,nw,_ = v.shape
        h = indices(nh,step)
        w = indices(nw,around,True)
        if home:
            # Keep the opening itself at full resolution. Interpolate elsewhere.
            h = np.union1d(h,np.flatnonzero(abs(v[:,0,2]-656)<8))
            w = np.union1d(w,np.flatnonzero((v[20,:,0]>0)&(abs(v[20,:,1])<11)))
        p = v[h][:,w]
        nx,ny = p.shape[:2]
        a = np.arange(nx*ny).reshape(nx,ny)[:-1]
        b = np.roll(a,-1,axis=1)
        quads = np.stack([a,b,b+ny,a+ny],-1).reshape(-1,4)
        if home:
            # The home oak is hollow. Omitting these trunk faces exposes its actual lip.
            t = np.arctan2(-p[...,1],p[...,0]).ravel()
            q = (np.sin(t)*27/5)**2 + ((p[...,2].ravel()-656)/6)**2
            keep = (q[quads].min(1) > 1.06) | (np.cos(t[quads[:,0]]) < 0)
            quads = quads[keep]
        self.add(p,quads[:,[0,1,2,0,2,3]])

    def bake(self,f):
        v = np.concatenate(self.vertices).astype('<f4')
        faces = np.concatenate(self.faces).astype('<u4')
        triangles = v[faces]
        low,high = triangles.min(1),triangles.max(1)
        centers = (low+high)*.5
        order = np.arange(len(faces))
        nodes = []
        def split(i,j):
            idx = len(nodes)
            nodes.append(None)
            ids = order[i:j]
            if j-i<=14:
                lo,hi = low[ids].min(0),high[ids].max(0)
                first,count = i,j-i
            else:
                p = centers[ids]
                axis = np.ptp(p,axis=0).argmax()
                m = (i+j)//2
                # Stable sorting makes the file identical across NumPy builds.
                order[i:j] = ids[np.argsort(p[:,axis],kind='stable')]
                al,ah = split(i,m)
                bl,bh = split(m,j)
                lo,hi = np.minimum(al,bl),np.maximum(ah,bh)
                first,count = 0,0
            nodes[idx] = (lo-.001,hi+.001,first,count,len(nodes))
            return lo,hi
        split(0,len(faces))
        fmt = np.dtype([('lo','<3f4'),('hi','<3f4'),('first','<u4'),('count','<u4'),('escape','<u4')])
        assert fmt.itemsize==36
        put(f,v)
        put(f,faces[order],'<u4')
        put(f,np.array(nodes,dtype=fmt),fmt)
        print('near surfaces:', len(v),'vertices,',len(faces),'triangles,',len(nodes),'BVH nodes')


def build(source,folder,out):
    out.parent.mkdir(exist_ok=True,parents=True)
    poses,fine = forest(folder)
    geo = source/'build/geo'
    def data(name):
        return np.load(geo/(name+'.npz'))
    trunk = data('trunk')['m_v'].reshape(-1,480,3)*CM
    limb = data('limb')['m_v'].reshape(-1,330,3)*CM
    land = data('land')['m_v'].reshape(-1,180,3)*CM
    log = transform(land,poses['land_m'][0])
    cavity = data('cavity')['m_v'].reshape(-1,420,3)*CM
    nest = data('nest')
    ground = data('ground')
    acorn = data('acorn')
    cloud = Geometry()
    temp = out.with_suffix('.part')
    with temp.open('wb') as f:
        f.write(b'SQCOL004')
        ac = np.load(source/'build/track.npz')['ac'][525,1]*CM
        cache = nest['M'][-1,:3,3]*CM
        f.write(struct.pack('<6f',*ac,*cache))
        grid(f,ground['far_v'].reshape(381,381,3),1)
        grid(f,ground['near_v'].reshape(891,800,3),2)
        grid(f,fine,3)
        # Radial contact field of the complete oak, including its flared root buttresses.
        heights = np.r_[np.arange(-10,81,1),np.arange(82,701,2),np.arange(705,1500,5)].astype('f')
        angles = np.arange(HOME_ANGLES)*(2*np.pi/HOME_ANGLES)
        radii = []
        for z in heights:
            ring = trunk[min(len(trunk)-1,np.searchsorted(trunk[:,0,2],z))]
            x,y = ring[:,0],ring[:,1]
            radii.append(np.interp(angles,np.arctan2(y,x),np.hypot(x,y),period=2*np.pi))
        put(f,heights)
        put(f,gaussian_filter1d(radii,.68,axis=0).ravel())
        # Averaged centre and extents allow a paw-sized contact patch to conform
        # to the displaced bark without jitter on every individual ridge.
        for j,tube in enumerate((limb,land,log)):
            center = tube.mean(1)
            half = .5*np.ptp(tube[...,1],axis=1)
            if j==2:
                half = np.linalg.norm(tube-center[:,None],axis=-1).mean(1)
            top = tube[...,2].max(1)
            bottom = tube[...,2].min(1)
            profile = np.column_stack((center,half,top,bottom))
            line = gaussian_filter1d(profile,1.45,axis=0)[indices(len(profile),3 if j<2 else 6)]
            if j<2:
                assert (np.diff(line[:,0])>0).all()
            put(f,line)
            print(('limb','landing','log')[j],len(line),line[0].round(3),line[-1].round(3))

        # Preserve the authored first stem in each prototype, including lean and taper.
        stems = []
        for name,rings in [('oakA',31),('oakB',35),('oakC',28),('under',13),('under2',8)]:
            stem = data(name)['wood_v'][:rings*18].reshape(rings,18,3)*CM
            center = stem.mean(1)
            radius = np.linalg.norm(stem-center[:,None],axis=-1).mean(1)
            assert (np.diff(center[:,2])>0).all()
            for suffix in ('_wood','_wood_Move','_fine_Move'):
                for pose in poses.get(name+suffix,()):
                    loc = transform(center,pose)
                    ring = np.column_stack((loc,radius*pose[7]))
                    # Keep the entire stem profile around the launch/catch pair.
                    if np.hypot(*pose[:2])>1700:
                        ring=ring[np.unique(np.r_[0,1,indices(rings,4)])]
                    stems.append(ring)
        stems.sort(key=lambda t:np.linalg.norm(t[0,:2]-[1022,12]))
        assert np.linalg.norm(stems[0][0,:2]-[1022,12])<3
        print('stems',len(stems),'adjacent trunk',stems[0][0],stems[0][12])
        f.write(struct.pack('<I',len(stems)))
        for stem in stems: put(f,stem)
        # Triangle hits use actual surface samples. A stackless BVH never needs
        # to read the full Nanite render meshes or synchronise with the GPU.
        cloud.tube(trunk,12,8,True)
        cloud.tube(cavity,4,5)
        cloud.tube(limb,6,11)
        cloud.tube(land,5,9)
        cloud.tube(log,6,10)
        cloud.add(nest['m_v']*CM,nest['m_f'][:,[0,1,2,0,2,3]])
        for key,nx,ny,s,t in [('nut',120,128,12,10),('cup',230,360,20,24),('stalk',18,16,3,3)]:
            v = acorn[key+'_v'].reshape(nx,ny,3)*CM
            for pose in poses['acorn_'+key]: cloud.tube(transform(v,pose),s,t)
        cloud.bake(f)
        leaf_contact(f,folder,poses,ground,fine)
    temp.replace(out)
    print(out,out.stat().st_size,'bytes')


if __name__=='__main__':
    p = argparse.ArgumentParser()
    p.add_argument('--source',type=Path,default=Path('../squirrel-view-opus-5-6'))
    p.add_argument('--forest',type=Path,default=DEFAULT)
    p.add_argument('--out',type=Path,default=HERE/'Collision.bin')
    args = p.parse_args()
    build(args.source,args.forest,args.out)

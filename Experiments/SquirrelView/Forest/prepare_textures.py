"""Derive UE texture inputs from the original oak, leaf and humus scalar fields."""
import argparse
from pathlib import Path

import cv2
import numpy as np

DEFAULT_OUT = Path(__file__).resolve().parents[3]/'Saved/Experiments/SquirrelView/Forest/Textures'


def normal_map(height, gain, size_m, strength=1., limit=2.8):
    """Tangent-space normal; increasing texture V follows image rows (DirectX)."""
    h = np.asarray(height,np.float32)
    dx = (np.roll(h,1,1) - np.roll(h,-1,1))*(.5*gain*h.shape[1]/size_m[0])
    dy = (np.roll(h,1,0) - np.roll(h,-1,0))*(.5*gain*h.shape[0]/size_m[1])
    # Gentle slope compression avoids sparkling on sub-pixel ridges.
    m = np.sqrt(1 + (dx*dx + dy*dy)/(limit*limit))/strength
    n = np.dstack([m,dy,dx])
    n /= np.sqrt((n*n).sum(-1))[...,None]
    return np.rint(np.clip(n*.5+.5,0,1)*255).astype(np.uint8)


def build(source, out):
    tex = Path(source)/'build/tex'
    out.mkdir(parents=True,exist_ok=True)
    def read(stem, size=None):
        a = cv2.imread(str(tex/(stem+'.png')),cv2.IMREAD_UNCHANGED)
        if a is None: raise FileNotFoundError(stem)
        if size: a = cv2.resize(a,size,interpolation=cv2.INTER_CUBIC)
        if a.ndim == 2: return a.astype(np.float32)/np.iinfo(a.dtype).max
        return a
    def write(stem, data):
        file = out/f'T_SV_{stem}.png'
        assert cv2.imwrite(str(file),data,[cv2.IMWRITE_PNG_COMPRESSION,3])
        assert np.array_equal(cv2.imread(str(file),cv2.IMREAD_UNCHANGED),data)
        print(file.name, data.shape, np.round(data.mean((0,1))[::-1],2),flush=True)
    write('Bark_C',read('bark_col'))
    # Hero bark already displaces the trunk. The full height is for distant trees.
    write('Bark_N',normal_map(read('bark_bump'),.004,(.8,1.6),.86))
    write('ForestBark_N',normal_map(read('bark_full'),.034,(.8,1.6),.94))
    write('Detail_N',normal_map(read('bark_micro_h'),.0016,(.1,.1),.76))
    # Linear masks. R is half the source brightness multiplier, G is the grain relief.
    grain = read('bark_micro_v')
    h = read('bark_micro_h')
    write('Detail_M',np.rint(np.dstack([np.ones_like(h),h,grain])*255).astype(np.uint8))
    write('Humus_C',read('humus_col'))
    write('Humus_N',normal_map(read('humus_h'),.012,(1.,1.),.8))
    # Preserve normalised atlas coordinates. The source 4096x1280 lacks a full
    # power-of-two mip chain in traditional UE texture import.
    leaf_size = (4096,2048)
    write('Leaf_C',read('leaf_col',leaf_size))
    write('Leaf_N',normal_map(read('leaf_vein',leaf_size),.0007,(.54,.16),.74))
    # Smooth cut wood and dirt get modest relief, unlike the ridged oak exterior.
    write('Fibre_N',normal_map(h,.0016,(.10,.10),.37))


if __name__=='__main__':
    p = argparse.ArgumentParser()
    p.add_argument('--source',type=Path,default=Path('../squirrel-view-opus-5-6'))
    p.add_argument('--out',type=Path,default=DEFAULT_OUT)
    args = p.parse_args()
    build(args.source, args.out)

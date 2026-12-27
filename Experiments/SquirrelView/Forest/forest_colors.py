"""CPU side of the Squirrel View materials. Arrays use Blender's local metres and UVs.

Direct colours are stored as sqrt(linearRGB) for precision in 8-bit mesh attributes.
The UE materials square these channels. Leaf instead stores a texture multiplier.
All four bytes must be passed unchanged (no automatic sRGB conversion).
"""
import numpy as np


def ramp(x, lo, hi, smooth=False):
    t = np.clip((x-lo)/(hi-lo), 0, 1)
    return t*t*(3-2*t) if smooth else t


def mix(a, b, t):
    w = t[:, None]
    return np.asarray(a, np.float32)*(1-w) + np.asarray(b, np.float32)*w


def palette(x, keys):
    p, col = zip(*keys)
    return np.stack([np.interp(x, p, ch) for ch in zip(*col)], -1).astype(np.float32)


# Tiled, deterministic value noise. Authoring happens once, not on the GPU.
_TABLE = np.random.default_rng(7242).standard_normal((128, 128, 128), dtype=np.float32)


def noise(xyz, scale, seed=0):
    p = xyz*np.asarray(scale, np.float32)
    u = np.floor(p)
    f = p-u
    x, y, z = (f*f*(3-2*f)).T
    i, j, k = u.astype(np.int32).T
    i, j, k = (i + 29*seed) % 128, (j + 71*seed) % 128, (k + 91*seed) % 128
    a, b, c = (i+1) % 128, (j+1) % 128, (k+1) % 128
    n = _TABLE
    return (((n[i,j,k]*(1-x) + n[a,j,k]*x)*(1-y) + (n[i,b,k]*(1-x) + n[a,b,k]*x)*y)*(1-z)
          + ((n[i,j,c]*(1-x) + n[a,j,c]*x)*(1-y) + (n[i,b,c]*(1-x) + n[a,b,c]*x)*y)*z)


def grain(xyz, scale, seed=0):
    scale = np.asarray(scale, np.float32)
    return np.clip(.5 + .155*noise(xyz, scale, seed) + .082*noise(xyz, scale*2.09, seed+1), 0, 1)


# Adapted from floor.py and mats.py, including the radial cap colour variation.
FUNGI = {
    'Mycap':  ((.34,.235,.15), (.62,.54,.43)),
    'Mygill': ((.62,.55,.46), (.62,.55,.46)),
    'Mystem': ((.42,.33,.25), (.42,.33,.25)),
    'Bcap':   ((.235,.105,.04), (.36,.20,.09)),
    'Bstem':  ((.52,.42,.29), (.52,.42,.29)),
    'Acap':   ((.60,.03,.012), (.66,.085,.018)),
    'Agill':  ((.74,.70,.60), (.74,.70,.60)),
    'Astem':  ((.70,.66,.55), (.70,.66,.55)),
    'Awart':  ((.78,.72,.58), (.78,.72,.58)),
}
HERBS = {
    'Moss':   ((.020,.040,.006), (.172,.232,.040), 0),
    'Fern':   ((.050,.115,.014), (.075,.150,.018), 1),
    'Sorrel': ((.050,.125,.016), (.115,.225,.030), 1),
    'Grass':  ((.045,.085,.014), (.150,.185,.040), 1),
}


def vertex_rgba(material, xyz, uv, c):
    xyz = np.asarray(xyz, dtype=np.float32)
    uv = np.asarray(uv, dtype=np.float32)
    c = np.asarray(c, dtype=np.float32).reshape(-1)
    if len(c) != len(xyz) or len(uv) != len(c):
        raise ValueError("xyz, uv and c must refer to the same vertices")
    if len(xyz) > 120_000:
        return np.concatenate([vertex_rgba(material, xyz[i:i+120_000], uv[i:i+120_000],
                                           c[i:i+120_000]) for i in range(0,len(xyz),120_000)])
    alpha = np.ones_like(c)
    if material == 'Leaf':
        # atlas cells 0-3 carry live pigments, 4-7 carry senescent leaf pigments.
        v = (c*7.31 + .377) % 1.0
        t = v-.5
        col = np.stack([1-.19*t, 1+.085*t, 1+.25*t], -1)*(.74+.48*v[:,None])*.5
        alpha = (uv[:,1] > .5).astype(np.float32)
    elif material == 'Nut':
        st = grain(xyz, (900,900,60), 8)
        bl = grain(xyz, 130, 9)
        col = palette(st*.7 + bl*.3, [
            (.30,(.085,.032,.010)), (.50,(.255,.105,.030)), (.70,(.44,.215,.070))])
        col = mix(col, (.42,.30,.16), ramp(uv[:,1],.10,.02))
        col = mix(col, (.46,.30,.13), .55*ramp(uv[:,1],.50,.62))
        alpha = ramp(bl,.3,.7)
    elif material == 'Cup':
        col = mix((.060,.036,.018), (.30,.235,.150), ramp(c,.1,.95))
        col *= (.7 + .55*ramp(grain(xyz,1500),.3,.7))[:,None]
    elif material in HERBS:
        a,b,axis = HERBS[material]
        col = mix(a,b,ramp(uv[:,axis],0,1))
        col *= (.70 + .58*((c+.323)%1))[:,None]
    elif material in FUNGI:
        center,edge = FUNGI[material]
        col = mix(edge,center,ramp(c,0,.9))
        col *= (.82 + .3*ramp(grain(xyz,260),.3,.7))[:,None]
        if material == 'Mycap':
            col *= (1-.20*np.abs(np.sin(uv[:,0]*94.25))**3)[:,None]
    elif material == 'Hollow':
        fib = .68*grain(xyz,(170,170,15),1) + .32*grain(xyz,(640,640,60),2)
        cracks = .30 + .70*ramp(grain(xyz,(74,74,9),3),.36,.45)
        gr, bl = grain(xyz,420,4), grain(xyz,26,5)
        rim = mix((.060,.047,.034),(.225,.180,.125),fib)
        rim = mix(rim,mix((.030,.045,.010),(.120,.150,.040),gr),ramp(grain(xyz,38,6),.46,.62))
        fresh = mix((.20,.105,.048),(.44,.275,.145),fib)
        heartwood = mix((.036,.020,.011),(.175,.098,.050),fib)
        heartwood *= ((1-.45*ramp(bl,.45,.65))*cracks)[:,None]
        m = c + (bl-.5)*.25
        col = mix(mix(rim,fresh,ramp(m,.02,.18)),heartwood,ramp(m,.55,.98))
        col *= (.70+.5*ramp(gr,.3,.7))[:,None]
    elif material == 'BarkHero':
        big, fine, vf = grain(xyz,3.1,1), grain(xyz,140,2), grain(xyz,900,3)
        alpha = ramp(c+(fine-.5)*1.1,.34,.60,True)
        col = mix((.030,.048,.008),(.165,.205,.030),vf)
        col *= mix((1,1,1),(1.38,1.22,1.12),ramp(big,.35,.65))
    elif material == 'BarkTree':
        alpha = .75*(1-ramp(xyz[:,2],.1,2.6,True))*ramp(grain(xyz,2.2,1),.42,.62)
        col = np.broadcast_to(np.float32([.060,.085,.016]),(len(xyz),3))
    elif material == 'Humus':
        # Fade to dark autumn colours outside the worn path.
        n = grain(xyz,1.7,7)
        alpha = ramp(np.linalg.norm(xyz,axis=1),5,11)
        far = mix((.095,.052,.022),(.050,.060,.016),ramp(grain(xyz,.35),.42,.60))
        col = mix((.020,.013,.007),far,ramp(grain(xyz,9),.35,.65))
        col *= (.75+.45*ramp(n,.3,.7))[:,None]
    elif material == 'Bedding':
        a = grain(xyz,(110,420,300),6)
        b = grain(xyz,(430,130,300),7)
        w = ramp(grain(xyz,90),.42,.58,True)
        col = mix((.020,.012,.007),(.165,.100,.054),ramp(a*w+b*(1-w),.32,.68))
        col *= (.7+.55*ramp(grain(xyz,900),.3,.7))[:,None]
    elif material == 'Strand':
        col = palette(c,[(0,(.050,.028,.015)),(.55,(.150,.088,.045)),
                         (.85,(.30,.200,.110)),(1,(.40,.31,.19))])
        col *= (.65+.60*ramp(grain(xyz,700),.3,.7))[:,None]
    elif material == 'Crumb':
        # Per-instance variation applied by the UE master, shared by all soil crumbs.
        col = np.float32([.045,.029,.017])*(.55+.9*ramp(grain(xyz,2.4),.3,.7))[:,None]
    else:
        raise ValueError('No forest material for '+str(material))
    if material != 'Leaf':
        col = np.sqrt(np.clip(col,0,1))
    return np.rint(np.clip(np.column_stack([col,alpha]),0,1)*255).astype(np.uint8)

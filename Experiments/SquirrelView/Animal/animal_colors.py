"""Linear per-control-point colour for the squirrel's coat and skin.

The colour stops, taper and body masks come from Zambrini's rig.py and extras.py
(MIT, see ../LICENSE.squirrel-view). Fine spatial noise is evaluated in rest
space so that its pattern stays attached while the skin deforms.
"""
import numpy as np


def mix(a, b, t):
    w = np.asarray(t)[..., None]
    return np.asarray(a)*(1-w) + np.asarray(b)*w


def remap(x, a, b, smooth=False):
    t = np.clip((x-a)/(b-a), 0, 1)
    return t*t*(3-2*t) if smooth else t


def ramp(x, stops):
    t, rgb = zip(*stops)
    return np.stack([np.interp(x, t, v) for v in zip(*rgb)], axis=-1)


def hsv(rgb, shift, sat, gain):
    # Hue in turns, with zero shift at Blender's 0.5.
    r, g, b = np.moveaxis(rgb, -1, 0)
    v = np.amax(rgb, axis=-1)
    d = np.maximum(v-np.amin(rgb, axis=-1), 1e-12)
    h = np.where(v == r, (g-b)/d, np.where(v == g, 2+(b-r)/d, 4+(r-g)/d))
    sector = ((h/6 + shift-.5)[..., None] + np.array([0, 2/3, 1/3])) % 1
    hue = np.clip(np.abs(sector*6-3)-1, 0, 1)
    return np.maximum(0, (v[..., None] + (hue - 1) * d[..., None] * sat) * gain)


def rgba(rgb, roughness):
    a = np.broadcast_to(roughness, rgb.shape[:-1])[..., None]
    return np.rint(np.clip(np.concatenate([rgb, a], axis=-1), 0, 1)*255).astype('u1')


def coat(paw):
    hx, hz, hue = paw.hx, paw.hz, paw.hue
    h = np.minimum(hue, 1)
    arm = ramp(h, [(0, (.026, .0085, .0035)), (.45, (.070, .0205, .0060)),
                   (.8, (.118, .040, .0115)), (1, (.165, .072, .026))])
    hand = ramp(h, [(0, (.017, .0070, .0036)), (.5, (.042, .0145, .0055)), (1, (.105, .042, .0150))])
    fin = ramp(h, [(0, (.013, .0065, .0042)), (.5, (.030, .0125, .0065)), (1, (.070, .032, .0150))])
    cream = mix((.20, .145, .092), (.40, .31, .215), h)
    c = mix(arm, hand, remap(hx, -.020, .002, True))
    c = mix(c, fin, remap(hx, .010, .016, True))
    c = mix(c, cream, remap(hz, -.22, -.70)*remap(hx, .0, -.006))
    # Intercept follows arc length along each original curve.
    lengths = np.linalg.norm(np.diff(paw.loc, axis=1), axis=-1)
    u = np.pad(np.cumsum(lengths, axis=1), ((0, 0), (1, 0)))
    u /= np.maximum(u[:, -1:], 1e-9)
    c = c[:, None, :]
    c = mix(hsv(c, .5, .38, .42), c, remap(u, .05, .50))
    c = mix(c, hsv(c, .512, .80, 1.7), remap(u, .70, .92) * (hue[:, None] * 7.31 > 3.2))
    c = mix(c, (.0095, .006, .0045), remap(u, .15, .50) * (hue[:, None] > 1.2))
    radius = np.where(hx > .010, .000030, np.where(hx > -.004, .000036, .000043))
    radius *= np.where(hue > 1.2, 1.35, 1)
    return rgba(hsv(c, .513, 1.08, 1.3), .34), radius


def tail(hue, count):
    u = np.linspace(0, 1, count)[None, :]
    base = ramp(hue, [(0, (.030, .0105, .0045)), (.6, (.075, .0235, .0072)),
                      (1, (.135, .050, .0160))])[:, None, :]
    c = ramp(u, [(0, (.030, .022, .018)), (.25, (.045, .020, .010)), (1, (1, 1, 1))])
    c = mix(c, base, remap(u, .12, .42))
    c = mix(c, hsv(base, .5, .7, .34), remap(u, .55, .72))
    c = mix(c, (.42, .27, .150), remap(u, .78, .92))
    return rgba(c, .32)


def claw(c):
    return rgba(ramp(c, [(0, (.030, .018, .013)), (.45, (.050, .030, .020)),
                         (.85, (.17, .115, .075)), (1, (.32, .24, .17))]), .24)


def skin(v):
    from forest_colors import noise
    n = np.clip(.5 + .21*noise(v, 1400., 51) + .08*noise(v, 2800., 52), 0, 1)
    c = mix((.034, .022, .019), (.088, .056, .046), n)
    c = mix(c, (.125, .076, .064), remap(v[:, 2], -.0005, -.0025))
    return rgba(c * np.clip(.88 + .10*noise(v, 1500., 80), .55, 1.0)[:, None], .46)


def hawk(v, uv, c, k):
    from forest_colors import noise
    b = (uv[:, 1] + .08*noise(v, 60., 27)) % 1
    stripes = remap(b, .04, .16, True)*(1-remap(b, .42, .56, True))
    pale = mix((.40, .36, .30), (.58, .54, .48), c)
    dark = mix((.100, .080, .064), (.150, .124, .102), c)
    col = mix(mix(pale, dark, stripes*.92), (.060, .050, .044), k)
    col = mix(col, hsv(col, .5, .9, 1.35), remap(np.abs(uv[:, 0]-.5), .05, .012))
    return rgba(col, .62)

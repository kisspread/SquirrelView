"""Physical lens conversion for the UE Squirrel View scene.

Input: UE SceneColorSceneDepth, perspective linear RGB + axial depth (cm).
Output: the 21 mm equisolid camera, linear RGB + radial range (m). Projection,
atmospheric constants and solar radiance follow Zambrini, 2026, MIT. This pass
uses the actual UE depth at each pixel, including the sun and sky occlusion.
"""
from __future__ import annotations

import math
import numpy as np
import numba as nb

W, H = 1920, 1080
K = W * 42.0 / 36.0
ASPECT = W / H
MIN_FOV = math.degrees(2 * math.atan(math.tan(
    2 * math.asin(math.hypot(W, H) * .5 / K)) / math.hypot(1., H/W)))
AZ, EL = math.radians(35.), math.radians(27.)
SUN = np.array([math.cos(EL) * math.cos(AZ), math.cos(EL) * math.sin(AZ), math.sin(EL)])


def input_size(path):
    size = path.stat().st_size
    scale = int(round(math.sqrt(size / (16 * 9 * 8))))
    if scale < 1 or scale * scale * 16 * 9 * 8 != size:
        raise ValueError(f"{path} is not a complete 16:9 RGBA16F capture ({size:,} bytes)")
    return scale * 16, scale * 9


def uv_grid(width, height, hfov):
    if abs(width / height - ASPECT) > 1e-6:
        raise ValueError("Only 16:9 captures match the original camera gate")
    if not MIN_FOV <= hfov < 179.:
        raise ValueError(f"Perspective horizontal FOV must be in [{MIN_FOV:.4f},179) degrees")
    return _uv_grid(width, height, math.tan(math.radians(hfov * .5)))


@nb.njit(cache=True, fastmath=True)
def _uv_grid(width, height, tangent):
    # Evaluate the inverse projection and its two axis derivatives once. At
    # 1.5x capture resolution the output's centre magnifies the source slightly
    # but its corners minify by several pixels along the radial axis.
    out = np.empty((H, W, 6), dtype=np.float32)
    for j in range(H):
        for i in range(W):
            x, y = i + .5 - W*.5, j + .5 - H*.5
            r = math.sqrt(x*x + y*y)
            s2 = (r/K)**2
            ts = width / (tangent*K) * math.sqrt(1 - s2) / (1 - 2*s2)
            rs = ts * (1 - s2 / (1 - s2) + 4*s2 / (1 - 2*s2))
            out[j, i, 0] = width*.5 - .5 + ts*x
            out[j, i, 1] = height*.5 - .5 + ts*y
            out[j, i, 2] = x/r
            out[j, i, 3] = y/r
            out[j, i, 4] = rs
            out[j, i, 5] = ts
    return out


@nb.njit(fastmath=True, inline="always")
def _linear(a, x, y, k):
    h, w = a.shape[:2]
    x, y = min(max(x, 0.), w - 1.001), min(max(y, 0.), h - 1.001)
    i, j = int(x), int(y)
    u, v = x - i, y - j
    return ((1-v)*((1-u)*a[j, i, k] + u*a[j, i+1, k]) +
            v*((1-u)*a[j+1, i, k] + u*a[j+1, i+1, k]))


@nb.njit(fastmath=True, inline="always")
def _weights(x):
    x2 = x*x
    return (-.5*x + x2*(1-.5*x), 1+x2*(-2.5+1.5*x),
            .5*x+x2*(2-1.5*x), -.5*x2*(1-x))


@nb.njit(fastmath=True, inline="always")
def _cubic(a, i, j, k, u, v):
    # Catmull-Rom, limited to the nearest four samples to avoid HDR ringing.
    c = 0.
    for by in range(4):
        c += v[by] * (u[0]*a[j+by-1, i-1, k] + u[1]*a[j+by-1, i, k] +
                      u[2]*a[j+by-1, i+1, k] + u[3]*a[j+by-1, i+2, k])
    mn = min(a[j, i, k], a[j, i+1, k], a[j+1, i, k], a[j+1, i+1, k])
    mx = max(a[j, i, k], a[j, i+1, k], a[j+1, i, k], a[j+1, i+1, k])
    return min(max(c, mn), mx)


@nb.njit(cache=True, fastmath=True)
def _project(a, grid, cam, sun, up, gain, haze, disc, sky):
    h, w = a.shape[:2]
    rgb = np.empty((H, W, 3), np.float32)
    depth = np.empty((H, W), np.float32)
    for j in range(H):
        for i in range(W):
            x, y, rx, ry, rs, ts = grid[j, i]
            dx, dy, dz = cam[j, i]
            cm = a[min(h-1, int(y+.5)), min(w-1, int(x+.5)), 3]
            d = cm * (-.01 / dz) if cm > .0001 else 1e4
            is_sky = d >= sky
            depth[j, i] = min(d, 250.)
            nx = min(6, max(1, int(math.ceil(rs / 1.32))))
            ny = min(4, max(1, int(math.ceil(ts / 1.32))))
            u, v = int(x), int(y)
            if nx*ny == 1 and 0 < u < w - 2 and 0 < v < h - 2:
                wx, wy = _weights(x-u), _weights(y-v)
                r = _cubic(a, u, v, 0, wx, wy)
                g = _cubic(a, u, v, 1, wx, wy)
                b = _cubic(a, u, v, 2, wx, wy)
            else:
                # Anisotropic quadrature keeps fine branches from strobing
                # at the corners without softening the centre of the eye.
                r, g, b = 0., 0., 0.
                for yy in range(ny):
                    ty = ((yy+.5)/ny-.5)*ts
                    for xx in range(nx):
                        tx = ((xx+.5)/nx-.5)*rs
                        sx, sy = x + rx*tx - ry*ty, y + ry*tx + rx*ty
                        r += _linear(a, sx, sy, 0)
                        g += _linear(a, sx, sy, 1)
                        b += _linear(a, sx, sy, 2)
                r, g, b = r/(nx*ny), g/(nx*ny), b/(nx*ny)
            r, g, b = max(0., r * gain[0]), max(0., g * gain[1]), max(0., b * gain[2])
            if (is_sky and disc > 0.) or (not is_sky and haze > 0. and d > 1.):
                cs = min(1., max(0., dx*sun[0]+dy*sun[1]+dz*sun[2]))
                if is_sky:
                    alpha = (1.06 - math.sqrt(2.-2.*cs) / .00465) / .12
                    energy = min(1., max(0., alpha)) * 1200. * disc
                    r, g, b = r + energy, g + .93*energy, b + .8*energy
                else:
                    trans = math.exp(-.005 * haze * (d-1.))
                    base = (1.-trans)*(.9 + .45*(dx*up[0]+dy*up[1]+dz*up[2]))
                    warm = (1.-trans)*(.34*cs**4 + .85*cs**40)
                    r = trans*r + base*.23 + warm
                    g = trans*g + base*.29 + warm*.80
                    b = trans*b + base*.35 + warm*.55
            rgb[j, i, 0] = r
            rgb[j, i, 1] = g
            rgb[j, i, 2] = b
    return rgb, depth


def read_plate(path, size, grid, cam, rotation, gain, haze=1., disc=1., sky=200., native=None, frame=None):
    w, h = size
    # FFloat16Color serializes as R,G,B,A, rows top to bottom. Alpha is the
    # linear depth along UE local +X, not device Z or distance down the ray.
    pixels = np.fromfile(path, dtype="<f2")
    if len(pixels) != w*h*4:
        raise ValueError(f"Incomplete or mixed-resolution capture {path}")
    plate = pixels.reshape(h, w, 4).astype(np.float32)
    del pixels
    if not np.isfinite(plate).all():
        if not np.isfinite(plate[:, :, :3]).all():
            raise ValueError(f"Non-finite scene color in {path}")
        np.nan_to_num(plate[:, :, 3], copy=False, nan=65504., posinf=65504., neginf=0.)
    if native is not None:
        rgb, depth = _project(plate, grid, cam, rotation.T @ SUN, rotation[2],
                              np.asarray(gain, np.float64), 0., 0., sky)
        native.apply(frame, plate, rgb, cam, rotation.T @ SUN, rotation[2], haze, disc, sky)
        return rgb, depth
    return _project(plate, grid, cam, rotation.T @ SUN, rotation[2],
                    np.asarray(gain, np.float64), haze, disc, sky)


@nb.njit(cache=True, fastmath=True)
def _scatter_disc(c, m, focus, scale):
    """Depth-aware disk scatter in O(radius) via scanline differences.

    A sharp foreground point occludes a blurred background. A defocused
    foreground point spreads across its silhouette. The two layers are
    separated at the focus sphere to avoid painting bright bokeh over paws.
    """
    h, w = m.shape
    near = np.zeros((h, w+1, 4), dtype=np.float32)
    far = np.zeros((h, w+1, 4), dtype=np.float32)
    # The discretized kernel is normalized over all rows before edge clipping.
    # Storing all diameters at 1/8-pixel increments also avoids per-pixel sqrt.
    limit = 80
    rows = np.zeros((limit*8+1, limit+1), dtype=np.float32)
    norm = np.zeros(limit*8+1, dtype=np.float32)
    for q in range(limit*8+1):
        r = q * .125
        total = 0.
        for dy in range(int(r+.5)+1):
            if dy <= r:
                a = max(.5, math.sqrt(max(0., r*r-dy*dy)))
            else:
                a = max(.0, math.sqrt(max(0., r*r - (dy-.5)**2)) * (r+.5-dy))
            rows[q, dy] = a
            total += 2.*a * (1 if dy == 0 else 2)
        norm[q] = 1./max(1., total)
    for j in range(h):
        for i in range(w):
            d = m[j, i]
            dst = near if d < focus else far
            q = min(limit*8, int(.5+8.*scale*abs(1./max(.002,d) - 1./focus)))
            n = int(q*.125+.5)
            for dj in range(-min(n, j), min(n, h-1-j)+1):
                y = j+dj
                width = rows[q, abs(dj)]
                if width <= 0.:
                    continue
                # Split the subpixel endpoint between two prefix taps.
                a = max(0., i+.5-width)
                b = min(float(w), i+.5+width)
                l, r = int(a), int(b)
                frac_l, frac_r = a-l, b-r
                inv = norm[q]
                for k in range(4):
                    s = inv if k == 3 else inv*c[j, i, k]
                    dst[y, l, k] += s*(1.-frac_l)
                    dst[y, l+1, k] += s*frac_l
                    dst[y, r, k] -= s*(1.-frac_r)
                    if r < w:
                        dst[y, r+1, k] -= s*frac_r
    out = np.empty_like(c)
    for j in range(h):
        a, b = np.zeros(4, np.float64), np.zeros(4, np.float64)
        for i in range(w):
            for k in range(4):
                a[k] += near[j, i, k]
                b[k] += far[j, i, k]
            wt = min(1., max(0., a[3]))
            if b[3] < .01 and a[3] > .01:
                wt = 1.
            for k in range(3):
                fg = a[k]/a[3] if a[3] > .001 else c[j, i, k]
                bg = b[k]/b[3] if b[3] > .001 else c[j, i, k]
                out[j, i, k] = max(0., fg*wt + bg*(1.-wt))
    return out


def defocus(c, m, focus, fstop, amount):
    if amount == 0.:
        return c
    # As in Cycles' PANO kernel, the focal surface is spherical. The physical
    # aperture diameter uses Camera.lens (50 mm), not fisheye_lens (21 mm).
    return _scatter_disc(c, m, focus, .025 / fstop * (K * .5) * amount)

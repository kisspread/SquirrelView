"""Optional 0.42-frame synthetic shutter for a single centre sample.

For real shutter subframes this pass is bypassed. Motion of the eye comes
from the two adjacent quarter-frame keys; foreground pixels use the original
IK bones (estimated by distance to their 3D capsules) and the acorn path.
"""
from __future__ import annotations

import math
import numpy as np
import numba as nb

from lens import K


def _limbs(pawpose, path):
    # Only the rest skeleton is needed by pawpose.Paw.bones, not the
    # 98,000 hair roots or any of the render meshes.
    with np.load(path) as data:
        for sign in (1, -1):
            paw = pawpose.Paw.__new__(pawpose.Paw)
            paw.side = sign
            paw.H = data["H"] * [1., sign, 1.]
            paw.T = data["T"] * [1., sign, 1.]
            paw.PAR = data["PAR"]
            yield paw


def _moving_bones(track, paw, i):
    side = "L" if paw.side == 1 else "R"
    poses = [paw.bones(*(track[k+side][i, j] for k in ("w", "R", "e", "f", "s", "h")))
             for j in range(3)]
    for bone, radius in [(0, .017), (17, .021), *[(b, .006) for b in range(1, 5)],
                         *[(b, .004) for b in range(5, 17)]]:
        rotations, centres = zip(*((a[bone], t[bone]) for a, t in poses))
        a = rotations[1] @ paw.H[bone] + centres[1]
        b = rotations[1] @ paw.T[bone] + centres[1]
        yield a, b, radius, rotations, centres


def _acorn(tr, i):
    t = i / 30.
    if 18.72 <= t < 22.60 or 27.25 <= t <= 28.06:
        p = tr["ac"][i]
        # The acorn's motion here is primarily translation. Exact orientation
        # and occlusion are rendered by UE for native shutter subframes.
        yield p[1] + [0., 0., -.006], p[1] + [0., 0., .006], .0105, [np.eye(3)]*3, p


class Exposure:
    def __init__(self, tr, source):
        import pawpose

        self.tr = tr
        self.paws = list(_limbs(pawpose, source / "build/geo/paw.npz"))

    def transforms(self, i):
        tr = self.tr
        r = tr["R"][i]
        p = tr["eye"][i]
        ids = [0, 2]
        camera = [np.column_stack((r[j].T @ r[1], r[j].T @ (p[1] - p[j]))) for j in ids]
        mats = [camera]
        proxies = []
        bodies = list(_acorn(tr, i))
        for paw in self.paws:
            bodies.extend(_moving_bones(tr, paw, i))
        for a, b, radius, rotations, origins in bodies:
            start = r[1].T @ (a-p[1])
            axis = r[1].T @ (b-a)
            proxies.append(np.r_[start, axis, 1./max(1e-12, np.dot(axis, axis)), 1./radius**2])
            ends = []
            mid_inv = np.linalg.inv(rotations[1])
            for j in ids:
                mr = r[j].T @ rotations[j] @ mid_inv
                offset = mr @ (p[1]-origins[1]) + r[j].T @ (origins[j]-p[j])
                ends.append(np.column_stack((mr @ r[1], offset)))
            mats.append(ends)
        return np.asarray(mats, np.float32), np.asarray(proxies, np.float32)

    def apply(self, cam, c, depth, i, amount):
        if amount == 0.:
            return c
        mats, proxies = self.transforms(i)
        vectors = _velocities(cam, depth, mats, proxies, amount * .42/.5)
        return _integrate(c, vectors)


@nb.njit(inline="always", fastmath=True)
def _reproject(m, x, y, z):
    xx = m[0, 0]*x + m[0, 1]*y + m[0, 2]*z + m[0, 3]
    yy = m[1, 0]*x + m[1, 1]*y + m[1, 2]*z + m[1, 3]
    zz = m[2, 0]*x + m[2, 1]*y + m[2, 2]*z + m[2, 3]
    d = math.sqrt(xx*xx+yy*yy+zz*zz)
    scale = K / math.sqrt(max(1e-10, 2.*d*(d-zz)))
    return xx*scale, -yy*scale


@nb.njit(cache=True, fastmath=True)
def _velocities(cam, depth, mats, proxies, scale):
    h, w = depth.shape
    vectors = np.empty((h, w, 2), np.float32)
    for j in range(h):
        for i in range(w):
            d = depth[j, i]
            x, y, z = cam[j, i, 0]*d, cam[j, i, 1]*d, cam[j, i, 2]*d
            b = 0
            if d < .24:
                # A little extra radius catches the tips of the coat.
                best = 1.65
                for index in range(len(proxies)):
                    p = proxies[index]
                    u, v, t = x-p[0], y-p[1], z-p[2]
                    a = min(1., max(0., (p[3]*u+p[4]*v+p[5]*t)*p[6]))
                    r2 = ((u-a*p[3])**2 + (v-a*p[4])**2 + (t-a*p[5])**2)*p[7]
                    if r2 < best:
                        b, best = index+1, r2
            u0, v0 = _reproject(mats[b, 0], x, y, z)
            u1, v1 = _reproject(mats[b, 1], x, y, z)
            du, dv = (u1-u0)*scale, (v1-v0)*scale
            cap = min(1., 450./max(.001, math.sqrt(du*du+dv*dv)))
            vectors[j, i, 0], vectors[j, i, 1] = du*cap, dv*cap
    return vectors


@nb.njit(cache=True, fastmath=True)
def _integrate(c, velocity):
    """Scatter a continuous line on the pixel grid, feathered at either end."""
    h, w = c.shape[:2]
    accum = np.zeros((h, w, 4), np.float32)
    for j in range(h):
        for i in range(w):
            vx, vy = velocity[j, i]
            horizontal = abs(vx) >= abs(vy)
            major, minor = (vx, vy) if horizontal else (vy, vx)
            length = max(1., abs(major))
            slope = minor/major if length > 1. else 0.
            radius = int(length*.5+.5)
            for q in range(-radius, radius+1):
                a = i+q if horizontal else j+q
                if a < 0 or a >= (w if horizontal else h):
                    continue
                b = (j if horizontal else i) + q*slope
                m = math.floor(b)
                coverage = min(1., max(0., length*.5+.5-abs(q)))/length
                for n in range(2):
                    px, py = (a, m+n) if horizontal else (m+n, a)
                    if 0 <= px < w and 0 <= py < h:
                        weight = coverage * ((1.-(b-m)) if n == 0 else (b-m))
                        for k in range(3):
                            accum[py, px, k] += c[j, i, k]*weight
                        accum[py, px, 3] += weight
    out = np.empty_like(c)
    for j in range(h):
        for i in range(w):
            den = accum[j, i, 3]
            for k in range(3):
                out[j, i, k] = accum[j, i, k] / den if den > .001 else c[j, i, k]
    return out

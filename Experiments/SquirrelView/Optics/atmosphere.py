"""Optical integration of atmospheric terms for a native UE HDR capture.

The UE path tracer resolves colour over its lens and shutter, but outputs the
nearest reversed-Z hit over all samples (PathTracingCore.ush, WriteDepth).
A sharp test of that depth in a defocused region produces noisy cut-outs.
Here only the optical extinction and the visible solar disc are integrated.
We never filter the UE RGB a second time. The calculation is done in pinhole
space, before the fisheye warp, to match UE's aperture and focal plane.
"""
from __future__ import annotations

import math
import cv2
import numba as nb
import numpy as np


@nb.njit(cache=True, fastmath=True)
def _fields(plate, focal, sun, haze, disc, sky):
    h, w = plate.shape[:2]
    fields = np.zeros((h, w, 3), np.float32)
    visible = False
    support = .00465 * 1.06 + .708/focal
    cs_min = 1. - .5*support*support
    for y in range(h):
        py = (h*.5 - y - .5) / focal
        for x in range(w):
            px = (x + .5 - w*.5) / focal
            z = plate[y, x, 3] * .01
            if z < 1.e-6:
                z = 1.e4
            # Inverse axial distance is proportional to angular velocity and
            # signed circle of confusion. It interpolates smoothly over planes.
            fields[y, x, 2] = 1./max(.002, z)
            length = math.sqrt(1.+px*px+py*py)
            distance = z*length
            if distance >= sky:
                if disc > 0.:
                    cs = (px*sun[0]+py*sun[1]-sun[2])/length
                    if cs > cs_min:
                        # Subpixel disc quadrature avoids flicker as the sun
                        # crosses the centre of a pixel or a thin branch.
                        weight = 0.
                        for ay in range(4):
                            v = py + ((ay+.5)*.25 - .5)/focal
                            for ax in range(4):
                                u = px + ((ax+.5)*.25 - .5)/focal
                                c = (u*sun[0]+v*sun[1]-sun[2])/math.sqrt(1.+u*u+v*v)
                                alpha = (1.06 - math.sqrt(max(0., 2.-2.*c)) / .00465) / .12
                                weight += min(1., max(0., alpha))
                        fields[y, x, 1] = weight * .0625
                        visible = True
            elif distance > 1. and haze > 0.:
                # Average the amount of scattered light, never the distance.
                fields[y, x, 0] = -math.expm1(-.005 * haze * (distance-1.))
                visible = True
    return fields, visible


@nb.njit(cache=True, fastmath=True)
def _velocities(inv_z, focal, transforms, shutter):
    # Only distant objects and sky contribute to these layers. Limit the
    # translation term near the lens, where the nearest hit can be a moving
    # paw and the raw depth cannot estimate the motion of the background.
    h, w = inv_z.shape
    vectors = np.empty((h, w, 2), np.float32)
    a, b = transforms[0], transforms[1]
    for j in range(h):
        y = (h*.5 - j - .5)/focal
        for i in range(w):
            x = (i + .5 - w*.5)/focal
            z = min(1., max(0., inv_z[j, i]))
            u, v = 0., 0.
            for n in range(2):
                m = a if n == 0 else b
                xx = m[0, 0]*x + m[0, 1]*y - m[0, 2] + z*m[0, 3]
                yy = m[1, 0]*x + m[1, 1]*y - m[1, 2] + z*m[1, 3]
                zz = m[2, 0]*x + m[2, 1]*y - m[2, 2] + z*m[2, 3]
                sign = -1. if n == 0 else 1.
                u += sign * xx / max(.1, -zz)
                v -= sign * yy / max(.1, -zz)
            scale = min(focal * shutter / .5, .24*w / max(.00001, math.sqrt(u*u+v*v)))
            vectors[j, i, 0] = u * scale
            vectors[j, i, 1] = v * scale
    return vectors


@nb.njit(cache=True, fastmath=True)
def _composite(rgb, fields, cam, sun, up, disc):
    h, w = rgb.shape[:2]
    for j in range(h):
        for i in range(w):
            alpha = min(1., max(0., fields[j, i, 0]))
            solar = min(1., max(0., fields[j, i, 1]))
            if alpha > 1.e-6:
                dx, dy, dz = cam[j, i]
                cs = min(1., max(0., dx*sun[0] + dy*sun[1] + dz*sun[2]))
                base = alpha * (.9 + .45*(dx*up[0]+dy*up[1]+dz*up[2]))
                warm = alpha * (.34*cs**4 + .85*cs**40)
                rgb[j, i, 0] = (1.-alpha)*rgb[j, i, 0] + base*.23 + warm
                rgb[j, i, 1] = (1.-alpha)*rgb[j, i, 1] + base*.29 + warm*.80
                rgb[j, i, 2] = (1.-alpha)*rgb[j, i, 2] + base*.35 + warm*.55
            if solar > 1.e-6:
                energy = 1200. * disc * solar
                rgb[j, i, 0] += energy
                rgb[j, i, 1] += energy*.93
                rgb[j, i, 2] += energy*.80


class NativeAir:
    def __init__(self, size, grid, hfov, aperture, shutter, track):
        self.track = track
        self.aperture = aperture
        self.shutter = shutter
        # Raw coverage is estimated at plate resolution. After this integration
        # there is no need to scatter millions of tiny, sub-pixel duplicates.
        self.target = (1920, 1080) if size[0] > 1920 else size
        self.factor = self.target[0] / size[0]
        self.focal = size[0] * .5 / math.tan(math.radians(hfov*.5))
        self.map = cv2.convertMaps((grid[..., :2]+.5)*self.factor-.5, None, cv2.CV_16SC2)

    def apply(self, i, plate, rgb, cam, sun, up, haze, disc, sky):
        from lens import _scatter_disc
        from motion import _integrate

        if haze == 0. and disc == 0.:
            return
        layers, visible = _fields(plate, self.focal, sun, haze, disc, sky)
        if not visible:
            return
        if self.factor < 1.:
            layers = cv2.resize(layers, self.target, interpolation=cv2.INTER_AREA)
        tr = self.track
        f = self.focal*self.factor
        z = 1. / np.maximum(.0001, layers[..., 2])
        focus = tr["foc"][i, 1]
        radius = f * self.aperture * .025 / tr["fst"][i, 1]
        if radius > 0.:
            # CoC in perspective pixels is radius * |1/z - 1/focus|.
            # The foreground layer masks the integrated far layer according
            # to its own coverage, preserving crisp in-focus occluders.
            layers = _scatter_disc(layers, z, focus, radius)
        if self.shutter > 0.:
            rot, eye = tr["R"][i], tr["eye"][i]
            transforms = np.asarray([
                np.column_stack((rot[j].T @ rot[1], rot[j].T @ (eye[1]-eye[j])))
                for j in (0, 2)], dtype=np.float32)
            vectors = _velocities(layers[..., 2], f, transforms, self.shutter)
            layers = _integrate(layers, vectors)
        # The atmosphere is continuous. A sub-pixel reconstruction filter
        # suppresses depth winner noise on thin, sharp, distant leaf edges.
        layers = cv2.GaussianBlur(layers, (5, 5), .62, borderType=cv2.BORDER_REPLICATE)
        fields = cv2.remap(layers, *self.map, cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)
        _composite(rgb, fields, cam, sun, up, disc)

"""Export Zambrini's three samples per frame to Unreal, plus an audit of the conversion.

Run with the NumPy + SciPy interpreter used to generate the source project.
No renderer is launched. No data is written under the original source tree.
"""
from __future__ import annotations

import argparse
import csv
from pathlib import Path
import wave
import numpy as np
from scipy.spatial.transform import Rotation

HERE = Path(__file__).resolve().parent
DEFAULT_SOURCE = HERE / "Source"
FRAME_COUNT, FPS = 900, 30
COLUMN_NAMES = "frame,x,y,z,qx,qy,qz,qw,focus_cm,fstop,ev,lid,seg,tau,slow".split(",")
MIRROR = np.array([1., -1., 1.])


def poses(track):
    # Columns of R are Blender's right/up/back. The UE camera looks down local
    # +X, with local +Y to the right and +Z up. Reverse world Y once.
    r = track["R"]
    basis = np.stack((-r[..., 2], r[..., 0], r[..., 1]), axis=-1) * MIRROR[:, None]
    if np.max(np.abs(np.linalg.det(basis) - 1.)) > 1e-7:
        raise ValueError("Handedness or rotation failure")
    quats = Rotation.from_matrix(basis.reshape(-1, 3, 3)).as_quat()
    # Keep interpolation between all three samples on the short arc.
    flips = (np.einsum("ij,ij->i", quats[1:], quats[:-1]) < 0)
    quats[1:] *= np.cumprod(np.where(flips, -1., 1.))[:, None]
    return track["eye"] * MIRROR * 100., quats.reshape(FRAME_COUNT, 3, 4)


def table(track, sample, location, quat):
    return np.column_stack((
        np.arange(FRAME_COUNT), location[:, sample], quat[:, sample],
        track["foc"][:, sample] * 100., track["fst"][:, sample],
        track["ev"][:, sample], np.clip(track["lid"][:, sample], 0., 1.),
        track["seg"], track["tau"][:, sample], track["slow"][:, sample],
    ))


def verify_csv(file, track, sample):
    a = np.loadtxt(file, delimiter=",", skiprows=1)
    if (a.shape != (FRAME_COUNT, len(COLUMN_NAMES)) or not np.all(np.isfinite(a))
            or not np.array_equal(a[:, 0], np.arange(FRAME_COUNT))
            or not np.array_equal(np.flatnonzero(np.diff(a[:, 12])) + 1, [384, 780])):
        raise ValueError(f"Malformed track in {file}")
    pos = a[:, 1:4] * MIRROR * .01
    pos_err = np.linalg.norm(pos - track["eye"][:, sample], axis=-1).max()
    # Verify with FQuat::RotateVector, independent of scipy's matrix conversion.
    q, w = a[:, None, 4:7], a[:, None, 7:8]
    v = np.eye(3)
    t = 2. * np.cross(q, v)
    f, right, up = np.moveaxis((v + w * t + np.cross(q, t)) * MIRROR, 1, 0)
    recovered = np.stack((right, up, -f), axis=-1)
    dir_err = np.abs(recovered - track["R"][:, sample]).max()
    if pos_err > 1e-8 or dir_err > 1e-8:
        raise ValueError(f"Pose mismatch {pos_err:.5g}, {dir_err:.5g}")
    print(f"{file.name}: {len(a)} frames, max position error {pos_err:.3g} m, max axis error {dir_err:.3g}")


def check_audio(file):
    with wave.open(str(file), "rb") as audio:
        params = (audio.getnchannels(), audio.getsampwidth(), audio.getframerate(),
                  audio.getnframes())
        if params != (2, 2, 48000, 48000 * FRAME_COUNT // FPS):
            raise ValueError(f"Incompatible PCM format or duration {params}")
        data = np.frombuffer(audio.readframes(audio.getnframes()), dtype="<i2")
    peak = np.abs(data.astype(float)).max() / 32768
    if not (0.01 < peak < 1.):
        raise ValueError(f"Check audio level {peak}")
    print(f"{file.name}: 48 kHz stereo 16 bit, 1,600 samples/frame, {20*np.log10(peak):.2f} dBFS peak")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=DEFAULT_SOURCE)
    parser.add_argument("--output", type=Path, default=HERE)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    build = args.source / "build"
    with np.load(build / "track.npz") as data:
        track = dict(data)
    loc, quat = poses(track)
    for i, name in enumerate(("camera_open.csv", "camera.csv", "camera_close.csv")):
        path = args.output / name
        with path.open("w", encoding="ascii", newline="") as handle:
            out = csv.writer(handle, lineterminator="\n")
            out.writerow(COLUMN_NAMES)
            for row in table(track, i, loc, quat):
                out.writerow([format(value, ".12g") for value in row])
        verify_csv(path, track, i)
    check_audio(build / "audio.wav")


if __name__ == "__main__":
    main()

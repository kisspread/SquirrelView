"""Bake a small, deterministic interactive sound bank for Squirrel View.

Run with Python 3.13, NumPy and SciPy. The original audio.py building blocks
are credited in Source/LICENSE. No recorded samples or pre-mixed film audio.
"""
from __future__ import annotations

import argparse
import importlib.util
from pathlib import Path
import sys
import wave

sys.dont_write_bytecode = True
import numpy as np
from scipy.signal import fftconvolve

BASE = Path(__file__).resolve().parent
SOURCE = BASE / "Source/src/audio.py"
DEST = BASE / "LiveAudio"
spec = importlib.util.spec_from_file_location("squirrel_sounds", SOURCE)
fx = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fx)
SR = fx.SR


def seconds(length):
    return np.arange(round(length*SR), dtype=np.float64)/SR


def loop(raw, duration, overlap):
    """Equal-power overlap of independent stochastic heads and tails.

    The first sample comes from the sample immediately after the last one.
    This also preserves the slope at the seam instead of fading to silence.
    """
    n, wet = round(SR * duration), round(SR * overlap)
    assert raw.ndim == 2 and raw.shape[0] >= n+wet
    result = raw[:n].copy()
    cross = np.linspace(0., np.pi/2., wet)[:, None]
    result[:wet] = raw[n:n+wet]*np.cos(cross) + raw[:wet]*np.sin(cross)
    return result


def ambience():
    # Restore normal time: the game moves through the forest at the player's
    # pace, and the source film's slow-motion section must not repeat.
    fx.TAU = fx.t
    body = fx.ambience()
    return loop(body, 23.0, 3.0)


def running():
    n = int(SR*8.)
    mix = np.zeros((n, 2))
    for channel in (0, 1):
        for index, (freq, amplitude) in enumerate(zip((90, 180, 360, 720, 1440, 2900),
                                                     (1., .81, .68, .55, .29, .15))):
            band = fx.band(freq*.7, freq*1.4, 2)
            s = fx.noise(n, 300 + 10*channel + index, band)
            flutter = fx.flut(n, 600 + 10*channel + index, 1.5 + freq/400, 9 + freq/90, .4)
            mix[:, channel] += amplitude*s*flutter
    return loop(mix, 6.75, 1.20)


def foot(surface, seed):
    g = fx.rng(seed)
    out = np.zeros(round(.38*SR))
    if surface == "Branch":
        fx.put(out, 0., fx.moss(g))
        fx.put(out, .006, fx.claws(g, .36, 3), .17)
        fx.put(out, .025, fx.thump(g, g.uniform(112, 164), .021, .26))
    elif surface == "Leaf":
        fx.put(out, 0., fx.crunch(g, g.uniform(.75, 1.16)))
        fx.put(out, .008, fx.burst(.16, 600, 2100, g, .01, .048), .074)
    else:
        fx.put(out, 0., fx.claws(g, 1.08))
        fx.put(out, .007, fx.burst(.11, 1400, 7200, g, .005, .035), .13)
        fx.put(out, g.uniform(.024, .051), fx.claws(g, .55, 2), .27)
    return out


def jump():
    g = fx.rng(77)
    out = np.zeros(int(.48*SR))
    for at, strength in [(0., .42), (.016, .34), (.043, .29)]:
        fx.put(out, at, fx.claws(g, 1.3, 6), strength)
    fx.put(out, .011, fx.thump(g, 173., .04, .42))
    brush = fx.rustle(.39, g)
    fx.put(out, .03, brush * fx.hump(len(brush), .06, .88), .61)
    fx.put(out, .04, fx.burst(.39, 100, 1000, g, .023, .098), .14)
    return out


def land():
    g = fx.rng(771)
    out = np.zeros(int(.84*SR))
    t = seconds(.5)
    phase = np.cumsum(58. + 92.*np.exp(-t/.035)) * 2.*np.pi/SR
    fx.put(out, 0., np.sin(phase) * np.exp(-t/.083), .78)
    fx.put(out, 0., fx.burst(.30, 90, 900, g, .001, .035), .27)
    fx.put(out, 0., fx.burst(.24, 900, 6000, g, .001, .014), .13)
    for at in (0., .012, .031, .052, .085):
        fx.put(out, at, fx.claws(g, 1.3), .30)
    brush = fx.rustle(.71, g, dens=1.4)
    fx.put(out, .016, brush * np.linspace(1., 0., len(brush))**2, .67)
    return out


def pickup():
    g = fx.rng(364)
    out = np.zeros(round(.45*SR))
    brush = fx.rustle(.33, g, dens=.76)
    fx.put(out, 0., brush * fx.hump(len(brush), .12, .6), .18)
    for at, strength in ((.006, 1.), (.047, .6), (.085, .46), (.188, .18)):
        fx.put(out, at, fx.shell(g), .28 * strength)
    return out


def store_acorn():
    g = fx.rng(288)
    out = np.zeros(round(.61*SR))
    for at, strength in ((0., 1.), (.055, .42), (.11, .55), (.145, .25), (.23, .30), (.31, .12)):
        fx.put(out, at, fx.shell(g, True), .35 * strength)
    return out + fftconvolve(out, fx.DEN[:, 0])[:len(out)] * .17


def bird(fn, seed):
    parts = fn(fx.rng(seed))
    n = max(int(at*SR) + len(block) for at, block in parts)
    dry = np.zeros(n + int(.75*SR))
    for at, block in parts:
        fx.put(dry, at, block)
    # A mono emitter can be positioned in UE; no baked camera panning.
    distant = fftconvolve(dry, fx.FAR[:, 0])[:len(dry)]
    return dry + .56*distant


def sounds():
    # Ceiling and short-term target RMS leave headroom for overlapping events.
    yield "SW_Woodland", ambience(), .24, .024
    yield "SW_Rush", running(), .18, .029
    for s, key in enumerate(("Branch", "Leaf", "Climb")):
        for i in range(3):
            yield f"SW_{key}_{i+1:02d}", foot(key, 911 + 13*s + i), .36, .083
    yield "SW_Jump", jump(), .44, .096
    yield "SW_Land", land(), .56, .130
    yield "SW_Pickup", pickup(), .38, .078
    yield "SW_Store", store_acorn(), .44, .088
    for i, fn in enumerate((fx.robin, fx.chaffinch, fx.nuthatch, fx.tit)):
        yield f"SW_Bird_{i+1:02d}", bird(fn, 201+i), .19, .053


def write_wave(path, samples, ceiling, level, seed):
    samples = np.asarray(samples, dtype=np.float64)
    looping = samples.ndim == 2
    if not looping:
        samples = samples[:, None]
        samples[:16] *= np.linspace(0., 1., 16)[:, None]
        samples[-1200:] *= np.linspace(1., 0., 1200)[:, None]
    if not np.isfinite(samples).all():
        raise ValueError(path)
    energy = np.mean(samples**2, axis=1)
    if looping:
        rms = np.sqrt(energy.mean())
    else:
        samples_per_window = int(SR*.035)
        avg = np.r_[0., np.cumsum(energy)]
        rms = np.sqrt(np.max(avg[samples_per_window:]-avg[:-samples_per_window])/samples_per_window)
    samples *= min(level / max(rms, 1.e-12), ceiling / max(1.e-12, np.max(abs(samples))) * 1.3)
    samples = ceiling * np.tanh(samples / ceiling)
    pcm = np.rint(samples*32767. + fx.rng(seed).triangular(-1, 0, 1, samples.shape)).astype("<i2")
    if not looping:
        pcm[[0,-1], :] = 0
    with wave.open(str(path), "wb") as h:
        h.setparams((pcm.shape[1], 2, SR, len(pcm), "NONE", "not compressed"))
        h.writeframes(pcm.tobytes())
    return verify(path, looping)


def verify(path, looping):
    with wave.open(str(path), "rb") as h:
        assert h.getframerate() == 48000 and h.getsampwidth() == 2
        assert h.getnchannels() == (2 if looping else 1)
        pcm = np.frombuffer(h.readframes(h.getnframes()), dtype="<i2").reshape(-1, h.getnchannels())
    signal = pcm.astype(np.float64)/32768.
    peak, rms = np.max(abs(signal)), np.sqrt((signal**2).mean())
    assert .01 < peak < .62 and .001 < rms < .15, path
    if looping:
        seam = abs(signal[0]-signal[-1]) / np.std(np.diff(signal, axis=0), axis=0)
        assert max(seam) < 5., (path, seam)
        check = f"seam={max(seam):.2f} sd"
    else:
        assert not pcm[[0, -1]].any()
        first = np.flatnonzero(abs(signal[:, 0]) > .02*peak)[0] / SR
        assert first < .055, (path, first)
        check = f"onset={1000.*first:.1f}ms"
    print(f"{path.stem:18s} {len(pcm)/SR:5.2f}s peak={20*np.log10(peak):5.1f} "
          f"rms={20*np.log10(rms):5.1f} dBFS {check}", flush=True)
    return signal


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=DEST)
    args = parser.parse_args()
    args.output.mkdir(exist_ok=True, parents=True)
    count = 0
    for count, (name, samples, ceiling, level) in enumerate(sounds(), start=1):
        write_wave(args.output/(name+".wav"), samples, ceiling, level, 921+count)
    assert count == 19
    print("Verified 2 loops and 17 action / bird sounds")


if __name__ == "__main__":
    main()

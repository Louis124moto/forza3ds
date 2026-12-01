#!/usr/bin/env python3
"""Cuts the nature recordings into short seamless loops for the game.

    python3 -I tools/make_sounds.py <folder with the .ogg recordings>

The recordings are described in docs/SOUNDS.md. Each loop is mono, 22050 Hz,
stored in G.711 mu-law in data/amb_<name>.bin: "MUL1", u32 rate, u32 samples,
then one byte a sample. Needs ffmpeg and numpy.
"""
import os
import struct
import subprocess
import sys

import numpy as np

RATE = 22050
FADE = 1.0  # seconds of the end crossfaded into the start
# name: (start in the recording, loop length, high-pass in Hz, target RMS)
LOOPS = {
    "birds": (3.0, 20.0, 150, 0.070),
    "crickets": (190.0, 8.0, 150, 0.070),
    "waves": (163.0, 20.0, 40, 0.110),
    "stream": (65.0, 8.0, 40, 0.110),
}

def decode_file(path, start, length, highpass):
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-ss", str(start), "-t", str(length), "-i", path,
         "-af", f"highpass=f={highpass}", "-ac", "1", "-ar", str(RATE), "-f", "f32le", "-"],
        check=True, capture_output=True).stdout
    return np.frombuffer(raw, np.float32).astype(np.float64)


def seamless(x, samples, fade):
    """The end of the loop flows into its start (equal power crossfade)."""
    out = x[:samples].copy()
    t = (np.arange(fade) + 0.5) / fade
    out[:fade] = x[:fade] * np.sin(t * np.pi / 2) + x[samples:samples + fade] * np.cos(t * np.pi / 2)
    return out


def level(x, rms):
    x = x * (rms / max(np.sqrt(np.mean(x * x)), 1e-9))
    # Soft knee above 0.6 so that a few loud peaks do not set the level.
    over = np.abs(x) > 0.6
    x[over] = np.sign(x[over]) * (0.6 + 0.35 * np.tanh((np.abs(x[over]) - 0.6) / 0.35))
    return np.clip(np.round(x * 32767), -32768, 32767).astype(np.int32)


def encode(pcm):
    """G.711 mu-law, and what the game gets back from it."""
    sign = np.where(pcm < 0, 0x80, 0)
    mag = np.minimum(np.abs(pcm), 32635) + 132
    exponent = np.floor(np.log2(mag)).astype(np.int32) - 7
    mantissa = (mag >> (exponent + 3)) & 15
    data = (~(sign | exponent << 4 | mantissa)) & 255
    back = ((((mantissa << 3) + 132) << exponent) - 132) * np.where(sign, -1, 1)
    return data.astype(np.uint8).tobytes(), back


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    source = sys.argv[1]
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    os.makedirs(os.path.join(root, "data"), exist_ok=True)
    for name, (start, length, highpass, rms) in LOOPS.items():
        samples, fade = int(length * RATE), int(FADE * RATE)
        x = decode_file(os.path.join(source, name + ".ogg"), start, length + FADE + 0.5, highpass)
        if len(x) < samples + fade:
            sys.exit(f"{name}: the recording is too short")
        pcm = level(seamless(x, samples, fade), rms)
        data, decoded = encode(pcm)
        error = np.mean((decoded - pcm) ** 2.0)
        snr = 10 * np.log10(np.mean(pcm.astype(float) ** 2) / max(error, 1e-9))
        path = os.path.join(root, "data", f"amb_{name}.bin")
        with open(path, "wb") as out:
            out.write(b"MUL1" + struct.pack("<II", RATE, samples) + data)
        print(f"{name}: {length:.0f} s, {os.path.getsize(path)} bytes, "
              f"peak {np.abs(pcm).max()}, SNR {snr:.1f} dB")


if __name__ == "__main__":
    main()

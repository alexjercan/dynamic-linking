#!/usr/bin/env python3
"""Generate the Office sounds. The output has no random or time-dependent input.

Usage: gen_sfx.py [--check] [DIRECTORY]
The sounds are the picks from clanker/office-sfx-audition.html, which has the same synth.
"""

import argparse
import math
from pathlib import Path
import struct
import sys
import wave


DEFAULT_DIRECTORY = Path(__file__).resolve().parents[2] / "assets" / "office" / "sfx"
RATE = 44100
SAMPLE_BYTES = 2
FULL_SCALE = 32767

FADE = 0.005            # Seconds. The end of each layer, so that it does not click.
FILTER_STEP = 32        # Samples between two changes of a moving filter.
LOUDNESS_WINDOW = 0.03  # Seconds. The loudest window sets the level.
PEAK = 0.95
TAU = 2 * math.pi


def tone(shape, pitch, length, at=0, gain=1, attack=0.002, decay=5, vibrato=None, fm=None, **filters):
    """One layer of a sound. All times are in seconds, and all pitches in Hz.

    A pitch or a filter cutoff can be a pair (from, to). A decay of 0 keeps the level.
    vibrato is (Hz, depth). fm is (ratio, index) of a sine that moves the phase, and decays with the layer.
    filters are low, high, or band (the cutoff), and resonance.
    """
    return dict(shape=shape, pitch=pitch, length=length, at=at, gain=gain, attack=attack, decay=decay,
                vibrato=vibrato, fm=fm, **filters)


def noise(length, **options):
    return tone("noise", RATE, length, **options)


def midi(note):
    return 440 * 2 ** ((note - 69) / 12)


def tune(notes, step, shape, length, last, **options):
    """A melody of MIDI notes. The last note has its own length."""
    return [tone(shape, midi(note), last if i == len(notes) - 1 else length, at=i * step, **options)
            for i, note in enumerate(notes)]


def repeat(copies, *layers):
    """The same layers again for each copy (time, pitch, gain). The pitch does not change noise."""
    result = []
    for time, pitch, gain in copies:
        for layer in layers:
            copy = dict(layer, at=layer["at"] + time, gain=layer["gain"] * gain)
            if layer["shape"] != "noise":
                copy["pitch"] = scale(layer["pitch"], pitch)
            result.append(copy)
    return result


def scale(value, factor):
    return tuple(part * factor for part in value) if isinstance(value, tuple) else value * factor


# Name: loudness and layers.
SOUNDS = {
    "ui_hover": (0.035, [tone("triangle", (620, 540), 0.045)]),
    "ui_click": (0.1, [tone("triangle", (520, 210), 0.07), noise(0.01, low=1800, gain=0.4)]),
    # A CRT switches on.
    "ui_open": (0.11, [
        tone("sine", (60, 120), 0.45, attack=0.03, decay=3),
        tone("sine", (2500, 9500), 0.3, attack=0.05, decay=3, gain=0.14),
        noise(0.03, low=2500, gain=0.6)]),
    # A CRT switches off.
    "ui_close": (0.1, [
        tone("sine", (5200, 60), 0.2, decay=2.5),
        noise(0.02, low=3000, gain=0.7),
        tone("sine", 70, 0.16, gain=0.7)]),
    "ui_send": (0.12, tune([76, 83], 0.07, "triangle", 0.09, 0.2)),
    "ui_error": (0.13, repeat([(0, 1, 1), (0.12, 1, 1)], tone("square", 130, 0.09, decay=1, low=1800))),
    # Two bell tones that go up.
    "alert_question": (0.16, [
        tone("sine", midi(76), 0.3, fm=(2, 0.8)),
        tone("sine", midi(81), 0.5, at=0.15, fm=(2, 0.8))]),
    "alert_error": (0.18, repeat([(0, 1, 1), (0.1, 1, 1), (0.2, 1, 1)], tone("square", 988, 0.06, decay=1, low=5000))),
    # A tick, then a lower tock.
    "alert_hourglass": (0.09, [
        noise(0.015, band=2600, resonance=6), tone("sine", 1100, 0.03, gain=0.5),
        noise(0.018, at=0.2, band=1700, resonance=6), tone("sine", 780, 0.035, at=0.2, gain=0.5)]),
    "alert_job_done": (0.14, [tone("sine", 1760, 0.45, decay=7), tone("sine", 3520, 0.2, gain=0.25)]),
    "speech_pop": (0.07, [tone("sine", (520, 260), 0.05, decay=2), tone("sine", (260, 640), 0.07, at=0.05, decay=4)]),
    # Heavy wood, then the latch.
    "door_open": (0.13, [
        tone("sine", (120, 70), 0.16), noise(0.05, low=700),
        noise(0.018, at=0.13, band=1800, resonance=3, gain=0.6)]),
    # Three keys go down and up.
    "desk_type": (0.055, repeat(
        [(0, 1, 1), (0.085, 1, 0.75), (0.15, 1, 0.9)],
        noise(0.007, band=4300, resonance=2), noise(0.012, at=0.022, band=2300, resonance=3, gain=0.5))),
    "whiteboard_write": (0.075, repeat(
        [(0, 1, 1), (0.12, 1, 0.7), (0.21, 1, 0.9)],
        noise(0.085, attack=0.025, decay=2, band=(2200, 3600), resonance=1.5))),
    # The print head goes across and back, with a stop at each end.
    "printer_print": (0.1, [
        *repeat([(0, 1, 1), (0.21, 0.84, 1)],
                noise(0.17, attack=0.05, decay=1.2, band=(900, 2100), resonance=2),
                tone("triangle", (190, 260), 0.17, attack=0.04, decay=1.2, gain=0.35)),
        noise(0.014, at=0.185, low=1400, gain=0.7), noise(0.018, at=0.4, low=1100, gain=0.9)]),
    "server_beep": (0.075, [
        tone("sine", 1865, 0.05, decay=0.5), tone("sine", 1865, 0.05, at=0.09, decay=0.5),
        tone("sine", 2489, 0.09, at=0.18, decay=2)]),
    "water_glug": (0.1, repeat(
        [(0, 1, 1), (0.06, 1.3, 0.6), (0.1, 0.85, 0.9), (0.17, 1.12, 0.7)], tone("sine", (600, 1150), 0.045, decay=3))),
    # A warm melody that ends on a low note.
    "coffee_gather": (0.12, [
        *tune([67, 71, 74], 0.1, "triangle", 0.3, 0.3, attack=0.008, low=2200),
        tone("triangle", midi(72), 0.5, at=0.32, attack=0.01, decay=4, low=2200),
        tone("sine", midi(60), 0.5, at=0.32, attack=0.01, decay=4, gain=0.6)]),
    "clock_tick": (0.07, [noise(0.006, band=3400, resonance=5), tone("sine", 2100, 0.018, gain=0.4)]),
    "agent_hire": (0.17, tune([67, 72, 76], 0.13, "saw", 0.14, 0.42, attack=0.012, decay=1.5, low=(900, 3200))),
    "agent_unpack": (0.12, [tone("sine", (130, 65), 0.13), noise(0.05, low=550, gain=0.8)]),
    # A sad trombone.
    "agent_fire": (0.16, [
        *tune([55, 54, 53], 0.2, "saw", 0.19, 0.19, attack=0.02, decay=0.8, low=(500, 1500), resonance=2),
        tone("saw", (midi(52), midi(50.5)), 0.6, at=0.6, attack=0.02, decay=1.5, low=(1500, 450), resonance=2,
             vibrato=(6, 0.03))]),
}

SHAPES = {
    "sine": lambda phase: math.sin(TAU * phase),
    "triangle": lambda phase: 1 - 4 * abs((phase + 0.25) % 1 - 0.5),
    "square": lambda phase: 1 if phase % 1 < 0.5 else -1,
    "saw": lambda phase: 2 * ((phase + 0.5) % 1) - 1,
}


def slide(value, part):
    return value[0] * (value[1] / value[0]) ** part if isinstance(value, tuple) else value


def round_half_up(value):
    return math.floor(value + 0.5)


def white_noise(count, seed):
    """xorshift32"""
    state, result = seed * 2654435761 % 2 ** 32, []
    for _ in range(count):
        state ^= state << 13 & 0xffffffff
        state ^= state >> 17
        state ^= state << 5 & 0xffffffff
        result.append(state / 2 ** 31 - 1)
    return result


def apply_filter(samples, kind, cutoff, resonance):
    """Biquad filter from the Audio EQ Cookbook, with a cutoff that can move."""
    x1 = x2 = y1 = y2 = 0
    for i, x in enumerate(samples):
        if i % FILTER_STEP == 0:
            angle = TAU * slide(cutoff, i / len(samples)) / RATE
            cos, alpha = math.cos(angle), math.sin(angle) / (2 * resonance)
            a0, a1, a2 = 1 + alpha, -2 * cos, 1 - alpha
            b0, b1, b2 = {"low": ((1 - cos) / 2, 1 - cos, (1 - cos) / 2), "band": (alpha, 0, -alpha)}[kind]
        y = (b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2) / a0
        x2, x1, y2, y1 = x1, x, y1, y
        samples[i] = y


def render_layer(layer, seed):
    length, attack = layer["length"], layer["attack"]
    count = round_half_up(length * RATE)
    decays = [math.exp(-layer["decay"] * max(0, i / RATE - attack) / (length - attack)) for i in range(count)]
    if layer["shape"] == "noise":
        samples = white_noise(count, seed)
    else:
        shape, samples, phase = SHAPES[layer["shape"]], [], 0
        for i in range(count):
            time, moved = i / RATE, phase
            if layer["fm"]:
                ratio, index = layer["fm"]
                moved += index * decays[i] * math.sin(TAU * ratio * phase) / TAU
            samples.append(shape(moved))
            pitch = slide(layer["pitch"], time / length)
            if layer["vibrato"]:
                speed, depth = layer["vibrato"]
                pitch *= 1 + depth * math.sin(TAU * speed * time)
            phase += pitch / RATE
    for kind in ("low", "band"):
        if kind in layer:
            apply_filter(samples, kind, layer[kind], layer.get("resonance", math.sqrt(0.5)))
    fade = min(FADE, length / 4)
    return [sample * decays[i] * min(1, i / RATE / attack) * min(1, (length - i / RATE) / fade) * layer["gain"]
            for i, sample in enumerate(samples)]


def loudness(samples):
    """The RMS of the loudest short window."""
    size = round_half_up(LOUDNESS_WINDOW * RATE)
    total = most = 0
    for i, sample in enumerate(samples):
        total += sample ** 2 - (samples[i - size] ** 2 if i >= size else 0)
        most = max(most, total)
    return math.sqrt(most / size)


def render(level, layers):
    """The samples of a sound as 16-bit numbers."""
    output = [0.0] * (math.ceil(max(layer["at"] + layer["length"] for layer in layers) * RATE) + 1)
    for index, layer in enumerate(layers):
        start = round_half_up(layer["at"] * RATE)
        for i, sample in enumerate(render_layer(layer, index + 1)):
            output[start + i] += sample
    gain = min(level / loudness(output), PEAK / max(map(abs, output)))
    return [round_half_up(sample * gain * FULL_SCALE) for sample in output]


def write_wav(path, samples):
    with wave.open(str(path), "wb") as file:
        file.setnchannels(1)
        file.setsampwidth(SAMPLE_BYTES)
        file.setframerate(RATE)
        file.writeframes(struct.pack(f"<{len(samples)}h", *samples))


def read_wav(path):
    with wave.open(str(path), "rb") as file:
        if (file.getnchannels(), file.getsampwidth(), file.getframerate()) != (1, SAMPLE_BYTES, RATE):
            raise ValueError(f"{path} has a wrong format")
        return struct.unpack(f"<{file.getnframes()}h", file.readframes(file.getnframes()))


def same_sound(first, second):
    """Math libraries can round the last bit in a different way, so one step of difference is correct."""
    return len(first) == len(second) and all(abs(a - b) <= 1 for a, b in zip(first, second))


def main():
    parser = argparse.ArgumentParser(description="Generate the Office sounds.")
    parser.add_argument("directory", nargs="?", type=Path, default=DEFAULT_DIRECTORY)
    parser.add_argument("--check", action="store_true", help="compare the existing files with the generated sounds")
    options = parser.parse_args()
    generated = {f"{name}.wav": render(*sound) for name, sound in SOUNDS.items()}
    if options.check:
        present = {path.name for path in options.directory.glob("*.wav")}
        wrong = present ^ generated.keys()
        wrong |= {name for name in present & generated.keys()
                  if not same_sound(read_wav(options.directory / name), generated[name])}
        if wrong:
            sys.exit(f"Out of date: {', '.join(sorted(wrong))}")
        return
    options.directory.mkdir(parents=True, exist_ok=True)
    for name, samples in generated.items():
        write_wav(options.directory / name, samples)


if __name__ == "__main__":
    main()

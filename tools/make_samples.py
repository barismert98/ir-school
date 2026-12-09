"""Generate helpers/irs_samples.c and .h: example remote presses with made-up codes.

Pulse layouts mirror the encoders in flipperzero-firmware (dev branch):
  lib/infrared/encoder_decoder/nec/infrared_encoder_nec.c    reset, encode_repeat
  lib/infrared/encoder_decoder/sirc/infrared_encoder_sirc.c  reset, encode_repeat
  lib/infrared/encoder_decoder/common/infrared_common_encoder.c  encode_pdwm
The firmware sends its data buffer from bit 0 upwards, so every byte goes out
LSB first. Pulses are microseconds: + is light on, - is light off.

Usage:
  py tools/make_samples.py          write the C files
  py tools/make_samples.py --check  decode every sample and compare the C files
"""

import sys
from pathlib import Path

HELPERS = Path(__file__).resolve().parent.parent / "helpers"
OUTPUT_C = HELPERS / "irs_samples.c"
OUTPUT_H = HELPERS / "irs_samples.h"
PULSES_PER_LINE = 12

# infrared_protocol_nec_i.h
NEC_HEADER_MARK = 9000
NEC_HEADER_SPACE = 4500
NEC_MARK = 560
NEC_ZERO_SPACE = 560
NEC_ONE_SPACE = 1690
NEC_REPEAT_PERIOD = 110000
NEC_REPEAT_MARK = 9000
NEC_REPEAT_SPACE = 2250
NEC_PREAMBLE_TOLERANCE = 200
NEC_BIT_TOLERANCE = 120
HELD_REPEATS = 3
# Darkness longer than any space inside a frame (the header's 4.5 ms is the longest).
NEC_FRAME_GAP_MIN = 2 * NEC_HEADER_SPACE

# infrared_protocol_sirc_i.h
SIRC_HEADER_MARK = 2400
SIRC_SPACE = 600
SIRC_ZERO_MARK = 600
SIRC_ONE_MARK = 1200
SIRC_REPEAT_PERIOD = 45000
SIRC_FRAMES = 3  # INFRARED_SIRC_REPEAT_COUNT_MIN
SIRC_COMMAND_BITS = 7
SIRC_ADDRESS_BITS = 5
SIRC_TOLERANCE = 120
# Far longer than any SIRC space (600 us), far shorter than the gap between frames.
SIRC_FRAME_GAP_MIN = 5000

# A made-up air conditioner: a header no Flipper protocol uses, then 112
# pulse-distance bits sent MSB first. Firmware preambles (mark, space) to avoid.
AC_HEADER_MARK = 6000
AC_HEADER_SPACE = 3000
AC_MARK = 500
AC_ZERO_SPACE = 500
AC_ONE_SPACE = 1500
FIRMWARE_PREAMBLES = [
    (9000, 4500),  # NEC
    (4500, 4500),  # Samsung32
    (4000, 4000),  # RCA
    (8500, 4225),  # Pioneer
    (3456, 1728),  # Kaseikyo
    (2400, 600),  # SIRC
    (2666, 889),  # RC6
]
PREAMBLE_TOLERANCE = 200
AC_STATE = [0xB4, 0x4B, 0x10, 0x18, 0x02, 0x00, 0x30, 0x00, 0x00, 0x81, 0x00, 0x0C, 0x00]
AC_STATE.append(sum(AC_STATE) & 0xFF)  # checksum byte, as many AC remotes end with

# Same codes as core/irs_demo_remote.c so the examples and Fake TV agree.
TV_ADDRESS = 0x2C
TV_POWER = 0x10
TV_VOLUME_UP = 0x11
SONY_ADDRESS = 0x0B
SONY_COMMAND = 0x25


def bits_lsb_first(value, count):
    return [(value >> i) & 1 for i in range(count)]


def bits_msb_first(value, count):
    return [(value >> (count - 1 - i)) & 1 for i in range(count)]


def nec_bits(address, command):
    data = [address, ~address & 0xFF, command, ~command & 0xFF]
    return [bit for byte in data for bit in bits_lsb_first(byte, 8)]


def nec_frame(address, command):
    frame = [NEC_HEADER_MARK, -NEC_HEADER_SPACE]
    for bit in nec_bits(address, command):
        frame += [NEC_MARK, -(NEC_ONE_SPACE if bit else NEC_ZERO_SPACE)]
    return frame + [NEC_MARK]


def nec_held(address, command, repeats):
    """A frame, then repeat codes every 110 ms like infrared_encoder_nec_encode_repeat."""
    frame = nec_frame(address, command)
    pulses = list(frame)
    gap = NEC_REPEAT_PERIOD - sum(abs(p) for p in frame)
    repeat_gap = NEC_REPEAT_PERIOD - NEC_REPEAT_MARK - NEC_REPEAT_SPACE - NEC_MARK
    for _ in range(repeats):
        pulses += [-gap, NEC_REPEAT_MARK, -NEC_REPEAT_SPACE, NEC_MARK]
        gap = repeat_gap
    return pulses


def sirc_pulses(address, command):
    bits = bits_lsb_first(command, SIRC_COMMAND_BITS) + bits_lsb_first(address, SIRC_ADDRESS_BITS)
    frame = [SIRC_HEADER_MARK, -SIRC_SPACE]
    for bit in bits:
        frame += [SIRC_ONE_MARK if bit else SIRC_ZERO_MARK, -SIRC_SPACE]
    frame.pop()  # the last space is part of the gap to the next frame
    gap = SIRC_REPEAT_PERIOD - sum(abs(p) for p in frame)
    pulses = []
    for index in range(SIRC_FRAMES):
        if index:
            pulses.append(-gap)
        pulses += frame
    return pulses


def ac_pulses():
    pulses = [AC_HEADER_MARK, -AC_HEADER_SPACE]
    for byte in AC_STATE:
        for bit in bits_msb_first(byte, 8):
            pulses += [AC_MARK, -(AC_ONE_SPACE if bit else AC_ZERO_SPACE)]
    return pulses + [AC_MARK]


def near(value, target, tolerance):
    return abs(abs(value) - target) <= tolerance


def split_frames(pulses, min_gap):
    frames, current = [], []
    for pulse in pulses:
        if pulse < 0 and -pulse >= min_gap:
            frames.append(current)
            current = []
        else:
            current.append(pulse)
    return frames + [current]


def decode_nec(pulses):
    """Like infrared_decoder_nec_interpret: (address, command, repeat codes) or None."""
    frames = split_frames(pulses, NEC_FRAME_GAP_MIN)
    first = frames[0]
    if not (near(first[0], NEC_HEADER_MARK, NEC_PREAMBLE_TOLERANCE)
            and near(first[1], NEC_HEADER_SPACE, NEC_PREAMBLE_TOLERANCE)):
        return None
    bits = []
    for space in first[3::2]:
        if near(space, NEC_ONE_SPACE, NEC_BIT_TOLERANCE):
            bits.append(1)
        elif near(space, NEC_ZERO_SPACE, NEC_BIT_TOLERANCE):
            bits.append(0)
        else:
            return None
    if len(bits) != 32:
        return None
    data = [sum(bit << i for i, bit in enumerate(bits[n * 8:(n + 1) * 8])) for n in range(4)]
    if data[1] != ~data[0] & 0xFF or data[3] != ~data[2] & 0xFF:
        return None
    repeats = sum(
        1 for frame in frames[1:]
        if len(frame) == 3 and near(frame[0], NEC_REPEAT_MARK, NEC_PREAMBLE_TOLERANCE)
        and near(frame[1], NEC_REPEAT_SPACE, NEC_PREAMBLE_TOLERANCE)
    )
    return data[0], data[2], repeats


def decode_sirc(pulses):
    """Like infrared_decoder_sirc_interpret for 12 bits: (address, command, frames)."""
    frames = split_frames(pulses, SIRC_FRAME_GAP_MIN)
    decoded = set()
    for frame in frames:
        if not near(frame[0], SIRC_HEADER_MARK, SIRC_TOLERANCE * 2):
            return None
        bits = [1 if near(mark, SIRC_ONE_MARK, SIRC_TOLERANCE) else 0 for mark in frame[2::2]]
        if len(bits) != SIRC_COMMAND_BITS + SIRC_ADDRESS_BITS:
            return None
        value = sum(bit << i for i, bit in enumerate(bits))
        decoded.add((value >> SIRC_COMMAND_BITS, value & 0x7F))
    if len(decoded) != 1:
        return None
    address, command = decoded.pop()
    return address, command, len(frames)


def decode_ac(pulses):
    """No firmware preamble may match, and the bits must read back as the state."""
    for mark, space in FIRMWARE_PREAMBLES:
        if near(pulses[0], mark, PREAMBLE_TOLERANCE) and near(pulses[1], space, PREAMBLE_TOLERANCE):
            return None
    bits = [1 if -space > (AC_ZERO_SPACE + AC_ONE_SPACE) // 2 else 0 for space in pulses[3::2]]
    return [sum(bit << (7 - i) for i, bit in enumerate(bits[n:n + 8])) for n in range(0, len(bits), 8)]


# (C enum suffix, C array name, menu title, pulses, decoder, expected decode)
SAMPLES = [
    ("TvVolumeUp", "tv_volume_up", "TV remote: Vol+",
     nec_held(TV_ADDRESS, TV_VOLUME_UP, 0), decode_nec, (TV_ADDRESS, TV_VOLUME_UP, 0)),
    ("TvPower", "tv_power", "TV remote: Power",
     nec_held(TV_ADDRESS, TV_POWER, 0), decode_nec, (TV_ADDRESS, TV_POWER, 0)),
    ("SonyPress", "sony_press", "Sony-style press",
     sirc_pulses(SONY_ADDRESS, SONY_COMMAND), decode_sirc, (SONY_ADDRESS, SONY_COMMAND, SIRC_FRAMES)),
    ("HeldButton", "held_button", "Held button (Vol+)",
     nec_held(TV_ADDRESS, TV_VOLUME_UP, HELD_REPEATS), decode_nec,
     (TV_ADDRESS, TV_VOLUME_UP, HELD_REPEATS)),
    ("AirConditioner", "air_conditioner", "Air conditioner",
     ac_pulses(), decode_ac, AC_STATE),
]


def render_h():
    lines = [
        "/* Generated by tools/make_samples.py. Do not edit by hand. */",
        "#pragma once",
        "",
        "#include <stddef.h>",
        "#include <stdint.h>",
        "",
        "/* Order of the samples in irs_sample_get. */",
        "typedef enum {",
    ]
    lines += [f"    IrsSample{suffix}," for suffix, *_ in SAMPLES]
    lines += [
        "    IrsSampleCount,",
        "} IrsSampleId;",
        "",
        "/* A made-up remote press, stored as the pulses an IR receiver would deliver. */",
        "typedef struct {",
        "    const char* title;",
        "    const int32_t* pulses; /* microseconds; + is light on, - is light off */",
        "    uint16_t pulse_count;",
        "} IrsSample;",
        "",
        "size_t irs_sample_count(void);",
        "const IrsSample* irs_sample_get(size_t index);",
        "",
    ]
    return "\n".join(lines)


def render_c():
    lines = [
        "/* Generated by tools/make_samples.py. Do not edit by hand.",
        " * The codes are made up and belong to no real remote. */",
        '#include "irs_samples.h"',
        "",
        "#define COUNT_OF_PULSES(array) (sizeof(array) / sizeof((array)[0]))",
        "",
        "/* clang-format off */",
    ]
    for _, name, _, pulses, _, _ in SAMPLES:
        lines.append(f"static const int32_t {name}[] = {{")
        for i in range(0, len(pulses), PULSES_PER_LINE):
            lines.append("    " + ", ".join(map(str, pulses[i:i + PULSES_PER_LINE])) + ",")
        lines += ["};", ""]
    lines.append("static const IrsSample samples[IrsSampleCount] = {")
    for _, name, title, *_ in SAMPLES:
        lines.append(f'    {{"{title}", {name}, COUNT_OF_PULSES({name})}},')
    lines += [
        "};",
        "/* clang-format on */",
        "",
        "size_t irs_sample_count(void) {",
        "    return IrsSampleCount;",
        "}",
        "",
        "const IrsSample* irs_sample_get(size_t index) {",
        "    return index < IrsSampleCount ? &samples[index] : NULL;",
        "}",
        "",
    ]
    return "\n".join(lines)


def check():
    failures = 0
    for _, name, _, pulses, decode, expected in SAMPLES:
        decoded = decode(pulses)
        ok = decoded == expected
        failures += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {name}: {len(pulses)} pulses, decoded {decoded}")
    for path, render in ((OUTPUT_C, render_c), (OUTPUT_H, render_h)):
        if not path.exists() or path.read_text(encoding="utf-8") != render():
            failures += 1
            print(f"FAIL {path.name} is missing or out of date, run tools/make_samples.py")
    return failures


if __name__ == "__main__":
    if "--check" in sys.argv:
        sys.exit(1 if check() else 0)
    HELPERS.mkdir(exist_ok=True)
    OUTPUT_C.write_text(render_c(), encoding="utf-8", newline="\n")
    OUTPUT_H.write_text(render_h(), encoding="utf-8", newline="\n")
    print(f"Wrote {OUTPUT_C} and {OUTPUT_H}")

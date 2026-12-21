#!/usr/bin/env python3
"""Generate synthetic fixtures for audio (Phase I).

Members in tests/audio_archive:
  AUDIO.DAT   0x60 volume, 0x61 LOAD_MIDI M004 play, 0x64 WAV_LOAD
              SE_009 slot3 play loop0, 0x65 WAV_PLAY slot3,
              0x66 SE_SETUP SE_010, 0x67 SE_START, 0x63 STOP_MIDI.
  GATED.DAT   FLAG[7]=0 + LOAD_MIDI, FLAG[14]=0 + SE_SETUP/SE_START
              (gates faithful to the pseudocode: request recorded, no sound).
  MISSING.DAT LOAD_MIDI NOPE, WAV_LOAD SE_999, SE_SETUP SE_999,
              SE_START (typed failures, no crash).
  LOOP.DAT    WAV_LOAD SE_009 slot1 play loop=1 + WAV_PLAY loop=1
              (success+loop!=0 does not end the turn, pseudocode 0x40c9c0).

Usage: python3 tools/make_audio_fixtures.py
"""
import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "tests", "audio_archive")
MIDI_OUT = os.path.join(HERE, "..", "tests", "audio_midi_archive")
EFF_OUT = os.path.join(HERE, "..", "tests", "audio_eff_archive")


def make_member(bytecode):
    anchors = [0]
    base = 2 + (len(anchors) + 1) * 2 + 8
    assert 0x1A not in bytecode
    out = struct.pack(">H", base)
    for a in anchors:
        out += struct.pack(">H", a)
    out += struct.pack(">H", 0x000A)
    out += b"ver 1.17"
    out += bytecode + b"\x1a"
    return out


def make_archive(members, path):
    toc_size = 16 * (len(members) + 1)
    offset = 2 + toc_size
    toc = b""
    data = b""
    for name, blob in members:
        toc += name.encode()[:12].ljust(12, b"\x00") + struct.pack("<I", offset)
        data += blob
        offset += len(blob)
    toc += b"\x00" * 12 + struct.pack("<I", offset)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(struct.pack("<H", toc_size) + toc + data)


def ins(op, body=b""):
    return bytes([op, len(body)]) + body


def name_body(name, tail):
    return name.encode() + b"\x00" + tail


def audio_member():
    code = b""
    code += ins(0x60)
    code += ins(0x61, name_body("M004", bytes([0, 0])))
    code += ins(0x64, name_body("SE_009", bytes([0, 0, 0, 0, 0, 0, 3])))
    code += ins(0x65, bytes([0, 0, 0, 0, 0, 3]))
    code += ins(0x66, name_body("SE_010", bytes([0])))
    code += ins(0x67)
    code += ins(0x63)
    code += bytes([0xFF, 0x00])
    return make_member(code)


def gated_member():
    code = b""
    code += ins(0x4D, bytes([7, 0]))    # FLAG[7]=0: MIDI off
    code += ins(0x61, name_body("M004", bytes([0, 0])))
    code += ins(0x4D, bytes([14, 0]))   # FLAG[14]=0: PCM off
    code += ins(0x66, name_body("SE_010", bytes([0])))
    code += ins(0x67)
    code += bytes([0xFF, 0x00])
    return make_member(code)


def missing_member():
    code = b""
    code += ins(0x61, name_body("NOPE", bytes([0, 0])))
    code += ins(0x64, name_body("SE_999", bytes([0, 0, 0, 0, 0, 0, 1])))
    code += ins(0x66, name_body("SE_999", bytes([0])))
    code += ins(0x67)
    code += bytes([0xFF, 0x00])
    return make_member(code)


def loop_member():
    code = b""
    code += ins(0x64, name_body("SE_009", bytes([0, 0, 0, 0, 0, 1, 1])))
    code += ins(0x65, bytes([0, 0, 0, 0, 1, 1]))
    code += bytes([0xFF, 0x00])
    return make_member(code)


def synth_midi():
    """Minimal synthetic SMF (1 note) so the fixture does not depend on
    the real game MIDI in the distribution package."""
    track = (b"\x00\xff\x51\x03\x07\xa1\x20"      # tempo 500000 us
             b"\x00\x90\x3c\x64"                    # note on C4
             b"\x60\x80\x3c\x00"                    # +96 ticks, note off
             b"\x00\xff\x2f\x00")
    return (b"MThd" + struct.pack(">IHHH", 6, 0, 1, 48) +
            b"MTrk" + struct.pack(">I", len(track)) + track)


def synth_wav(samples=2205):
    """Synthetic mono 22050 Hz 16-bit PCM (simple tone)."""
    import math
    data = b"".join(struct.pack(
        "<h", int(8000 * math.sin(2 * math.pi * 440 * i / 22050)))
        for i in range(samples))
    fmt = struct.pack("<HHIIHH", 1, 1, 22050, 44100, 2, 16)
    body = b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt
    body += b"data" + struct.pack("<I", len(data)) + data
    return b"RIFF" + struct.pack("<I", len(body)) + body


if __name__ == "__main__":
    make_archive([
        ("AUDIO.DAT", audio_member()),
        ("GATED.DAT", gated_member()),
        ("MISSING.DAT", missing_member()),
        ("LOOP.DAT", loop_member()),
    ], OUT)
    make_archive([("M004.MID", synth_midi())], MIDI_OUT)
    make_archive([("SE_009.WAV", synth_wav()),
                  ("SE_010.WAV", synth_wav(1102))], EFF_OUT)
    print("wrote", OUT, MIDI_OUT, EFF_OUT)

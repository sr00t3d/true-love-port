#!/usr/bin/env python3
"""Generate synthetic fixtures for the UI/mouse instrumentation (input queue).

Generates linux_port/tests/ui_archive with minimal members exercising:
  WAIT.DAT    PHONE_WINDOW + CHOICE_WINDOW + synchronous 0xad poll
              (display=3, FUN_00404550): hover selects an item, left
              click/Enter confirms (anchor 1, FLAG[1]=1), right
              click/Esc cancels (anchor 2, FLAG[1]=2), hover outside falls
              through to the 0xae sequence and back to the poll.
  STATE5.DAT  same with display=4 (async path FUN_004046f0):
              clicking an item selects the item anchor.
  REGION.DAT  a single 0xae: the wait consumes the positional queue entry.

WAIT/STATE5 anchors: 0 entry, 1 confirm, 2 cancel, 3 item list
(first 0xae), 4 select item 1, 5 select item 2, 6 poll.
Items: region 1 (64,86)-(192,106) anchor 4; region 2 (64,110)-(192,130)
anchor 5; event type 0 index 0 (SYSVAR1 bit 0, set at the start).

Usage: python3 tools/make_ui_fixtures.py
Output: tests/ui_archive
"""
import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "tests", "ui_archive")


def be16(v):
    return struct.pack(">H", v)


def make_member(bytecode, anchors):
    base = 2 + (len(anchors) + 1) * 2 + 8
    assert 0x1A not in bytecode, "bytecode contains 0x1A (record terminator)"
    out = struct.pack(">H", base)
    for a in anchors:
        out += struct.pack(">H", a)
    out += struct.pack(">H", 0x000A)
    out += b"ver 1.17"
    out += bytecode
    out += b"\x1a"
    return out


def make_archive(members, path):
    # Real container: [name12][u32LE absolute start] + nameless
    # sentinel at EOF (correction, report §18).
    toc_size = 16 * (len(members) + 1)
    data_start = 2 + toc_size
    toc = b""
    data = b""
    offset = data_start
    for name, blob in members:
        toc += name.encode()[:12].ljust(12, b"\x00") + struct.pack("<I", offset)
        data += blob
        offset += len(blob)
    toc += b"\x00" * 12 + struct.pack("<I", offset)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(struct.pack("<H", toc_size) + toc + data)
    return path


def poll_member(display_mode):
    code = bytearray()
    anchors = [0] * 7
    # SYSVAR1[0] |= 1 (bit 0 of the regions event)
    code += bytes([0x49, 0x03, 0x00, 0x01, 0x01])
    # PHONE_WINDOW "hello"
    code += bytes([0x70, 0x05]) + b"hello"
    # CHOICE_WINDOW x=24 y=328 "choice"
    body = be16(24) + be16(328) + b"choice"
    code += bytes([0x71, len(body)]) + body
    # display mode (3 = synchronous poll, 4 = state 5)
    code += bytes([0x17, 0x01, display_mode])
    anchors[6] = len(code)  # poll
    # 0xad p1=1 p2=2 list=3 count=2
    code += bytes([0xAD, 0x07]) + be16(1) + be16(2) + be16(3) + bytes([2])
    anchors[3] = len(code)  # list = first 0xae
    # item 1 / region 1 -> anchor 4
    code += bytes([0xAE, 0x0D]) + be16(64) + be16(86) + be16(192) + be16(106) \
        + be16(4) + bytes([0]) + be16(0)
    # item 2 / region 2 -> anchor 5
    code += bytes([0xAE, 0x0D]) + be16(64) + be16(110) + be16(192) + be16(130) \
        + be16(5) + bytes([0]) + be16(0)
    # no match: back to the poll
    code += bytes([0x28, 0x02]) + be16(6)
    anchors[1] = len(code)  # confirm: FLAG[1]=1
    code += bytes([0x4D, 0x02, 0x01, 0x01, 0xFF])
    anchors[2] = len(code)  # cancel: FLAG[1]=2
    code += bytes([0x4D, 0x02, 0x01, 0x02, 0xFF])
    anchors[4] = len(code)  # selection 1: FLAG[2]=1, back to the poll
    code += bytes([0x4D, 0x02, 0x02, 0x01, 0x28, 0x02]) + be16(6)
    anchors[5] = len(code)  # selection 2: FLAG[2]=2, back to the poll
    code += bytes([0x4D, 0x02, 0x02, 0x02, 0x28, 0x02]) + be16(6)
    return make_member(bytes(code), anchors)


def region_member():
    code = bytearray()
    code += bytes([0x49, 0x03, 0x00, 0x01, 0x01])  # SYSVAR1 bit 0
    # 0xae region (64,86)-(192,106) -> anchor 1, event type 0 index 0
    code += bytes([0xAE, 0x0D]) + be16(64) + be16(86) + be16(192) + be16(106) \
        + be16(1) + bytes([0]) + be16(0)
    code += bytes([0xFF])  # no match: end
    anchor1 = len(code)
    code += bytes([0x4D, 0x02, 0x01, 0x01, 0xFF])  # FLAG[1]=1
    return make_member(bytes(code), [0, anchor1])


def bounds_member():
    # 0xac origin (64,86): the 0xae hit-test uses ix=max(0,x1-origin_x),
    # iy=max(0,y1-origin_y) (FUN_0040e8b0). With the origin, mouse (10,10)
    # matches region (64,86)-(192,106); without it, it would fall outside.
    code = bytearray()
    code += bytes([0x49, 0x03, 0x00, 0x01, 0x01])  # SYSVAR1 bit 0
    code += bytes([0xAC, 0x02, 64, 86])             # SET_BOUNDS_MIN
    code += bytes([0xAE, 0x0D]) + be16(64) + be16(86) + be16(192) + be16(106) \
        + be16(1) + bytes([0]) + be16(0)
    code += bytes([0xFF])
    anchor1 = len(code)
    code += bytes([0x4D, 0x02, 0x01, 0x01, 0xFF])  # FLAG[1]=1
    return make_member(bytes(code), [0, anchor1])


def parent_member():
    # The port's parent producer: CHOICE_WINDOW registers the window and
    # UiService pushes the return (next instruction); the 0x13 after the
    # jump comes back here. VAR[1] counts passes: on the 2nd it diverts
    # to the end with FLAG[2]=2. Without the push, 0x13 with an empty stack
    # would land at the end on the 1st pass (VAR[1]=1).
    code = bytearray()
    anchors = [0, 0, 0]
    body = be16(66) + be16(88) + b"opt"
    code += bytes([0x71, len(body)]) + body        # CHOICE_WINDOW
    anchors[1] = len(code)                          # parent return
    code += bytes([0x4C, 0x03, 0x01]) + be16(1)    # VAR[1] += 1
    # IF_VAR_CMP VAR[1] >= 2 -> anchor 2 (end)
    code += bytes([0x44, 0x06, 0x01, 0x02]) + be16(2) + be16(2)
    code += bytes([0x13, 0x00])                     # POP_PARENT_CTX
    anchors[2] = len(code)
    code += bytes([0x4D, 0x02, 0x02, 0x02, 0xFF])  # FLAG[2]=2
    return make_member(bytes(code), anchors)


def warp_member():
    # 0xab CURSOR_WARP x=100 y=50 (FUN_0040e6c0, SetCursorPos), then
    # FLAG[1]=1. Zero occurrences in the corpus; the fixture proves the request.
    code = bytearray()
    code += bytes([0xAB, 0x04]) + be16(100) + be16(50)
    code += bytes([0x4D, 0x02, 0x01, 0x01, 0xFF])
    return make_member(bytes(code), [0])


MEMBERS = [
    ("WAIT.DAT", poll_member(3)),
    ("STATE5.DAT", poll_member(4)),
    ("REGION.DAT", region_member()),
    ("BOUNDS.DAT", bounds_member()),
    ("PARENT.DAT", parent_member()),
    ("WARP.DAT", warp_member()),
]

if __name__ == "__main__":
    path = make_archive(MEMBERS, OUT)
    print("generated:", path, os.path.getsize(path), "bytes, members:",
          ", ".join(n for n, _ in MEMBERS))

#!/usr/bin/env python3
"""Generate synthetic fixtures to test the logical buffer of encoded
records (XOR / ROR-2 / NOT) and anchor translation.

Generates linux_port/tests/enc_archive, a DATE-format container with minimal
hand-written members, plus tests/encx.dat (loose XOR member) and
tests/enc_manifest.json (expected anchors and PCs, for the checker).

Record format (see scripts/tl_dat.py and docs/relatorio.md §4):
  plain: payload + 0x1A (the first 2 payload bytes play the role of
         "magic" for the parser — they are the opcode+len of the 1st instruction).
  xor:   0x89CE + key + payload^key + (0x1A^key)
  ror2:  0x9597 + ROL-2(payload) + ROL-2(0x1A)
  not:   0x97D1 + ~payload + ~0x1A
Anchors are raw offsets relative to the base (bytecodeBase), pointing
at instruction starts *inside* the payloads (after magic/key).
The logical buffer preserves the raw layout (1:1 in-place decoding), so
the same anchor number works in both spaces — that is what the test proves.

Members (all use only opcodes already implemented by ScriptVM):
  PLAIN.DAT  Variant A in 1 plain record (reference oracle).
  ENCX.DAT   Variant A in 1 XOR record  (key 0x5A).
  ENCR.DAT   Variant A in 1 ROR-2 record.
  ENCN.DAT   Variant A in 1 NOT record.
  MIX.DAT    3 records (plain, XOR 0xA5, ROR-2) with 0x28 jumps between them.
  MAIN2.DAT  plain: 0x52 to ENCX2 (XOR) and back with 0x92.
  ENCX2.DAT  XOR: SET_FLAG[6]=3; 0x92.
  NEST.DAT   plain: 0x52 to ENCX3 (XOR, which does 0x52 to ENCN2/NOT).
  ENCX3.DAT  XOR: 0x52 to ENCN2 read from the decoded payload.
  ENCN2.DAT  NOT: SET_FLAG[11]=5; 0x92.

Variant A: SET_FLAG[1]=7; CALL anchor 1; SET_FLAG[2]=9; FF
           (anchor 1): SET_FLAG[3]=5; 0x91; FF

Usage: python3 tools/make_encoded_fixtures.py
"""
import json
import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "tests", "enc_archive")
MANIFEST = os.path.join(HERE, "..", "tests", "enc_manifest.json")

MAGIC = {"xor": 0x89CE, "ror2": 0x9597, "not": 0x97D1}


def rol2(b):
    return ((b << 2) | (b >> 6)) & 0xFF


def encode_byte(b, mode, key):
    if mode == "xor":
        return b ^ key
    if mode == "ror2":
        return rol2(b)
    if mode == "not":
        return (~b) & 0xFF
    return b


def encode_record(payload, mode, key=0):
    """One record: magic [+ key] + encoded payload + encoded 0x1A terminator.
    For plain there is no magic: the payload goes as-is (its first 2 bytes are
    the 'magic' the parser reads)."""
    if mode == "plain":
        return bytes(payload) + b"\x1a"
    out = struct.pack(">H", MAGIC[mode])
    if mode == "xor":
        out += bytes([key])
    out += bytes(encode_byte(b, mode, key) for b in payload)
    out += bytes([encode_byte(0x1A, mode, key)])
    return out


def make_member(records, anchors):
    """records: list of (mode, payload, key).
    anchors: list of (record_index, offset_inside_payload).
    Returns (member_bytes, manifest) where manifest has the base and the anchors
    as raw offsets relative to the base."""
    n = len(anchors)
    base = 2 + (n + 1) * 2 + 8
    out = struct.pack(">H", base)
    # First build the records to learn the raw offsets.
    blobs = [encode_record(p, m, k) for (m, p, k) in records]
    # Raw offset (absolute in the file) where each payload starts.
    pos = base
    payload_start = []
    for (mode, _p, _k), blob in zip(records, blobs):
        hdr = 0 if mode == "plain" else (3 if mode == "xor" else 2)
        payload_start.append(pos + hdr)
        pos += len(blob)
    raw_anchors = []
    for (rec_idx, off_in_payload) in anchors:
        raw_anchors.append(payload_start[rec_idx] + off_in_payload - base)
    for a in raw_anchors:
        out += struct.pack(">H", a)
    out += struct.pack(">H", 0x000A)
    out += b"ver 1.17"
    for blob in blobs:
        out += blob
    assert len(out) == pos, "inconsistent layout"
    manifest = {"base": base, "anchors": raw_anchors,
                "anchor_pcs": [base + a for a in raw_anchors]}
    return out, manifest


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


# Variant A: CALL to anchor 1 and return with 0x91.
VAR_A = bytes([
    0x4D, 0x02, 0x01, 0x07,        # SET_FLAG FLAG[1]=7
    0x2B, 0x02, 0x00, 0x01,        # CALL_EVENT anchor 1
    0x4D, 0x02, 0x02, 0x09,        # SET_FLAG FLAG[2]=9
    0xFF,                          # halt
])
VAR_A_TAIL = bytes([
    0x4D, 0x02, 0x03, 0x05,        # SET_FLAG FLAG[3]=5
    0x91, 0x00,                    # VM_RETURN
    0xFF,
])
# Anchor 1 points at the start of the tail, inside the same payload.
VAR_A_ANCHORS = [(0, 0), (0, len(VAR_A))]

# MIX: 0x28 jumps between records of different modes.
MIX_REC0 = bytes([
    0x4D, 0x02, 0x01, 0x07,        # SET_FLAG FLAG[1]=7
    0x28, 0x02, 0x00, 0x01,        # JUMP_ANCHOR 1 (XOR record)
])
MIX_REC1 = bytes([
    0x4D, 0x02, 0x03, 0x05,        # SET_FLAG FLAG[3]=5
    0x28, 0x02, 0x00, 0x02,        # JUMP_ANCHOR 2 (ROR-2 record)
])
MIX_REC2 = bytes([
    0x4D, 0x02, 0x02, 0x09,        # SET_FLAG FLAG[2]=9
    0xFF,
])
MIX_ANCHORS = [(0, 0), (1, 0), (2, 0)]


def op52(name):
    body = name.encode() + b"\x00"
    return bytes([0x52, len(body)]) + body


MEMBERS = {}
MANIFESTS = {}


def add(name, records, anchors):
    blob, mani = make_member(records, anchors)
    MEMBERS[name] = blob
    MANIFESTS[name] = mani


add("PLAIN.DAT", [("plain", VAR_A + VAR_A_TAIL, 0)], VAR_A_ANCHORS)
add("ENCX.DAT", [("xor", VAR_A + VAR_A_TAIL, 0x5A)], VAR_A_ANCHORS)
add("ENCR.DAT", [("ror2", VAR_A + VAR_A_TAIL, 0)], VAR_A_ANCHORS)
add("ENCN.DAT", [("not", VAR_A + VAR_A_TAIL, 0)], VAR_A_ANCHORS)
add("MIX.DAT", [("plain", MIX_REC0, 0), ("xor", MIX_REC1, 0xA5),
                ("ror2", MIX_REC2, 0)], MIX_ANCHORS)
add("MAIN2.DAT", [("plain", bytes([0x4D, 0x02, 0x04, 0x01]) + op52("ENCX2") +
                   bytes([0x4D, 0x02, 0x05, 0x02, 0xFF]), 0)], [(0, 0)])
add("ENCX2.DAT", [("xor", bytes([0x4D, 0x02, 0x06, 0x03, 0x92, 0x00, 0xFF]), 0x3C)],
    [(0, 0)])
add("NEST.DAT", [("plain", bytes([0x4D, 0x02, 0x07, 0x01]) + op52("ENCX3") +
                  bytes([0x4D, 0x02, 0x08, 0x02, 0xFF]), 0)], [(0, 0)])
add("ENCX3.DAT", [("xor", bytes([0x4D, 0x02, 0x09, 0x03]) + op52("ENCN2") +
                   bytes([0x4D, 0x02, 0x0A, 0x04, 0x92, 0x00, 0xFF]), 0x77)],
    [(0, 0)])
add("ENCN2.DAT", [("not", bytes([0x4D, 0x02, 0x0B, 0x05, 0x92, 0x00, 0xFF]), 0)],
    [(0, 0)])

if __name__ == "__main__":
    path = make_archive(list(MEMBERS.items()), OUT)
    print("generated:", path, os.path.getsize(path), "bytes, members:",
          ", ".join(MEMBERS))
    raw = os.path.join(HERE, "..", "tests", "encx.dat")
    with open(raw, "wb") as f:
        f.write(MEMBERS["ENCX.DAT"])
    print("generated:", raw)
    with open(MANIFEST, "w") as f:
        json.dump(MANIFESTS, f, indent=1, sort_keys=True)
    print("generated:", MANIFEST)

#!/usr/bin/env python3
"""Gera fixtures sintéticas para savebuf/END (0x53/0x54, FUN_00409e00/409f70).

Semântica cravada nos pseudos + varredura de chamadores E8 no binário:
  refresh do END (FUN_00409e00): ctor da VM (0x409166), 0x53 mode!=1,2
    (0x40c711) e 0x54 mode 0 (0x40c7bf). LOAD_GAME não faz refresh.
  escrita do END (FUN_00409f70): único chamador 0x40c75e, no fim do
    handler do 0x53 (todos os modos, exceto refresh falho em mode!=1,2).
    SAVE_GAME nunca escreve o END. OPEN_EXISTING: END ausente não é criado.

Membros (tests/savebuf_archive), base variável conforme nº de âncoras:
  BOOT54.DAT  0x54 mode1 idx5 exp0x77 -> âncora1 (FLAG[2]=1); senão FLAG[1]=1
  REF54.DAT   idem com 0x54 mode0 (refresh antes de comparar)
  W53M0/M1/M2/M3.DAT  0x53 mode N idx5 value; FF
  SAVE23.DAT  0x23 slot0 C=0; FF
  LOAD24.DAT  0x24 slot0 C=1; FF
  KEEPBUF.DAT 0x53 mode1 idx7=0x5A; 0x24 slot0 C=1; FF

Uso: python3 tools/make_savebuf_fixtures.py
Saída: tests/savebuf_archive
"""
import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
OUT = os.path.join(ROOT, "tests", "savebuf_archive")


def make_member(bytecode, anchors=(0,)):
    assert 0x1A not in bytecode, "bytecode contém 0x1A (terminador)"
    base = 2 + (len(anchors) + 1) * 2 + 8
    out = struct.pack(">H", base)
    for a in anchors:
        out += struct.pack(">H", a)
    out += struct.pack(">H", 0x000A)
    out += b"ver 1.17"
    out += bytecode
    out += b"\x1a"
    return out


def make_archive(members, path):
    # Container real: [nome12][u32LE start absoluto] + sentinela sem
    # nome em EOF (correção, relatorio §18).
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


def branch54(mode):
    # 0x54 (7B) -> âncora1 @12; FLAG[1]=1 (4B) @7; FF @11; FLAG[2]=1 @12; FF
    return make_member(bytes([
        0x54, 0x05, mode, 0x05, 0x77, 0x00, 0x01,
        0x4D, 0x02, 0x01, 0x01,
        0xFF,
        0x4D, 0x02, 0x02, 0x01,
        0xFF,
    ]), anchors=(0, 12))


MEMBERS = [
    ("BOOT54.DAT", branch54(1)),
    ("REF54.DAT", branch54(0)),
    ("W53M0.DAT", make_member(bytes([0x53, 0x03, 0x00, 0x05, 0x11, 0xFF]))),
    ("W53M1.DAT", make_member(bytes([0x53, 0x03, 0x01, 0x05, 0x22, 0xFF]))),
    ("W53M2.DAT", make_member(bytes([0x53, 0x03, 0x02, 0x05, 0x33, 0xFF]))),
    ("W53M3.DAT", make_member(bytes([0x53, 0x03, 0x03, 0x05, 0x44, 0xFF]))),
    ("SAVE23.DAT", make_member(bytes([0x23, 0x03, 0x01, 0x01, 0x00, 0xFF]))),
    ("LOAD24.DAT", make_member(bytes([0x24, 0x03, 0x01, 0x01, 0x01, 0xFF]))),
    ("KEEPBUF.DAT", make_member(bytes([
        0x53, 0x03, 0x01, 0x07, 0x5A,
        0x24, 0x03, 0x01, 0x01, 0x01,
        0xFF,
    ]))),
]

if __name__ == "__main__":
    path = make_archive(MEMBERS, OUT)
    print("gerado:", path, os.path.getsize(path), "bytes, membros:",
          [m[0] for m in MEMBERS])

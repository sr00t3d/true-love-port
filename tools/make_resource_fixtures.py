#!/usr/bin/env python3
"""Gera linux_port/tests/resource_archive: container sintético da Fase F.

Membros:
  TEST.MRS    4x2, pixels [0,1,2,3,3,2,1,0], paleta conhecida, footer count=0
  FX.MRS      16x16 sólido + footer FX count=1 (desc/LUT conhecidos)
  TEST.MID    SMF formato 0, 1 track, division 48
  SE_999.WAV  RIFF PCM mono 22050 Hz 16-bit, 100 amostras
  NAME_T.DAT  nametable ROR-2 com 3 rótulos
  TRUNC.MRS   truncado (menor que header+paleta)
  BADBYTE.MRS byte [3] inválido
  BADDIM.MRS  largura 0
  BAD.MID     sem MThd
  BAD.WAV     sem RIFF

Container no formato real: [nome12][u32LE start absoluto] + sentinela
sem nome em EOF (relatorio §18).
"""
import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "tests", "resource_archive")


def make_archive(members, path):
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


def mrs(w, h, pixels, special=(10, 20, 30), footer=b"\x00", byte3=0):
    out = bytearray(b"CD\x00") + bytes([byte3])
    out += struct.pack("<HHHH", w, h, 0, 0)
    out += bytes(special)
    for i in range(246):
        out += bytes([i & 0xFF, (i + 1) & 0xFF, (i + 2) & 0xFF])
    out += b"\x00" * 27
    # Um token literal com todos os pixels (n <= 63) ou runs sólidos.
    if len(pixels) <= 63:
        out.append(len(pixels))
        out += bytes(pixels)
    else:
        # literal do primeiro pixel + runs sólidos do restante (cor igual);
        # run: flag 0x40 + ext b => count = b + 0x40 + 1 (máx. 320)
        out += bytes([1, pixels[0]])
        rest = len(pixels) - 1
        while rest:
            chunk = min(rest, 320)
            if chunk <= 64:
                out.append(0x40 + chunk - 1)
            else:
                out += bytes([0x40, chunk - 0x41])
            rest -= chunk
    out += footer
    return bytes(out)


def fx_footer():
    desc = bytearray(20)
    desc[0] = 1          # enabled
    desc[1] = 12         # step limit
    struct.pack_into(">HHHH", desc, 12, 336, 56, 9, 64)
    lut = b"".join(struct.pack(">HB", k, 10) for k in range(16))
    return bytes(desc) + lut + b"\x00" * 60 + b"\x01"


def midi():
    track = b"\x00\xff\x2f\x00"  # delta 0, end-of-track
    return (b"MThd" + struct.pack(">IHHH", 6, 0, 1, 48) +
            b"MTrk" + struct.pack(">I", len(track)) + track)


def wav(samples=100):
    data = b"\x00\x00" * samples
    fmt = struct.pack("<HHIIHH", 1, 1, 22050, 44100, 2, 16)
    body = b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt
    body += b"data" + struct.pack("<I", len(data)) + data
    return b"RIFF" + struct.pack("<I", len(body)) + body


def nametable(labels):
    out = bytearray(b"\x95\x97")
    for label in labels:
        for ch in label:
            out.append(0x80 if ch == " " else ((ord(ch) << 2) | (ord(ch) >> 6)) & 0xFF)
        out.append(0)
    return bytes(out)


MEMBERS = [
    ("TEST.MRS", mrs(4, 2, [0, 1, 2, 3, 3, 2, 1, 0])),
    ("FX.MRS", mrs(16, 16, [5] * 256, footer=fx_footer())),
    ("TEST.MID", midi()),
    ("SE_999.WAV", wav()),
    ("NAME_T.DAT", nametable(["alpha", "beta gamma", "delta"])),
    ("TRUNC.MRS", b"CD\x00\x00\x04\x00"),
    ("BADBYTE.MRS", mrs(1, 1, [1], byte3=9)),
    ("BADDIM.MRS", mrs(0, 2, [])),
    ("BAD.MID", b"NOPE" + b"\x00" * 20),
    ("BAD.WAV", b"NOPE" + b"\x00" * 40),
]

if __name__ == "__main__":
    path = make_archive(MEMBERS, OUT)
    print("gerado:", path, os.path.getsize(path), "bytes, membros:",
          [m[0] for m in MEMBERS])

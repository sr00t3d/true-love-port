#!/usr/bin/env python3
"""Gera fixtures sintéticas para testar a troca multi-membro (0x50/0x51/0x52/0x92).

Gera linux_port/tests/ctx_archive, um container no formato DATE com membros
mínimos escritos à mão. Cada membro tem um único evento (âncora 0) e usa só
opcodes já implementados pela ScriptVM, para isolar o teste na troca de
contexto. Nenhum byte 0x1A aparece no bytecode (é o terminador de registro).

Membros:
  MAIN.DAT   SET_FLAG[1]=7; 0x52 ALT; SET_FLAG[2]=9; FF
             (A -> B -> A; o retorno deve executar o SET_FLAG[2])
  ALT.DAT    SET_FLAG[3]=5; 0x52 ALT2; SET_FLAG[4]=6; 0x92; FF
             (aninhamento A -> B -> C -> B -> A)
  ALT2.DAT   SET_FLAG[5]=3; 0x92; FF
  ALT3.DAT   SET_FLAG[6]=2; 0x91; FF
             (0x91 com a pilha CALL vazia: prova que 0x50/0x51 a limparam)
  NOPE.DAT   SET_FLAG[1]=1; 0x52 MISSING; FF
             (membro ausente: o loader original retorna 0 -> fim de script)
  ORPHAN.DAT 0x92; FF
             (0x92 sem 0x52 anterior: erro explícito, sem salto para PC velho)
  RESET.DAT  0x50 ALT3; FF
  RESET51.DAT 0x51 ALT3; FF

Uso: python3 tools/make_ctx_fixtures.py
Saída: tests/ctx_archive
"""
import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "tests", "ctx_archive")


def make_member(bytecode):
    """Monta um .DAT mínimo: base, 1 âncora (0), 'ver 1.17', 1 registro plain."""
    anchors = [0]
    base = 2 + (len(anchors) + 1) * 2 + 8
    assert 0x1A not in bytecode, "bytecode contém 0x1A (terminador de registro)"
    out = struct.pack(">H", base)
    for a in anchors:
        out += struct.pack(">H", a)
    out += struct.pack(">H", 0x000A)
    out += b"ver 1.17"
    out += bytecode
    out += b"\x1a"
    return out


def make_archive(members, path):
    """members: lista de (nome, bytes). Container DATE: TOC u16LE + entradas."""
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


MEMBERS = [
    ("MAIN.DAT", make_member(bytes([
        0x4D, 0x02, 0x01, 0x07,              # SET_FLAG FLAG[1]=7
        0x52, 0x05, 0x41, 0x4C, 0x54, 0, 0,  # 0x52 "ALT"
        0x4D, 0x02, 0x02, 0x09,              # SET_FLAG FLAG[2]=9
        0xFF,                                # halt
    ]))),
    ("ALT.DAT", make_member(bytes([
        0x4D, 0x02, 0x03, 0x05,                    # SET_FLAG FLAG[3]=5
        0x52, 0x06, 0x41, 0x4C, 0x54, 0x32, 0, 0,  # 0x52 "ALT2"
        0x4D, 0x02, 0x04, 0x06,                    # SET_FLAG FLAG[4]=6
        0x92, 0x00,                                # 0x92 retorna a MAIN
        0xFF,
    ]))),
    ("ALT2.DAT", make_member(bytes([
        0x4D, 0x02, 0x05, 0x03,  # SET_FLAG FLAG[5]=3
        0x92, 0x00,              # 0x92 retorna a ALT
        0xFF,
    ]))),
    ("ALT3.DAT", make_member(bytes([
        0x4D, 0x02, 0x06, 0x02,  # SET_FLAG FLAG[6]=2
        0x91, 0x00,              # 0x91 com pilha CALL vazia -> erro
        0xFF,
    ]))),
    ("NOPE.DAT", make_member(bytes([
        0x4D, 0x02, 0x01, 0x01,                          # SET_FLAG FLAG[1]=1
        0x52, 0x09, 0x4D, 0x49, 0x53, 0x53, 0x49, 0x4E,  # 0x52 "MISSING"
        0x47, 0, 0,
        0xFF,
    ]))),
    ("ORPHAN.DAT", make_member(bytes([
        0x92, 0x00,  # 0x92 sem contexto salvo -> erro
        0xFF,
    ]))),
    ("RESET.DAT", make_member(bytes([
        0x50, 0x06, 0x41, 0x4C, 0x54, 0x33, 0, 0,  # 0x50 "ALT3"
        0xFF,
    ]))),
    ("RESET51.DAT", make_member(bytes([
        0x51, 0x06, 0x41, 0x4C, 0x54, 0x33, 0, 0,  # 0x51 "ALT3"
        0xFF,
    ]))),
    # Nametable crua (95 97 + rótulos ROR-2) e um membro que tenta trocar para
    # ela: o loader aceita os bytes, mas não é script executável.
    ("NAME.DAT", bytes([0x95, 0x97]) + b"\x00\x00"),
    ("NOLOAD.DAT", make_member(bytes([
        0x52, 0x06, 0x4E, 0x41, 0x4D, 0x45, 0, 0,  # 0x52 "NAME"
        0xFF,
    ]))),
]

if __name__ == "__main__":
    path = make_archive(MEMBERS, OUT)
    print("gerado:", path, os.path.getsize(path), "bytes, membros:",
          ", ".join(n for n, _ in MEMBERS))
    # O membro MAIN também como arquivo .DAT solto, para testar o comportamento
    # sem carregador (ContextChange, como antes).
    raw = os.path.join(HERE, "..", "tests", "ctx_main.dat")
    with open(raw, "wb") as f:
        f.write(dict(MEMBERS)["MAIN.DAT"])
    print("gerado:", raw)

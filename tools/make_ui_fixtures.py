#!/usr/bin/env python3
"""Gera fixtures sintéticas para a instrumentação UI/mouse (fila de input).

Gera linux_port/tests/ui_archive com membros mínimos que exercitam:
  WAIT.DAT    PHONE_WINDOW + CHOICE_WINDOW + poll 0xad síncrono
              (display=3, FUN_00404550): hover seleciona item, clique
              esquerdo/Enter confirma (âncora 1, FLAG[1]=1), clique
              direito/Esc cancela (âncora 2, FLAG[1]=2), hover fora cai
              para a sequência 0xae e volta ao poll.
  STATE5.DAT  idem com display=4 (caminho assíncrono FUN_004046f0):
              clique sobre o item seleciona a âncora do item.
  REGION.DAT  só um 0xae: a espera consome a entrada posicional da fila.

Âncoras de WAIT/STATE5: 0 entrada, 1 confirmar, 2 cancelar, 3 lista de
itens (primeiro 0xae), 4 seleção item 1, 5 seleção item 2, 6 poll.
Itens: região 1 (64,86)-(192,106) âncora 4; região 2 (64,110)-(192,130)
âncora 5; evento tipo 0 índice 0 (SYSVAR1 bit 0, ligado no início).

Uso: python3 tools/make_ui_fixtures.py
Saída: tests/ui_archive
"""
import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "tests", "ui_archive")


def be16(v):
    return struct.pack(">H", v)


def make_member(bytecode, anchors):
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


def poll_member(display_mode):
    code = bytearray()
    anchors = [0] * 7
    # SYSVAR1[0] |= 1 (bit 0 do evento das regiões)
    code += bytes([0x49, 0x03, 0x00, 0x01, 0x01])
    # PHONE_WINDOW "hello"
    code += bytes([0x70, 0x05]) + b"hello"
    # CHOICE_WINDOW x=24 y=328 "choice"
    body = be16(24) + be16(328) + b"choice"
    code += bytes([0x71, len(body)]) + body
    # display mode (3 = poll síncrono, 4 = estado 5)
    code += bytes([0x17, 0x01, display_mode])
    anchors[6] = len(code)  # poll
    # 0xad p1=1 p2=2 list=3 count=2
    code += bytes([0xAD, 0x07]) + be16(1) + be16(2) + be16(3) + bytes([2])
    anchors[3] = len(code)  # lista = primeiro 0xae
    # item 1 / região 1 -> âncora 4
    code += bytes([0xAE, 0x0D]) + be16(64) + be16(86) + be16(192) + be16(106) \
        + be16(4) + bytes([0]) + be16(0)
    # item 2 / região 2 -> âncora 5
    code += bytes([0xAE, 0x0D]) + be16(64) + be16(110) + be16(192) + be16(130) \
        + be16(5) + bytes([0]) + be16(0)
    # sem match: volta ao poll
    code += bytes([0x28, 0x02]) + be16(6)
    anchors[1] = len(code)  # confirmar: FLAG[1]=1
    code += bytes([0x4D, 0x02, 0x01, 0x01, 0xFF])
    anchors[2] = len(code)  # cancelar: FLAG[1]=2
    code += bytes([0x4D, 0x02, 0x01, 0x02, 0xFF])
    anchors[4] = len(code)  # seleção 1: FLAG[2]=1, volta ao poll
    code += bytes([0x4D, 0x02, 0x02, 0x01, 0x28, 0x02]) + be16(6)
    anchors[5] = len(code)  # seleção 2: FLAG[2]=2, volta ao poll
    code += bytes([0x4D, 0x02, 0x02, 0x02, 0x28, 0x02]) + be16(6)
    return make_member(bytes(code), anchors)


def region_member():
    code = bytearray()
    code += bytes([0x49, 0x03, 0x00, 0x01, 0x01])  # SYSVAR1 bit 0
    # 0xae região (64,86)-(192,106) -> âncora 1, evento tipo 0 índice 0
    code += bytes([0xAE, 0x0D]) + be16(64) + be16(86) + be16(192) + be16(106) \
        + be16(1) + bytes([0]) + be16(0)
    code += bytes([0xFF])  # sem match: fim
    anchor1 = len(code)
    code += bytes([0x4D, 0x02, 0x01, 0x01, 0xFF])  # FLAG[1]=1
    return make_member(bytes(code), [0, anchor1])


def bounds_member():
    # 0xac origem (64,86): o hit-test 0xae usa ix=max(0,x1-origem_x),
    # iy=max(0,y1-origem_y) (FUN_0040e8b0). Com origem, mouse (10,10)
    # casa na região (64,86)-(192,106); sem origem, ficaria fora.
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
    # Produtor parental do port: CHOICE_WINDOW registra a janela e o
    # UiService empurra o retorno (instrução seguinte); o 0x13 depois
    # do salto volta para cá. VAR[1] conta as passagens: na 2ª, desvia
    # para o fim com FLAG[2]=2. Sem o push, o 0x13 com pilha vazia
    # cairia no fim na 1ª passagem (VAR[1]=1).
    code = bytearray()
    anchors = [0, 0, 0]
    body = be16(66) + be16(88) + b"opt"
    code += bytes([0x71, len(body)]) + body        # CHOICE_WINDOW
    anchors[1] = len(code)                          # retorno parental
    code += bytes([0x4C, 0x03, 0x01]) + be16(1)    # VAR[1] += 1
    # IF_VAR_CMP VAR[1] >= 2 -> âncora 2 (fim)
    code += bytes([0x44, 0x06, 0x01, 0x02]) + be16(2) + be16(2)
    code += bytes([0x13, 0x00])                     # POP_PARENT_CTX
    anchors[2] = len(code)
    code += bytes([0x4D, 0x02, 0x02, 0x02, 0xFF])  # FLAG[2]=2
    return make_member(bytes(code), anchors)


def warp_member():
    # 0xab CURSOR_WARP x=100 y=50 (FUN_0040e6c0, SetCursorPos), depois
    # FLAG[1]=1. Zero ocorrências no corpus; fixture prova o pedido.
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
    print("gerado:", path, os.path.getsize(path), "bytes, membros:",
          ", ".join(n for n, _ in MEMBERS))

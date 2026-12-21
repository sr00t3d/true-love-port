#!/usr/bin/env python3
"""Appends the TLPL1 payload to the end of a converter/updater .exe.

Usage: montar_payload.py <exe> <prefix>=<folder-or-file> [...]
Each file is stored as <prefix>/<relative-path>. The payload only
carries the port engine, templates and tools — never original game
files (DATE/DATG/MRS/MIDI/EFF/SAVE/END are refused).
"""
import os
import struct
import sys

PROIBIDOS = {"DATE", "DATG", "MRS", "MIDI", "EFF", "SAVE", "END"}


def coletar(prefixo, caminho):
    itens = []
    if os.path.isfile(caminho):
        itens.append((f"{prefixo}/{os.path.basename(caminho)}", caminho))
    else:
        for base, _dirs, arquivos in os.walk(caminho):
            for nome in sorted(arquivos):
                full = os.path.join(base, nome)
                rel = os.path.relpath(full, caminho).replace(os.sep, "/")
                itens.append((f"{prefixo}/{rel}", full))
    for nome, _full in itens:
        if os.path.basename(nome) in PROIBIDOS:
            raise SystemExit(f"REFUSED: game file in payload: {nome}")
    return itens


def main():
    exe = sys.argv[1]
    itens = []
    for arg in sys.argv[2:]:
        prefixo, caminho = arg.split("=", 1)
        itens.extend(coletar(prefixo, caminho))
    with open(exe, "ab") as f:
        offset = f.tell()
        for nome, caminho in itens:
            dados = open(caminho, "rb").read()
            nome_b = nome.encode()
            f.write(struct.pack("<I", len(nome_b)))
            f.write(nome_b)
            f.write(struct.pack("<Q", len(dados)))
            f.write(dados)
            print(f"  payload: {nome} ({len(dados)} bytes)")
        f.write(struct.pack("<Q", offset))
        f.write(b"TLPL1END")
    print(f"{exe}: payload with {len(itens)} items starting at {offset}")


if __name__ == "__main__":
    main()

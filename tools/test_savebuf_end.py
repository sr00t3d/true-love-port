#!/usr/bin/env python3
"""Verifica savebuf refresh + trigger de escrita do END.

Evidência do engine: pseudos FUN_0040c6d0 (0x53), FUN_0040c780 (0x54),
FUN_00409e00 (refresh), FUN_00409f70 (escrita), FUN_0040a6b0 (0x23),
FUN_0040a980 (0x24) + varredura de chamadores E8 no T_LOVE95.EXE:
  refresh: 0x409166 (ctor), 0x40c711 (0x53), 0x40c7bf (0x54 mode 0)
  escrita: só 0x40c75e (fim do 0x53) — 0x23 nunca escreve o END,
           0x24 nunca faz refresh, END ausente não é criado
           (OPEN_EXISTING), refresh falho no 0x53 mode!=1,2 aborta
           sem persistir e no 0x54 mode 0 é ignorado.

Todos os casos usam cópias/arquivos novos em tempfile; o SAVE/END
originais nunca são tocados.

Uso: python3 tools/make_savebuf_fixtures.py
     cmake --build build -j2
     python3 tools/test_savebuf_end.py
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
BIN = os.path.join(ROOT, "build", "truelove_dat_inspect")
ARCHIVE = os.path.join(ROOT, "tests", "savebuf_archive")


def run(args, timeout=60):
    p = subprocess.run(args, capture_output=True, text=True, timeout=timeout)
    return p.returncode, p.stdout + p.stderr


def flow(member, save=None, end=None):
    args = [BIN, ARCHIVE, "--member", member, "--flow", "0", "--skip-ui"]
    if save:
        args += ["--save-file", save]
    if end:
        args += ["--save-end", end]
    return run(args)


def pattern():
    b = bytearray((i * 7 + 3) & 0xFF for i in range(256))
    b[5] = 0x77
    b[6] = 0x66
    return bytes(b)


def write(path, data):
    with open(path, "wb") as f:
        f.write(data)


def read(path):
    with open(path, "rb") as f:
        return f.read()


def flags(out):
    m = re.search(r"\n  flag=\[([0-9, ]*)\]", out)
    return [int(x) for x in m.group(1).split(",")] if m else None


def savebuf(out):
    m = re.search(r"\n  savebuf=\[([0-9, ]*)\]", out)
    return [int(x) for x in m.group(1).split(",")] if m else None


def check(name, ok, detail=""):
    print(("PASS " if ok else "FAIL ") + name +
          ((" — " + detail) if detail and not ok else ""))
    return ok


def case_boot_and_refresh54(tmp):
    ok = True
    for member, note in (("BOOT54.DAT", "ctor"), ("REF54.DAT", "0x54 mode0")):
        end = os.path.join(tmp, "END_" + member)
        write(end, pattern())
        rc, out = flow(member, end=end)
        fl = flags(out)
        if not fl or fl[2] != 1 or fl[1] != 0:
            print("FAIL boot_and_refresh54 %s: flag=%r" % (note, fl)); ok = False
        if read(end) != pattern() or os.path.exists(end + ".bak"):
            print("FAIL boot_and_refresh54 %s: END modificado pelo 0x54" % note); ok = False
    # REF54 sem END: refresh falha, é ignorado, compara buffer zerado.
    end = os.path.join(tmp, "END_absent")
    rc, out = flow("REF54.DAT", end=end)
    fl = flags(out)
    if not fl or fl[1] != 1 or "refresh=falhou-ignorado" not in out:
        print("FAIL boot_and_refresh54 ausente: flag=%r" % (fl,)); ok = False
    if os.path.exists(end):
        print("FAIL boot_and_refresh54 ausente: END foi criado"); ok = False
    return check("boot_and_refresh54", ok)


def case_write53_modes(tmp):
    ok = True
    for member, want5, note in (("W53M0.DAT", 0x11, "mode0 refresh+write"),
                                ("W53M1.DAT", 0x22, "mode1 write"),
                                ("W53M3.DAT", 0x44, "mode3 refresh+write")):
        end = os.path.join(tmp, "END_" + member)
        write(end, pattern())
        rc, out = flow(member, end=end)
        data = read(end)
        if data[5] != want5 or data[6] != 0x66 or len(data) != 256:
            print("FAIL write53_modes %s: END[5]=%#x END[6]=%#x len=%d"
                  % (note, data[5], data[6], len(data))); ok = False
        if not os.path.exists(end + ".bak") or read(end + ".bak") != pattern():
            print("FAIL write53_modes %s: .bak != END anterior" % note); ok = False
        if "END persistido" not in out:
            print("FAIL write53_modes %s: sem 'END persistido'" % note); ok = False
    # mode2 commit-only: RAM intacta, mas o END é reescrito (.bak prova).
    end = os.path.join(tmp, "END_W53M2")
    write(end, pattern())
    rc, out = flow("W53M2.DAT", end=end)
    if read(end) != pattern():
        print("FAIL write53_modes mode2: END mudou"); ok = False
    if not os.path.exists(end + ".bak") or read(end + ".bak") != pattern():
        print("FAIL write53_modes mode2: sem reescrita (.bak ausente)"); ok = False
    if "commit-only" not in out or "END persistido" not in out:
        print("FAIL write53_modes mode2: detalhe inesperado"); ok = False
    return check("write53_modes", ok)


def case_write53_absent(tmp):
    ok = True
    # mode1/mode2 sem END: persistência falha (OPEN_EXISTING), nada criado.
    for member, want_buf in (("W53M1.DAT", 0x22), ("W53M2.DAT", 0x77)):
        end = os.path.join(tmp, "END_abs_" + member)
        rc, out = flow(member, end=end)
        if os.path.exists(end):
            print("FAIL write53_absent %s: END criado" % member); ok = False
        if "END não persistido" not in out:
            print("FAIL write53_absent %s: sem diagnóstico" % member); ok = False
        sb = savebuf(out)
        # mode1 grava na RAM (0x22); mode2 não grava (buffer zerado, não 0x77)
        want = want_buf if member == "W53M1.DAT" else 0
        if not sb or sb[5] != want:
            print("FAIL write53_absent %s: savebuf[5]=%r esperado %r"
                  % (member, sb[5] if sb else None, want)); ok = False
    # mode0/mode3 sem END: refresh falha -> aborta sem escrever/persistir.
    for member in ("W53M0.DAT", "W53M3.DAT"):
        end = os.path.join(tmp, "END_abs_" + member)
        rc, out = flow(member, end=end)
        if os.path.exists(end):
            print("FAIL write53_absent %s: END criado" % member); ok = False
        if "refresh do END falhou" not in out or "aborta sem escrever" not in out:
            print("FAIL write53_absent %s: sem abort diagnóstico" % member); ok = False
        sb = savebuf(out)
        if not sb or sb[5] != 0:
            print("FAIL write53_absent %s: savebuf[5] escrito apesar do abort" % member)
            ok = False
    return check("write53_absent", ok)


def case_save23_load24(tmp):
    ok = True
    save = os.path.join(tmp, "SAVE")
    end = os.path.join(tmp, "END")
    write(end, pattern())
    rc, out = flow("SAVE23.DAT", save=save, end=end)
    if "SAVE_GAME slot 0 gravado" not in out:
        print("FAIL save23_load24: slot não gravado"); ok = False
    if read(end) != pattern() or os.path.exists(end + ".bak"):
        print("FAIL save23_load24: 0x23 escreveu o END"); ok = False
    # 0x23 com END ausente também não cria.
    end2 = os.path.join(tmp, "END2")
    rc, out = flow("SAVE23.DAT", save=save, end=end2)
    if os.path.exists(end2):
        print("FAIL save23_load24: 0x23 criou END ausente"); ok = False
    # LOAD24: não escreve nem faz refresh do END.
    rc, out = flow("LOAD24.DAT", save=save, end=end)
    if read(end) != pattern() or os.path.exists(end + ".bak"):
        print("FAIL save23_load24: 0x24 tocou o END"); ok = False
    # Savebuf em memória sobrevive ao load (sem refresh/zero no 0x24):
    # END ausente, 0x53 mode1 põe 0x5A na RAM, load encerra o turno.
    end3 = os.path.join(tmp, "END3")
    rc, out = flow("KEEPBUF.DAT", save=save, end=end3)
    sb = savebuf(out)
    if not sb or sb[7] != 0x5A:
        print("FAIL save23_load24: savebuf[7]=%r após load, esperado 0x5A"
              % (sb[7] if sb else None,)); ok = False
    if os.path.exists(end3):
        print("FAIL save23_load24: END criado no KEEPBUF"); ok = False
    return check("save23_load24_no_end", ok)


def case_truncated_end(tmp):
    ok = True
    end = os.path.join(tmp, "END")
    write(end, pattern()[:10])
    rc, out = flow("BOOT54.DAT", end=end)
    fl = flags(out)
    if not fl or fl[2] != 1:
        print("FAIL truncated_end: refresh parcial não leu END[5]"); ok = False
    rc, out = flow("W53M0.DAT", end=end)
    data = read(end)
    if len(data) != 256 or data[5] != 0x11 or data[6] != 0x66 or data[10] != 0:
        print("FAIL truncated_end: len=%d [5]=%#x [6]=%#x [10]=%#x"
              % (len(data), data[5], data[6], data[10])); ok = False
    return check("truncated_end", ok)


def main():
    for path, label in ((BIN, "binário"), (ARCHIVE, "savebuf_archive")):
        if not os.path.exists(path):
            print("não encontrado: %s (%s) — rode make_savebuf_fixtures.py e compile"
                  % (path, label))
            return 1
    tmp = tempfile.mkdtemp(prefix="tlsavebuf_")
    results = []
    try:
        results.append(case_boot_and_refresh54(tmp))
        results.append(case_write53_modes(tmp))
        results.append(case_write53_absent(tmp))
        results.append(case_save23_load24(tmp))
        results.append(case_truncated_end(tmp))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    passed = sum(1 for r in results if r)
    print("%d/%d casos PASS" % (passed, len(results)))
    return 0 if passed == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())

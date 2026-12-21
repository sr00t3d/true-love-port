#!/usr/bin/env python3
"""Verifica a Fase E: LOAD_GAME/SAVE_GAME ligados ao serviço de SAVE.

Roda truelove_dat_inspect --flow sobre tests/save_archive (fixtures
sintéticas) e tests/save_real_archive (MAIN/TITLE reais + LOADER), com
--save-file/--save-end apontando para cópias em diretório temporário.
O SAVE original do usuário nunca é tocado: todos os testes usam cópias
ou arquivos novos em tempfile.mkdtemp.

Semântica verificada nos pseudos (FUN_0040a6b0 / FUN_0040a980 /
FUN_0040a160 / FUN_0040acd0 / FUN_00409c00):
  pcA/pcB do slot são os endereços de loop salvos pelo 0x14, não o PC
  corrente; o 0x24 retoma a execução NA ENTRADA do membro carregado,
  guiada pelos stores restaurados; pcC é o retorno do 0x52.

Casos:
  roundtrip_c1   save (0x23, C=0) + load (0x24, C=1) no mesmo fluxo;
                 stores restaurados, FLAG NÃO restaurado (quirk do
                 original: FUN_0040a980 pula o bloco FLAG), endereços
                 de loop restaurados, END (pré-existente)
                 persistido pelo 0x53 mode1 com os demais bytes do
                 refresh de boot preservados, backup + escrita
                 atômica, slot validado por save_edit.py.
  continue_c0    save numa execução, load noutra (0x24 C=0): carrega o
                 membro na entrada, re-salva no caminho e volta via
                 0x92 para o PC de retorno (pcC).
  save_c1        save com C=1 (0x23): grava o slot e encerra o turno;
                 sem 0x14 nem 0x52, pcA=pcB=pcC=0.
  empty_slot     load de slot nunca gravado: erro explícito, sem salto.
  no_service     sem --save-file, 0x23/0x24 continuam emitindo pedidos.
  real_save      load do slot 7 real (cópia do SAVE): TITLE na entrada
                 0x4f8, pcC=0x1009 restaurado. A primeira instrução do
                 TITLE verdadeiro é SAVE_GAME slot 8 (autosave), então
                 a cópia muda só no slot 8. (Antes da correção do
                 container start_abs, relatorio §18, este caso rodava
                 o membro TAKARA rotulado TITLE e esperava 0x3e.)
  regression     test_ctx_switch.py (7/7), test_encoded_flow.py (9/9) e
                 sweep_regression.py (234 membros byte-idêntica).

Uso: python3 tools/make_save_fixtures.py   # (re)gera as fixtures
     cmake --build build -j2
     python3 tools/test_save_service.py
Saída: PASS/FAIL por caso e resumo. Exit 0 se tudo passar.
"""
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
BIN = os.path.join(ROOT, "build", "truelove_dat_inspect")
ARCHIVE = os.path.join(ROOT, "tests", "save_archive")
REAL_ARCHIVE = os.path.join(ROOT, "tests", "save_real_archive")
SAVE_EDIT = os.path.join(ROOT, "..", "scripts", "save_edit.py")
if not os.path.exists(SAVE_EDIT):
    SAVE_EDIT = os.path.join(HERE, "save_edit.py")
REAL_SAVE = os.path.join(ROOT, "..", "SAVE")


def run(args, timeout=120):
    p = subprocess.run(args, capture_output=True, text=True, timeout=timeout)
    return p.returncode, p.stdout + p.stderr


def flow(archive, member, save=None, end=None):
    args = [BIN, archive, "--member", member, "--flow", "0", "--skip-ui"]
    if save:
        args += ["--save-file", save]
    if end:
        args += ["--save-end", end]
    return run(args)


def state_dump(out):
    """Extrai o bloco 'estado final' do trace em dict."""
    m = re.search(r"estado final: membro=(\S+) pc=0x([0-9a-f]+) alt=(\d+) frames=(\d+)",
                  out)
    if not m:
        return None
    d = {"membro": m.group(1), "pc": int(m.group(2), 16),
         "alt": int(m.group(3)), "frames": int(m.group(4))}
    for key in ("var", "stat", "flag", "sysvar1", "sysvar2"):
        mm = re.search(r"\n  %s=\[([0-9, ]*)\]" % key, out)
        if mm:
            d[key] = [int(x) for x in mm.group(1).split(",") if x.strip()]
    mm = re.search(r'salvo: pcA=0x([0-9a-f]+) pcB=0x([0-9a-f]+) pcC=0x([0-9a-f]+) '
                   r'nomeA="([^"]*)" nomeB="([^"]*)" selector=(\d+)', out)
    if mm:
        d["salvo"] = {"pcA": int(mm.group(1), 16), "pcB": int(mm.group(2), 16),
                      "pcC": int(mm.group(3), 16), "nomeA": mm.group(4),
                      "nomeB": mm.group(5), "selector": int(mm.group(6))}
    mm = re.search(r"\n  loopA=0x([0-9a-f]+) loopB=0x([0-9a-f]+)", out)
    if mm:
        d["loopA"] = int(mm.group(1), 16)
        d["loopB"] = int(mm.group(2), 16)
    return d


def save_slot_json(save_path, slot):
    rc, out = run([sys.executable, SAVE_EDIT, save_path, "--json"])
    if rc != 0:
        raise RuntimeError("save_edit.py --json falhou: " + out[:300])
    data = json.loads(out)
    slots = data["slots"] if isinstance(data, dict) and "slots" in data else data
    return slots[slot]


def check(name, ok, detail=""):
    print(("PASS " if ok else "FAIL ") + name + ((" — " + detail) if detail and not ok else ""))
    return ok


def case_roundtrip_c1(tmp):
    save = os.path.join(tmp, "SAVE")
    end = os.path.join(tmp, "END")
    # END pré-existente: o original abre com OPEN_EXISTING (FUN_00409f70)
    # e nunca cria o arquivo; o ctor carrega o savebuf dele.
    open(end, "wb").write(bytes([0x5A] * 256))
    rc, out = flow(ARCHIVE, "MAIN2.DAT", save, end)
    ok = True
    for needle in ("SAVE_GAME slot 0 gravado", "LOAD_GAME slot 0"):
        if needle not in out:
            print("FAIL roundtrip_c1: faltou %r" % needle)
            ok = False
    st = state_dump(out)
    if st is None:
        print("FAIL roundtrip_c1: sem bloco 'estado final'")
        return False
    # Stores restaurados do slot 0...
    for label, got, want in (("VAR[7]", st["var"][7], 0x1234),
                             ("STAT[3]", st["stat"][3], 5),
                             ("SYSVAR2[2]", st["sysvar2"][2], 0x40),
                             ("membro", st["membro"], "MENU2"),
                             ("pc", st["pc"], 40),
                             ("loopA", st["loopA"], 0x1F),
                             ("loopB", st["loopB"], 0x13)):
        if got != want:
            print("FAIL roundtrip_c1: %s=%r, esperado %r" % (label, got, want))
            ok = False
    # ...exceto FLAG, que o original NÃO restaura (FUN_0040a980 pula o bloco).
    if st["flag"][3] != 0:
        print("FAIL roundtrip_c1: FLAG[3]=%r, esperado 0 (quirk: load não restaura FLAG)"
              % st["flag"][3])
        ok = False
    # Slot validado pelo serializador de referência (reencode byte-identical).
    rc2, out2 = run([sys.executable, SAVE_EDIT, save, "--verify"])
    if rc2 != 0:
        print("FAIL roundtrip_c1: save_edit.py --verify falhou: " + out2[:300])
        ok = False
    slot = save_slot_json(save, 0)
    # pcA/pcB são os endereços de loop do 0x14 (MAIN2 @0x1f, MENU2 @0x13);
    # pcC é o retorno do 0x52 (após o 0x52 em MAIN2, @0x2a).
    for label, got, want in (("nomeA", slot["nameA"], "MAIN2"),
                             ("nomeB", slot["nameB"], "MENU2"),
                             ("sel", slot["sel"], 1),
                             ("pcA", slot["pcA"], 31),
                             ("pcB", slot["pcB"], 19),
                             ("pcC", slot["pcC"], 42)):
        if got != want:
            print("FAIL roundtrip_c1: cauda %s=%r, esperado %r" % (label, got, want))
            ok = False
    # END persistido pelo 0x53 mode1 do MENU2 (não pelo 0x23): [0]=0xAA
    # e os demais bytes são os do refresh de boot (0x5A preservado).
    if not os.path.exists(end) or os.path.getsize(end) != 256:
        print("FAIL roundtrip_c1: END ausente ou com tamanho errado")
        ok = False
    elif open(end, "rb").read()[0] != 0xAA or open(end, "rb").read()[1] != 0x5A:
        print("FAIL roundtrip_c1: END[0]/END[1] inesperados")
        ok = False
    # Primeira gravação: sem .bak (não havia arquivo) e sem .tmp restante.
    if os.path.exists(save + ".bak") or os.path.exists(save + ".tmp"):
        print("FAIL roundtrip_c1: .bak/.tmp inesperado na primeira gravação")
        ok = False
    # Segunda gravação: .bak == conteúdo anterior, sem .tmp restante.
    before = open(save, "rb").read()
    rc, out = flow(ARCHIVE, "MAIN2.DAT", save, end)
    if not os.path.exists(save + ".bak"):
        print("FAIL roundtrip_c1: .bak ausente após a segunda gravação")
        ok = False
    elif open(save + ".bak", "rb").read() != before:
        print("FAIL roundtrip_c1: .bak não é igual ao SAVE anterior")
        ok = False
    if os.path.exists(save + ".tmp") or os.path.exists(end + ".tmp"):
        print("FAIL roundtrip_c1: .tmp restante após a segunda gravação")
        ok = False
    return check("roundtrip_c1", ok)


def case_continue_c0(tmp):
    save = os.path.join(tmp, "SAVE")
    end = os.path.join(tmp, "END")
    open(end, "wb").write(bytes([0x5A] * 256))
    rc, out1 = flow(ARCHIVE, "MAIN3.DAT", save, end)
    ok = True
    for needle in ("SAVE_GAME slot 1 gravado", "RESTORE_NAMED_SCRIPT_CONTEXT"):
        if needle not in out1:
            print("FAIL continue_c0 (run 1): faltou %r" % needle)
            ok = False
    st1 = state_dump(out1)
    if st1 is None or st1["flag"][7] != 1:
        print("FAIL continue_c0 (run 1): FLAG[7] não marcado após o retorno")
        ok = False
    # MENU3 escreveu o savebuf com 0x53 mode1: o END é persistido ali,
    # não no SAVE_GAME seguinte (FUN_0040a6b0 não chama FUN_00409f70).
    if not os.path.exists(end) or os.path.getsize(end) != 256:
        print("FAIL continue_c0 (run 1): END ausente ou com tamanho errado")
        ok = False
    elif open(end, "rb").read()[0] != 0xAA or open(end, "rb").read()[1] != 0x5A:
        print("FAIL continue_c0 (run 1): END[0]/END[1] inesperados")
        ok = False
    slot = save_slot_json(save, 1)
    for label, got, want in (("nomeA", slot["nameA"], "MAIN3"),
                             ("nomeB", slot["nameB"], "MENU3"),
                             ("sel", slot["sel"], 1),
                             ("pcA", slot["pcA"], 31),
                             ("pcB", slot["pcB"], 19),
                             ("pcC", slot["pcC"], 42)):
        if got != want:
            print("FAIL continue_c0 (run 1): cauda %s=%r, esperado %r" % (label, got, want))
            ok = False
    rc, out2 = flow(ARCHIVE, "LOADR.DAT", save, end)
    # O load retoma MENU3 NA ENTRADA (0x0e), não em pcB (0x13).
    for needle in ("LOAD_GAME slot 1", "MENU3", "entrada 0xe"):
        if needle not in out2:
            print("FAIL continue_c0 (run 2): faltou %r" % needle)
            ok = False
    st2 = state_dump(out2)
    if st2 is None:
        print("FAIL continue_c0 (run 2): sem bloco 'estado final'")
        return False
    for label, got, want in (("membro", st2["membro"], "MAIN3"),
                             ("FLAG[7]", st2["flag"][7], 1),
                             ("VAR[7]", st2["var"][7], 0x1234),
                             ("loopA", st2["loopA"], 0x1F),
                             ("loopB", st2["loopB"], 0x13)):
        if got != want:
            print("FAIL continue_c0 (run 2): %s=%r, esperado %r" % (label, got, want))
            ok = False
    return check("continue_c0", ok)


def case_save_c1(tmp):
    save = os.path.join(tmp, "SAVE")
    rc, out = flow(ARCHIVE, "SAVE1.DAT", save)
    ok = True
    for needle in ("SAVE_GAME slot 3 gravado", "encerra o turno (C!=0)"):
        if needle not in out:
            print("FAIL save_c1: faltou %r" % needle)
            ok = False
    slot = save_slot_json(save, 3)
    for label, got, want in (("nomeA", slot["nameA"], "SAVE1"),
                             ("nomeB", slot["nameB"], ""),
                             ("sel", slot["sel"], 0),
                             ("pcA", slot["pcA"], 0),
                             ("pcB", slot["pcB"], 0),
                             ("pcC", slot["pcC"], 0),
                             ("var7", slot["var"][7], 0x1234),
                             ("stat3", slot["stat"][3], 5)):
        if got != want:
            print("FAIL save_c1: %s=%r, esperado %r" % (label, got, want))
            ok = False
    return check("save_c1", ok)


def case_empty_slot(tmp):
    save = os.path.join(tmp, "SAVE")
    open(save, "wb").write(b"\x00" * (9 * 1324))
    rc, out = flow(ARCHIVE, "EMPTY.DAT", save)
    ok = "vazio (sem membro salvo no SAVE)" in out
    if not ok:
        print("FAIL empty_slot: saída não menciona slot vazio:\n" + out[-500:])
    # Arquivo truncado: o load falha explicitamente, sem salto nem escrita.
    trunc = os.path.join(tmp, "SAVE_TRUNC")
    open(trunc, "wb").write(b"\x00" * 100)
    rc, out = flow(ARCHIVE, "EMPTY.DAT", trunc)
    if "não leu o slot" not in out:
        print("FAIL empty_slot: arquivo truncado não gerou 'não leu o slot':\n"
              + out[-500:])
        ok = False
    if os.path.getsize(trunc) != 100:
        print("FAIL empty_slot: arquivo truncado foi modificado pelo load")
        ok = False
    return check("empty_slot", ok)


def case_no_service(tmp):
    rc, out = flow(ARCHIVE, "MAIN2.DAT")
    ok = ("SAVE_GAME solicita gravação" in out and "serviço SAVE não conectado" in out)
    if not ok:
        print("FAIL no_service: sem pedido explícito:\n" + out[-500:])
    return check("no_service", ok)


def case_real_save(tmp):
    save = os.path.join(tmp, "SAVE")
    shutil.copyfile(REAL_SAVE, save)
    before = hashlib.sha256(open(save, "rb").read()).hexdigest()
    rc, out = flow(REAL_ARCHIVE, "LOADR7.DAT", save)
    ok = True
    # O load retoma TITLE NA ENTRADA (0x4f8); pcC=0x1009 é o retorno do 0x52.
    for needle in ("LOAD_GAME slot 7", "TITLE", "entrada 0x4f8", "pcC=0x1009"):
        if needle not in out:
            print("FAIL real_save: faltou %r" % needle)
            ok = False
    st = state_dump(out)
    if st is None:
        print("FAIL real_save: sem bloco 'estado final'")
        return False
    if st["salvo"]["pcC"] != 0x1009 or st["salvo"]["nomeB"] != "TITLE":
        print("FAIL real_save: contexto salvo != TITLE/pcC=0x1009: %r" % (st["salvo"],))
        ok = False
    after_bytes = open(save, "rb").read()
    before_bytes = open(REAL_SAVE, "rb").read()
    touched = sorted({i // 1324 for i in range(len(before_bytes))
                      if before_bytes[i] != after_bytes[i]})
    # §19: SAVE_GAME C!=0 é fim de turno (op=-1), não parada: o fluxo
    # do TITLE grava slot 8 e depois slot 7 antes do poll.
    if touched != [7, 8]:
        print("FAIL real_save: autosave do TITLE tocou slots %r (esperado [7, 8])"
              % touched)
        ok = False
    return check("real_save", ok)


def case_regression():
    ok = True
    for tool in ("test_ctx_switch.py", "test_encoded_flow.py"):
        rc, out = run([sys.executable, os.path.join(HERE, tool)])
        if rc != 0:
            print("FAIL regression: %s exit %d\n%s" % (tool, rc, out[-500:]))
            ok = False
    if not (os.path.exists(os.path.join(ROOT, "..", "DATE")) and
            os.path.exists(os.path.join(ROOT, "..", "DATG"))):
        print("SKIP regression/sweep (arquivos do jogo ausentes)")
        return check("regression", ok)
    rc, out = run([sys.executable, os.path.join(HERE, "sweep_regression.py")])
    if rc != 0:
        print("FAIL regression: sweep_regression.py exit %d\n%s" % (rc, out[-500:]))
        ok = False
    return check("regression", ok)


def main():
    for path, label in ((BIN, "binário"), (ARCHIVE, "save_archive")):
        if not os.path.exists(path):
            print("não encontrado: %s (%s)" % (path, label))
            return 1
    tmp = tempfile.mkdtemp(prefix="tlsave_")
    results = []
    try:
        results.append(case_roundtrip_c1(tmp))
        results.append(case_continue_c0(tmp))
        results.append(case_save_c1(tmp))
        results.append(case_empty_slot(tmp))
        results.append(case_no_service(tmp))
        if os.path.exists(REAL_ARCHIVE) and os.path.exists(REAL_SAVE):
            results.append(case_real_save(tmp))
        else:
            print("SKIP real_save (save_real_archive/SAVE reais fora do "
                  "pacote de distribuição)")
        results.append(case_regression())
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    passed = sum(1 for r in results if r)
    print("%d/%d casos PASS" % (passed, len(results)))
    return 0 if passed == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())

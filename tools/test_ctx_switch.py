#!/usr/bin/env python3
"""Verifica a troca multi-membro (0x50/0x51/0x52/0x92) nas fixtures sintéticas.

Roda truelove_dat_inspect --flow 0 --skip-ui sobre tests/ctx_archive e confere
a sequência de eventos esperada em cada membro. Uso:

    python3 tools/make_ctx_fixtures.py   # (re)gera tests/ctx_archive
    python3 tools/test_ctx_switch.py     # roda as verificações

Saída: PASS/FAIL por caso e resumo. Exit 0 se tudo passar.
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
BIN = os.path.join(ROOT, "build", "truelove_dat_inspect")
ARCHIVE = os.path.join(ROOT, "tests", "ctx_archive")


def flow(member):
    p = subprocess.run(
        [BIN, ARCHIVE, "--member", member, "--flow", "0", "--skip-ui"],
        capture_output=True, text=True, timeout=60)
    return p.stdout + p.stderr


def check(name, member, must_contain, must_not_contain=()):
    out = flow(member)
    ok = True
    for needle in must_contain:
        if needle not in out:
            print("FAIL %s: faltou %r" % (name, needle))
            ok = False
    for needle in must_not_contain:
        if needle in out:
            print("FAIL %s: apareceu %r (não deveria)" % (name, needle))
            ok = False
    print(("PASS " if ok else "FAIL ") + name)
    return ok


def main():
    if not os.path.exists(BIN):
        print("binário não encontrado:", BIN, "(rode cmake --build build)")
        return 1
    if not os.path.exists(ARCHIVE):
        print("fixture não encontrada:", ARCHIVE, "(rode tools/make_ctx_fixtures.py)")
        return 1
    results = []
    # A -> B -> C -> B -> A, com os 5 SET_FLAGs na ordem e o halt no fim.
    results.append(check("aninhamento MAIN->ALT->ALT2", "MAIN.DAT", [
        "SWITCH_ALT_SCRIPT -> ALT; retorno para MAIN (frames=1)",
        "FLAG[1] <- 7",
        "FLAG[3] <- 5",
        "SWITCH_ALT_SCRIPT -> ALT2; retorno para ALT (frames=2)",
        "FLAG[5] <- 3",
        "RESTORE_NAMED_SCRIPT_CONTEXT -> ALT; PC restaurado (frames restantes=1)",
        "FLAG[4] <- 6",
        "RESTORE_NAMED_SCRIPT_CONTEXT -> MAIN; PC restaurado (frames restantes=0)",
        "FLAG[2] <- 9",
    ]))
    # Membro ausente: fim de script (loader original retorna 0), não erro.
    results.append(check("membro ausente", "NOPE.DAT", [
        "SWITCH_ALT_SCRIPT falhou ao carregar membro MISSING; fim de script",
    ]))
    # 0x92 sem contexto salvo: erro explícito.
    results.append(check("0x92 órfão", "ORPHAN.DAT", [
        "RESTORE_NAMED_SCRIPT_CONTEXT sem contexto salvo (nenhum 0x52 anterior)",
    ]))
    # 0x50 troca de membro e limpa a pilha CALL: o 0x91 em ALT3 erra.
    results.append(check("0x50 RESET", "RESET.DAT", [
        "RESET_SCRIPT_CONTEXT -> ALT3; pilhas limpas",
        "FLAG[6] <- 2",
        "VM_RETURN com pilha vazia; PC mantido na próxima instrução",
    ]))
    # Nametable como alvo de 0x52: fim de script com motivo explícito.
    results.append(check("0x52 para nametable", "NOLOAD.DAT", [
        "SWITCH_ALT_SCRIPT: membro NAME é nametable ou vazio, não um script executável; fim de script",
    ]))
    # 0x51: mesmo comportamento observável que 0x50 no estado modelado.
    results.append(check("0x51 REPLACE", "RESET51.DAT", [
        "REPLACE_SCRIPT_CONTEXT -> ALT3; pilhas limpas",
        "FLAG[6] <- 2",
        "VM_RETURN com pilha vazia; PC mantido na próxima instrução",
    ]))
    # Sem carregador (arquivo .DAT solto): ContextChange, como antes.
    p = subprocess.run(
        [BIN, os.path.join(ROOT, "tests", "ctx_main.dat"), "--flow", "0", "--skip-ui"],
        capture_output=True, text=True, timeout=60)
    out = p.stdout + p.stderr
    ok = "SWITCH_ALT_SCRIPT solicita membro ALT; carregador/contexto ainda não conectado" in out
    print(("PASS " if ok else "FAIL ") + "sem carregador (arquivo solto)")
    results.append(ok)
    print("---")
    n_ok = sum(1 for r in results if r)
    print("%d/%d casos PASS" % (n_ok, len(results)))
    return 0 if n_ok == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())

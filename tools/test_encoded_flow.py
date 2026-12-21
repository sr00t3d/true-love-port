#!/usr/bin/env python3
"""Verifica o buffer lógico de registros codificados (XOR/ROR-2/NOT).

Roda truelove_dat_inspect --flow 0 --skip-ui sobre tests/enc_archive e
confere que cada variante codificada executa exatamente como o oráculo
plain (mesma sequência de SET_FLAGs, mesmos PCs de salto traduzidos), que a
troca de contexto 0x52/0x92 funciona através de membros codificados e que
um membro XOR solto (sem archive) também executa. Uso:

    python3 tools/make_encoded_fixtures.py  # (re)gera tests/enc_archive
    python3 tools/test_encoded_flow.py      # roda as verificações

Saída: PASS/FAIL por caso e resumo. Exit 0 se tudo passar.
"""
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
BIN = os.path.join(ROOT, "build", "truelove_dat_inspect")
ARCHIVE = os.path.join(ROOT, "tests", "enc_archive")
MANIFEST = os.path.join(ROOT, "tests", "enc_manifest.json")

FLAG_RE = re.compile(r"FLAG\[(\d+)\] <- (\d+)")


def run(args):
    p = subprocess.run(args, capture_output=True, text=True, timeout=60)
    return p.stdout + p.stderr


def flow(member, archive=ARCHIVE):
    return run([BIN, archive, "--member", member, "--flow", "0", "--skip-ui"])


def flag_sequence(out):
    return [(int(a), int(b)) for a, b in FLAG_RE.findall(out)]


def check(name, out, flags=None, must_contain=(), must_not_contain=("Error", "erro")):
    ok = True
    if flags is not None:
        got = flag_sequence(out)
        if got != flags:
            print("FAIL %s: FLAGs %s != esperado %s" % (name, got, flags))
            ok = False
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
        print("fixture não encontrada:", ARCHIVE, "(rode tools/make_encoded_fixtures.py)")
        return 1
    with open(MANIFEST) as f:
        mani = json.load(f)
    results = []
    # Variante A plain é o oráculo; as 3 codificadas têm que executar igual,
    # com o CALL caindo no PC traduzido da âncora 1.
    oracle_flags = [(1, 7), (3, 5), (2, 9)]
    for member in ("PLAIN.DAT", "ENCX.DAT", "ENCR.DAT", "ENCN.DAT"):
        out = flow(member)
        target_pc = "0x%x" % mani[member]["anchor_pcs"][1]
        results.append(check("variante A (%s)" % member, out, flags=oracle_flags,
                             must_contain=["CALL anchor=1 @%s" % target_pc,
                                           "RETURN"]))
    # MIX: saltos 0x28 entre registros plain -> XOR -> ROR-2.
    out = flow("MIX.DAT")
    results.append(check("modos misturados", out, flags=[(1, 7), (3, 5), (2, 9)],
                         must_contain=[
                             "JUMP anchor=1 @0x%x" % mani["MIX.DAT"]["anchor_pcs"][1],
                             "JUMP anchor=2 @0x%x" % mani["MIX.DAT"]["anchor_pcs"][2]]))
    # MAIN2 -> ENCX2 (XOR) -> MAIN2 via 0x92.
    out = flow("MAIN2.DAT")
    results.append(check("0x52/0x92 com membro XOR", out, flags=[(4, 1), (6, 3), (5, 2)],
                         must_contain=[
                             "SWITCH_ALT_SCRIPT -> ENCX2; retorno para MAIN2 (frames=1)",
                             "RESTORE_NAMED_SCRIPT_CONTEXT -> MAIN2; PC restaurado (frames restantes=0)"]))
    # NEST -> ENCX3 (XOR, 0x52 lido do payload decodificado) -> ENCN2 (NOT).
    out = flow("NEST.DAT")
    results.append(check("aninhamento por membros codificados", out,
                         flags=[(7, 1), (9, 3), (11, 5), (10, 4), (8, 2)],
                         must_contain=[
                             "SWITCH_ALT_SCRIPT -> ENCX3; retorno para NEST (frames=1)",
                             "SWITCH_ALT_SCRIPT -> ENCN2; retorno para ENCX3 (frames=2)",
                             "RESTORE_NAMED_SCRIPT_CONTEXT -> ENCX3; PC restaurado (frames restantes=1)",
                             "RESTORE_NAMED_SCRIPT_CONTEXT -> NEST; PC restaurado (frames restantes=0)"]))
    # Membro XOR solto (sem archive, sem carregador): executa igual.
    out = run([BIN, os.path.join(ROOT, "tests", "encx.dat"), "--flow", "0", "--skip-ui"])
    results.append(check("membro XOR solto", out, flags=oracle_flags,
                         must_contain=["CALL anchor=1 @0x%x" % mani["ENCX.DAT"]["anchor_pcs"][1]]))
    # O inspetor lista os modos dos registros.
    out = run([BIN, ARCHIVE, "--member", "ENCX.DAT"])
    results.append(check("modos listados no cabeçalho", out, flags=None,
                         must_contain=["mode=xor"], must_not_contain=()))
    print("---")
    n_ok = sum(1 for r in results if r)
    print("%d/%d casos PASS" % (n_ok, len(results)))
    return 0 if n_ok == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())

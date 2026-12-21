#!/usr/bin/env python3
"""Verifica a instrumentação UI/mouse: fila de input scriptado + UI_TRACE.

Casos:
  a) espera resolvida por clique scriptado (hover seleciona, clique confirma)
  b) clique/hover fora da região não avança a seleção (cai para 0xae, gira
     de volta ao poll; região isolada sem match termina sem FLAG)
  c) fila esgotada para com diagnóstico exato (exit 3, INPUT_QUEUE_EXHAUSTED)
  d) replay determinístico: mesma fila = UI_TRACE byte-idêntico
  e) cancelar com clique direito / confirmar com Enter após hover
  f) caminho estado 5 (display=4): clique sobre o item seleciona

Uso:
    python3 tools/make_ui_fixtures.py
    python3 tools/test_ui_input.py
Saída: PASS/FAIL por caso e resumo. Exit 0 se tudo passar.
"""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
BIN = os.path.join(ROOT, "build", "truelove_dat_inspect")
ARCHIVE = os.path.join(ROOT, "tests", "ui_archive")


def run(member, inputs):
    with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False) as f:
        f.write("\n".join(inputs) + "\n")
        path = f.name
    try:
        p = subprocess.run(
            [BIN, ARCHIVE, "--member", member, "--flow", "0",
             "--ui-trace", "--input-file", path],
            capture_output=True, text=True, timeout=60)
        return p.returncode, p.stdout + p.stderr
    finally:
        os.unlink(path)


def check(name, cond, out=""):
    print(("PASS " if cond else "FAIL ") + name)
    if not cond and out:
        print("\n".join(out.splitlines()[-25:]))
    return cond


def main():
    if not os.path.exists(BIN):
        print("binário não encontrado:", BIN, "(rode cmake --build build)")
        return 1
    if not os.path.exists(ARCHIVE):
        print("fixture não encontrada:", ARCHIVE,
              "(rode tools/make_ui_fixtures.py)")
        return 1
    results = []

    # a) hover região 1 + clique confirmar -> FLAG[1]=1, FLAG[2]=1
    rc, out = run("WAIT.DAT", ["hover 128,96 regiao1", "click 128,96 confirmar"])
    results.append(check("a) espera resolvida por clique scriptado",
        rc == 0 and "result=hover_item" in out and "result=confirm_p1" in out
        and "flag=[0, 1, 1," in out and "inputs_consumed=2" in out, out))

    # b) hover fora (242,243) não seleciona; volta ao poll; Esc cancela.
    rc, out = run("WAIT.DAT", ["hover 242,243 fora", "key escape cancelar"])
    results.append(check("b) hover fora gira e não seleciona",
        rc == 0 and "result=hover_miss_fallthrough" in out
        and out.count("match=0") >= 2 and "result=cancel_p2" in out
        and "flag=[0, 2, 0," in out, out))
    # b2) região isolada, clique fora: sem match, sem FLAG.
    rc, out = run("REGION.DAT", ["click 242,243 fora"])
    results.append(check("b2) região isolada fora não avança",
        "match=0" in out and "flag=[0, 0," in out, out))
    # b3) região isolada, clique dentro: match consome a entrada.
    rc, out = run("REGION.DAT", ["click 128,96 dentro"])
    results.append(check("b3) região isolada dentro casa",
        "match=1" in out and "flag=[0, 1," in out
        and "input_idx=0" in out, out))

    # c) fila esgotada no poll e na região: diagnóstico exato, exit 3.
    rc, out = run("WAIT.DAT", ["hover 128,96 regiao1"])
    results.append(check("c) fila esgotada no poll para com diagnóstico",
        rc == 3 and "INPUT_QUEUE_EXHAUSTED poll 0xad member=WAIT" in out
        and "result=queue_exhausted" in out, out))
    rc, out = run("REGION.DAT", [])
    results.append(check("c2) fila esgotada na região para com diagnóstico",
        rc == 3 and "INPUT_QUEUE_EXHAUSTED region 0xae member=REGION" in out,
        out))

    # d) replay determinístico: UI_TRACE byte-idêntico em duas execuções.
    inputs = ["hover 128,120 regiao2", "hover 128,96 regiao1",
              "click 128,96 confirmar"]
    _, out1 = run("WAIT.DAT", inputs)
    _, out2 = run("WAIT.DAT", inputs)
    trace1 = [l for l in out1.splitlines() if l.startswith("UI_TRACE")]
    trace2 = [l for l in out2.splitlines() if l.startswith("UI_TRACE")]
    results.append(check("d) replay determinístico (UI_TRACE idêntico)",
        trace1 == trace2 and len(trace1) >= 5, out1))

    # e) hover região 2 + Enter confirma; clique direito cancela.
    rc, out = run("WAIT.DAT", ["hover 128,120 regiao2", "key enter confirmar"])
    results.append(check("e) Enter confirma seleção da região 2",
        rc == 0 and "result=confirm_p1" in out and "flag=[0, 1, 2," in out,
        out))
    rc, out = run("WAIT.DAT", ["hover 128,96 regiao1", "rclick 128,96 cancelar"])
    results.append(check("e2) clique direito cancela",
        rc == 0 and "result=cancel_p2" in out and "flag=[0, 2, 1," in out,
        out))

    # f) estado 5 (conclusão extraída do binário): clique
    #    sobre o item 2 seleciona; clique direito cancela p/ p2. Enter
    #    sem hover e clique fora de item são fallthrough, não p1.
    rc, out = run("STATE5.DAT", ["click 128,120 item2", "rclick 128,120 cancelar"])
    results.append(check("f) estado 5 clique seleciona item",
        rc == 0 and "path=state5" in out and "result=item_select" in out
        and "result=cancel_p2" in out, out))
    rc, out = run("STATE5.DAT", ["click 10,10 fora", "rclick 10,10 cancelar"])
    results.append(check("f2) estado 5 clique fora é fallthrough",
        rc == 0 and "result=miss_fallthrough" in out
        and "result=confirm_p1" not in out, out))

    print("---")
    n_ok = sum(1 for r in results if r)
    print("%d/%d casos PASS" % (n_ok, len(results)))
    return 0 if n_ok == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())

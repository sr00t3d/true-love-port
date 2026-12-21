#!/usr/bin/env python3
"""Cadeia verdadeira do slot 2 com nomes corretos (relatorio §19).

Usa cópias descartáveis de SAVE/END em diretório temporário; os
originais do lab nunca são tocados. Casos:
  a) load completo do slot 2 + fila tests/slot2_inputs.txt:
     MENU -> MAIN (bit 239) -> 930 -> MAIN lista -> MAYUMI presente
     -> ENDING -> MAIN novo jogo -> TITLE poll (fila esgotada, exit 3)
  b) ramo "I love you too!" no 930: 2 cliques até ENDING/TITLE
  c) slot 0 item 0 alcança o loop de agenda (MENU 0x193b); slot 2 não
  d) boot MAIN --entry: TITLE autosave slot 8/7 como fim de turno,
     LOAD_PAGE NAME_L resolvido (44 labels), poll do título
  e) replay determinístico da cadeia (a): UI_TRACE byte-idêntico

Uso: python3 tools/test_slot2_chain.py
"""
import os
import shutil
import subprocess
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
LAB = os.path.join(ROOT, "..")

GAME_FILES = [os.path.join(LAB, n) for n in ("DATE", "DATG", "MRS", "MIDI", "EFF", "SAVE", "END")]
def skip_without_game():
    """Pacote de distribuição não traz arquivos do jogo: casos que os
    exigem pulam com aviso explícito (nunca contam como passados)."""
    if all(os.path.exists(p) for p in GAME_FILES):
        return False
    print("SKIP casos com arquivos do jogo (ausentes; forneça-os na "
          "pasta pai ou rode no lab)")
    return True
BIN = os.path.join(ROOT, "build", "truelove_dat_inspect")
DATE = os.path.join(LAB, "DATE")
QUEUE = os.path.join(ROOT, "tests", "slot2_inputs.txt")


def run(args, queue_text=None):
    with tempfile.TemporaryDirectory() as td:
        save = os.path.join(td, "SAVE_run")
        end = os.path.join(td, "END_run")
        shutil.copyfile(os.path.join(LAB, "SAVE"), save)
        shutil.copyfile(os.path.join(LAB, "END"), end)
        queue = QUEUE
        if queue_text is not None:
            queue = os.path.join(td, "queue.txt")
            with open(queue, "w") as f:
                f.write(queue_text)
        cmd = [BIN, DATE] + args + ["--ui-trace", "--input-file", queue,
               "--save-file", save, "--save-end", end,
               "--max-steps", "40000"]
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
        return p.returncode, p.stdout + p.stderr


def check(name, cond, out=""):
    print(("PASS " if cond else "FAIL ") + name)
    if not cond and out:
        print("\n".join(out.splitlines()[-25:]))
    return cond


def main():
    if skip_without_game():
        return 77
    for path in (BIN, DATE, QUEUE):
        if not os.path.exists(path):
            print("não encontrado:", path)
            return 1
    results = []

    # a) cadeia canônica do slot 2
    rc, out = run(["--member", "MENU.DAT", "--flow", "0", "--load-slot", "2"])
    markers = [
        "LOAD_GAME slot 2 -> MENU (entrada 0x200; selector 1)",
        "label=menu_item0 result=item_select",
        "RESTORE_NAMED_SCRIPT_CONTEXT -> MAIN; PC restaurado (frames restantes=0) @0x129f",
        "SWITCH_ALT_SCRIPT -> 930",
        "label=escolha_930_amigos result=item_select",
        "label=lista_mayumi result=item_select",
        "SWITCH_ALT_SCRIPT -> MAYUMI",
        "label=presente_item0 result=item_select",
        "SWITCH_ALT_SCRIPT -> ENDING",
        "VM_RETURN com pilha vazia; PC mantido na próxima instrução",
        "SWITCH_ALT_SCRIPT -> TITLE",
        "SAVE_GAME slot 8 gravado; encerra o turno (C!=0)",
        "PAGE_RESOLVED resource=NAME_L.DAT page=20 nametable=1 labels=44",
        "INPUT_QUEUE_EXHAUSTED poll 0xad member=TITLE pc=0x5a6",
        "agenda_polls=0",
    ]
    results.append(check("slot2 cadeia completa MENU->930->MAYUMI->ENDING->TITLE",
                         rc == 3 and all(m in out for m in markers), out))

    # b) ramo amor no 930
    rc, out = run(["--member", "MENU.DAT", "--flow", "0", "--load-slot", "2"],
                  queue_text="click 272,112 menu_item0\n"
                             "click 184,352 escolha_930_amor\n")
    results.append(check("slot2 ramo amor 930->ENDING->TITLE",
                         rc == 3 and "SWITCH_ALT_SCRIPT -> ENDING" in out
                         and "member=TITLE" in out, out))

    # c) agenda: slot 0 alcança, slot 2 não
    rc, out = run(["--member", "MENU.DAT", "--flow", "0", "--load-slot", "0"],
                  queue_text="click 272,112 menu_item0\n")
    results.append(check("slot0 item0 alcanca loop de agenda MENU 0x193b",
                         "INPUT_QUEUE_EXHAUSTED poll 0xad member=MENU pc=0x193b" in out,
                         out))

    # d) boot MAIN --entry
    rc, out = run(["--member", "MAIN.DAT", "--flow", "0", "--entry",
                   "--restore-slot", "2"],
                  queue_text="")
    results.append(check("boot MAIN->TITLE autosave fim de turno + NAME_L",
                         rc == 3
                         and "SAVE_GAME slot 8 gravado; encerra o turno" in out
                         and "SAVE_GAME slot 7 gravado; encerra o turno" in out
                         and "LOAD_GAME slot 8: stores restaurados; encerra o turno" in out
                         and "labels=44" in out, out))

    # e) replay determinístico
    _, out1 = run(["--member", "MENU.DAT", "--flow", "0", "--load-slot", "2"])
    _, out2 = run(["--member", "MENU.DAT", "--flow", "0", "--load-slot", "2"])
    trace1 = [l for l in out1.splitlines() if l.startswith("UI_TRACE")]
    trace2 = [l for l in out2.splitlines() if l.startswith("UI_TRACE")]
    results.append(check("replay UI_TRACE byte-identico",
                         trace1 == trace2 and len(trace1) > 20))

    print("---")
    n_ok = sum(1 for r in results if r)
    print("%d/%d casos PASS" % (n_ok, len(results)))
    return 0 if n_ok == len(results) else 1


if __name__ == "__main__":
    raise SystemExit(main())

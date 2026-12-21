#!/usr/bin/env python3
"""Verifica a camada de UI interativa real (Fase G).

Eventos em coordenadas de JANELA entram pelo UiService (letterbox
640x400) e chegam à VM pelos mesmos pontos da fila scriptada.
Casos:
  a) agenda (slot 0): opções CHOICE_WINDOW coletadas, hover+clique
     reais selecionam e confirmam (var230=1), mesmo desfecho da fila
  b) cadeia do slot 2 com cliques reais (janela 1280x800, escala 2):
     mesmo desfecho da fila scriptada (ENDING -> TITLE, agenda 0)
  c) letterbox/resize/foco: clique na barra ignorado, clique pausado
     ignorado, após resize o mesmo ponto de jogo volta a casar
  d) teclado: Enter confirma, Esc cancela (fixture WAIT)
  e) origem 0xac: mouse (10,10) casa só com a origem aplicada
  f) produtor parental: CHOICE_WINDOW empurra retorno, 0x13 volta
  g) warp 0xab: pedido registrado e consumido pelo serviço
  h) timeout de espera: tick longo sinaliza timeout sem salto na VM
  i) adaptador SDL (se o binário existir): eventos injetados via
     SDL_PushEvent com driver dummy chegam ao mesmo desfecho
  j) itens do poll 0xad expostos ao host (controle/foco): retângulos
     e enabled da espera corrente, sem mudar o desfecho

Uso: python3 tools/test_ui_service.py
"""
import os
import shutil
import subprocess
import sys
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
SDL_BIN = os.path.join(ROOT, "build", "truelove_ui")
ARCHIVE = os.path.join(ROOT, "tests", "ui_archive")
DATE = os.path.join(LAB, "DATE")


def run_events(archive, member, events, extra=None, use_save=False):
    with tempfile.TemporaryDirectory() as td:
        ev = os.path.join(td, "events.txt")
        with open(ev, "w") as f:
            f.write(events)
        cmd = [BIN, archive, "--member", member, "--flow", "0",
               "--ui-events", ev, "--max-steps", "40000"]
        if use_save:
            save = os.path.join(td, "SAVE_run")
            end = os.path.join(td, "END_run")
            shutil.copyfile(os.path.join(LAB, "SAVE"), save)
            shutil.copyfile(os.path.join(LAB, "END"), end)
            cmd += ["--save-file", save, "--save-end", end]
        if extra:
            cmd += extra
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
        return p.returncode, p.stdout + p.stderr


def check(name, cond, out=""):
    print(("PASS " if cond else "FAIL ") + name)
    if not cond and out:
        print("\n".join(out.splitlines()[-30:]))
    return cond


def main():
    for path in (BIN, ARCHIVE):
        if not os.path.exists(path):
            print("não encontrado:", path)
            return 1
    results = []

    if not skip_without_game():
        # a) agenda slot 0, janela 1280x800 (escala 2)
        rc, out = run_events(DATE, "MENU.DAT",
            "window 1280 800\nclick 544 224\nmove 256 192\nclick 256 192\n",
            extra=["--load-slot", "0"], use_save=True)
        results.append(check("a) agenda com eventos reais + opções coletadas",
            "UI_CHOICES count=3" in out and "ART_LEARNING" in out
            and "result=hover_item" in out and "result=confirm_p1" in out
            and "agenda_confirm=1" in out and "var230=1" in out, out))

        # j) itens do poll expostos (foco de controle): a agenda
        # espera num poll com itens habilitados antes do clique.
        results.append(check("j) itens do poll 0xad expostos (agenda)",
            "UI_POLL_ITEMS count=" in out and "enabled=1" in out, out))

        # b) slot 2: mesmos cliques da fila, em coordenadas de janela x2
        rc, out = run_events(DATE, "MENU.DAT",
            "window 1280 800\nclick 544 224\nclick 368 736\n"
            "click 176 176\nclick 368 704\n",
            extra=["--load-slot", "2"], use_save=True)
        results.append(check("b) cadeia slot 2 com cliques reais = fila",
            "SWITCH_ALT_SCRIPT -> 930" in out
            and "SWITCH_ALT_SCRIPT -> MAYUMI" in out
            and "SWITCH_ALT_SCRIPT -> ENDING" in out
            and "agenda_polls=0" in out, out))

    # c) letterbox 800x800 (escala 1.25, offset y=150), foco e resize.
    # game (128,96) = janela (160,270); y=10 é barra preta.
    rc, out = run_events(ARCHIVE, "WAIT.DAT",
        "window 800 800\nclick 160 10\nfocus lost\nclick 160 270\n"
        "focus gained\nmove 160 270\nresize 1280 800\nclick 256 192\n")
    # Clique com foco perdido despausa (o clique na janela devolve o
    # foco no WM; ignorá-lo deixava o input morto após alt-tab —
    # bug na tela de nome).
    results.append(check("c) letterbox/foco/resize",
        "why=fora_do_letterbox" in out
        and "why=click_regains_focus" in out
        and "result=hover_item" in out and "result=confirm_p1" in out
        and "flag=[0, 1, 1," in out, out))

    # d) teclado na fixture WAIT (janela 640x400, escala 1)
    rc, out = run_events(ARCHIVE, "WAIT.DAT",
        "window 640 400\nmove 128 96\nkey enter\n")
    results.append(check("d) Enter confirma",
        "result=confirm_p1" in out and "flag=[0, 1, 1," in out, out))
    rc, out = run_events(ARCHIVE, "WAIT.DAT",
        "window 640 400\nmove 128 96\nkey escape\n")
    # flag[2]=0: movimento real não seleciona mais (bug,
    # hover acumulado navegava pelos menus sem clique).
    results.append(check("d2) Esc cancela",
        "result=cancel_p2" in out and "flag=[0, 2, 0," in out
        and "state=waiting_input->cancelled" in out, out))

    # e) origem 0xac
    rc, out = run_events(ARCHIVE, "BOUNDS.DAT",
        "window 640 400\nclick 10 10\n")
    results.append(check("e) origem 0xac aplicada no hit-test",
        "kind=bounds_origin" in out and "match=1" in out
        and "flag=[0, 1," in out, out))

    # f) produtor parental + retorno 0x13 (sem eventos: roda direto)
    rc, out = run_events(ARCHIVE, "PARENT.DAT", "window 640 400\n")
    results.append(check("f) push parental e retorno 0x13",
        "parent_push" in out and "POP_PARENT_CTX" in out
        and "var=[0, 2," in out and "flag=[0, 0, 2," in out, out))

    # g) warp 0xab
    rc, out = run_events(ARCHIVE, "WARP.DAT", "window 640 400\n")
    results.append(check("g) warp do cursor pedido e consumido",
        "kind=cursor_warp" in out
        and "UI_SERVICE cursor_warp game=100,50" in out
        and "flag=[0, 1," in out, out))

    # h) timeout: tick de 2s numa espera com timeout de 1s
    rc, out = run_events(ARCHIVE, "WAIT.DAT",
        "window 640 400\ntick 2000\n",
        extra=["--ui-timeout-ms", "1000"])
    results.append(check("h) timeout sinaliza sem salto na VM",
        "state=waiting_input->timeout" in out and rc == 3, out))

    # i) adaptador SDL com driver dummy (só onde SDL2 existe)
    if os.path.exists(SDL_BIN) and not skip_without_game():
        with tempfile.TemporaryDirectory() as td:
            ev = os.path.join(td, "events.txt")
            with open(ev, "w") as f:
                f.write("window 1280 800\nclick 544 224\n"
                        "move 256 192\nclick 256 192\nquit\n")
            save = os.path.join(td, "SAVE_run")
            end = os.path.join(td, "END_run")
            shutil.copyfile(os.path.join(LAB, "SAVE"), save)
            shutil.copyfile(os.path.join(LAB, "END"), end)
            env = dict(os.environ, SDL_VIDEODRIVER="dummy",
                       SDL_AUDIODRIVER="dummy")
            p = subprocess.run(
                [SDL_BIN, DATE, "--member", "MENU.DAT", "--load-slot", "0",
                 "--save-file", save, "--save-end", end,
                 "--events", ev, "--max-frames", "200"],
                capture_output=True, text=True, timeout=120, env=env)
            out = p.stdout + p.stderr
            results.append(check("i) adaptador SDL (dummy) agenda",
                p.returncode == 0 and "choice_option" in out
                and "UI_SUMMARY" in out, out))
    else:
        print("SKIP i) truelove_ui não compilado (sem SDL2 neste ambiente)")

    print("---")
    n_ok = sum(1 for r in results if r)
    print("%d/%d casos PASS" % (n_ok, len(results)))
    return 0 if n_ok == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Portão de qualidade (Fase K): build + suíte + sweep.

Um comando só, resumo verde/vermelho por item, exit != 0 se algo
falhar. Testes que precisam do binário SDL (app/ui) são pulados com
aviso explícito quando o build não tem SDL2 — nunca contam como
passados.

Uso:
  python3 tools/run_all_tests.py            # build + tudo
  python3 tools/run_all_tests.py --no-build # só testes + sweep
  python3 tools/run_all_tests.py --fuzz     # + fuzzing de robustez
  python3 tools/run_all_tests.py --soundfont CAMINHO|none
      # cenário de timbre (§29): repassa TRUELOVE_SOUNDFONT a todos
      # os testes; sem a opção, vale a detecção automática da GM.
      # Fallback: --soundfont /inexistente (ou none).
"""
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")

TESTS = [
    ("resource", "test_resource_service.py", False),
    ("ui_input", "test_ui_input.py", False),
    ("ctx_switch", "test_ctx_switch.py", False),
    ("encoded", "test_encoded_flow.py", False),
    ("save", "test_save_service.py", False),
    ("savebuf", "test_savebuf_end.py", False),
    ("slot2_chain", "test_slot2_chain.py", False),
    ("ui_service", "test_ui_service.py", False),
    ("render", "test_render_service.py", False),
    ("audio", "test_audio_service.py", False),
    ("bgm_async", "test_bgm_async.py", False),
    ("bgm_stream", "test_bgm_stream.py", False),
    ("timbre_fm", "test_timbre_fm.py", False),
    ("window_shake", "test_window_shake.py", True),
    ("fx_anim", "test_fx_anim.py", False),
    ("ptbr_full", "test_ptbr_full_text.py", True),
    ("app_playable", "test_app_playable.py", True),
]


def run(label, cmd, env=None):
    t0 = time.time()
    p = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True,
                       env=env)
    dt = time.time() - t0
    tail = (p.stdout + p.stderr).strip().splitlines()
    if p.returncode == 77:
        print(f"[pulado] {label} ({dt:.1f}s) — sem arquivos do jogo")
        return True
    print(f"[{'ok' if p.returncode == 0 else 'FALHA'}] {label} "
          f"({dt:.1f}s)" + (f" — {tail[-1]}" if tail else ""))
    if p.returncode != 0:
        for line in tail[-15:]:
            print("   ", line)
    return p.returncode == 0


def main():
    args = sys.argv[1:]
    if "--soundfont" in args:
        i = args.index("--soundfont")
        if i + 1 >= len(args):
            print("--soundfont exige CAMINHO|none")
            return 2
        os.environ["TRUELOVE_SOUNDFONT"] = args[i + 1]
        print(f"cenário soundfont: TRUELOVE_SOUNDFONT={args[i + 1]}")
    elif os.environ.get("TRUELOVE_SOUNDFONT"):
        print("cenário soundfont: TRUELOVE_SOUNDFONT="
              + os.environ["TRUELOVE_SOUNDFONT"])
    else:
        print("cenário soundfont: detecção automática")
    ok = True
    if "--no-build" not in args:
        ok &= run("build", ["cmake", "-S", ".", "-B", "build",
                            "-DCMAKE_BUILD_TYPE=Release"])
        ok &= run("compile", ["cmake", "--build", "build", "-j4"])
    has_sdl = os.path.exists(os.path.join(ROOT, "build", "truelove"))
    selftest = os.path.join(ROOT, "build", "truelove_vm_selftest")
    if os.path.exists(selftest):
        ok &= run("vm_selftest", [selftest])
    for label, script, needs_sdl in TESTS:
        if needs_sdl and not has_sdl:
            print(f"[pulado] {label} — build sem SDL2 (binário truelove "
                  "ausente); rode no notebook para validar")
            continue
        ok &= run(label, [sys.executable, os.path.join("tools", script)])
    # Sweep comparado byte a byte com a referência vigente (só com os
    # arquivos do jogo e a referência; fora do lab ele pula).
    if not (os.path.exists(os.path.join(ROOT, "..", "DATE")) and
            os.path.exists(os.path.join(ROOT, "sweep_after_slot2re.log"))):
        print("[pulado] sweep — sem arquivos do jogo/referência "
              "(pacote de distribuição)")
        print("SUÍTE", "VERDE" if ok else "VERMELHA")
        return 0 if ok else 1
    sweep_out = os.path.join(ROOT, "build", "sweep_new.log")
    if run("sweep", [sys.executable,
                     os.path.join("tools", "sweep_regression.py"),
                     sweep_out]):
        ref = os.path.join(ROOT, "sweep_after_slot2re.log")
        same = open(sweep_out, "rb").read() == open(ref, "rb").read()
        print(f"[{'ok' if same else 'FALHA'}] sweep_diff — "
              + ("byte-idêntico a sweep_after_slot2re.log" if same
                 else "DIFERE de sweep_after_slot2re.log"))
        ok &= same
    else:
        ok = False
    if "--fuzz" in args:
        ok &= run("fuzz", [sys.executable,
                           os.path.join("tools", "test_fuzz_robustness.py")])
    print("SUÍTE", "VERDE" if ok else "VERMELHA")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())

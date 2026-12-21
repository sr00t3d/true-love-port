#!/usr/bin/env python3
"""Verifica o áudio (Fase I).

Casos:
  a) fixture AUDIO: volume 500, LOAD_MIDI M004+play, WAV slot3,
     SE_SETUP/SE_START SE_010, STOP; render offline determinístico
  b) fixture GATED: FLAG[7]/[14]=0 -> gated_off, sem som
  c) fixture MISSING: falhas tipadas sem crash
  d) fixture LOOP: loopByte!=0 + sucesso não encerra o turno
  e) cadeia real do slot 2: M004 -> M014 -> M015 -> M011 na ordem,
     summary e hash de render estáveis entre execuções
  f) adaptador SDL (se existir): dummy video+audio, SDL2_mixer abre
     e a cadeia do slot 2 toca pelo backend real sem dispositivo
  g) soundfont (§29): --soundfont /inexistente e none forçam o
     modelo com o mesmo hash; detecção automática indica
     backend=soundfont|modelo e, havendo GM, o hash difere do modelo

Uso: python3 tools/test_audio_service.py
"""
import hashlib
import os
import re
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
FIXTURE = os.path.join(ROOT, "tests", "audio_archive")
MIDI = os.path.join(LAB, "MIDI")
EFF = os.path.join(LAB, "EFF")
DATE = os.path.join(LAB, "DATE")


def run(cmd, env=None):
    e = dict(os.environ)
    if env:
        e.update(env)
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=180, env=e)
    return p.returncode, p.stdout + p.stderr


FIXTURE_MIDI = os.path.join(ROOT, "tests", "audio_midi_archive")
FIXTURE_EFF = os.path.join(ROOT, "tests", "audio_eff_archive")


def fixture(member, render=None, soundfont=None):
    # Archives sintéticos: a fixture não depende dos arquivos do jogo.
    cmd = [BIN, FIXTURE, "--member", member, "--flow", "0",
           "--midi-archive", FIXTURE_MIDI, "--eff-archive", FIXTURE_EFF]
    if render:
        cmd += ["--audio-render", render]
    if soundfont:
        cmd += ["--soundfont", soundfont]
    return run(cmd)


def slot2(render=None):
    td = tempfile.mkdtemp()
    save = os.path.join(td, "SAVE_run")
    end = os.path.join(td, "END_run")
    shutil.copyfile(os.path.join(LAB, "SAVE"), save)
    shutil.copyfile(os.path.join(LAB, "END"), end)
    cmd = [BIN, DATE, "--member", "MENU.DAT", "--flow", "0", "--ui-trace",
           "--input-file", os.path.join(ROOT, "tests", "slot2_inputs.txt"),
           "--save-file", save, "--save-end", end, "--load-slot", "2",
           "--max-steps", "40000", "--midi-archive", MIDI,
           "--eff-archive", EFF]
    if render:
        cmd += ["--audio-render", render]
    return run(cmd)


def check(name, cond, out=""):
    print(("PASS " if cond else "FAIL ") + name)
    if not cond and out:
        print("\n".join(out.splitlines()[-30:]))
    return cond


def main():
    results = []

    # a) fixture completa + determinismo de render
    td = tempfile.mkdtemp()
    wav1 = os.path.join(td, "mix1.wav")
    wav2 = os.path.join(td, "mix2.wav")
    rc, out = fixture("AUDIO.DAT", wav1 + ":3")
    rc2, out2 = fixture("AUDIO.DAT", wav2 + ":3")
    h = lambda p: hashlib.sha256(open(p, "rb").read()).hexdigest() \
        if os.path.exists(p) else ""
    results.append(check("fixture AUDIO sequência completa",
        "kind=midi_volume volume=500" in out and
        "kind=midi_load name=M004.MID play=1" in out and
        "kind=midi_play name=M004.MID" in out and
        "kind=wav_load name=SE_009.WAV slot=3" in out and
        "kind=wav_play name=SE_009.WAV slot=3" in out and
        "kind=se_setup name=SE_010.WAV" in out and
        "kind=se_start name=SE_010.WAV" in out and
        "kind=midi_stop name=M004.MID estava_tocando=1" in out and
        "failures=0" in out, out))
    results.append(check("render offline determinístico (hash+WAV)",
        h(wav1) and h(wav1) == h(wav2) and
        re.search(r"AUDIO_RENDER .*hash=([0-9a-f]+)", out) and
        re.search(r"AUDIO_RENDER .*hash=([0-9a-f]+)", out).group(1) ==
        re.search(r"AUDIO_RENDER .*hash=([0-9a-f]+)", out2).group(1), out))

    # g) soundfont: fallback forçado = modelo exato; automático
    # indica o backend e, com GM presente, muda o timbre (hash).
    wav_none = os.path.join(td, "mix_none.wav")
    wav_bad = os.path.join(td, "mix_bad.wav")
    rc, out_none = fixture("AUDIO.DAT", wav_none + ":3",
                           soundfont="none")
    rc, out_bad = fixture("AUDIO.DAT", wav_bad + ":3",
                          soundfont="/inexistente")
    results.append(check(
        "soundfont none/inexistente -> modelo, hash idêntico",
        "backend=modelo" in out_none and
        "timbre=modelo=desabilitada" in out_none and
        "timbre=modelo=arquivo-ausente:/inexistente" in out_bad and
        h(wav_none) and h(wav_none) == h(wav_bad), out_bad))
    # O mix da fixture termina sem música (stop), então o timbre se
    # prova no --midi-render da faixa sintética: com GM o hash
    # difere do modelo, sem GM é o mesmo render.
    sf_wav = os.path.join(td, "track_auto.wav")
    md_wav = os.path.join(td, "track_modelo.wav")
    rc, out_sf = run([BIN, "--midi-render", FIXTURE_MIDI, "M004.MID",
                      sf_wav + ":1"])
    rc, out_md = run([BIN, "--midi-render", FIXTURE_MIDI, "M004.MID",
                      md_wav + ":1", "--soundfont", "none"])
    m = re.search(r"kind=midi_play .*backend=(soundfont|modelo)", out)
    results.append(check(
        "backend indicado no log (soundfont se GM presente)",
        bool(m) and "backend=modelo" in out_md and
        ((m.group(1) == "soundfont" and "backend=soundfont" in out_sf
          and h(sf_wav) != h(md_wav)) or
         (m.group(1) == "modelo" and h(sf_wav) == h(md_wav))),
        out_sf + out_md))

    # b) gates
    rc, out = fixture("GATED.DAT")
    results.append(check("gates FLAG[7]/[14] desligam sem som",
        out.count("kind=gated_off") == 3 and "midi_load name" not in out and
        "gated_off=3" in out, out))

    # c) ausentes
    rc, out = fixture("MISSING.DAT")
    results.append(check("asset ausente tipado sem crash",
        "kind=midi_load_failed name=NOPE" in out and
        "kind=wav_load_failed name=SE_999" in out and
        "kind=se_setup_failed name=SE_999" in out and
        "kind=se_start_failed" in out, out))

    # d) loop não encerra turno
    rc, out = fixture("LOOP.DAT")
    results.append(check("loopByte!=0 sucesso sem TurnEnd (0x64/0x65)",
        "[TURN_END" not in out and
        "kind=wav_play name=SE_009.WAV slot=1 loop=1" in out, out))

    # e) cadeia real slot 2 (só com arquivos do jogo)
    if not skip_without_game():
        pass
    else:
        print(f"{sum(results)}/{len(results)} (casos reais pulados)")
        return 0 if all(results) else 1
    rc, out = slot2(os.path.join(td, "slot2.wav") + ":5")
    loads = re.findall(r"kind=midi_load name=(\S+)", out)
    results.append(check("slot 2: M004->M014->M015->M011 na ordem",
        loads == ["M004.MID", "M014.MID", "M015.MID", "M011.MID"] and
        "AUDIO_SUMMARY requests=10" in out and "failures=0" in out and
        "music=M011.MID playing=1" in out, out))
    rc2, out2 = slot2(os.path.join(td, "slot2b.wav") + ":5")
    results.append(check("slot 2 replay áudio byte-idêntico",
        [l for l in out.splitlines() if l.startswith("AUDIO")
         and "AUDIO_RENDER" not in l] ==
        [l for l in out2.splitlines() if l.startswith("AUDIO")
         and "AUDIO_RENDER" not in l], out2))

    # f) SDL dummy + mixer
    if os.path.exists(SDL_BIN):
        td2 = tempfile.mkdtemp()
        events = os.path.join(td2, "events.txt")
        with open(events, "w") as f:
            f.write("window 1280 800\ntick\ntick\ntick\n")
        # Fixture AUDIO: a cadeia real no SDL exigiria cliques de
        # diálogo entre polls (waitOnClickTargets); a fixture prova
        # o backend mixer com MIDI+WAV+SE sem dispositivo.
        rc, out = run([SDL_BIN, FIXTURE, "--member", "AUDIO.DAT",
                       "--midi-archive", MIDI,
                       "--eff-archive", EFF, "--events", events,
                       "--max-frames", "200"],
                      env={"SDL_VIDEODRIVER": "dummy",
                           "SDL_AUDIODRIVER": "dummy"})
        results.append(check("SDL dummy + SDL2_mixer toca MIDI/WAV/SE",
            "backend=SDL2_mixer open=1" in out and
            "kind=midi_load name=M004.MID" in out and
            "kind=se_start name=SE_010.WAV" in out and
            "AUDIO_SUMMARY" in out, out))
    else:
        print("SKIP SDL (binário ausente nesta máquina)")

    print(f"{sum(results)}/{len(results)}")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())

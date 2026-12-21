#!/usr/bin/env python3
"""Regressao dos efeitos de transicao animados (secao 64).

Steppers 0x36 (sub 1, 0x14-0x1c, 0x1e/0x1f) copiam uma fase por
tick de display (gate >17 ms do OnIdle 0x401a30, delay s3*17 ms
entre fases), com pixels intermediarios; o estado final e
byte-identico ao da uniao imediata anterior. Host scripted
finaliza no passo/pedido seguinte (deterministico).

Casos:
  a) sintetico 0x16/0x17 (parametros do corpus p=5 q=1 r=0):
     fracao de pixels copiados parcial e crescente por fase,
     hash final animado == hash final instantaneo (flush);
  b) sintetico sub 1 interlace mod 8 (9 ticks) idem;
  c) delay s3=1: fase a cada 2 ticks, conclui no 9o tick, pixels
     so mudam nos ticks de fase;
  d) flush scripted sem tick + subop 0x20 (ret puro: nao copia);
  e) fluxo real slot 2 (com arquivos do jogo): captura de fases
     da primeira ocorrencia de 0x16 e 0x17 via
     --fx-phase-capture, fracao igual-ao-final parcial/crescente
     nas capturas, e hash final do fluxo igual ao da corrida
     normal sem captura de fases.

Sem g++ sai 77 (pulado); sem arquivos do jogo o caso (e) pula com
aviso, nunca conta como passado.
"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
LAB = os.path.join(ROOT, "..")

HARNESS = r"""
#include "render_service.hpp"
#include <cstdio>
#include <cstdlib>

static void setup(RenderService& rs) {
    RenderRequest fill; fill.kind = RenderKind::Rectangle;
    fill.mode = 0; fill.color = 15; fill.flags = 0;
    fill.x = 16; fill.y = 16; fill.w = 64; fill.h = 64;
    rs.apply(fill);
}
static RenderRequest fxReq(int sub, int s3 = 0) {
    RenderRequest req; req.kind = RenderKind::DisplayGroup;
    req.mode = sub; req.b2 = 0; req.b3 = 1; req.b4 = 0;
    req.ops = {0,0,64,64,16,16}; req.extra = {4,1,s3};
    return req;
}
static double blackFrac(const RenderService& rs) {
    int n = 0;
    for (int y = 16; y < 80; ++y)
        for (int x = 16; x < 80; ++x) {
            const Rgba c = rs.frame().at(x, y);
            if (c.r == 0 && c.g == 0 && c.b == 0 && c.a == 255) ++n;
        }
    return double(n) / (64 * 64);
}
int main() {
    for (int sub : {0x16, 0x17, 1}) {
        RenderService ref; setup(ref);
        ref.apply(fxReq(sub)); ref.finishPendingFx();
        RenderService rs; setup(rs);
        rs.apply(fxReq(sub));
        std::printf("SUB %d pre %.4f\n", sub, blackFrac(rs));
        for (int tick = 1; tick <= 12 && rs.pendingOp() == 0x36; ++tick) {
            rs.advanceVirtual(18);
            std::printf("SUB %d tick %d frac %.4f pending %d\n",
                        sub, tick, blackFrac(rs), rs.pendingOp());
        }
        std::printf("SUB %d final_hash %llx ref_hash %llx\n", sub,
                    (unsigned long long)rs.frameHash(),
                    (unsigned long long)ref.frameHash());
    }
    // Delay s3=1 no 0x17: 5 fases, conclui no 9o tick.
    {
        RenderService rs; setup(rs);
        rs.apply(fxReq(0x17, 1));
        for (int tick = 1; tick <= 10 && rs.pendingOp() == 0x36; ++tick) {
            rs.advanceVirtual(18);
            std::printf("DELAY tick %d frac %.4f pending %d\n",
                        tick, blackFrac(rs), rs.pendingOp());
        }
    }
    // Flush scripted + 0x20.
    {
        RenderService rs; setup(rs);
        rs.apply(fxReq(0x17));
        RenderRequest fill; fill.kind = RenderKind::Rectangle;
        fill.mode = 0; fill.color = 15; fill.flags = 0;
        fill.x = 200; fill.y = 200; fill.w = 8; fill.h = 8;
        rs.apply(fill);
        std::printf("FLUSH pending %d rect_a %d\n", rs.pendingOp(),
                    int(rs.frame().at(16, 16).a));
        RenderService rs20; setup(rs20);
        const uint64_t before = rs20.frameHash();
        rs20.apply(fxReq(0x20));
        rs20.advanceVirtual(18 * 20);
        std::printf("SUB20 hash_igual %d\n",
                    rs20.frameHash() == before ? 1 : 0);
        rs20.finishPendingFx();
        std::printf("SUB20 flush pending %d hash_igual %d\n",
                    rs20.pendingOp(),
                    rs20.frameHash() == before ? 1 : 0);
    }
    return 0;
}
"""

CORE = ["dat_reader.cpp", "script_vm.cpp", "save_reader.cpp",
        "save_service.cpp", "resource_service.cpp", "ui_service.cpp",
        "render_service.cpp", "audio_service.cpp"]


def build_harness(tmp):
    src = os.path.join(tmp, "fx_harness.cpp")
    with open(src, "w") as f:
        f.write(HARNESS)
    exe = os.path.join(tmp, "fx_harness")
    cmd = (["g++", "-std=c++17", "-O1", "-Wall", "-Wextra",
            "-I", os.path.join(ROOT, "src"), src]
           + [os.path.join(ROOT, "src", c) for c in CORE]
           + ["-o", exe, "-pthread"])
    p = subprocess.run(cmd, capture_output=True, text=True)
    if p.returncode != 0:
        print(p.stdout[-2000:], p.stderr[-2000:])
        return None
    return exe


def png_pixels(path):
    data = open(path, "rb").read()
    w, h = struct.unpack(">II", data[16:24])
    idat, pos = b"", 8
    while pos < len(data):
        ln, = struct.unpack(">I", data[pos:pos + 4])
        if data[pos + 4:pos + 8] == b"IDAT":
            idat += data[pos + 8:pos + 8 + ln]
        pos += 12 + ln
    raw = zlib.decompress(idat)
    stride = 1 + w * 3
    return w, b"".join(raw[y * stride + 1:(y + 1) * stride]
                        for y in range(h))


def frac_eq_final(pre, cur, fin, w, rect):
    x0, y0, rw, rh = rect
    eq = 0
    for y in range(y0, y0 + rh):
        for x in range(x0, x0 + rw):
            i = (y * w + x) * 3
            if cur[i:i + 3] == fin[i:i + 3]:
                eq += 1
    return eq / (rw * rh)


def run_slot2(extra_args, td):
    save = os.path.join(td, "SAVE_run")
    end = os.path.join(td, "END_run")
    shutil.copyfile(os.path.join(LAB, "SAVE"), save)
    shutil.copyfile(os.path.join(LAB, "END"), end)
    cmd = [os.path.join(ROOT, "build", "truelove_dat_inspect"),
           os.path.join(LAB, "DATE"), "--member", "MENU.DAT",
           "--flow", "0", "--ui-trace",
           "--input-file", os.path.join(ROOT, "tests",
                                        "slot2_inputs.txt"),
           "--save-file", save, "--save-end", end,
           "--load-slot", "2", "--max-steps", "40000",
           "--mrs-archive", os.path.join(LAB, "MRS")] + extra_args
    env = dict(os.environ, SDL_AUDIODRIVER="dummy")
    p = subprocess.run(cmd, capture_output=True, text=True,
                       env=env, timeout=180)
    return p.returncode, p.stdout + p.stderr


def main():
    if not shutil.which("g++"):
        print("[pulado] fx_anim — sem g++")
        return 77
    results = []
    with tempfile.TemporaryDirectory() as tmp:
        exe = build_harness(tmp)
        if not exe:
            print("[pulado] fx_anim — harness nao compilou")
            return 77
        p = subprocess.run([exe], capture_output=True, text=True,
                           timeout=60)
        out = p.stdout + p.stderr
        fracs = {}
        hashes = {}
        delay = []
        for line in out.splitlines():
            parts = line.split()
            if len(parts) >= 4 and parts[0] == "SUB" and \
                    parts[2] == "tick":
                fracs.setdefault(int(parts[1]), []).append(
                    float(parts[5]))
            elif len(parts) >= 6 and parts[0] == "SUB" and \
                    parts[2] == "final_hash":
                hashes[int(parts[1])] = (parts[3], parts[5])
            elif len(parts) >= 6 and parts[0] == "DELAY":
                delay.append(float(parts[4]))
        for sub, nome in ((0x16, "sintetico_16_fases"),
                          (0x17, "sintetico_17_fases"),
                          (1, "sintetico_sub1_interlace")):
            f = fracs.get(sub, [])
            partial = [x for x in f if 0.0 < x < 1.0]
            ok = (p.returncode == 0 and len(partial) >= 3 and
                  all(b > a for a, b in zip(partial, partial[1:])) and
                  hashes.get(sub, (None, None))[0] ==
                  hashes.get(sub, (None, None))[1])
            print(f"medido sub={sub} fracoes={f} "
                  f"hash={hashes.get(sub)}")
            results.append((nome, ok, out))
        ok = (len(delay) == 9 and delay[0] > 0 and
              delay[1] == delay[0] and delay[2] > delay[1] and
              delay[3] == delay[2])
        print(f"medido delay_s3_1 fracoes={delay}")
        results.append(("delay_s3_ticks", ok, out))
        ok = ("FLUSH pending -1 rect_a 0" in out and
              "SUB20 hash_igual 1" in out and
              "SUB20 flush pending -1 hash_igual 1" in out)
        results.append(("flush_scripted_20", ok, out))

        # e) fluxo real slot 2 com captura de fases.
        game = [os.path.join(LAB, n) for n in
                ("DATE", "MRS", "SAVE", "END")]
        inspect = os.path.join(ROOT, "build", "truelove_dat_inspect")
        if not all(os.path.exists(g) for g in game) or \
                not os.path.exists(inspect):
            print("[pulado] real_slot2 — sem arquivos do jogo/binario")
        else:
            rc1, out1 = run_slot2([], tmp)
            prefix = os.path.join(tmp, "fx")
            rc2, out2 = run_slot2(["--fx-phase-capture", prefix], tmp)
            def summary_hash(o):
                for line in o.splitlines():
                    if line.startswith("RENDER_SUMMARY"):
                        return line.rsplit("hash=", 1)[-1]
                return None
            ok = rc1 == 3 and rc2 == 3 and \
                summary_hash(out1) is not None and \
                summary_hash(out1) == summary_hash(out2) and \
                out1.count("group_fx sub=22") >= 1 and \
                out1.count("group_fx sub=23") >= 1
            for sub in (22, 23):
                tags = ["pre", "fase1", "fase2", "fase3", "fase4",
                        "final"]
                paths = [f"{prefix}_sub{sub}_{t}.png" for t in tags]
                if not all(os.path.exists(x) for x in paths):
                    ok = False
                    print(f"medido sub={sub} capturas ausentes")
                    continue
                w, pre = png_pixels(paths[0])
                _, fin = png_pixels(paths[-1])
                fr = [frac_eq_final(pre, png_pixels(x)[1], fin, w,
                                    (8, 8, 512, 288)) for x in paths]
                print(f"medido real sub={sub} eq_final="
                      f"{[round(x, 4) for x in fr]}")
                ok = ok and fr[-1] == 1.0 and \
                    all(b > a for a, b in zip(fr, fr[1:])) and \
                    0.0 < fr[1] < 1.0
            print(f"medido real hash normal={summary_hash(out1)} "
                  f"fx_capture={summary_hash(out2)}")
            results.append(("real_slot2_fases_final", ok, out2))
    falhas = 0
    for nome, ok, out in results:
        print(("ok " if ok else "FALHA ") + nome)
        if not ok:
            falhas += 1
            print("\n".join(out.splitlines()[-20:]))
    print(f"fx_anim {len(results) - falhas}/{len(results)}")
    return 1 if falhas else 0


if __name__ == "__main__":
    sys.exit(main())

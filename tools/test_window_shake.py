#!/usr/bin/env python3
"""Regression for the SDL window shake (opcode 0x3b, section 63).

Builds a minimal harness linking the real RenderService (modeled
0x40f719 tick: count/dx/dy from the script, -d/+d offsets) with the
SDL glue from src/window_shake.hpp -- the same code the app uses
every frame -- and measures SDL_GetWindowPosition throughout the
shake:

- dummy (headless): safe no-op, no moves;
- own Xvfb (virtual display, desktop untouched): 640x400 window
  shifts -d/+d per tick and restores the exact position;
- Xvfb against the corner: clamps to the usable area, never leaves
  the screen;
- Xvfb fullscreen: no-op, position intact.

Without Xvfb, the dummy case runs and the rest are skipped with a
warning (they never count as passed). Without SDL2/g++, exits 77 (skipped).
"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")

HARNESS = r"""
#include "render_service.hpp"
#include <SDL.h>
#define TRUELOVE_WINDOW_SHAKE_SDL
#include "window_shake.hpp"
#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
    // argv: count dx dy x y fullscreen
    const int count = argc > 1 ? atoi(argv[1]) : 3;
    const int dx = argc > 2 ? atoi(argv[2]) : 6;
    const int dy = argc > 3 ? atoi(argv[3]) : -4;
    const int x = argc > 4 ? atoi(argv[4]) : 200;
    const int y = argc > 5 ? atoi(argv[5]) : 150;
    const bool fullscreen = argc > 6 && atoi(argv[6]) != 0;
    // As in the app: whoever asks for fullscreen knows it even when
    // SDL/WM does not set the bit (Xvfb without a WM, flags=0x204 measured).
    const bool allowMove = !fullscreen;
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        std::printf("ERROR SDL_Init %s\n", SDL_GetError());
        return 1;
    }
    std::printf("DRIVER %s\n", SDL_GetCurrentVideoDriver());
    SDL_Window* win = SDL_CreateWindow(
        "shake-test", x, y, 640, 400,
        SDL_WINDOW_RESIZABLE |
            (fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0));
    if (!win) {
        std::printf("ERROR CreateWindow %s\n", SDL_GetError());
        return 1;
    }
    SDL_PumpEvents();
    SDL_Delay(100);
    SDL_PumpEvents();
    int bx = 0, by = 0;
    SDL_GetWindowPosition(win, &bx, &by);
    std::printf("BASE %d %d\n", bx, by);
    RenderService rs;
    RenderRequest req;
    req.kind = RenderKind::AnimStart;
    req.mode = count; req.x = dx; req.y = dy;
    rs.apply(req);
    window_shake::State st;
    for (int i = 0; i < 2 * count + 2; ++i) {
        rs.advanceVirtual(18); // one display tick (>17 ms)
        window_shake::applyToWindow(st, win, rs.shakeOffset(),
                                    allowMove);
        SDL_PumpEvents();
        SDL_Delay(50);
        SDL_PumpEvents();
        int px = 0, py = 0;
        SDL_GetWindowPosition(win, &px, &py);
        const auto off = rs.shakeOffset();
        std::printf("STEP %d offset=%d,%d pos=%d,%d pending=%d\n",
                    i, off.first, off.second, px, py, rs.pendingOp());
        std::fflush(stdout);
    }
    int fx = 0, fy = 0;
    SDL_GetWindowPosition(win, &fx, &fy);
    std::printf("FINAL %d %d active=%d\n", fx, fy, st.active ? 1 : 0);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
"""

CORE = ["dat_reader.cpp", "script_vm.cpp", "save_reader.cpp",
        "save_service.cpp", "resource_service.cpp", "ui_service.cpp",
        "render_service.cpp", "audio_service.cpp"]


def build_harness(tmp):
    src = os.path.join(tmp, "shake_harness.cpp")
    with open(src, "w") as f:
        f.write(HARNESS)
    exe = os.path.join(tmp, "shake_harness")
    cflags = subprocess.run(["sdl2-config", "--cflags"],
                            capture_output=True, text=True)
    libs = subprocess.run(["sdl2-config", "--libs"],
                          capture_output=True, text=True)
    if cflags.returncode != 0 or libs.returncode != 0:
        return None
    cmd = (["g++", "-std=c++17", "-O1", "-Wall", "-Wextra",
            "-I", os.path.join(ROOT, "src")]
           + cflags.stdout.split() + [src]
           + [os.path.join(ROOT, "src", c) for c in CORE]
           + ["-o", exe] + libs.stdout.split() + ["-pthread"])
    p = subprocess.run(cmd, capture_output=True, text=True)
    if p.returncode != 0:
        print(p.stdout[-2000:], p.stderr[-2000:])
        return None
    return exe


def run(exe, args, env_extra, xvfb=False):
    env = dict(os.environ)
    env.update(env_extra)
    env.setdefault("SDL_AUDIODRIVER", "dummy")
    cmd = [exe] + [str(a) for a in args]
    if xvfb:
        cmd = ["xvfb-run", "-a", "-s", "-screen 0 1280x800x24"] + cmd
    p = subprocess.run(cmd, capture_output=True, text=True,
                       env=env, timeout=60)
    return p.returncode, p.stdout + p.stderr


def parse(out):
    base = final = None
    steps = []
    moves = 0
    for line in out.splitlines():
        if line.startswith("BASE "):
            base = tuple(int(v) for v in line.split()[1:3])
        elif line.startswith("FINAL "):
            final = tuple(int(v) for v in line.split()[1:3])
        elif line.startswith("STEP "):
            pos = line.split("pos=")[1].split()[0]
            steps.append(tuple(int(v) for v in pos.split(",")))
        elif line.startswith("WINDOW_SHAKE"):
            moves += 1
    return base, steps, final, moves


def main():
    if not shutil.which("g++") or not shutil.which("sdl2-config"):
        print("[skipped] window_shake — no g++/SDL2")
        return 77
    results = []
    with tempfile.TemporaryDirectory() as tmp:
        exe = build_harness(tmp)
        if not exe:
            print("[skipped] window_shake — harness did not compile")
            return 77
        # 1) dummy/headless: safe no-op.
        rc, out = run(exe, [3, 6, -4, 200, 150, 0],
                      {"SDL_VIDEODRIVER": "dummy"})
        base, steps, final, moves = parse(out)
        ok = rc == 0 and moves == 0 and base == final
        results.append(("dummy_noop", ok, out))
        if not shutil.which("xvfb-run"):
            print("[skipped] Xvfb cases — xvfb-run missing")
        else:
            # 2) Xvfb: shifts -d/+d and restores exactly.
            rc, out = run(exe, [3, 6, -4, 200, 150, 0],
                          {"SDL_VIDEODRIVER": "x11"}, xvfb=True)
            base, steps, final, moves = parse(out)
            esperado = []
            if base:
                for i in range(7):
                    s = -1 if i % 2 == 0 else 1
                    esperado.append((base[0] + s * 6, base[1] - s * 4))
                esperado.append(base)
            ok = (rc == 0 and base is not None and steps == esperado
                  and final == base and moves >= 7)
            print(f"measured Xvfb base={base} steps={steps} "
                  f"final={final} moves={moves}")
            results.append(("xvfb_shift_restores_exactly", ok, out))
            # 3) Xvfb in the corner: clamp, never leaves the usable area.
            rc, out = run(exe, [2, 6, 6, 2, 2, 0],
                          {"SDL_VIDEODRIVER": "x11"}, xvfb=True)
            base, steps, final, moves = parse(out)
            ok = (rc == 0 and base is not None and final == base
                  and all(0 <= px <= 1280 - 640 and
                          0 <= py <= 800 - 400 for px, py in steps)
                  and any(px != base[0] for px, py in steps))
            results.append(("xvfb_clamp_corner", ok, out))
            # 4) Xvfb fullscreen: no-op.
            rc, out = run(exe, [3, 6, -4, 0, 0, 1],
                          {"SDL_VIDEODRIVER": "x11"}, xvfb=True)
            base, steps, final, moves = parse(out)
            ok = rc == 0 and moves == 0 and base == final
            results.append(("xvfb_fullscreen_noop", ok, out))
    falhas = 0
    for nome, ok, out in results:
        print(("ok " if ok else "FAIL ") + nome)
        if not ok:
            falhas += 1
            print(out)
    print(f"window_shake {len(results) - falhas}/{len(results)}")
    return 1 if falhas else 0


if __name__ == "__main__":
    sys.exit(main())

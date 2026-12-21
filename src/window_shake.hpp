// Window shake for opcode 0x3b (section 63, 0.1.33).
//
// Parameters proven in the original binary (T_LOVE95.EXE):
// - Handler 0x40bca0 (docs/pseudos/pseudo_0x40bca0.c): the opcode
//   body is [count:u8][dx:i8][dy:i8]; it writes dx to display+0x24d4,
//   dy to +0x24d8, count to +0x24dc, counter(+0x24e0)=0 and
//   state(+0x243c)=0. Amplitude and duration come from the script; they are not
//   engine constants: duration = (2*count+2) display ticks.
// - Tick 0x40f719 (docs/full_disasm.txt f719-f866): if
//   counter>=count, it completes (op=-1) by calling 0x20438, the
//   MFC CenterWindow (re-centers clamped to the usable area, SWP flags
//   0x15). Otherwise it reads the window's current rectangle and moves
//   relative to it: state 0: -d (state=1); state 1: +2d
//   (state=2); state 2: -2d, counter++ (state=1). That is, the
//   window oscillates between base-d and base+d, one step per tick, and
//   ends at base-d before re-centering. The move uses the wrapper
//   0x1df00 (SetWindowPos) with flags 5 (SWP_NOSIZE|SWP_NOZORDER).
// - Pacing: OnIdle 0x401a30 only ticks when now > last+17 ms
//   (gate already modeled in RenderService::tick, section 30).
//
// The RenderService already models count/dx/dy and exposes shakeOffset()
// (-d/+d/0,0). This module is the missing half: applying the
// offset to the real SDL window. Deliberate differences from
// the original, as a port requirement: it restores the exact position
// from before the shake (the original re-centers; if the window
// was already centered, the result is the same), never steals focus
// (SDL_SetWindowPosition neither raises nor activates the window; the
// original SetWindowPos did not even pass SWP_NOACTIVATE on the move),
// clamping to the display's usable area so it does not leave the screen, and a safe
// no-op with no real window (fullscreen, minimized/hidden, headless
// dummy/offscreen driver). Dragging the window midway through the
// shake shifts the base along with it, like the original relative move.
#pragma once

#include <algorithm>
#include <optional>
#include <utility>

namespace window_shake {

struct Bounds {
    int x{}, y{}, w{}, h{};
};

// Clamped target: the whole window inside the usable area when it
// fits; if it does not fit on an axis, that axis does not move (it stays at the
// base), so the shake never pushes the window out.
inline std::pair<int, int> clampTarget(int baseX, int baseY,
                                       int offX, int offY,
                                       int winW, int winH,
                                       const std::optional<Bounds>& b) {
    int tx = baseX + offX;
    int ty = baseY + offY;
    if (b) {
        if (winW <= b->w)
            tx = std::clamp(tx, b->x, b->x + b->w - winW);
        else
            tx = baseX;
        if (winH <= b->h)
            ty = std::clamp(ty, b->y, b->y + b->h - winH);
        else
            ty = baseY;
    }
    return {tx, ty};
}

// Pure state machine (no SDL): it receives the RenderService's current
// offset and the window's current position each frame and
// returns the position to apply, or nullopt if nothing changes.
struct State {
    bool active{false};
    int baseX{}, baseY{};       // exact position to restore
    int lastTargetX{}, lastTargetY{}; // last applied target
    int lastOffX{}, lastOffY{};

    // movable=false (fullscreen/dummy/minimized): safe no-op;
    // if a shake was active and the offset reached zero, it only ends
    // the state without moving (the window is no longer where it was).
    std::optional<std::pair<int, int>> update(
            std::pair<int, int> offset, int curX, int curY,
            int winW, int winH,
            const std::optional<Bounds>& bounds, bool movable) {
        if (!movable) {
            if (offset == std::pair<int, int>{0, 0}) active = false;
            return std::nullopt;
        }
        if (!active) {
            if (offset == std::pair<int, int>{0, 0})
                return std::nullopt;
            active = true;
            baseX = curX;
            baseY = curY;
            lastTargetX = curX;
            lastTargetY = curY;
            lastOffX = lastOffY = 0;
        } else if (curX != lastTargetX || curY != lastTargetY) {
            // The user dragged (or the WM adjusted) midway through the
            // shake: the base follows, as in the original's relative
            // move; restoration goes to the new base.
            baseX += curX - lastTargetX;
            baseY += curY - lastTargetY;
            lastTargetX = curX;
            lastTargetY = curY;
        }
        if (offset == std::pair<int, int>{lastOffX, lastOffY} &&
            offset != std::pair<int, int>{0, 0})
            return std::nullopt; // same step, nothing to do
        lastOffX = offset.first;
        lastOffY = offset.second;
        if (offset == std::pair<int, int>{0, 0}) {
            active = false;
            lastTargetX = baseX;
            lastTargetY = baseY;
            if (curX == baseX && curY == baseY) return std::nullopt;
            return std::pair<int, int>{baseX, baseY}; // exact
        }
        const auto target = clampTarget(baseX, baseY, offset.first,
                                        offset.second, winW, winH,
                                        bounds);
        lastTargetX = target.first;
        lastTargetY = target.second;
        if (target.first == curX && target.second == curY)
            return std::nullopt;
        return target;
    }

    // Ends without moving (switch to fullscreen, quit): the next
    // non-zero offset starts a new shake from the current position.
    void cancel() { active = false; lastOffX = lastOffY = 0; }
};

} // namespace window_shake

#ifdef TRUELOVE_WINDOW_SHAKE_SDL
// SDL glue (include <SDL.h> first and define the macro): used by the
// app and by truelove_ui; the selftest uses only the pure part above.
#include <cstdio>
#include <cstring>
#include <string>

namespace window_shake {

// Driver with no real window: headless/dummy/offscreen become a no-op.
inline bool driverHasRealWindow() {
    const char* drv = SDL_GetCurrentVideoDriver();
    if (!drv) return false;
    return std::strcmp(drv, "dummy") != 0 &&
           std::strcmp(drv, "offscreen") != 0;
}

inline bool windowMovable(SDL_Window* win) {
    if (!win || !driverHasRealWindow()) return false;
    const Uint32 flags = SDL_GetWindowFlags(win);
    if (flags & (SDL_WINDOW_FULLSCREEN |
                 SDL_WINDOW_FULLSCREEN_DESKTOP |
                 SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN))
        return false;
    // A window covering the whole display does not move either.
    // (With no WM -- test Xvfb -- SDL does not even set the fullscreen
    // bit: measured flags=0x204; that is why the app also
    // passes the fullscreen state it controls itself.)
    int winW = 0, winH = 0;
    SDL_GetWindowSize(win, &winW, &winH);
    const int disp = SDL_GetWindowDisplayIndex(win);
    SDL_Rect bounds{};
    if (disp >= 0 && SDL_GetDisplayBounds(disp, &bounds) == 0 &&
        winW >= bounds.w && winH >= bounds.h)
        return false;
    return true;
}

// Applies the current offset to the window. Logs WINDOW_SHAKE on each
// real move (base/offset/target/position read back), which
// also serves as a measurement on a virtual display. It never raises or
// focuses the window: only SDL_SetWindowPosition.
inline void applyToWindow(State& st, SDL_Window* win,
                          std::pair<int, int> offset,
                          bool allowMove = true) {
    if (!win) return;
    int curX = 0, curY = 0, winW = 0, winH = 0;
    SDL_GetWindowPosition(win, &curX, &curY);
    SDL_GetWindowSize(win, &winW, &winH);
    std::optional<Bounds> bounds;
    const int disp = SDL_GetWindowDisplayIndex(win);
    SDL_Rect usable{};
    if (disp >= 0 && SDL_GetDisplayUsableBounds(disp, &usable) == 0)
        bounds = Bounds{usable.x, usable.y, usable.w, usable.h};
    const bool wasActive = st.active;
    const auto target = st.update(offset, curX, curY, winW, winH,
                                  bounds,
                                  allowMove && windowMovable(win));
    if (!target) return;
    SDL_SetWindowPosition(win, target->first, target->second);
    int gotX = 0, gotY = 0;
    SDL_GetWindowPosition(win, &gotX, &gotY);
    std::printf("WINDOW_SHAKE base=%d,%d offset=%d,%d target=%d,%d "
                "pos=%d,%d restore=%d\n",
                st.baseX, st.baseY, offset.first, offset.second,
                target->first, target->second, gotX, gotY,
                (wasActive && !st.active) ? 1 : 0);
    std::fflush(stdout);
}

} // namespace window_shake
#endif // TRUELOVE_WINDOW_SHAKE_SDL

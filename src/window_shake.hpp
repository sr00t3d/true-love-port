// Sacudida de janela do opcode 0x3b (secao 63, 0.1.33).
//
// Parametros provados no binario original (T_LOVE95.EXE):
// - Handler 0x40bca0 (docs/pseudos/pseudo_0x40bca0.c): corpo do
//   opcode e [count:u8][dx:i8][dy:i8]; grava dx em display+0x24d4,
//   dy em +0x24d8, count em +0x24dc, counter(+0x24e0)=0 e
//   state(+0x243c)=0. Amplitude e duracao vem do script, nao sao
//   constantes do engine: duracao = (2*count+2) ticks de display.
// - Tick 0x40f719 (docs/full_disasm.txt f719-f866): se
//   counter>=count, conclui (op=-1) chamando 0x20438, o
//   CenterWindow do MFC (recentra com clamp na area util, flags
//   SWP 0x15). Senao le o retangulo atual da janela e move
//   relativo a ele: state 0: -d (state=1); state 1: +2d
//   (state=2); state 2: -2d, counter++ (state=1). Ou seja, a
//   janela oscila entre base-d e base+d, um passo por tick, e
//   termina em base-d antes de recentrar. O move usa o wrapper
//   0x1df00 (SetWindowPos) com flags 5 (SWP_NOSIZE|SWP_NOZORDER).
// - Ritmo: OnIdle 0x401a30 so ticka quando now > ultimo+17 ms
//   (gate ja modelado em RenderService::tick, secao 30).
//
// O RenderService ja modela count/dx/dy e expoe shakeOffset()
// (-d/+d/0,0). Este modulo e a metade que faltava: aplicar o
// offset na janela SDL de verdade. Diferencas deliberadas em
// relacao ao original, por requisito do port: restaura a posicao
// exata de antes da sacudida (o original recentra; se a janela
// ja estava centrada, o resultado e o mesmo), nunca rouba foco
// (SDL_SetWindowPosition nao levanta nem ativa a janela; o
// SetWindowPos original nem passava SWP_NOACTIVATE no move),
// clamp na area util do display para nao sair da tela, e no-op
// seguro sem janela real (fullscreen, minimizada/oculta, driver
// dummy/offscreen de headless). Arrastar a janela no meio da
// sacudida desloca a base junto, como o move relativo original.
#pragma once

#include <algorithm>
#include <optional>
#include <utility>

namespace window_shake {

struct Bounds {
    int x{}, y{}, w{}, h{};
};

// Alvo clampado: janela inteira dentro da area util quando ela
// cabe; se nao cabe num eixo, esse eixo nao se move (fica na
// base), para a sacudida nunca empurrar a janela para fora.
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

// Maquina de estado pura (sem SDL): recebe o offset corrente do
// RenderService e a posicao atual da janela a cada frame e
// devolve a posicao a aplicar, ou nullopt se nada muda.
struct State {
    bool active{false};
    int baseX{}, baseY{};       // posicao exata a restaurar
    int lastTargetX{}, lastTargetY{}; // ultimo alvo aplicado
    int lastOffX{}, lastOffY{};

    // movable=false (fullscreen/dummy/minimizada): no-op seguro;
    // se uma sacudida estava ativa e o offset zerou, so encerra
    // o estado sem mover (a janela ja nao esta onde estava).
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
            // Usuario arrastou (ou o WM ajustou) no meio da
            // sacudida: a base acompanha, como no move relativo
            // do original; a restauracao vai para a nova base.
            baseX += curX - lastTargetX;
            baseY += curY - lastTargetY;
            lastTargetX = curX;
            lastTargetY = curY;
        }
        if (offset == std::pair<int, int>{lastOffX, lastOffY} &&
            offset != std::pair<int, int>{0, 0})
            return std::nullopt; // mesmo passo, nada a fazer
        lastOffX = offset.first;
        lastOffY = offset.second;
        if (offset == std::pair<int, int>{0, 0}) {
            active = false;
            lastTargetX = baseX;
            lastTargetY = baseY;
            if (curX == baseX && curY == baseY) return std::nullopt;
            return std::pair<int, int>{baseX, baseY}; // exata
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

    // Encerra sem mover (troca p/ fullscreen, quit): o proximo
    // offset nao-zero comeca uma sacudida nova da posicao atual.
    void cancel() { active = false; lastOffX = lastOffY = 0; }
};

} // namespace window_shake

#ifdef TRUELOVE_WINDOW_SHAKE_SDL
// Cola SDL (incluir <SDL.h> antes e definir a macro): usada pelo
// app e pelo truelove_ui; o selftest usa so a parte pura acima.
#include <cstdio>
#include <cstring>
#include <string>

namespace window_shake {

// Driver sem janela real: headless/dummy/offscreen viram no-op.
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
    // Janela cobrindo o display inteiro tambem nao se move.
    // (Sem WM -- Xvfb de teste -- o SDL nem poe o bit de
    // fullscreen: medido flags=0x204; por isso o app tambem
    // passa o estado de fullscreen que ele proprio controla.)
    int winW = 0, winH = 0;
    SDL_GetWindowSize(win, &winW, &winH);
    const int disp = SDL_GetWindowDisplayIndex(win);
    SDL_Rect bounds{};
    if (disp >= 0 && SDL_GetDisplayBounds(disp, &bounds) == 0 &&
        winW >= bounds.w && winH >= bounds.h)
        return false;
    return true;
}

// Aplica o offset corrente na janela. Loga WINDOW_SHAKE a cada
// move real (base/offset/alvo/posicao lida de volta), o que
// tambem serve de medida em display virtual. Nunca levanta nem
// foca a janela: so SDL_SetWindowPosition.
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

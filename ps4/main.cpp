// TrueLove PS4 -- full script VM wired up.
//
// RULE: the physical PlayStation 4 is in charge,
// the emulator is only a test bench. Nothing that only works in
// shadPS4 may be the main path; anything bench-only is marked as a
// test. That is why this host uses only console APIs: sceVideoOut,
// scePad, sceAudioOut, sceUserService and libkernel -- no SDL.
//
// It reuses the Linux port core without duplicating logic: ScriptVM,
// RenderService (640x400, PT-BR overlay, plates, calendar),
// AudioService (MIDI/WAV, FM/OPL synth, streaming), UiService,
// ResourceService and SaveService all compile from the same repo
// src/. What is PS4-only lives here: direct sceVideoOut
// presentation, controller input by default: D-pad/stick navigates
// the clickable items of the current wait with a visible highlight
// over the focused item, X confirms, O goes back/cancels, triangle
// is menu/right click, square is Enter -- no free cursor in front
// of someone playing with a controller. The mouse is optional
// support from the console itself: the cursor only appears if the
// person touches the DualShock 4 touchpad or enables mouse mode
// with R3 (stick moves the cursor, X clicks); the D-pad returns to
// focus. A USB mouse has no usable signature in OpenOrbis 0.5.4
// (Mouse.h is a stub), so it is not promised. The language selector,
// external game files and writable state outside the package also
// live here.
//
// Game files (the user's, never in the .pkg): DATE, DATG, MRS,
// MIDI, EFF in
//   /data/truelove/  /mnt/usb0/truelove/  /mnt/usb0/
//   /app0/gamefiles/ (shadPS4 bench only)  /app0/
// SAVE/END never accompany the game nor seed the state: the save is
// the player's, created by the game in the writable state (debug
// stays on the author's PC). The own PT-BR translation ships in the
// package at /app0/assets/misc/Datebr (same as the
// Linux distribution); an external copy at
// lang/pt-br-propria/Datebr takes priority.
// Player state (SAVE/END/language.txt) in a writable console
// folder, in this order:
//   /data/truelove/save/  /mnt/usb0/truelove/save/
// (/app0 is read-only on real hardware; it only enters as a last
// bench resort, declared in the log.)
//
// Audio: a dedicated thread on the main sceAudioOut port, 48 kHz
// S16 stereo, 256-frame granularity, mixing the AudioService BGM
// stream (22050 mono, linearly resampled) and the active effect PCM.
// Core FM/OPL timbre, own parameters, no fluidsynth, no soundfont
// and no third-party asset: it is the console sound decision,
// measured against the Linux FluidR3 GM and declared as an
// approximation, never equality.
//
// The autopilot is BENCH ONLY: it only engages if autopilot.txt
// exists in /app0/gamefiles/ (the shadPS4 folder), never from /data
// or USB, and never through idleness -- on real hardware, without
// that bench file, the game waits for the person forever. The route
// plays only through the controller path and records PNG captures
// in <state>/captures/. Any controller input cancels it.

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <mutex>
#include <thread>
#include <orbis/AudioOut.h>
#include <orbis/Pad.h>
#include <orbis/Sysmodule.h>
#include <orbis/SystemService.h>
#include <orbis/UserService.h>
#include <orbis/VideoOut.h>
#include <orbis/libkernel.h>
#include <sys/stat.h>
#include <unistd.h>

#include "audio_service.hpp"
#include "font_data.hpp"
#include "dat_reader.hpp"
#include "render_service.hpp"
#include "resource_service.hpp"
#include "save_service.hpp"
#include "script_vm.hpp"
#include "ui_service.hpp"

namespace {

// ---------- file utilities ----------
bool fileExists(const std::string& p) {
    struct stat st {};
    return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}
long fileSize(const std::string& p) {
    struct stat st {};
    return ::stat(p.c_str(), &st) == 0 ? long(st.st_size) : -1;
}
std::string readTextFile(const std::string& p) {
    FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) return {};
    std::string out;
    char buf[256];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
    std::fclose(f);
    return out;
}
void mkdirs(const std::string& path) {
    std::string cur;
    for (size_t i = 0; i < path.size(); ++i) {
        cur += path[i];
        if (path[i] == '/' && cur.size() > 1)
            ::mkdir(cur.substr(0, cur.size() - 1).c_str(), 0777);
    }
    ::mkdir(path.c_str(), 0777);
}
bool writableDir(const std::string& dir) {
    mkdirs(dir);
    const std::string probe = dir + "/.probe";
    FILE* f = std::fopen(probe.c_str(), "wb");
    if (!f) return false;
    std::fputs("ok", f);
    std::fclose(f);
    ::unlink(probe.c_str());
    return true;
}

// Console clock/wait (no SDL): process counter and
// sceKernelUsleep, the same on real hardware and on the bench.
uint32_t nowMs() {
    const uint64_t freq = sceKernelGetProcessTimeCounterFrequency();
    const uint64_t cnt = sceKernelGetProcessTimeCounter();
    return freq ? uint32_t(cnt * 1000 / freq) : 0;
}

// Debug log on the console itself (/data/truelove/ps4-debug.log),
// readable over FTP: on real hardware stdout is not visible, and the
// first physical boot stayed on the system splash (pic1) while the
// app ran behind it, so VideoOut results must be provable after.
FILE* g_log = nullptr;
void dlog(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    std::printf("%s", buf);
    if (!g_log) {
        g_log = std::fopen("/data/truelove/ps4-debug.log", "ab");
        if (!g_log) g_log = std::fopen("/mnt/usb0/truelove-debug.log", "ab");
    }
    if (g_log) { std::fputs(buf, g_log); std::fflush(g_log); }
}

// ---------- VideoOut presentation ----------
// Follows the OpenOrbis graphics sample path that is proven on real
// hardware: flip equeue + wait for the flip, 1920x1080 cap, buffers
// on 2 MB boundaries. The bench (shadPS4) accepted flips submitted
// with no wait and unaligned second buffer; the physical console
// kept the system splash on screen.
int g_video = -1;
OrbisKernelEqueue g_flipQueue = 0;
int g_vw = 1920, g_vh = 1080;
uint32_t* g_vbuf[2] = {nullptr, nullptr};
int g_vidx = 0;
int64_t g_flipId = 0;

uint32_t packRgb(int r, int g, int b) {
    return 0x80000000u | (uint32_t(r) << 16) | (uint32_t(g) << 8) |
           uint32_t(b);
}

bool videoInit() {
    g_video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN,
                              ORBIS_VIDEO_OUT_BUS_MAIN, 0, nullptr);
    if (g_video < 0) {
        std::printf("[truelove-ps4] sceVideoOutOpen failed %d\n", g_video);
        return false;
    }
    OrbisVideoOutResolutionStatus st {};
    int reportedW = 0, reportedH = 0;
    if (sceVideoOutGetResolutionStatus(g_video, &st) == 0 &&
        st.width >= 640 && st.height >= 400) {
        reportedW = int(st.width);
        reportedH = int(st.height);
        // Cap at 1280x720 (960x540 is rejected by RegisterBuffers on the physical console): the console scales the buffer to the TV,
        // and the CPU nearest-neighbour scale of a 640x400 frame is
        // the frame cost on the physical Jaguar cores (1920x1080
        // buffers made the first physical test visibly slow).
        g_vw = std::min(reportedW, 1280);
        g_vh = std::min(reportedH, 720);
    }
    dlog("[truelove-ps4] VideoOut reported %dx%d buffers %dx%d\n",
         reportedW, reportedH, g_vw, g_vh);
    // Flip queue, as in the sample: without waiting for flips the
    // queue fills and the physical console never leaves the splash.
    int qrc = sceKernelCreateEqueue(&g_flipQueue, "truelove flip queue");
    int arc = qrc == 0
                  ? sceVideoOutAddFlipEvent(g_flipQueue, g_video, nullptr)
                  : -1;
    dlog("[truelove-ps4] flip queue create=%d addEvent=%d\n", qrc, arc);
    const size_t bufSize = size_t(g_vw) * g_vh * 4;
    const size_t align = 0x200000;
    const size_t stride = ((bufSize + align - 1) / align) * align;
    const size_t total = stride * 2;
    off_t off = 0;
    int rc = sceKernelAllocateDirectMemory(
        0, sceKernelGetDirectMemorySize(), total, align, 3, &off);
    if (rc < 0) {
        std::printf("[truelove-ps4] AllocateDirectMemory %d\n", rc);
        return false;
    }
    void* mem = nullptr;
    rc = sceKernelMapDirectMemory(&mem, total, 0x33, 0, off, align);
    if (rc < 0 || !mem) {
        std::printf("[truelove-ps4] MapDirectMemory %d\n", rc);
        return false;
    }
    g_vbuf[0] = static_cast<uint32_t*>(mem);
    g_vbuf[1] = reinterpret_cast<uint32_t*>(static_cast<char*>(mem) + stride);
    OrbisVideoOutBufferAttribute attr {};
    sceVideoOutSetBufferAttribute(&attr, 0x80000000,
                                  ORBIS_VIDEO_OUT_TILING_MODE_LINEAR, 0,
                                  g_vw, g_vh, g_vw);
    void* bufs[2] = {g_vbuf[0], g_vbuf[1]};
    rc = sceVideoOutRegisterBuffers(g_video, 0, bufs, 2, &attr);
    dlog("[truelove-ps4] RegisterBuffers rc=%d\n", rc);
    if (rc < 0) {
        std::printf("[truelove-ps4] RegisterBuffers %d\n", rc);
        return false;
    }
    sceVideoOutSetFlipRate(g_video, ORBIS_VIDEO_OUT_FLIP_60HZ);
    // Dismiss the system splash (pic1). Without this the physical
    // console keeps the splash on screen forever while the app runs
    // behind it -- flips succeed, nothing is visible. The bench
    // (shadPS4) has no splash, so it never showed. Same call as the
    // OpenOrbis piglet sample setup.
    const uint32_t mrc = sceSysmoduleLoadModuleInternal(
        ORBIS_SYSMODULE_INTERNAL_SYSTEM_SERVICE);
    const int32_t hrc = sceSystemServiceHideSplashScreen();
    dlog("[truelove-ps4] hide splash loadModule=%u hide=%d\n", mrc, hrc);
    return true;
}

// 640x400 RenderService frame with the controller overlay already
// drawn (focus highlight / support cursor / footer), scaled to the
// display with letterbox. shake = 0x3b shake offset in game pixels
// (there is no window; it shifts the presented frame).
void present(const Surface& frame, std::pair<int, int> shake) {
    if (g_video < 0) return;
    const uint32_t presentStart = nowMs();
    // Scale into cached staging RAM, then one sequential memcpy to
    // the VideoOut buffer: per-pixel writes straight into direct
    // (GPU) memory measured 43 ms/frame on the physical console.
    static std::vector<uint32_t> stage;
    if (int(stage.size()) != g_vw * g_vh) stage.assign(size_t(g_vw) * g_vh, 0);
    uint32_t* px = stage.data();
    int dw = g_vw, dh = dw * kGameH / kGameW;
    if (dh > g_vh) { dh = g_vh; dw = dh * kGameW / kGameH; }
    const int ox = (g_vw - dw) / 2 + shake.first * dw / kGameW;
    const int oy = (g_vh - dh) / 2 + shake.second * dh / kGameH;
    // Clear only the letterbox bars, not the whole buffer, and reuse
    // a scaled row when the source row repeats (720/400 = 1.8x, so
    // most rows repeat): the physical CPU pays per pixel here.
    const uint32_t bar = packRgb(8, 8, 14);
    for (int y = 0; y < g_vh; ++y) {
        uint32_t* dst = &px[size_t(y) * g_vw];
        if (y < oy || y >= oy + dh) {
            for (int x = 0; x < g_vw; ++x) dst[x] = bar;
        } else {
            for (int x = 0; x < ox && x < g_vw; ++x) dst[x] = bar;
            for (int x = std::max(ox + dw, 0); x < g_vw; ++x) dst[x] = bar;
        }
    }
    static std::vector<int> xmap;
    static int xmapDw = 0;
    if (xmapDw != dw) {
        xmap.assign(dw, 0);
        for (int x = 0; x < dw; ++x) xmap[x] = x * kGameW / dw;
        xmapDw = dw;
    }
    int prevSy = -1;
    const uint32_t* prevRow = nullptr;
    for (int y = 0; y < dh; ++y) {
        const int sy = y * kGameH / dh;
        const int dy = oy + y;
        if (dy < 0 || dy >= g_vh) continue;
        uint32_t* dst = &px[size_t(dy) * g_vw];
        if (sy == prevSy && prevRow && ox >= 0 && ox + dw <= g_vw) {
            std::memcpy(dst + ox, prevRow, size_t(dw) * sizeof(uint32_t));
            continue;
        }
        const Rgba* src = &frame.px[size_t(sy) * kGameW];
        for (int x = 0; x < dw; ++x) {
            const int dx = ox + x;
            if (dx < 0 || dx >= g_vw) continue;
            const Rgba c = src[xmap[x]];
            dst[dx] = packRgb(c.r, c.g, c.b);
        }
        prevSy = sy;
        prevRow = (ox >= 0 && ox + dw <= g_vw) ? dst + ox : nullptr;
    }
    std::memcpy(g_vbuf[g_vidx], px, size_t(g_vw) * g_vh * sizeof(uint32_t));
    const int64_t flipId = ++g_flipId;
    const int rc = sceVideoOutSubmitFlip(
        g_video, g_vidx, ORBIS_VIDEO_OUT_FLIP_VSYNC, flipId);
    if (flipId <= 5 || rc < 0) {
        OrbisVideoOutFlipStatus fs {};
        const int frc = sceVideoOutGetFlipStatus(g_video, &fs);
        dlog("[truelove-ps4] flip %lld rc=%d statusRc=%d flipArg=%lld "
             "pending=%d gpuPending=%d current=%d\n",
             (long long)flipId, rc, frc, (long long)fs.flipArg,
             fs.numFlipPending, fs.numGpuFlipPending, fs.currentBuffer);
    }
    // No flip wait: on the physical console flips succeed queued
    // (proven in the 0.05 debug log; the stuck splash was the
    // missing hide call, not the flip path), and waiting on the
    // flip equeue made the game visibly slow. Pace to ~60 Hz here
    // instead: present is called once per loop iteration.
    static uint32_t lastPresentEnd = 0;
    static uint32_t presentMsSum = 0, presentMsMax = 0;
    static uint32_t intervalSum = 0, intervalMax = 0;
    const uint32_t presentMs = nowMs() - presentStart;
    presentMsSum += presentMs;
    presentMsMax = std::max(presentMsMax, presentMs);
    if (lastPresentEnd) {
        const uint32_t interval = presentStart - lastPresentEnd;
        intervalSum += interval;
        intervalMax = std::max(intervalMax, interval);
    }
    if (flipId % 300 == 0) {
        OrbisVideoOutFlipStatus fs {};
        sceVideoOutGetFlipStatus(g_video, &fs);
        dlog("[truelove-ps4] present avg=%ums max=%ums interval "
             "avg=%ums max=%ums flipArg=%lld pending=%d\n",
             presentMsSum / 300, presentMsMax, intervalSum / 300,
             intervalMax, (long long)fs.flipArg, fs.numFlipPending);
        presentMsSum = 0;
        presentMsMax = 0;
        intervalSum = 0;
        intervalMax = 0;
    }
    // Pace at 17 ms, just over the 16.7 ms vsync: pacing under it
    // lets the flip queue build to two pending frames, which is
    // felt as cursor latency on the physical console.
    const uint32_t elapsed = nowMs() - lastPresentEnd;
    if (lastPresentEnd && elapsed < 17)
        sceKernelUsleep((17 - elapsed) * 1000);
    lastPresentEnd = nowMs();
    g_vidx = 1 - g_vidx;
}

// ---------- controller by default, mouse as support ----------
// Focusable item in game coordinates. It comes, in this order, from:
// enabled items of the current 0xad poll (exposed by the VM),
// CHOICE_WINDOW 0x71 options when the poll carries no items, or 0xae
// regions collected on the last evaluation of a state-4 screen
// (e.g. MUSIC ROOM, where the click dispatches and the script tests
// the position against the following regions -- after the first
// click the real regions become focus items). With no enumerable
// item (state-4 dialogue), X advances and the D-pad opens a 16x16
// focus grid to reach position-sensitive controls without a free
// cursor.
struct FocusItem {
    int x1{}, y1{}, x2{}, y2{};
    int cx() const { return (x1 + x2) / 2; }
    int cy() const { return (y1 + y2) / 2; }
};

void blendRect(Surface& s, int x, int y, int w, int h, Rgba c, int alpha) {
    for (int j = y; j < y + h; ++j)
        for (int i = x; i < x + w; ++i) {
            if (!s.inside(i, j)) continue;
            Rgba& d = s.px[size_t(j) * s.w + i];
            d.r = uint8_t((c.r * alpha + d.r * (255 - alpha)) / 255);
            d.g = uint8_t((c.g * alpha + d.g * (255 - alpha)) / 255);
            d.b = uint8_t((c.b * alpha + d.b * (255 - alpha)) / 255);
            d.a = 255;
        }
}
void frameThick(Surface& s, int x, int y, int w, int h, Rgba c, int t) {
    for (int i = 0; i < t; ++i) s.frameRect(x + i, y + i, w - 2 * i, h - 2 * i, c);
}
int textWidthSurf(const std::string& text) {
    int w = 0;
    for (unsigned char c : text)
        w += c == ' ' ? 4 : (c >= 32 && c < 127 ? kFontAdvance[c - 32] : 8);
    return w;
}
void drawTextSurf(Surface& s, int x, int y, const std::string& text, Rgba c) {
    int cx = x;
    for (unsigned char ch : text) {
        if (ch == ' ') { cx += 4; continue; }
        if (ch < 32 || ch >= 127) { cx += 8; continue; }
        const auto& glyph = kFontGlyphs[ch - 32];
        for (int row = 0; row < kFontGlyphH; ++row) {
            const uint16_t bits = glyph[size_t(row)];
            if (!bits) continue;
            for (int col = 0; col < kFontGlyphW; ++col)
                if (bits & (1u << (15 - col))) s.put(cx + col, y + row, c);
        }
        cx += kFontAdvance[ch - 32];
    }
}
// Controller button icons (14x14): 0=X, 1=O, 2=triangle, 3=square.
void drawPadIcon(Surface& s, int x, int y, int kind, Rgba c) {
    if (kind == 0) {
        for (int i = 0; i < 12; ++i) {
            s.put(x + 1 + i, y + 1 + i, c); s.put(x + 2 + i, y + 1 + i, c);
            s.put(x + 12 - i, y + 1 + i, c); s.put(x + 11 - i, y + 1 + i, c);
        }
    } else if (kind == 1) {
        for (int i = 0; i < 14; ++i)
            for (int j = 0; j < 14; ++j) {
                const int dx = i - 6, dy = j - 6;
                const int d2 = dx * dx + dy * dy;
                if (d2 >= 30 && d2 <= 49) s.put(x + i, y + j, c);
            }
    } else if (kind == 2) {
        for (int i = 0; i < 13; ++i) {
            s.put(x + 6 - i / 2, y + 1 + i, c);
            s.put(x + 7 + i / 2, y + 1 + i, c);
        }
        for (int i = 0; i < 14; ++i) s.put(x + i, y + 13, c);
    } else {
        frameThick(s, x + 1, y + 1, 12, 12, c, 2);
    }
}
void drawFocusHighlight(Surface& s, const FocusItem& it) {
    const int x = std::max(0, it.x1 - 3), y = std::max(0, it.y1 - 3);
    const int w = std::min(kGameW - x, it.x2 - it.x1 + 6);
    const int h = std::min(kGameH - y, it.y2 - it.y1 + 6);
    if (w < 6 || h < 6) return;
    blendRect(s, it.x1, it.y1, it.x2 - it.x1, it.y2 - it.y1,
              Rgba{255, 190, 70, 255}, 42);
    frameThick(s, x, y, w, h, Rgba{18, 16, 10, 255}, 2);
    frameThick(s, x + 2, y + 2, w - 4, h - 4, Rgba{255, 205, 85, 255}, 2);
    // Reinforced corners: the highlight stays readable over bright art.
    const Rgba amber{255, 220, 120, 255};
    const int L = 10;
    for (int i = 0; i < L; ++i) {
        for (int t = 0; t < 3; ++t) {
            s.put(x + i, y + t, amber); s.put(x + t, y + i, amber);
            s.put(x + w - 1 - i, y + t, amber); s.put(x + w - 1 - t, y + i, amber);
            s.put(x + i, y + h - 1 - t, amber); s.put(x + t, y + h - 1 - i, amber);
            s.put(x + w - 1 - i, y + h - 1 - t, amber);
            s.put(x + w - 1 - t, y + h - 1 - i, amber);
        }
    }
}
void drawCursorSurf(Surface& s, float fx, float fy) {
    const int x = int(fx), y = int(fy);
    for (int i = 0; i < 16; ++i)
        for (int j = 0; j < 2 + i / 2; ++j)
            s.put(x + j + 1, y + i,
                  j == 0 ? Rgba{255, 240, 180, 255} : Rgba{20, 20, 30, 255});
}
void drawFooter(Surface& s, bool pt, bool top) {
    const int y = top ? 0 : kGameH - 24;
    blendRect(s, 0, y, kGameW, 24, Rgba{10, 10, 16, 255}, 170);
    struct Part { int icon; const char* pt; const char* en; };
    const Part parts[] = {{0, "confirma", "confirm"}, {1, "volta", "back"},
                          {2, "menu", "menu"}, {3, "Enter", "Enter"}};
    int x = 14;
    const Rgba ink{238, 232, 214, 255};
    for (const Part& part : parts) {
        drawPadIcon(s, x, y + 5, part.icon, Rgba{255, 205, 85, 255});
        x += 18;
        const std::string label = pt ? part.pt : part.en;
        drawTextSurf(s, x, y + 2, label, ink);
        x += textWidthSurf(label) + 18;
    }
    const std::string tail = pt ? "R3: mouse (suporte)" : "R3: mouse (support)";
    drawTextSurf(s, kGameW - textWidthSurf(tail) - 12, y + 2, tail,
                 Rgba{178, 184, 200, 255});
}
void drawHelp(Surface& s, bool pt) {
    blendRect(s, 70, 52, 500, 296, Rgba{12, 14, 22, 255}, 238);
    frameThick(s, 70, 52, 500, 296, Rgba{214, 178, 106, 255}, 2);
    const Rgba title{255, 236, 190, 255}, ink{232, 236, 244, 255};
    drawTextSurf(s, 92, 66, pt ? "Controle (padrao)" : "Controller (default)",
                 title);
    const char* linesPt[] = {
        "D-pad / analogico: mover o foco",
        "X: confirmar    O: voltar / cancelar",
        "Triangulo: menu / clique direito",
        "Quadrado: Enter",
        "Dialogo: X avanca",
        "",
        "Mouse e so suporte, nao precisa dele:",
        "R3 liga/desliga o cursor (analogico move,",
        "X clica). Mexer no touchpad tambem mostra",
        "o cursor. D-pad volta para o foco.",
        "",
        "Options: fechar esta ajuda",
    };
    const char* linesEn[] = {
        "D-pad / left stick: move focus",
        "X: confirm    O: back / cancel",
        "Triangle: menu / right click",
        "Square: Enter",
        "Dialogue: X advances",
        "",
        "Mouse is only support, never required:",
        "R3 toggles the cursor (stick moves it,",
        "X clicks). Touching the touchpad also",
        "shows it. D-pad returns to focus.",
        "",
        "Options: close this help",
    };
    int y = 98;
    for (int i = 0; i < 12; ++i) {
        drawTextSurf(s, 92, y, pt ? linesPt[i] : linesEn[i], ink);
        y += 20;
    }
}
// Deterministic PNG (stored zlib) of the surface with overlay
// already drawn: the proof capture shows exactly what the screen shows.
uint32_t crc32Png(const uint8_t* data, size_t len) {
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return crc ^ 0xffffffffu;
}
bool writePngSurface(const Surface& surf, const std::string& path) {
    std::vector<uint8_t> raw;
    raw.reserve(size_t(surf.h) * (1 + size_t(surf.w) * 3));
    for (int y = 0; y < surf.h; ++y) {
        raw.push_back(0);
        for (int x = 0; x < surf.w; ++x) {
            const Rgba c = surf.px[size_t(y) * surf.w + x];
            raw.push_back(c.r); raw.push_back(c.g); raw.push_back(c.b);
        }
    }
    std::vector<uint8_t> idat = {0x78, 0x01};
    size_t pos = 0;
    while (pos < raw.size()) {
        const size_t chunk = std::min<size_t>(65535, raw.size() - pos);
        const bool last = pos + chunk == raw.size();
        idat.push_back(last ? 1 : 0);
        idat.push_back(uint8_t(chunk)); idat.push_back(uint8_t(chunk >> 8));
        const uint16_t nlen = uint16_t(~uint16_t(chunk));
        idat.push_back(uint8_t(nlen)); idat.push_back(uint8_t(nlen >> 8));
        idat.insert(idat.end(), raw.begin() + pos, raw.begin() + pos + chunk);
        pos += chunk;
    }
    uint32_t adlerA = 1, adlerB = 0;
    for (uint8_t byte : raw) {
        adlerA = (adlerA + byte) % 65521;
        adlerB = (adlerB + adlerA) % 65521;
    }
    const uint32_t adler = (adlerB << 16) | adlerA;
    for (int i = 3; i >= 0; --i) idat.push_back(uint8_t(adler >> (i * 8)));
    std::vector<uint8_t> png = {137, 80, 78, 71, 13, 10, 26, 10};
    auto chunkOut = [&](const char* type, const std::vector<uint8_t>& data) {
        const uint32_t len = uint32_t(data.size());
        for (int i = 3; i >= 0; --i) png.push_back(uint8_t(len >> (i * 8)));
        const size_t crcStart = png.size();
        for (int i = 0; i < 4; ++i) png.push_back(uint8_t(type[i]));
        png.insert(png.end(), data.begin(), data.end());
        const uint32_t crc = crc32Png(png.data() + crcStart, 4 + data.size());
        for (int i = 3; i >= 0; --i) png.push_back(uint8_t(crc >> (i * 8)));
    };
    std::vector<uint8_t> ihdr;
    for (int i = 3; i >= 0; --i) ihdr.push_back(uint8_t(uint32_t(surf.w) >> (i * 8)));
    for (int i = 3; i >= 0; --i) ihdr.push_back(uint8_t(uint32_t(surf.h) >> (i * 8)));
    ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});
    chunkOut("IHDR", ihdr);
    chunkOut("IDAT", idat);
    chunkOut("IEND", {});
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(png.data(), 1, png.size(), f) == png.size();
    std::fclose(f);
    return ok;
}

// Host input state: controller is the default; mouse is support.
struct ControllerUi {
    bool mouseMode{false};       // cursor visible only here
    bool mouseByTouch{false};
    float cursorX{320}, cursorY{200};
    std::vector<FocusItem> items;
    int focusIdx{-1};
    std::string sig;
    int lastCx{320}, lastCy{0};
    bool gridMode{false};
    int gridCol{20}, gridRow{12};  // 16x16 cells (40x25)
    bool helpOpen{false};
    bool pt{false};
    // 0xae regions collected per state-4 screen (member+pc signature).
    std::map<std::string, std::vector<FocusItem>> regionsBySig;
    bool collecting{false};
    std::string collectSig;
    std::vector<FocusItem> pendingRegions;

    static constexpr int kCellW = 16, kCellH = 16;
    bool hasFocus() const {
        return !mouseMode && focusIdx >= 0 && focusIdx < int(items.size());
    }
    std::pair<int, int> actionPoint() const {
        if (mouseMode) return {int(cursorX), int(cursorY)};
        if (hasFocus()) return {items[size_t(focusIdx)].cx(),
                                items[size_t(focusIdx)].cy()};
        if (gridMode) return {gridCol * kCellW + kCellW / 2,
                              gridRow * kCellH + kCellH / 2};
        return {320, 350};  // dialogue/free click: X advances
    }
    void setItems(std::vector<FocusItem> next, const std::string& nextSig) {
        if (nextSig == sig) { items = std::move(next); return; }
        sig = nextSig;
        items = std::move(next);
        gridMode = false;
        focusIdx = items.empty() ? -1 : 0;
        for (size_t i = 0; i < items.size(); ++i)
            if (lastCx > items[i].x1 && lastCx < items[i].x2 &&
                lastCy > items[i].y1 && lastCy < items[i].y2) {
                focusIdx = int(i);
                break;
            }
        if (hasFocus()) {
            lastCx = items[size_t(focusIdx)].cx();
            lastCy = items[size_t(focusIdx)].cy();
            std::printf("[truelove-ps4] FOCUS sig=%s items=%zu focus=%d "
                        "rect=%d,%d-%d,%d\n",
                        sig.c_str(), items.size(), focusIdx,
                        items[size_t(focusIdx)].x1, items[size_t(focusIdx)].y1,
                        items[size_t(focusIdx)].x2, items[size_t(focusIdx)].y2);
        } else {
            std::printf("[truelove-ps4] FOCUS sig=%s items=%zu focus=-1\n",
                        sig.c_str(), items.size());
        }
    }
    // Move focus in a direction (D-pad/stick). With no items, opens
    // the focus grid from the last point. Returns true if it moved.
    bool move(int dx, int dy) {
        if (items.empty()) {
            if (!gridMode) {
                gridMode = true;
                gridCol = std::clamp(lastCx / kCellW, 0, kGameW / kCellW - 1);
                gridRow = std::clamp(lastCy / kCellH, 0, kGameH / kCellH - 1);
                std::printf("[truelove-ps4] FOCUS_GRID opens cell=%d,%d\n",
                            gridCol, gridRow);
                return true;
            }
            const int nc = std::clamp(gridCol + dx, 0, kGameW / kCellW - 1);
            const int nr = std::clamp(gridRow + dy, 0, kGameH / kCellH - 1);
            if (nc == gridCol && nr == gridRow) return false;
            gridCol = nc; gridRow = nr;
            lastCx = gridCol * kCellW + kCellW / 2;
            lastCy = gridRow * kCellH + kCellH / 2;
            return true;
        }
        if (!hasFocus()) focusIdx = 0;
        const FocusItem& cur = items[size_t(focusIdx)];
        int best = -1;
        long bestScore = 0;
        for (size_t i = 0; i < items.size(); ++i) {
            if (int(i) == focusIdx) continue;
            const int ddx = items[i].cx() - cur.cx();
            const int ddy = items[i].cy() - cur.cy();
            const int primary = dx != 0 ? ddx * dx : ddy * dy;
            const int perp = dx != 0 ? std::abs(ddy) : std::abs(ddx);
            if (primary <= 2) continue;
            const long score = long(primary) + 2L * perp;
            if (best < 0 || score < bestScore) { best = int(i); bestScore = score; }
        }
        if (best < 0) {
            // Wrap: circular list/grid, like a console menu.
            long wrapScore = 0;
            for (size_t i = 0; i < items.size(); ++i) {
                if (int(i) == focusIdx) continue;
                const int ddx = items[i].cx() - cur.cx();
                const int ddy = items[i].cy() - cur.cy();
                const int primary = dx != 0 ? ddx * dx : ddy * dy;
                const int perp = dx != 0 ? std::abs(ddy) : std::abs(ddx);
                const long score = long(primary) + 2L * perp;
                if (best < 0 || score < wrapScore) {
                    best = int(i); wrapScore = score;
                }
            }
        }
        if (best < 0 || best == focusIdx) return false;
        focusIdx = best;
        lastCx = items[size_t(focusIdx)].cx();
        lastCy = items[size_t(focusIdx)].cy();
        std::printf("[truelove-ps4] FOCUS_MOVE dir=%d,%d focus=%d/%zu "
                    "rect=%d,%d-%d,%d\n",
                    dx, dy, focusIdx, items.size(),
                    items[size_t(focusIdx)].x1, items[size_t(focusIdx)].y1,
                    items[size_t(focusIdx)].x2, items[size_t(focusIdx)].y2);
        return true;
    }
    void drawOverlay(Surface& s, bool waitingAdvance) const {
        if (mouseMode) {
            drawCursorSurf(s, cursorX, cursorY);
        } else if (hasFocus()) {
            drawFocusHighlight(s, items[size_t(focusIdx)]);
            const bool top = items[size_t(focusIdx)].y2 > kGameH - 30;
            drawFooter(s, pt, top);
        } else if (gridMode) {
            FocusItem cell{gridCol * kCellW, gridRow * kCellH,
                           gridCol * kCellW + kCellW,
                           gridRow * kCellH + kCellH};
            drawFocusHighlight(s, cell);
            drawFooter(s, pt, cell.y2 > kGameH - 30);
        } else if (waitingAdvance) {
            // Dialogue/free click: no item highlight (there is no
            // enumerable item), just the discreet X badge to advance.
            blendRect(s, kGameW - 34, kGameH - 30, 28, 24,
                      Rgba{10, 10, 16, 255}, 150);
            drawPadIcon(s, kGameW - 27, kGameH - 25, 0,
                        Rgba{255, 205, 85, 255});
        }
        if (helpOpen) drawHelp(s, pt);
    }
};

// ---------- audio: BGM streaming + effect, direct sceAudioOut ----------
// Physical console path: main sceAudioOut port, 48 kHz S16 stereo,
// 256-frame granularity as in the OpenOrbis audio-wav sample, a
// dedicated thread feeding the port. No SDL: the toolchain SDL was
// an emulator/bench layer and real hardware is in charge. Core
// FM/OPL timbre (own parameters, no soundfont and no third-party
// asset): a console decision measured against the Linux FluidR3,
// not a promise of equality.
struct AudioOut {
    AudioService* audio = nullptr;
    std::atomic<bool> musicOn{false};
    std::atomic<double> gain{0.5};
    std::atomic<uint32_t> callbacks{0};
    // Active effect (mono PCM at kAudioRate) and position, under mutex.
    std::mutex effectMutex;
    std::vector<int16_t> effect;
    size_t effectPos = 0;
    bool effectLoop = false;
    // 22050 -> 48000 resampling with fractional phase.
    double phase = 0.0;
    int16_t cur = 0, next = 0;
    std::atomic<bool> primed{false};

    int16_t nextMusicSample() {
        if (!musicOn.load() || !audio) return 0;
        if (!primed.load()) {
            int16_t buf[2] = {0, 0};
            audio->readMusicStream(buf, 2, gain.load());
            cur = buf[0];
            next = buf[1];
            primed.store(true);
            phase = 0.0;
        }
        const double step = double(kAudioRate) / 48000.0;
        phase += step;
        while (phase >= 1.0) {
            phase -= 1.0;
            cur = next;
            int16_t s = 0;
            audio->readMusicStream(&s, 1, gain.load());
            next = s;
        }
        return int16_t(cur + (next - cur) * phase);
    }
    int16_t nextEffectSample() {
        if (effect.empty()) return 0;
        // The effect is also 22050: advance one every ~2.18 output
        // samples using the same simplified fractional clock.
        static thread_local double ephase = 0.0;
        ephase += double(kAudioRate) / 48000.0;
        if (ephase >= 1.0) {
            ephase -= 1.0;
            ++effectPos;
            if (effectPos >= effect.size()) {
                if (effectLoop) effectPos = 0;
                else { effect.clear(); return 0; }
            }
        }
        return effect[std::min(effectPos, effect.size() - 1)];
    }
};

// Console audio thread: fills 256 stereo frames and delivers them
// to the main port. sceAudioOutOutput with NULL waits for the
// previous block to finish (OpenOrbis audio-wav sample pattern).
void audioThread(AudioOut* out, int32_t handle) {
    int16_t buf[256 * 2];
    for (;;) {
        {
            // One lock per 256-frame block, not per sample, and never
            // held across the blocking output wait below.
            std::lock_guard<std::mutex> lock(out->effectMutex);
            for (int i = 0; i < 256; ++i) {
                const int effect = out->nextEffectSample();
                const int v = int(out->nextMusicSample()) + effect * 3 / 4;
                const int16_t smp = int16_t(std::clamp(v, -32767, 32767));
                buf[i * 2] = smp;
                buf[i * 2 + 1] = smp;
            }
        }
        sceAudioOutOutput(handle, nullptr);
        if (sceAudioOutOutput(handle, buf) < 0) {
            std::printf("[truelove-ps4] sceAudioOutOutput failed\n");
            return;
        }
        out->callbacks.fetch_add(1);
    }
}

// ---------- proof autopilot ----------
struct Step {
    const char* label;
    int x, y;          // point of the item to focus (game coordinates);
                       // the autopilot navigates focus to it, no cursor
    int action;        // 0 none, 1 X, 2 O, 3 triangle, 4 square
    int dwellMs;       // minimum wait before acting
    bool capture;      // save a PNG before acting
};

// EN route: selector -> title -> MUSIC ROOM -> title -> START ->
// name -> opening -> schedule -> menu -> SYSTEM -> save ->
// back -> title. Game coordinates (Linux window 1280x800 / 2),
// the same ones proven in tools/test_app_playable.py.
const Step kRouteEn[] = {
    {"selector_en", 320, 158, 1, 2500, true},
    {"title_splash", 320, 350, 1, 2500, true},
    {"title_menu", 320, 223, 0, 1500, true},
    {"music_room_open", 320, 223, 1, 1500, false},
    {"music_room", 408, 100, 0, 2500, true},
    {"music_play", 408, 100, 1, 2500, true},
    {"music_next", 484, 116, 1, 2500, true},
    {"music_eject", 356, 156, 1, 2500, false},
    {"title_again", 320, 350, 1, 2000, true},
    {"start", 320, 172, 1, 1500, false},
    {"name_entry", 367, 119, 0, 1500, true},
    {"name_P", 367, 119, 1, 700, false},
    {"name_e", 191, 167, 1, 700, false},
    {"name_r", 399, 167, 1, 700, false},
    {"name_c", 159, 167, 1, 700, false},
    {"name_i", 255, 167, 1, 700, false},
    {"name_o", 351, 167, 1, 900, true},
    {"name_finish", 415, 247, 1, 1500, false},
    {"type_normal", 360, 335, 1, 2000, true},
    {"opening_1", 320, 350, 1, 2000, true},
    {"opening_2", 320, 350, 1, 1200, false},
    {"opening_3", 320, 350, 1, 1200, true},
    {"opening_4", 320, 350, 1, 1200, false},
    {"opening_5", 320, 350, 1, 1200, false},
    {"opening_6", 320, 350, 1, 1200, true},
    {"opening_7", 320, 350, 1, 1200, false},
    {"opening_8", 320, 350, 1, 1200, false},
    {"opening_9", 320, 350, 1, 1200, false},
    {"opening_10", 320, 350, 1, 1200, true},
    {"opening_11", 320, 350, 1, 1200, false},
    {"opening_12", 320, 350, 1, 1200, false},
    {"opening_13", 320, 350, 1, 1200, false},
    {"opening_14", 320, 350, 1, 1200, false},
    {"opening_15", 320, 350, 1, 1500, true},
    {"room_menu", 272, 112, 0, 1500, true},
    {"todays_action", 272, 112, 1, 2000, false},
    {"agenda", 128, 96, 0, 2000, true},
    {"agenda_option", 128, 96, 1, 1500, true},
    {"agenda_back_menu", 320, 200, 3, 2000, true},
    {"menu_panel", 275, 150, 0, 1500, true},
    {"system_open", 275, 150, 1, 2000, false},
    {"system_screen", 320, 200, 0, 2000, true},
    {"system_save_open", 275, 145, 1, 2000, false},
    {"save_list", 200, 102, 0, 2000, true},
    {"save_slot0", 200, 102, 1, 2500, true},
    {"save_data_confirm", 256, 178, 1, 2500, true},
    {"save_data_yes", 272, 176, 1, 1500, true},
    {"save_data_yes2", 272, 176, 1, 2500, true},
    {"save_done_dialog", 320, 350, 1, 2000, true},
    {"menu_after_save", 320, 200, 3, 2000, true},
    {"system_again", 275, 150, 1, 2000, false},
    {"system_load_open", 275, 128, 1, 2000, true},
    {"load_list", 200, 102, 0, 2000, true},
    {"load_slot0", 200, 102, 1, 2500, true},
    {"load_confirm", 272, 112, 1, 3000, true},
    {"after_load", 320, 350, 1, 2000, true},
    {"menu_again", 320, 200, 3, 2000, true},
    {"go_back_title", 256, 166, 1, 2000, true},
    {"go_back_text", 320, 350, 1, 2000, true},
    {"go_back_yes", 350, 184, 1, 1500, true},
    {"go_back_yes2", 350, 184, 1, 3000, true},
    {"title_return", 320, 350, 0, 3000, true},
    {"route_done", 320, 350, 0, 2000, true},
};

// PT route: Portuguese selector -> title -> START -> name -> opening
// -> schedule (overlay and own translation proven on screen).
const Step kRoutePt[] = {
    {"selector_pt", 320, 212, 1, 2500, true},
    {"title_splash_pt", 320, 350, 1, 2500, true},
    {"title_menu_pt", 320, 172, 0, 1500, true},
    {"start_pt", 320, 172, 1, 1500, false},
    {"name_P_pt", 367, 119, 1, 700, false},
    {"name_e_pt", 191, 167, 1, 700, false},
    {"name_r_pt", 399, 167, 1, 700, false},
    {"name_c_pt", 159, 167, 1, 700, false},
    {"name_i_pt", 255, 167, 1, 700, false},
    {"name_o_pt", 351, 167, 1, 900, true},
    {"name_finish_pt", 415, 247, 1, 1500, false},
    {"type_normal_pt", 360, 335, 1, 2000, true},
    {"opening_pt_1", 320, 350, 1, 2000, true},
    {"opening_pt_2", 320, 350, 1, 1200, false},
    {"opening_pt_3", 320, 350, 1, 1200, true},
    {"opening_pt_4", 320, 350, 1, 1200, false},
    {"opening_pt_5", 320, 350, 1, 1200, false},
    {"opening_pt_6", 320, 350, 1, 1200, true},
    {"opening_pt_7", 320, 350, 1, 1200, false},
    {"opening_pt_8", 320, 350, 1, 1200, false},
    {"opening_pt_9", 320, 350, 1, 1200, false},
    {"opening_pt_10", 320, 350, 1, 1200, true},
    {"opening_pt_11", 320, 350, 1, 1200, false},
    {"opening_pt_12", 320, 350, 1, 1200, false},
    {"opening_pt_13", 320, 350, 1, 1200, false},
    {"opening_pt_14", 320, 350, 1, 1200, false},
    {"opening_pt_15", 320, 350, 1, 1500, true},
    {"room_pt", 272, 112, 0, 1500, true},
    {"todays_action_pt", 272, 112, 1, 2000, false},
    {"agenda_pt", 128, 96, 0, 2500, true},
    {"route_pt_done", 128, 96, 0, 2000, true},
};

// Blackjack route: CONTINUE slot 0 (state load) -> schedule
// SHOPPING -> back-street shop -> blackjack -> stand -> exit.
// Coordinates from the legitimate route proven in test_app_playable.py v3.
const Step kRouteBj[] = {
    {"selector_bj", 320, 158, 1, 2500, true},
    {"title_bj", 320, 350, 1, 2500, true},
    {"continue_open", 320, 188, 1, 1500, false},
    {"continue_list", 200, 102, 0, 2000, true},
    {"continue_slot0", 200, 102, 1, 1500, false},
    {"continue_confirm", 272, 112, 1, 2500, true},
    {"room_bj_1", 320, 350, 1, 1500, false},
    {"todays_bj", 272, 112, 1, 2000, false},
    {"agenda_bj_1", 320, 350, 1, 1200, false},
    {"agenda_bj_2", 272, 112, 1, 1500, false},
    {"agenda_shopping", 128, 96, 1, 2000, true},
    {"shopping_sub", 255, 252, 1, 2000, true},
    {"do_it", 128, 224, 1, 2500, false},
    {"shop_dialog_1", 450, 350, 1, 1500, true},
    {"back_streets", 100, 368, 1, 2000, true},
    {"bj_dialog_1", 450, 350, 1, 1200, false},
    {"bj_dialog_2", 450, 350, 1, 1200, false},
    {"bj_dialog_3", 450, 350, 1, 1200, false},
    {"bj_dialog_4", 450, 350, 1, 1200, false},
    {"bj_dialog_5", 450, 350, 1, 1200, false},
    {"bj_dialog_6", 450, 350, 1, 1200, false},
    {"bj_dialog_7", 450, 350, 1, 1200, false},
    {"bj_dialog_8", 450, 350, 1, 1500, true},
    {"play_game", 100, 350, 1, 2000, true},
    {"bj_dialog_9", 450, 350, 1, 1200, false},
    {"bj_dialog_10", 450, 350, 1, 1200, false},
    {"bj_dialog_11", 450, 350, 1, 1200, false},
    {"bj_dialog_12", 450, 350, 1, 1500, true},
    {"play_the_game", 100, 350, 1, 2500, true},
    {"bj_dialog_13", 450, 350, 1, 1200, false},
    {"bj_dialog_14", 450, 350, 1, 1200, false},
    {"bj_dialog_15", 450, 350, 1, 1200, false},
    {"bj_dialog_16", 450, 350, 1, 1200, false},
    {"bj_dialog_17", 450, 350, 1, 1200, false},
    {"bj_dialog_18", 450, 350, 1, 1500, true},
    {"bj_table", 100, 368, 0, 2500, true},
    {"bj_stand", 100, 358, 1, 2500, true},
    {"bj_result_1", 450, 350, 1, 1500, true},
    {"bj_result_2", 450, 350, 1, 1200, false},
    {"bj_result_3", 450, 350, 1, 1500, true},
    {"route_bj_done", 320, 350, 0, 2000, true},
};

// CG ROOM + help route: selector -> title -> Options help ->
// CG ROOM (character list) -> character -> mode choice
// -> triangle goes back. Action 5 = Options (help).
const Step kRouteCg[] = {
    {"selector_cg", 320, 158, 1, 2500, true},
    {"title_cg", 320, 350, 1, 2500, true},
    {"help_open", 320, 172, 5, 1500, true},
    {"help_close", 320, 172, 5, 1000, false},
    {"cg_room_open", 320, 204, 1, 2000, false},
    {"cg_list", 150, 30, 0, 2500, true},
    {"cg_character", 150, 30, 1, 2000, false},
    {"cg_mode", 440, 232, 0, 2500, true},
    {"cg_manual", 440, 196, 1, 2000, true},
    {"cg_advance_1", 320, 350, 1, 1500, false},
    {"cg_advance_2", 320, 350, 1, 1500, true},
    {"cg_back", 320, 200, 3, 2000, false},
    {"cg_route_done", 320, 172, 0, 2500, true},
};

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    { FILE* t = std::fopen("/data/truelove/ps4-debug.log", "wb");
      if (t) std::fclose(t); }
    dlog("[truelove-ps4] full VM starting (physical-console build)\n");

    // ---- external game files ----
    static const char* kDirs[] = {"/data/truelove/", "/mnt/usb0/truelove/",
                                  "/mnt/usb0/", "/app0/gamefiles/", "/app0/"};
    std::string gameDir;
    for (const char* d : kDirs) {
        if (fileExists(std::string(d) + "DATE") &&
            fileExists(std::string(d) + "MRS") &&
            fileExists(std::string(d) + "MIDI") &&
            fileExists(std::string(d) + "EFF")) {
            gameDir = d;
            break;
        }
    }
    if (gameDir.empty()) {
        std::printf("[truelove-ps4] game files not found "
                    "(external DATE/MRS/MIDI/EFF)\n");
        // No game: there is no warning screen via an empty selector;
        // it loops presenting black with a log line, without crashing.
        if (videoInit()) {
            Surface black;
            black.clear(Rgba{16, 18, 30, 255});
            for (;;) {
                present(black, {0, 0});
                sceKernelUsleep(100000);
            }
        }
        for (;;) sceKernelSleep(1);
    }
    std::printf("[truelove-ps4] game files in %s\n", gameDir.c_str());
    for (const char* n : {"DATE", "DATG", "MRS", "MIDI", "EFF"})
        std::printf("[truelove-ps4] external %s %ld bytes\n", n,
                    fileSize(gameDir + n));

    // Own translation: an external copy wins, otherwise the packaged one.
    std::string ptbrPath;
    for (const std::string& c :
         {gameDir + "lang/pt-br-propria/Datebr",
          std::string("/app0/assets/misc/Datebr"),
          gameDir + "lang/pt-br/Datebr"})
        if (fileExists(c)) { ptbrPath = c; break; }
    std::printf("[truelove-ps4] pt-br translation: %s (%ld bytes)\n",
                ptbrPath.empty() ? "absent" : ptbrPath.c_str(),
                ptbrPath.empty() ? -1L : fileSize(ptbrPath));

    // ---- writable state ----
    std::string stateDir;
    for (const char* d :
         {"/data/truelove/save", "/mnt/usb0/truelove/save", "/app0/save"})
        if (writableDir(d)) { stateDir = d; break; }
    if (stateDir.empty()) {
        // /app0 is read-only on real hardware: this is bench only
        // and the save may not persist. Declared, never silent.
        stateDir = "/app0/save";
        std::printf("[truelove-ps4] WARNING state with no writable console "
                    "folder; using /app0/save (bench)\n");
        mkdirs(stateDir);
    }
    std::printf("[truelove-ps4] state in %s\n", stateDir.c_str());
    const std::string savePath = stateDir + "/SAVE";
    const std::string endPath = stateDir + "/END";
    // The save belongs to the player and is born here: external
    // SAVE/END never seed or accompany the game.
    if (!fileExists(savePath)) {
        FILE* f = std::fopen(savePath.c_str(), "wb");
        if (f) {
            const auto fresh = freshSaveFile();
            std::fwrite(fresh.data(), 1, fresh.size(), f);
            std::fclose(f);
        }
        std::printf("[truelove-ps4] new SAVE created\n");
    }
    if (!fileExists(endPath)) {
        FILE* f = std::fopen(endPath.c_str(), "wb");
        if (f) {
            const std::array<uint8_t, 256> zeros{};
            std::fwrite(zeros.data(), 1, zeros.size(), f);
            std::fclose(f);
        }
        std::printf("[truelove-ps4] new END created\n");
    }
    std::printf("[truelove-ps4] state SAVE %ld END %ld bytes\n",
                fileSize(savePath), fileSize(endPath));

    // Autopilot BENCH ONLY: file only in /app0/gamefiles/
    // (shadPS4). In /data or on USB it is ignored, so the real
    // console never plays by itself.
    const bool bench = gameDir == "/app0/gamefiles/";
    std::string autopilot =
        bench ? readTextFile(gameDir + "autopilot.txt") : std::string();
    while (!autopilot.empty() &&
           (autopilot.back() == '\n' || autopilot.back() == '\r' ||
            autopilot.back() == ' '))
        autopilot.pop_back();
    const Step* route = nullptr;
    size_t routeLen = 0;
    if (autopilot == "en") { route = kRouteEn; routeLen = sizeof(kRouteEn) / sizeof(Step); }
    if (autopilot == "pt") { route = kRoutePt; routeLen = sizeof(kRoutePt) / sizeof(Step); }
    if (autopilot == "bj") { route = kRouteBj; routeLen = sizeof(kRouteBj) / sizeof(Step); }
    if (autopilot == "cg") { route = kRouteCg; routeLen = sizeof(kRouteCg) / sizeof(Step); }
    if (route)
        std::printf("[truelove-ps4] autopilot %s (%zu steps)\n",
                    autopilot.c_str(), routeLen);
    const std::string captureDir = stateDir + "/captures";
    if (route) mkdirs(captureDir);

    // ---- VideoOut + pad (physical console; no SDL) ----
    if (!videoInit()) {
        for (;;) sceKernelSleep(1);
    }
    int pad = -1;
    int touchResX = 1920, touchResY = 942;  // DS4; adjusted from the pad
    {
        // UserService belongs to the console and serves pad and
        // audio: always initialize it, not only if the pad opens.
        OrbisUserServiceInitializeParams param {};
        param.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
        sceUserServiceInitialize(&param);
    }
    if (scePadInit() == 0) {
        int32_t userId = 0;
        sceUserServiceGetInitialUser(&userId);
        pad = scePadOpen(userId, 0, 0, nullptr);
        std::printf("[truelove-ps4] scePadOpen user=%d handle=%d\n", userId,
                    pad);
        OrbisPadInformation info {};
        if (pad >= 0 && scePadGetControllerInformation(pad, &info) == 0 &&
            info.touchResolutionX > 0 && info.touchResolutionY > 0) {
            touchResX = info.touchResolutionX;
            touchResY = info.touchResolutionY;
        }
        std::printf("[truelove-ps4] touchpad resolution=%dx%d\n",
                    touchResX, touchResY);
    }

    // ---- language selector ----
    struct LangOpt { std::string code, label, path; };
    std::vector<LangOpt> options;
    options.push_back({"en", "English", gameDir + "DATE"});
    if (!ptbrPath.empty())
        options.push_back({"pt-br", "Portugu\xeas (BR)", ptbrPath});
    if (fileExists(gameDir + "DATG"))
        options.push_back({"de", "Deutsch", gameDir + "DATG"});
    int selected = 0;
    {
        const std::string remembered =
            readTextFile(stateDir + "/language.txt");
        for (size_t i = 0; i < options.size(); ++i)
            if (remembered.rfind(options[i].code, 0) == 0)
                selected = int(i);
    }
    std::printf("[truelove-ps4] LANGUAGE_SELECTOR options=%zu selected=%s\n",
                options.size(), options[size_t(selected)].code.c_str());

    RenderService selectorRender;
    ControllerUi ctl;
    uint32_t prevButtons = 0;
    uint32_t lastInputTick = nowMs();
    (void)lastInputTick;
    size_t stepIdx = 0;
    uint32_t stepSince = nowMs();
    uint32_t autoMoveSince = 0;
    bool autopilotDone = false;

    struct PadState {
        uint32_t buttons{0};
        float ax{0}, ay{0};
        bool touch{false};
        float touchX{0}, touchY{0};
    };
    auto readPad = [&]() {
        PadState st;
        if (pad < 0) return st;
        OrbisPadData data {};
        if (scePadReadState(pad, &data) == 0 && data.connected) {
            st.buttons = data.buttons;
            st.ax = (data.leftStick.x - 128) / 127.0f;
            st.ay = (data.leftStick.y - 128) / 127.0f;
            if (std::fabs(st.ax) < 0.18f) st.ax = 0;
            if (std::fabs(st.ay) < 0.18f) st.ay = 0;
            if (data.touch.fingers > 0) {
                st.touch = true;
                st.touchX = std::clamp(
                    data.touch.touch[0].x * float(kGameW) / float(touchResX),
                    0.0f, float(kGameW - 1));
                st.touchY = std::clamp(
                    data.touch.touch[0].y * float(kGameH) / float(touchResY),
                    0.0f, float(kGameH - 1));
            }
        }
        return st;
    };
    // D-pad/stick direction with controlled repeat: a tap moves one
    // item; holding repeats after 380 ms, then every 130 ms. The stick
    // (and WASD in the emulator, which is the stick) moves focus by
    // direction, never a free cursor in controller mode.
    struct DirRepeat { int dx{0}, dy{0}; uint32_t next{0}; };
    DirRepeat dirRepeat;
    auto directionStep = [&](const PadState& st, uint32_t now,
                             bool analogAllowed) -> std::pair<int, int> {
        int dx = 0, dy = 0;
        if (st.buttons & ORBIS_PAD_BUTTON_LEFT) dx = -1;
        else if (st.buttons & ORBIS_PAD_BUTTON_RIGHT) dx = 1;
        else if (st.buttons & ORBIS_PAD_BUTTON_UP) dy = -1;
        else if (st.buttons & ORBIS_PAD_BUTTON_DOWN) dy = 1;
        else if (analogAllowed &&
                 (std::fabs(st.ax) > 0.55f || std::fabs(st.ay) > 0.55f)) {
            if (std::fabs(st.ax) >= std::fabs(st.ay)) dx = st.ax > 0 ? 1 : -1;
            else dy = st.ay > 0 ? 1 : -1;
        }
        if (dx == 0 && dy == 0) { dirRepeat = DirRepeat{}; return {0, 0}; }
        if (dx != dirRepeat.dx || dy != dirRepeat.dy) {
            dirRepeat.dx = dx; dirRepeat.dy = dy;
            dirRepeat.next = now + 380;
            return {dx, dy};
        }
        if (now >= dirRepeat.next) {
            dirRepeat.next = now + 130;
            return {dx, dy};
        }
        return {0, 0};
    };
    auto setMouseMode = [&](bool on, const char* why) {
        if (ctl.mouseMode == on) return;
        ctl.mouseMode = on;
        if (!on) ctl.mouseByTouch = false;
        std::printf("[truelove-ps4] INPUT_MODE %s why=%s\n",
                    on ? "mouse_support" : "controller", why);
    };

    std::optional<int> chosen;
    while (!chosen) {
        const uint32_t now = nowMs();
        const PadState st = readPad();
        const uint32_t pressed = st.buttons & ~prevButtons;
        prevButtons = st.buttons;
        if (pressed || st.ax != 0 || st.ay != 0 || st.touch) {
            lastInputTick = now;
            if (route) {
                std::printf("[truelove-ps4] autopilot cancelled by controller\n");
                route = nullptr;
            }
        }
            // Support mouse: touchpad (emulator mouse via
        // mouse-to-touchpad) shows the cursor; R3 toggles the mode.
        if (st.touch) {
            ctl.cursorX = st.touchX;
            ctl.cursorY = st.touchY;
            ctl.mouseByTouch = true;
            setMouseMode(true, "touchpad");
        }
        if (pressed & ORBIS_PAD_BUTTON_R3)
            setMouseMode(!ctl.mouseMode, "r3");
        if (pressed & ORBIS_PAD_BUTTON_OPTIONS) ctl.helpOpen = !ctl.helpOpen;
        if (ctl.mouseMode && !ctl.mouseByTouch) {
            ctl.cursorX = std::clamp(ctl.cursorX + st.ax * 10.0f, 0.0f, 624.0f);
            ctl.cursorY = std::clamp(ctl.cursorY + st.ay * 10.0f, 0.0f, 384.0f);
        }
        const bool dpadPressed = pressed & (ORBIS_PAD_BUTTON_UP |
            ORBIS_PAD_BUTTON_DOWN | ORBIS_PAD_BUTTON_LEFT |
            ORBIS_PAD_BUTTON_RIGHT);
        if (dpadPressed && ctl.mouseMode) setMouseMode(false, "dpad");
        if (!ctl.mouseMode) {
            const auto dir = directionStep(st, now, true);
            if (dir.second < 0 && selected > 0) --selected;
            if (dir.second > 0 && selected + 1 < int(options.size()))
                ++selected;
        } else {
            dirRepeat = DirRepeat{};
        }
        auto confirmSelector = [&]() {
            if (ctl.mouseMode) {
                // In mouse mode, X/click confirms the option under the cursor.
                for (size_t i = 0; i < options.size(); ++i) {
                    const int y = 138 + int(i) * 54;
                    if (ctl.cursorX >= 170 && ctl.cursorX < 470 &&
                        ctl.cursorY >= y && ctl.cursorY < y + 40)
                        selected = int(i);
                }
            }
            chosen = selected;
        };
        if (pressed & ORBIS_PAD_BUTTON_CROSS) confirmSelector();
        if (pressed & ORBIS_PAD_BUTTON_TOUCH_PAD) {
            setMouseMode(true, "touchpad_button");
            confirmSelector();
        }
        if (route && stepIdx < routeLen && !chosen) {
            const Step& s = route[stepIdx];
            // Autopilot by controller only: navigates the selection
            // with the D-pad to the step's option, captures without a
            // cursor and confirms with X.
            int target = selected;
            for (size_t i = 0; i < options.size(); ++i) {
                const int y = 138 + int(i) * 54;
                if (s.y >= y && s.y < y + 40) target = int(i);
            }
            if (now - stepSince >= uint32_t(s.dwellMs)) {
                if (selected != target && now - autoMoveSince >= 200) {
                    selected += target > selected ? 1 : -1;
                    autoMoveSince = now;
                    std::printf("[truelove-ps4] AUTOPILOT_FOCUS selector "
                                "selected=%d target=%d\n", selected, target);
                } else if (selected == target) {
                    std::printf("[truelove-ps4] AUTOPILOT %zu %s selector "
                                "mode=controller selected=%d\n",
                                stepIdx, s.label, selected);
                    if (s.capture) {
                        std::vector<std::string> labels;
                        for (auto& o : options) labels.push_back(o.label);
                        selectorRender.drawLanguageSelector(labels, selected);
                        Surface shot = selectorRender.frame();
                        ctl.drawOverlay(shot, false);
                        char name[256];
                        std::snprintf(name, sizeof(name), "%s/%02zu_%s.png",
                                      captureDir.c_str(), stepIdx, s.label);
                        std::printf("[truelove-ps4] CAPTURE %s ok=%d\n", name,
                                    writePngSurface(shot, name) ? 1 : 0);
                    }
                    ++stepIdx;
                    stepSince = now;
                    chosen = selected;
                }
            }
        }
        std::vector<std::string> labels;
        for (auto& o : options) labels.push_back(o.label);
        selectorRender.drawLanguageSelector(labels, selected);
        Surface frame = selectorRender.frame();
        ctl.drawOverlay(frame, false);
        present(frame, {0, 0});
        sceKernelUsleep(1000); // flip wait paces vsync
    }
    const LangOpt lang = options[size_t(*chosen)];
    ctl.pt = lang.code == "pt-br";
    ctl.helpOpen = false;
    setMouseMode(false, "inicio_jogo_controle_padrao");
    std::printf("[truelove-ps4] LANGUAGE_SELECTED code=%s path=%s\n",
                lang.code.c_str(), lang.path.c_str());
    {
        FILE* f = std::fopen((stateDir + "/language.txt").c_str(), "wb");
        if (f) {
            std::fprintf(f, "%s\n", lang.code.c_str());
            std::fclose(f);
        }
    }

    // ---- VM + Linux core services ----
    DatScript mainScript;
    try {
        mainScript = readDatScript(lang.path, "MAIN.DAT");
    } catch (const std::exception& e) {
        std::printf("[truelove-ps4] error reading script: %s\n", e.what());
        for (;;) sceKernelSleep(1);
    }
    ScriptVM vm(mainScript);
    vm.setCurrentMemberName("MAIN");
    const std::string scriptPath = lang.path;
    vm.setMemberLoader([scriptPath](const std::string& name)
                           -> std::optional<DatScript> {
        for (const std::string& c : {name + ".DAT", name}) {
            try { return readDatScript(scriptPath, c); }
            catch (const std::exception&) {}
        }
        return std::nullopt;
    });
    SaveService service(savePath, endPath);
    vm.setSaveSlotLoader([&](uint8_t s) { return service.loadSlot(s); });
    vm.setSaveSlotWriter([&](uint8_t s, const SaveGameSlot& snap) {
        const bool ok = service.storeSlot(s, snap);
        std::printf("[truelove-ps4] SAVE slot=%u ok=%d\n", s, ok ? 1 : 0);
        return ok;
    });
    vm.setEndLoader(
        [&](std::array<uint8_t, 256>& b) { return service.loadEnd(b); });
    vm.setEndWriter([&](const std::array<uint8_t, 256>& b) {
        const bool ok = service.storeEnd(b);
        std::printf("[truelove-ps4] END ok=%d\n", ok ? 1 : 0);
        return ok;
    });

    auto resources = std::make_shared<ResourceService>(
        ResourceService::Archives{gameDir + "MRS", gameDir + "MIDI",
                                  gameDir + "EFF", scriptPath});
    // Warm the resource cache before the opening animation: on the
    // physical console the first frames hitched (loop interval
    // spikes of 75-133 ms) while graphics decoded on demand and
    // the FM BGM render competed for CPU. Decoding every MRS image
    // up front moves that cost to a short pause after the language
    // selector, before the curtain opens.
    {
        const uint32_t warmStart = nowMs();
        size_t warmed = 0;
        if (auto cat = resources->catalog(); cat.ok()) {
            for (const auto& entry : *cat.value) {
                bool ok = false;
                switch (entry.kind) {
                case ResourceKind::Mrs:
                    ok = resources->loadMrs(entry.name).ok();
                    break;
                case ResourceKind::Midi:
                    ok = resources->loadMidi(entry.name).ok();
                    break;
                case ResourceKind::Wav:
                    ok = resources->loadWav(entry.name).ok();
                    break;
                case ResourceKind::Page:
                    ok = resources->loadPage(entry.name).ok();
                    break;
                }
                if (ok) ++warmed;
            }
        }
        dlog("[truelove-ps4] resource warm-up %zu resources in %u ms\n",
             warmed, nowMs() - warmStart);
    }
    RenderService renderer(resources);
    renderer.setPortuguese(lang.code == "pt-br");
    AudioService audio(resources);
    audio.setTimbre("fm-opl");
    vm.setAudioEnable(true, true);

    AudioOut audioOut;
    audioOut.audio = &audio;
    // Main console port: same path on real hardware and on the
    // bench. Initial UserService user, as with the pad.
    int32_t audioHandle = -1;
    const int32_t audioInitRc = sceAudioOutInit();
    int32_t audioUser = 0;
    if (audioInitRc == 0) {
        sceUserServiceGetInitialUser(&audioUser);
        audioHandle = sceAudioOutOpen(
            audioUser, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, 256, 48000,
            ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
        if (audioHandle <= 0) {
            // The OpenOrbis audio-wav sample opens the main port as
            // the system user; retry that way before giving up.
            const int32_t retry = sceAudioOutOpen(
                ORBIS_USER_SERVICE_USER_ID_SYSTEM,
                ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, 256, 48000,
                ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
            dlog("[truelove-ps4] audio open user=%d handle=%d, "
                 "system-user retry handle=%d\n",
                 audioUser, audioHandle, retry);
            audioHandle = retry;
        }
    }
    const bool audioOk = audioHandle > 0;
    std::thread audioWorker;
    if (audioOk) audioWorker = std::thread(audioThread, &audioOut, audioHandle);
    dlog("[truelove-ps4] audio %s initRc=%d user=%d handle=%d "
         "sceAudioOut 48000 Hz 2 channels backend=%s\n",
         audioOk ? "open" : "failed", audioInitRc, audioUser, audioHandle,
         audio.backendName().c_str());

    UiService ui(vm);
    ui.setViewport(1280, 800, 1.0);
    ui.setWaitOnClickTargets(true);
    ui.setStepGate([&](const VmStep&) { return renderer.pendingOp() >= 0; });
    ui.setLogger([](const std::string& l) {
        std::printf("[truelove-ps4] %s\n", l.c_str());
    });
    ui.setStepObserver([&](const VmStep& step, const ScriptVM& vmRef) {
        // Collection of 0xae regions from a state-4 screen (MUSIC
        // ROOM etc.): after a click, the script evaluates the regions
        // against the position; the enabled rectangles become focus
        // items on the next wait of the same screen. Trace read only.
        if (ctl.collecting && step.opcode == 0xae &&
            step.uiTrace.find("mouse_region") != std::string::npos) {
            int x1 = 0, y1 = 0, x2 = 0, y2 = 0, ev = 0;
            const size_t rp = step.uiTrace.find("rect=");
            const size_t ep = step.uiTrace.find("event_value=");
            if (rp != std::string::npos && ep != std::string::npos &&
                std::sscanf(step.uiTrace.c_str() + rp,
                            "rect=%d,%d-%d,%d", &x1, &y1, &x2, &y2) == 4 &&
                std::sscanf(step.uiTrace.c_str() + ep,
                            "event_value=%d", &ev) == 1 &&
                ev != 0 && x2 - x1 >= 8 && y2 - y1 >= 8 &&
                x2 - x1 <= 420 && y2 - y1 <= 260) {
                FocusItem it{std::max(0, x1), std::max(0, y1),
                             std::min(kGameW, x2), std::min(kGameH, y2)};
                bool dup = false;
                for (const auto& old : ctl.pendingRegions)
                    if (old.x1 == it.x1 && old.y1 == it.y1 &&
                        old.x2 == it.x2 && old.y2 == it.y2)
                        dup = true;
                if (!dup && ctl.pendingRegions.size() < 64)
                    ctl.pendingRegions.push_back(it);
            }
        }
        if (route && (step.opcode == 0xad || step.opcode == 0xae) &&
            !step.uiTrace.empty())
            std::printf("[truelove-ps4] TRACE %s\n", step.uiTrace.c_str());
        for (const auto& line : renderer.observeStep(step, vmRef))
            std::printf("[truelove-ps4] %s\n", line.c_str());
        for (const auto& line : audio.observeStep(step))
            std::printf("[truelove-ps4] %s\n", line.c_str());
        if (step.audio && step.audio->enabled) {
            const AudioKind k = step.audio->kind;
            if (k == AudioKind::MidiStop ||
                (k == AudioKind::MidiLoad && !step.audio->playNow)) {
                audioOut.musicOn.store(false);
                audio.cancelMusicStream();
            } else if (k == AudioKind::MidiSetVolume) {
                audioOut.gain.store(audio.volume() / 1000.0);
            } else if (k == AudioKind::MidiPlay ||
                       (k == AudioKind::MidiLoad && step.audio->playNow)) {
                audioOut.musicOn.store(false);
                audio.startMusicStream();
                audioOut.gain.store(audio.volume() / 1000.0);
                audioOut.primed.store(false);
                audioOut.musicOn.store(true);
                dlog("[truelove-ps4] BGM name=%s dur=%.0fs backend=%s "
                     "gain=%.3f callbacks=%u\n",
                     audio.musicName().c_str(), audio.musicDurationSec(),
                     audio.backendName().c_str(), audioOut.gain.load(),
                     audioOut.callbacks.load());
            } else if (k == AudioKind::SeStart || k == AudioKind::WavPlay ||
                       (k == AudioKind::WavLoad && step.audio->playNow)) {
                bool loop = false;
                auto pcm = audio.activeEffectPcm(loop);
                {
                    std::lock_guard<std::mutex> lock(audioOut.effectMutex);
                    audioOut.effect = std::move(pcm);
                    audioOut.effectPos = 0;
                    audioOut.effectLoop = loop;
                }
                std::printf("[truelove-ps4] EFFECT samples=%zu loop=%d\n",
                            audioOut.effect.size(), loop ? 1 : 0);
            }
        }
    });

    // ---- game loop ----
    uint32_t frame = 0;
    stepSince = nowMs();
    std::string waitSig;
    auto refreshFocus = [&]() {
        // Items of the current wait, in order of preference. The
        // signature includes rectangles: the same screen with
        // different items (redrawn schedule) rebuilds focus; the same
        // wait keeps focus where the person left it (name, lists).
        std::vector<FocusItem> items;
        std::string sig;
        if (ui.pollWaiting()) {
            for (const auto& it : ui.pollItems()) {
                if (!it.enabled) continue;
                if (it.x2 - it.x1 < 4 || it.y2 - it.y1 < 4) continue;
                if (it.x2 - it.x1 > 620 && it.y2 - it.y1 > 380) continue;
                FocusItem f{std::max(0, it.x1), std::max(0, it.y1),
                            std::min(kGameW, it.x2), std::min(kGameH, it.y2)};
                bool dup = false;
                for (const auto& old : items)
                    if (old.x1 == f.x1 && old.y1 == f.y1 &&
                        old.x2 == f.x2 && old.y2 == f.y2)
                        dup = true;
                if (!dup) items.push_back(f);
            }
            sig = "poll:" + vm.currentMemberName() + ":" +
                  std::to_string(vm.currentPollPc());
            if (items.empty() && !ui.choiceOptions().empty()) {
                for (const auto& o : ui.choiceOptions()) {
                    const int w = int(o.text.size()) * 8 + 20;
                    items.push_back({std::max(0, o.x - 6),
                                     std::max(0, o.y - 2),
                                     std::min(kGameW, o.x - 6 + w),
                                     std::min(kGameH, o.y + 20)});
                }
                sig += ":choices";
            }
        } else if (ui.waitingClickTarget() ||
                   vm.clickInteractionMode() == 4) {
            sig = "click:" + vm.currentMemberName() + ":" +
                  std::to_string(vm.pc());
            const auto found = ctl.regionsBySig.find(sig);
            if (found != ctl.regionsBySig.end()) items = found->second;
        } else {
            sig = "none:" + vm.currentMemberName() + ":" +
                  std::to_string(vm.pc()) + ":" +
                  std::to_string(int(ui.state()));
        }
        for (const auto& it : items) {
            sig += "|" + std::to_string(it.x1) + "," + std::to_string(it.y1) +
                   "-" + std::to_string(it.x2) + "," + std::to_string(it.y2);
        }
        waitSig = sig;
        ctl.setItems(std::move(items), sig);
    };
    for (;;) {
        const uint32_t now = nowMs();
        const PadState st = readPad();
        const uint32_t pressed = st.buttons & ~prevButtons;
        prevButtons = st.buttons;
        if ((pressed || st.ax != 0 || st.ay != 0 || st.touch) && route &&
            !autopilotDone) {
            std::printf("[truelove-ps4] autopilot cancelled by controller\n");
            route = nullptr;
        }
        refreshFocus();

        auto sendEventAt = [&](UiEventType type, int gx, int gy) {
            // A dialogue page continuation consumes the click,
            // same as the Linux app.
            if (renderer.hasPendingWinctxPage() &&
                ui.state() == UiState::WaitingInput &&
                (type == UiEventType::MouseDownLeft ||
                 type == UiEventType::KeyEnter)) {
                for (const auto& line : renderer.advancePendingWinctxPage(&vm))
                    std::printf("[truelove-ps4] %s\n", line.c_str());
                return;
            }
            if ((type == UiEventType::MouseDownLeft ||
                 type == UiEventType::MouseDownRight) &&
                ui.waitingClickTarget()) {
                ctl.collecting = true;
                ctl.collectSig = waitSig;
                ctl.pendingRegions.clear();
            }
            UiEvent e;
            e.type = type;
            e.windowX = gx * 2;
            e.windowY = gy * 2;
            e.nowMs = now;
            ui.handleEvent(e);
        };
        auto pressButton = [&](int action) {
            // A button only acts during a real wait (poll or state-4
            // click). During a transition/animation the click would
            // queue in UiService and act on the next screen, off focus.
            if (!ui.pollWaiting() && !ui.waitingClickTarget() &&
                vm.clickInteractionMode() != 4 &&
                !renderer.hasPendingWinctxPage()) {
                std::printf("[truelove-ps4] BUTTON_IGNORED action=%d "
                            "no_wait sig=%s\n", action, waitSig.c_str());
                return;
            }
            // 1 X, 2 O, 3 triangle, 4 square -- always at the focus
            // point (controller) or the cursor (support mouse).
            const auto pt = ctl.actionPoint();
            if (action == 1) sendEventAt(UiEventType::MouseDownLeft, pt.first, pt.second);
            if (action == 2) sendEventAt(UiEventType::KeyEscape, pt.first, pt.second);
            if (action == 3) sendEventAt(UiEventType::MouseDownRight, pt.first, pt.second);
            if (action == 4) {
                // Enter uses the hover position: point focus first.
                UiEvent mv;
                mv.type = UiEventType::MouseMove;
                mv.windowX = pt.first * 2;
                mv.windowY = pt.second * 2;
                mv.nowMs = now;
                ui.handleEvent(mv);
                sendEventAt(UiEventType::KeyEnter, pt.first, pt.second);
            }
        };

        // Support mouse: touchpad shows the cursor; R3 toggles;
        // D-pad returns to the controller. Controller players never
        // see a cursor.
        if (st.touch) {
            ctl.cursorX = st.touchX;
            ctl.cursorY = st.touchY;
            ctl.mouseByTouch = true;
            setMouseMode(true, "touchpad");
        }
        if (pressed & ORBIS_PAD_BUTTON_R3)
            setMouseMode(!ctl.mouseMode, "r3");
        if (pressed & ORBIS_PAD_BUTTON_OPTIONS) ctl.helpOpen = !ctl.helpOpen;
        if (ctl.mouseMode && !ctl.mouseByTouch) {
            ctl.cursorX = std::clamp(ctl.cursorX + st.ax * 10.0f, 0.0f, 624.0f);
            ctl.cursorY = std::clamp(ctl.cursorY + st.ay * 10.0f, 0.0f, 384.0f);
        }
        const bool dpadPressed = pressed & (ORBIS_PAD_BUTTON_UP |
            ORBIS_PAD_BUTTON_DOWN | ORBIS_PAD_BUTTON_LEFT |
            ORBIS_PAD_BUTTON_RIGHT);
        if (dpadPressed && ctl.mouseMode) setMouseMode(false, "dpad");
        if (!ctl.mouseMode && !ctl.helpOpen) {
            const auto dir = directionStep(st, now, true);
            if (dir.first != 0 || dir.second != 0)
                ctl.move(dir.first, dir.second);
        } else {
            dirRepeat = DirRepeat{};
        }
        if (ctl.mouseMode) {
            // Support cursor position for the engine highlight.
            static float lastSentX = -1, lastSentY = -1;
            if (ctl.cursorX != lastSentX || ctl.cursorY != lastSentY) {
                lastSentX = ctl.cursorX;
                lastSentY = ctl.cursorY;
                UiEvent e;
                e.type = UiEventType::MouseMove;
                e.windowX = int(ctl.cursorX) * 2;
                e.windowY = int(ctl.cursorY) * 2;
                e.nowMs = now;
                ui.handleEvent(e);
            }
        }
        if (!ctl.helpOpen) {
            if (pressed & ORBIS_PAD_BUTTON_CROSS) pressButton(1);
            if (pressed & ORBIS_PAD_BUTTON_CIRCLE) pressButton(2);
            if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) pressButton(3);
            if (pressed & ORBIS_PAD_BUTTON_SQUARE) pressButton(4);
            if (pressed & ORBIS_PAD_BUTTON_TOUCH_PAD) {
                setMouseMode(true, "touchpad_button");
                pressButton(1);
            }
        }

        // Proof autopilot by CONTROLLER ONLY: navigates focus item by
        // item (one D-pad move every 160 ms, logged), captures with
        // the highlight visible and presses the button. It never
        // positions a cursor or clicks a free coordinate: the step
        // point only says WHICH item to focus. With no enumerable item
        // and a target outside the dialogue zone, it navigates the
        // focus grid; dialogue advances with X, as a person would.
        if (route && !autopilotDone && stepIdx < routeLen) {
            const Step& s = route[stepIdx];
            const bool ready = renderer.pendingOp() < 0 &&
                               (ui.pollWaiting() || ui.waitingClickTarget() ||
                                vm.clickInteractionMode() == 4);
            if (ready && now - stepSince >= uint32_t(s.dwellMs)) {
                bool navigated = true;
                bool advanceOnly = false;
                if (!ctl.items.empty() && s.action != 0 && s.action != 5) {
                    // A target inside an item (or within 30 px of its
                    // centre) focuses that item. A target outside is an
                    // advance step (splash/dialogue): never focus the
                    // neighbour -- that is how the autopilot almost
                    // exited through QUIT.
                    int target = -1;
                    long bestDist = 0;
                    for (size_t i = 0; i < ctl.items.size(); ++i) {
                        const auto& it = ctl.items[i];
                        if (s.x > it.x1 && s.x < it.x2 && s.y > it.y1 &&
                            s.y < it.y2) { target = int(i); break; }
                        const long d = long(it.cx() - s.x) * (it.cx() - s.x) +
                                       long(it.cy() - s.y) * (it.cy() - s.y);
                        if (d <= 900 && (target < 0 || d < bestDist)) {
                            target = int(i); bestDist = d;
                        }
                    }
                    if (target < 0) advanceOnly = true;
                    if (target >= 0 && ctl.focusIdx != target) {
                        navigated = false;
                        if (now - autoMoveSince >= 160) {
                            autoMoveSince = now;
                            const auto& cur = ctl.items[size_t(ctl.focusIdx)];
                            const auto& dst = ctl.items[size_t(target)];
                            const int ddx = dst.cx() - cur.cx();
                            const int ddy = dst.cy() - cur.cy();
                            const int before = ctl.focusIdx;
                            if (std::abs(ddx) >= std::abs(ddy) && ddx != 0)
                                ctl.move(ddx > 0 ? 1 : -1, 0);
                            else if (ddy != 0)
                                ctl.move(0, ddy > 0 ? 1 : -1);
                            std::printf("[truelove-ps4] AUTOPILOT_FOCUS %s "
                                        "focus=%d target=%d/%zu\n",
                                        s.label, ctl.focusIdx, target,
                                        ctl.items.size());
                            if (ctl.focusIdx == before) {
                                // Geometry with no directional path:
                                // focus directly and declare it in the log.
                                ctl.focusIdx = target;
                                ctl.lastCx = dst.cx();
                                ctl.lastCy = dst.cy();
                                std::printf("[truelove-ps4] AUTOPILOT_FOCUS "
                                            "%s direct_jump=%d\n",
                                            s.label, target);
                            }
                        }
                    }
                } else if (ctl.items.empty() && ui.waitingClickTarget() &&
                           s.action == 1 && s.y < 320) {
                    const int wantCol = std::clamp(s.x / ControllerUi::kCellW, 0, kGameW / ControllerUi::kCellW - 1);
                    const int wantRow = std::clamp(s.y / ControllerUi::kCellH, 0, kGameH / ControllerUi::kCellH - 1);
                    if (!ctl.gridMode || ctl.gridCol != wantCol ||
                        ctl.gridRow != wantRow) {
                        navigated = false;
                        if (now - autoMoveSince >= 120) {
                            autoMoveSince = now;
                            if (!ctl.gridMode) ctl.move(1, 0);
                            else if (ctl.gridCol != wantCol)
                                ctl.move(wantCol > ctl.gridCol ? 1 : -1, 0);
                            else
                                ctl.move(0, wantRow > ctl.gridRow ? 1 : -1);
                            std::printf("[truelove-ps4] AUTOPILOT_GRID %s "
                                        "cell=%d,%d target=%d,%d\n",
                                        s.label, ctl.gridCol, ctl.gridRow,
                                        wantCol, wantRow);
                        }
                    }
                }
                if (navigated) {
                    if (s.action == 5) {
                        ctl.helpOpen = !ctl.helpOpen;
                        std::printf("[truelove-ps4] AUTOPILOT_HELP open=%d\n",
                                    ctl.helpOpen ? 1 : 0);
                    }
                    const auto pt = ctl.actionPoint();
                    std::printf("[truelove-ps4] AUTOPILOT %zu %s member=%s "
                                "pc=0x%zx state=%s mode=controller focus=%d/%zu "
                                "grid=%d point=%d,%d audio_cb=%u\n",
                                stepIdx, s.label,
                                vm.currentMemberName().c_str(), vm.pc(),
                                uiStateName(ui.state()), ctl.focusIdx,
                                ctl.items.size(), ctl.gridMode ? 1 : 0,
                                pt.first, pt.second,
                                audioOut.callbacks.load());
                    if (s.capture) {
                        Surface shot = renderer.presentedFrame();
                        ctl.drawOverlay(shot, ui.waitingClickTarget());
                        char name[256];
                        std::snprintf(name, sizeof(name), "%s/%02zu_%s.png",
                                      captureDir.c_str(), stepIdx, s.label);
                        std::printf("[truelove-ps4] CAPTURE %s ok=%d "
                                    "hash=%llx\n",
                                    name, writePngSurface(shot, name) ? 1 : 0,
                                    (unsigned long long)renderer.frameHash());
                    }
                    if (s.action == 5) {
                        // already toggled before the capture
                    } else if (s.action != 0 && advanceOnly) {
                        // Advance with no item: X at the dialogue point,
                        // like a person pressing X outside a menu.
                        if (s.action == 1)
                            sendEventAt(UiEventType::MouseDownLeft, 320, 350);
                        else if (s.action == 3)
                            sendEventAt(UiEventType::MouseDownRight, 320, 200);
                        else
                            pressButton(s.action);
                    } else if (s.action != 0) {
                        pressButton(s.action);
                    }
                    ++stepIdx;
                    stepSince = now;
                    if (stepIdx >= routeLen) {
                        autopilotDone = true;
                        std::printf("[truelove-ps4] AUTOPILOT_DONE member=%s "
                                    "pc=0x%zx state SAVE %ld END %ld\n",
                                    vm.currentMemberName().c_str(), vm.pc(),
                                    fileSize(savePath), fileSize(endPath));
                    }
                }
            }
        }

        VmStep r = ui.runUntilWait();
        for (const auto& line : renderer.tick(int64_t(now)))
            std::printf("[truelove-ps4] %s\n", line.c_str());
        for (const auto& line : audio.advance(0.016))
            std::printf("[truelove-ps4] %s\n", line.c_str());
        vm.setPcmBusy(audio.pcmBusy());
        if (ctl.collecting && ui.state() == UiState::WaitingInput) {
            // Regions evaluated after the click: if the screen returned
            // to the same wait, they become focus items; otherwise they
            // are kept for when the screen comes back.
            if (!ctl.pendingRegions.empty()) {
                // Discard a rectangle containing several others (screen
                // background), keep the real controls.
                std::vector<FocusItem> kept;
                for (const auto& it : ctl.pendingRegions) {
                    int inside = 0;
                    for (const auto& other : ctl.pendingRegions)
                        if (&other != &it && other.x1 >= it.x1 &&
                            other.y1 >= it.y1 && other.x2 <= it.x2 &&
                            other.y2 <= it.y2)
                            ++inside;
                    if (inside < 2) kept.push_back(it);
                }
                ctl.regionsBySig[ctl.collectSig] = kept;
                std::printf("[truelove-ps4] FOCUS_REGIONS sig=%s items=%zu\n",
                            ctl.collectSig.c_str(), kept.size());
                for (const auto& it : kept)
                    std::printf("[truelove-ps4] FOCUS_REGION rect=%d,%d-%d,%d\n",
                                it.x1, it.y1, it.x2, it.y2);
            }
            ctl.collecting = false;
            ctl.pendingRegions.clear();
        }
        refreshFocus();

        Surface presented = renderer.presentedFrame();
        ctl.drawOverlay(presented, ui.waitingClickTarget());
        present(presented, renderer.shakeOffset());
        if (++frame % 600 == 0)
            dlog("[truelove-ps4] frame %u member=%s pc=0x%zx "
                 "state=%s mode=%s focus=%d/%zu audio_cb=%u musicOn=%d "
                 "gain=%.3f streamAvail=%zu/%zu underrun=%llu bgm=%s\n",
                 frame, vm.currentMemberName().c_str(), vm.pc(),
                 uiStateName(ui.state()),
                 ctl.mouseMode ? "mouse_support" : "controller",
                 ctl.focusIdx, ctl.items.size(),
                 audioOut.callbacks.load(),
                 audioOut.musicOn.load() ? 1 : 0, audioOut.gain.load(),
                 audio.musicStreamAvailableFrames(),
                 audio.musicStreamTotalFrames(),
                 (unsigned long long)audio.musicStreamUnderrunFrames(),
                 audio.musicName().c_str());
        if (r.kind == VmStepKind::Halted || r.kind == VmStepKind::Error) {
            std::printf("[truelove-ps4] VM stopped: %s\n", r.detail.c_str());
            if (route && !autopilotDone)
                std::printf("[truelove-ps4] AUTOPILOT_DONE vm_stopped=1\n");
            return r.kind == VmStepKind::Error ? 1 : 0;
        }
        sceKernelUsleep(1000); // flip wait paces vsync
    }
}

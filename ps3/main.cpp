// TrueLove PS3 — VM de script inteira ligada.
//
// REGRA: o PlayStation 3 físico manda,
// o emulador é só bancada. Nada que só funcione no RPCS3 pode ser o
// caminho principal; o que for só de bancada fica marcado como
// teste. Por isso este host usa só APIs do console via PSL1GHT:
// RSX/gcm para vídeo, ioPad para o DualShock 3, ioMouse para mouse
// USB (suporte opcional real do console), porta de áudio do
// sistema (48 kHz float) e sysutil — sem SDL.
//
// Reaproveita o núcleo do port Linux sem duplicar lógica: ScriptVM,
// RenderService (640x400, overlay PT-BR, placas, calendário),
// AudioService (MIDI/WAV, synth FM/OPL ajustado e medido),
// UiService, ResourceService e SaveService compilam do mesmo src/
// do repo. O PPU é big-endian: o núcleo lê/escreve todo formato em
// bytes com ordem explícita (le16/le32/be16/be32, putLe16), sem
// cast de struct sobre arquivo — provado na bancada comparando o
// SAVE gerado no PS3 com o do Linux.
//
// Controle como padrão, igual ao PS4: D-pad/analógico navega entre
// os itens clicáveis da espera corrente com destaque visível, X
// confirma, O volta/cancela, triângulo menu/clique direito,
// quadrado Enter, Start ajuda — sem cursor livre na frente de quem
// joga de controle. Mouse é suporte opcional do próprio console:
// cursor só aparece se a pessoa mexer num mouse USB ou ativar o
// modo mouse com R3 (analógico move, X clica); D-pad volta ao foco.
//
// Arquivos do jogo (do usuário, nunca no .pkg): DATE, DATG, MRS,
// MIDI, EFF em
//   /dev_hdd0/game/TRUL00001/USRDIR/gamefiles/
//   /dev_usb000/truelove/  /dev_usb000/
//   /dev_hdd0/game/TRUL00001/USRDIR/
// SAVE/END nunca acompanham o jogo nem semeiam o estado: save é do
// jogador, criado pelo jogo no estado gravável (debug fica no PC
// do autor). A tradução PT-BR própria acompanha o pacote em
// USRDIR/Datebr (igual à
// distribuição Linux); cópia externa em lang/pt-br-propria/Datebr
// tem prioridade.
// Estado do jogador (SAVE/END/language.txt) em pasta gravável do
// console: USRDIR/save/ ou /dev_usb000/truelove/save/.
//
// Áudio: thread própria alimentando a porta de áudio do sistema,
// 48 kHz float estéreo em blocos de 256 frames, mixando o stream
// de BGM do AudioService (22050 mono, reamostrado linear) e o PCM
// de efeito ativo. Timbre FM/OPL do núcleo, parâmetros próprios,
// sem fluidsynth, sem soundfont e sem asset de terceiro: decisão
// de console medida contra o FluidR3 GM do Linux, aproximação
// declarada, nunca igualdade.
//
// Piloto automático é SÓ bancada: só entra se existir
// autopilot.txt na pasta gamefiles/ (que não vai no .pkg; quem
// instala no físico não coloca esse arquivo), e nunca por
// ociosidade — sem esse arquivo de bancada, o jogo espera a pessoa
// para sempre. A rota joga só pelo caminho do controle e grava
// capturas PNG em <estado>/captures/. Qualquer entrada do controle
// cancela.

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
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

#include <audio/audio.h>
#include <io/mouse.h>
#include <io/pad.h>
#include <malloc.h>
#include <rsx/gcm_sys.h>
#include <rsx/mm.h>
#include <rsx/rsx.h>
#include <sys/stat.h>
#include <sys/systime.h>
#include <sysutil/sysutil.h>
#include <sysutil/video.h>
#include <unistd.h>

#include "audio_service.hpp"
#include "font_data.hpp"
#include "dat_reader.hpp"
#include "render_service.hpp"
#include "resource_service.hpp"
#include "save_service.hpp"
#include "script_vm.hpp"
#include "thread_compat.hpp"
#include "ui_service.hpp"

namespace {

// ---------- utilidades de arquivo ----------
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

// Relógio do console (sem SDL): tempo do sistema lv2, igual no
// físico e na bancada.
uint32_t nowMs() {
    u64 sec = 0, nsec = 0;
    sysGetCurrentTime(&sec, &nsec);
    return uint32_t(sec * 1000 + nsec / 1000000);
}

// Botões do host (bitmask próprio; readPad traduz o DualShock 3).
enum : uint32_t {
    BTN_UP = 1u << 0, BTN_DOWN = 1u << 1, BTN_LEFT = 1u << 2,
    BTN_RIGHT = 1u << 3, BTN_CROSS = 1u << 4, BTN_CIRCLE = 1u << 5,
    BTN_TRIANGLE = 1u << 6, BTN_SQUARE = 1u << 7, BTN_START = 1u << 8,
    BTN_SELECT = 1u << 9, BTN_R3 = 1u << 10, BTN_L3 = 1u << 11,
    BTN_L1 = 1u << 12, BTN_R1 = 1u << 13,
};

// ---------- apresentação RSX/gcm (console físico) ----------
gcmContextData* g_ctx = nullptr;
int g_vw = 1280, g_vh = 720;
uint32_t* g_vbuf[2] = {nullptr, nullptr};
u32 g_voff[2] = {0, 0};
int g_vidx = 0;
bool g_videoOk = false;

uint32_t packRgb(int r, int g, int b) {
    // VIDEO_BUFFER_FORMAT_XRGB: palavra 0xXXRRGGBB na memória RSX.
    return 0xff000000u | (uint32_t(r) << 16) | (uint32_t(g) << 8) |
           uint32_t(b);
}

bool videoInit() {
    videoState state {};
    if (videoGetState(0, 0, &state) != 0) {
        std::printf("[truelove-ps3] videoGetState falhou\n");
        return false;
    }
    videoResolution res {};
    if (videoGetResolution(state.displayMode.resolution, &res) == 0 &&
        res.width >= 640 && res.height >= 400) {
        g_vw = res.width;
        g_vh = res.height;
    }
    std::printf("[truelove-ps3] video %dx%d resId=%d\n", g_vw, g_vh,
                state.displayMode.resolution);
    void* host = memalign(1024 * 1024, 32 * 1024 * 1024);
    if (!host) return false;
    if (rsxInit(&g_ctx, 0x100000, 32 * 1024 * 1024, host) != 0) {
        std::printf("[truelove-ps3] rsxInit falhou\n");
        return false;
    }
    videoConfiguration config {};
    config.resolution = state.displayMode.resolution;
    config.format = VIDEO_BUFFER_FORMAT_XRGB;
    config.aspect = state.displayMode.aspect;
    config.pitch = uint32_t(g_vw) * 4;
    if (videoConfigure(0, &config, nullptr, 1) != 0) {
        std::printf("[truelove-ps3] videoConfigure falhou\n");
        return false;
    }
    gcmSetFlipMode(GCM_FLIP_VSYNC);
    for (int i = 0; i < 2; ++i) {
        g_vbuf[i] = static_cast<uint32_t*>(
            rsxMemalign(64, uint32_t(g_vw) * uint32_t(g_vh) * 4));
        if (!g_vbuf[i]) return false;
        if (gcmAddressToOffset(g_vbuf[i], &g_voff[i]) != 0) return false;
        if (gcmSetDisplayBuffer(uint8_t(i), g_voff[i],
                                uint32_t(g_vw) * 4, uint32_t(g_vw),
                                uint32_t(g_vh)) != 0)
            return false;
        for (int p = 0; p < g_vw * g_vh; ++p) g_vbuf[i][p] = packRgb(8, 8, 14);
    }
    gcmResetFlipStatus();
    gcmSetFlip(g_ctx, 0);
    rsxFlushBuffer(g_ctx);
    g_videoOk = true;
    return true;
}

// Frame 640x400 do RenderService já com o overlay do controle
// desenhado (destaque de foco/cursor de suporte/rodapé), escalado
// para o display com letterbox. shake = offset da sacudida 0x3b em
// pixels de jogo (a janela não existe; desloca o frame apresentado).
void present(const Surface& frame, std::pair<int, int> shake) {
    if (!g_videoOk) return;
    // Espera o flip anterior concluir antes de reusar o buffer.
    while (gcmGetFlipStatus() != 0) sysUsleep(200);
    gcmResetFlipStatus();
    uint32_t* px = g_vbuf[g_vidx];
    int dw = g_vw, dh = dw * kGameH / kGameW;
    if (dh > g_vh) { dh = g_vh; dw = dh * kGameW / kGameH; }
    const int ox = (g_vw - dw) / 2 + shake.first * dw / kGameW;
    const int oy = (g_vh - dh) / 2 + shake.second * dh / kGameH;
    for (int i = 0; i < g_vw * g_vh; ++i) px[i] = packRgb(8, 8, 14);
    for (int y = 0; y < dh; ++y) {
        const int sy = y * kGameH / dh;
        const int dy = oy + y;
        if (dy < 0 || dy >= g_vh) continue;
        uint32_t* dst = &px[size_t(dy) * g_vw];
        const Rgba* src = &frame.px[size_t(sy) * kGameW];
        for (int x = 0; x < dw; ++x) {
            const int dx = ox + x;
            if (dx < 0 || dx >= g_vw) continue;
            const Rgba c = src[x * kGameW / dw];
            dst[dx] = packRgb(c.r, c.g, c.b);
        }
    }
    gcmSetFlip(g_ctx, uint8_t(g_vidx));
    rsxFlushBuffer(g_ctx);
    g_vidx = 1 - g_vidx;
}

// ---------- controle como padrão, mouse como suporte ----------
// Item focável em coordenadas de jogo. Vem, nesta ordem: itens
// habilitados do poll 0xad corrente (expostos pela VM), opções
// CHOICE_WINDOW 0x71 quando o poll não traz itens, ou regiões 0xae
// coletadas na última avaliação de uma tela estado 4 (ex.: MUSIC
// ROOM, onde o clique despacha e o script testa a posição nas
// regiões seguintes — depois do primeiro clique as regiões reais
// viram foco). Sem item enumerável (diálogo estado 4), X avança e
// D-pad abre uma grade de foco 16x16 para alcançar controle
// sensível à posição sem cursor livre.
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
// Ícones dos botões do controle (14x14): 0=X, 1=O, 2=triângulo, 3=quadrado.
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
    // Cantos reforçados: o destaque continua legível sobre arte clara.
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
        "X clica). Mexer num mouse USB tambem mostra",
        "o cursor. D-pad volta para o foco.",
        "",
        "Start: fechar esta ajuda",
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
        "X clicks). Moving a USB mouse also",
        "shows it. D-pad returns to focus.",
        "",
        "Start: close this help",
    };
    int y = 98;
    for (int i = 0; i < 12; ++i) {
        drawTextSurf(s, 92, y, pt ? linesPt[i] : linesEn[i], ink);
        y += 20;
    }
}
// PNG determinístico (zlib stored) da superfície já com overlay:
// a captura de prova mostra exatamente o que a tela mostra.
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

// Estado de entrada do host: controle é o padrão; mouse é suporte.
struct ControllerUi {
    bool mouseMode{false};       // cursor visível só aqui
    bool mouseByTouch{false};
    float cursorX{320}, cursorY{200};
    std::vector<FocusItem> items;
    int focusIdx{-1};
    std::string sig;
    int lastCx{320}, lastCy{0};
    bool gridMode{false};
    int gridCol{20}, gridRow{12};  // células 16x16 (40x25)
    bool helpOpen{false};
    bool pt{false};
    // Regiões 0xae coletadas por tela estado 4 (assinatura membro+pc).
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
        return {320, 350};  // diálogo/clique livre: X avança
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
            std::printf("[truelove-ps3] FOCUS sig=%s items=%lu focus=%d "
                        "rect=%d,%d-%d,%d\n",
                        sig.c_str(), items.size(), focusIdx,
                        items[size_t(focusIdx)].x1, items[size_t(focusIdx)].y1,
                        items[size_t(focusIdx)].x2, items[size_t(focusIdx)].y2);
        } else {
            std::printf("[truelove-ps3] FOCUS sig=%s items=%lu focus=-1\n",
                        sig.c_str(), items.size());
        }
    }
    // Move o foco numa direção (D-pad/analógico). Sem itens, abre a
    // grade de foco a partir do último ponto. Retorna true se mexeu.
    bool move(int dx, int dy) {
        if (items.empty()) {
            if (!gridMode) {
                gridMode = true;
                gridCol = std::clamp(lastCx / kCellW, 0, kGameW / kCellW - 1);
                gridRow = std::clamp(lastCy / kCellH, 0, kGameH / kCellH - 1);
                std::printf("[truelove-ps3] FOCUS_GRID abre celula=%d,%d\n",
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
            // Wrap: lista/grade circular, como menu de console.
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
        std::printf("[truelove-ps3] FOCUS_MOVE dir=%d,%d focus=%d/%lu "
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
            // Diálogo/clique livre: sem destaque de item (não há item
            // enumerável), só o selo discreto de X para avançar.
            blendRect(s, kGameW - 34, kGameH - 30, 28, 24,
                      Rgba{10, 10, 16, 255}, 150);
            drawPadIcon(s, kGameW - 27, kGameH - 25, 0,
                        Rgba{255, 205, 85, 255});
        }
        if (helpOpen) drawHelp(s, pt);
    }
};

// ---------- áudio: BGM streaming + efeito, porta do sistema ----------
// Porta de áudio do sistema do PS3, 48 kHz float estéreo,
// blocos de 256 frames, thread própria. Timbre FM/OPL do núcleo
// (parâmetros próprios, sem soundfont nem asset de terceiro):
// decisão de console medida contra o FluidR3 do Linux, não
// promessa de igualdade.
struct AudioOut {
    AudioService* audio = nullptr;
    std::atomic<bool> musicOn{false};
    std::atomic<double> gain{0.5};
    std::atomic<uint32_t> callbacks{0};
    // Efeito ativo (PCM mono kAudioRate) e posição, sob mutex.
    tl::mutex effectMutex;
    std::vector<int16_t> effect;
    size_t effectPos = 0;
    bool effectLoop = false;
    // Reamostragem 22050 -> 48000 com fase fracionária.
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
        // Efeito também é 22050: avança um a cada ~2,18 amostras de
        // saída usando o mesmo relógio fracionário simplificado.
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

// Thread de áudio do console: alimenta os blocos float da porta
// do sistema à frente do índice de leitura. Mesmo caminho no
// físico e na bancada; sem SDL e sem soundfont.
struct AudioPort {
    u32 port = 0;
    audioPortConfig config {};
    bool ok = false;
};
void audioThread(AudioOut* out, AudioPort* port) {
    const u32 numBlocks = uint32_t(port->config.numBlocks);
    const u32 channels = uint32_t(port->config.channelCount);
    float* base = reinterpret_cast<float*>(
        uintptr_t(port->config.audioDataStart));
    auto fillBlock = [&](u32 block) {
        float* dst = base + size_t(block) * channels * 256;
        tl::lock_guard<tl::mutex> lock(out->effectMutex);
        for (int i = 0; i < 256; ++i) {
            const int effect = out->nextEffectSample();
            const int v = int(out->nextMusicSample()) + effect * 3 / 4;
            const float smp = float(std::clamp(v, -32767, 32767)) / 32767.0f;
            for (u32 c = 0; c < channels; ++c) dst[i * channels + c] = smp;
        }
        out->callbacks.fetch_add(1);
    };
    for (u32 b = 0; b < numBlocks; ++b) fillBlock(b);
    u32 next = 0;
    for (;;) {
        audioPortConfig cfg {};
        if (audioGetPortConfig(port->port, &cfg) != 0) {
            sysUsleep(5000);
            continue;
        }
        // Mantém metade dos blocos à frente do que está tocando.
        const u32 ahead = (cfg.readIndex + numBlocks - next) % numBlocks;
        if (ahead > numBlocks / 2) {
            fillBlock(next);
            next = (next + 1) % numBlocks;
        } else {
            sysUsleep(1000);
        }
    }
}

// ---------- piloto automático de prova ----------
struct Step {
    const char* label;
    int x, y;          // ponto do item a focar (coordenadas de jogo);
                       // o piloto navega o foco até ele, sem cursor
    int action;        // 0 nada, 1 X, 2 O, 3 triângulo, 4 quadrado
    int dwellMs;       // espera mínima antes de agir
    bool capture;      // gravar PNG antes de agir
};

// Rota EN: seletor -> título -> MUSIC ROOM -> título -> START ->
// nome -> abertura -> agenda -> menu -> SYSTEM -> salvar ->
// voltar -> título. Coordenadas de jogo (janela Linux 1280x800 / 2),
// as mesmas provadas em tools/test_app_playable.py.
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
    {"save_list", 268, 112, 0, 2000, true},
    {"save_slot0", 268, 112, 1, 2500, true},
    {"save_data_confirm", 272, 112, 1, 2500, true},
    {"save_data_yes", 272, 112, 1, 1500, true},
    {"save_data_yes2", 272, 112, 1, 2500, true},
    {"save_done_dialog", 320, 350, 1, 2000, true},
    {"menu_after_save", 320, 200, 3, 2000, true},
    {"system_again", 275, 150, 1, 2000, false},
    {"system_load_open", 275, 128, 1, 2000, true},
    {"load_list", 268, 112, 0, 2000, true},
    {"load_slot0", 268, 112, 1, 2500, true},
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

// Rota PT: seletor português -> título -> START -> nome -> abertura
// -> agenda (overlay e tradução própria provados na tela).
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

// Rota blackjack: CONTINUE slot 0 (load do estado) -> agenda
// SHOPPING -> loja dos fundos -> blackjack -> stand -> saída.
// Coordenadas da rota legítima provada em test_app_playable.py v3.
const Step kRouteBj[] = {
    {"selector_bj", 320, 158, 1, 2500, true},
    {"title_bj", 320, 350, 1, 2500, true},
    {"continue_open", 320, 188, 1, 1500, false},
    {"continue_list", 268, 112, 0, 2000, true},
    {"continue_slot0", 268, 112, 1, 1500, false},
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

// Rota CG ROOM + ajuda: seletor -> título -> ajuda Options ->
// CG ROOM (lista de personagens) -> personagem -> escolha de modo
// -> triângulo volta. Ação 5 = Options (ajuda).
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
    sysUtilRegisterCallback(0, [](u64 status, u64, void*) {
        if (status == SYSUTIL_EXIT_GAME) std::exit(0);
    }, nullptr);
    std::printf("[truelove-ps3] VM inteira iniciando (PS3)\n");

    // ---- arquivos externos do jogo ----
    static const char* kUsrDir = "/dev_hdd0/game/TRUL00001/USRDIR";
    static const char* kDirs[] = {
        "/dev_hdd0/game/TRUL00001/USRDIR/gamefiles/",
        "/dev_usb000/truelove/", "/dev_usb000/",
        "/dev_hdd0/game/TRUL00001/USRDIR/"};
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
        std::printf("[truelove-ps3] arquivos do jogo nao encontrados "
                    "(DATE/MRS/MIDI/EFF externos)\n");
        // Sem jogo: tela de aviso via seletor vazio não existe; fica
        // em loop apresentando preto com log, sem crash.
        if (videoInit()) {
            Surface black;
            black.clear(Rgba{16, 18, 30, 255});
            for (;;) {
                present(black, {0, 0});
                sysUsleep(100000);
            }
        }
        for (;;) sysSleep(1);
    }
    std::printf("[truelove-ps3] arquivos do jogo em %s\n", gameDir.c_str());
    for (const char* n : {"DATE", "DATG", "MRS", "MIDI", "EFF"})
        std::printf("[truelove-ps3] externo %s %ld bytes\n", n,
                    fileSize(gameDir + n));

    // Tradução própria: externa tem prioridade, senão a do pacote.
    std::string ptbrPath;
    for (const std::string& c :
         {gameDir + "lang/pt-br-propria/Datebr",
          std::string(kUsrDir) + "/Datebr",
          gameDir + "lang/pt-br/Datebr"})
        if (fileExists(c)) { ptbrPath = c; break; }
    std::printf("[truelove-ps3] traducao pt-br: %s (%ld bytes)\n",
                ptbrPath.empty() ? "ausente" : ptbrPath.c_str(),
                ptbrPath.empty() ? -1L : fileSize(ptbrPath));

    // ---- estado gravável ----
    std::string stateDir;
    for (const char* d : {"/dev_hdd0/game/TRUL00001/USRDIR/save",
                          "/dev_usb000/truelove/save"})
        if (writableDir(d)) { stateDir = d; break; }
    if (stateDir.empty()) {
        // Sem pasta gravável o save pode não persistir. Declarado,
        // nunca silencioso.
        stateDir = std::string(kUsrDir) + "/save";
        std::printf("[truelove-ps3] AVISO estado sem pasta gravavel "
                    "confirmada; usando USRDIR/save\n");
        mkdirs(stateDir);
    }
    std::printf("[truelove-ps3] estado em %s\n", stateDir.c_str());
    const std::string savePath = stateDir + "/SAVE";
    const std::string endPath = stateDir + "/END";
    // Save é do jogador e nasce aqui: SAVE/END externos nunca
    // semeiam nem acompanham o jogo.
    if (!fileExists(savePath)) {
        FILE* f = std::fopen(savePath.c_str(), "wb");
        if (f) {
            const auto fresh = freshSaveFile();
            std::fwrite(fresh.data(), 1, fresh.size(), f);
            std::fclose(f);
        }
        std::printf("[truelove-ps3] SAVE novo criado\n");
    }
    if (!fileExists(endPath)) {
        FILE* f = std::fopen(endPath.c_str(), "wb");
        if (f) {
            const std::array<uint8_t, 256> zeros{};
            std::fwrite(zeros.data(), 1, zeros.size(), f);
            std::fclose(f);
        }
        std::printf("[truelove-ps3] END novo criado\n");
    }
    std::printf("[truelove-ps3] estado SAVE %ld END %ld bytes\n",
                fileSize(savePath), fileSize(endPath));

    // Piloto automático SÓ bancada: autopilot.txt na pasta
    // gamefiles/, que não vai no .pkg. Sem esse arquivo o físico
    // nunca joga sozinho, e nunca por ociosidade.
    const bool bench =
        gameDir == "/dev_hdd0/game/TRUL00001/USRDIR/gamefiles/";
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
        std::printf("[truelove-ps3] piloto automatico %s (%lu passos)\n",
                    autopilot.c_str(), routeLen);
    const std::string captureDir = stateDir + "/captures";
    if (route) mkdirs(captureDir);

    // ---- vídeo RSX + pad + mouse USB (console físico) ----
    if (!videoInit()) {
        for (;;) sysSleep(1);
    }
    ioPadInit(7);
    ioMouseInit(4);
    std::printf("[truelove-ps3] ioPad/ioMouse inicializados\n");

    // ---- seletor de idioma ----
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
    std::printf("[truelove-ps3] LANGUAGE_SELECTOR opcoes=%lu selected=%s\n",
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
    float mouseCursorX = 320, mouseCursorY = 200;
    uint8_t prevMouseButtons = 0;
    auto readPad = [&]() {
        PadState st;
        padData data {};
        if (ioPadGetData(0, &data) == 0 && data.len > 0) {
            const uint8_t d1 = data.button[PAD_BUTTON_OFFSET_DIGITAL1];
            const uint8_t d2 = data.button[PAD_BUTTON_OFFSET_DIGITAL2];
            if (d1 & PAD_CTRL_UP) st.buttons |= BTN_UP;
            if (d1 & PAD_CTRL_DOWN) st.buttons |= BTN_DOWN;
            if (d1 & PAD_CTRL_LEFT) st.buttons |= BTN_LEFT;
            if (d1 & PAD_CTRL_RIGHT) st.buttons |= BTN_RIGHT;
            if (d1 & PAD_CTRL_START) st.buttons |= BTN_START;
            if (d1 & PAD_CTRL_SELECT) st.buttons |= BTN_SELECT;
            if (d1 & PAD_CTRL_R3) st.buttons |= BTN_R3;
            if (d1 & PAD_CTRL_L3) st.buttons |= BTN_L3;
            if (d2 & PAD_CTRL_CROSS) st.buttons |= BTN_CROSS;
            if (d2 & PAD_CTRL_CIRCLE) st.buttons |= BTN_CIRCLE;
            if (d2 & PAD_CTRL_TRIANGLE) st.buttons |= BTN_TRIANGLE;
            if (d2 & PAD_CTRL_SQUARE) st.buttons |= BTN_SQUARE;
            if (d2 & PAD_CTRL_L1) st.buttons |= BTN_L1;
            if (d2 & PAD_CTRL_R1) st.buttons |= BTN_R1;
            st.ax = (data.button[PAD_BUTTON_OFFSET_ANALOG_LEFT_X] - 128) / 127.0f;
            st.ay = (data.button[PAD_BUTTON_OFFSET_ANALOG_LEFT_Y] - 128) / 127.0f;
            if (std::fabs(st.ax) < 0.18f) st.ax = 0;
            if (std::fabs(st.ay) < 0.18f) st.ay = 0;
        }
        // Mouse USB é suporte opcional real do console: mexer mostra
        // o cursor, botão esquerdo confirma, direito abre menu.
        mouseData mouse {};
        if (ioMouseGetData(0, &mouse) == 0 && mouse.update) {
            if (mouse.x_axis != 0 || mouse.y_axis != 0) {
                mouseCursorX = std::clamp(mouseCursorX + mouse.x_axis,
                                          0.0f, float(kGameW - 1));
                mouseCursorY = std::clamp(mouseCursorY + mouse.y_axis,
                                          0.0f, float(kGameH - 1));
                st.touch = true;
                st.touchX = mouseCursorX;
                st.touchY = mouseCursorY;
            }
            const uint8_t mb = mouse.buttons;
            if ((mb & 1) && !(prevMouseButtons & 1)) st.buttons |= BTN_CROSS;
            if ((mb & 2) && !(prevMouseButtons & 2)) st.buttons |= BTN_TRIANGLE;
            prevMouseButtons = mb;
        }
        return st;
    };
    // Direção do D-pad/analógico com repetição controlada: toque move
    // um item; segurar repete após 380 ms a cada 130 ms. Analógico
    // (e WASD no emulador, que é o analógico) move foco por direção,
    // nunca cursor livre no modo controle.
    struct DirRepeat { int dx{0}, dy{0}; uint32_t next{0}; };
    DirRepeat dirRepeat;
    auto directionStep = [&](const PadState& st, uint32_t now,
                             bool analogAllowed) -> std::pair<int, int> {
        int dx = 0, dy = 0;
        if (st.buttons & BTN_LEFT) dx = -1;
        else if (st.buttons & BTN_RIGHT) dx = 1;
        else if (st.buttons & BTN_UP) dy = -1;
        else if (st.buttons & BTN_DOWN) dy = 1;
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
        std::printf("[truelove-ps3] INPUT_MODE %s why=%s\n",
                    on ? "mouse_suporte" : "controle", why);
    };

    std::optional<int> chosen;
    while (!chosen) {
        sysUtilCheckCallback();
        const uint32_t now = nowMs();
        const PadState st = readPad();
        const uint32_t pressed = st.buttons & ~prevButtons;
        prevButtons = st.buttons;
        if (pressed || st.ax != 0 || st.ay != 0 || st.touch) {
            lastInputTick = now;
            if (route) {
                std::printf("[truelove-ps3] piloto cancelado por controle\n");
                route = nullptr;
            }
        }
        // Mouse suporte: mouse USB mostra o cursor; R3 alterna o modo.
        if (st.touch) {
            ctl.cursorX = st.touchX;
            ctl.cursorY = st.touchY;
            ctl.mouseByTouch = true;
            setMouseMode(true, "mouse_usb");
        }
        if (pressed & BTN_R3)
            setMouseMode(!ctl.mouseMode, "r3");
        if (pressed & (BTN_START | BTN_SELECT)) ctl.helpOpen = !ctl.helpOpen;
        if (ctl.mouseMode && !ctl.mouseByTouch) {
            ctl.cursorX = std::clamp(ctl.cursorX + st.ax * 6.0f, 0.0f, 624.0f);
            ctl.cursorY = std::clamp(ctl.cursorY + st.ay * 6.0f, 0.0f, 384.0f);
        }
        const bool dpadPressed = pressed & (BTN_UP |
            BTN_DOWN | BTN_LEFT |
            BTN_RIGHT);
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
                // No modo mouse, X/clique confirma a opção sob o cursor.
                for (size_t i = 0; i < options.size(); ++i) {
                    const int y = 138 + int(i) * 54;
                    if (ctl.cursorX >= 170 && ctl.cursorX < 470 &&
                        ctl.cursorY >= y && ctl.cursorY < y + 40)
                        selected = int(i);
                }
            }
            chosen = selected;
        };
        if (pressed & BTN_CROSS) confirmSelector();
        if (route && stepIdx < routeLen && !chosen) {
            const Step& s = route[stepIdx];
            // Piloto só por controle: navega a seleção com D-pad até a
            // opção do passo, captura sem cursor e confirma com X.
            int target = selected;
            for (size_t i = 0; i < options.size(); ++i) {
                const int y = 138 + int(i) * 54;
                if (s.y >= y && s.y < y + 40) target = int(i);
            }
            if (now - stepSince >= uint32_t(s.dwellMs)) {
                if (selected != target && now - autoMoveSince >= 200) {
                    selected += target > selected ? 1 : -1;
                    autoMoveSince = now;
                    std::printf("[truelove-ps3] AUTOPILOT_FOCUS selector "
                                "selected=%d target=%d\n", selected, target);
                } else if (selected == target) {
                    std::printf("[truelove-ps3] AUTOPILOT %lu %s selector "
                                "mode=controle selected=%d\n",
                                stepIdx, s.label, selected);
                    if (s.capture) {
                        std::vector<std::string> labels;
                        for (auto& o : options) labels.push_back(o.label);
                        selectorRender.drawLanguageSelector(labels, selected);
                        Surface shot = selectorRender.frame();
                        ctl.drawOverlay(shot, false);
                        char name[256];
                        std::snprintf(name, sizeof(name), "%s/%02lu_%s.png",
                                      captureDir.c_str(), stepIdx, s.label);
                        std::printf("[truelove-ps3] CAPTURE %s ok=%d\n", name,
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
        sysUsleep(16000);
    }
    const LangOpt lang = options[size_t(*chosen)];
    ctl.pt = lang.code == "pt-br";
    ctl.helpOpen = false;
    setMouseMode(false, "inicio_jogo_controle_padrao");
    std::printf("[truelove-ps3] LANGUAGE_SELECTED code=%s path=%s\n",
                lang.code.c_str(), lang.path.c_str());
    {
        FILE* f = std::fopen((stateDir + "/language.txt").c_str(), "wb");
        if (f) {
            std::fprintf(f, "%s\n", lang.code.c_str());
            std::fclose(f);
        }
    }

    // ---- VM + serviços do núcleo Linux ----
    DatScript mainScript;
    try {
        mainScript = readDatScript(lang.path, "MAIN.DAT");
    } catch (const std::exception& e) {
        std::printf("[truelove-ps3] erro lendo script: %s\n", e.what());
        for (;;) sysSleep(1);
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
        std::printf("[truelove-ps3] SAVE slot=%u ok=%d\n", s, ok ? 1 : 0);
        return ok;
    });
    vm.setEndLoader(
        [&](std::array<uint8_t, 256>& b) { return service.loadEnd(b); });
    vm.setEndWriter([&](const std::array<uint8_t, 256>& b) {
        const bool ok = service.storeEnd(b);
        std::printf("[truelove-ps3] END ok=%d\n", ok ? 1 : 0);
        return ok;
    });

    auto resources = std::make_shared<ResourceService>(
        ResourceService::Archives{gameDir + "MRS", gameDir + "MIDI",
                                  gameDir + "EFF", scriptPath});
    RenderService renderer(resources);
    renderer.setPortuguese(lang.code == "pt-br");
    AudioService audio(resources);
    audio.setTimbre("fm-opl");
    vm.setAudioEnable(true, true);

    AudioOut audioOut;
    audioOut.audio = &audio;
    // Porta de áudio do sistema: mesmo caminho no físico e na
    // bancada.
    AudioPort audioPort;
    if (audioInit() == 0) {
        audioPortParam param {};
        param.numChannels = AUDIO_PORT_2CH;
        param.numBlocks = AUDIO_BLOCK_16;
        param.attrib = 0;
        param.level = 0;
        if (audioPortOpen(&param, &audioPort.port) == 0 &&
            audioGetPortConfig(audioPort.port, &audioPort.config) == 0 &&
            audioPortStart(audioPort.port) == 0)
            audioPort.ok = true;
    }
    tl::thread audioWorker;
    if (audioPort.ok)
        audioWorker = tl::thread([&]() { audioThread(&audioOut, &audioPort); });
    std::printf("[truelove-ps3] audio %s porta do sistema 48000 Hz "
                "2 canais blocos=%llu backend=%s\n",
                audioPort.ok ? "aberto" : "falhou",
                (unsigned long long)audioPort.config.numBlocks,
                audio.backendName().c_str());

    UiService ui(vm);
    ui.setViewport(1280, 800, 1.0);
    ui.setWaitOnClickTargets(true);
    ui.setStepGate([&](const VmStep&) { return renderer.pendingOp() >= 0; });
    ui.setLogger([](const std::string& l) {
        std::printf("[truelove-ps3] %s\n", l.c_str());
    });
    ui.setStepObserver([&](const VmStep& step, const ScriptVM& vmRef) {
        // Coleta de regiões 0xae de tela estado 4 (MUSIC ROOM etc.):
        // depois de um clique, o script avalia as regiões com a
        // posição; os retângulos habilitados viram itens de foco na
        // próxima espera da mesma tela. Só leitura do trace.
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
            std::printf("[truelove-ps3] TRACE %s\n", step.uiTrace.c_str());
        for (const auto& line : renderer.observeStep(step, vmRef))
            std::printf("[truelove-ps3] %s\n", line.c_str());
        for (const auto& line : audio.observeStep(step))
            std::printf("[truelove-ps3] %s\n", line.c_str());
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
                std::printf("[truelove-ps3] BGM name=%s dur=%.0fs backend=%s\n",
                            audio.musicName().c_str(),
                            audio.musicDurationSec(),
                            audio.backendName().c_str());
            } else if (k == AudioKind::SeStart || k == AudioKind::WavPlay ||
                       (k == AudioKind::WavLoad && step.audio->playNow)) {
                bool loop = false;
                auto pcm = audio.activeEffectPcm(loop);
                {
                    tl::lock_guard<tl::mutex> lock(audioOut.effectMutex);
                    audioOut.effect = std::move(pcm);
                    audioOut.effectPos = 0;
                    audioOut.effectLoop = loop;
                }
                std::printf("[truelove-ps3] EFEITO amostras=%lu loop=%d\n",
                            audioOut.effect.size(), loop ? 1 : 0);
            }
        }
    });

    // ---- loop do jogo ----
    uint32_t frame = 0;
    stepSince = nowMs();
    std::string waitSig;
    auto refreshFocus = [&]() {
        // Itens da espera corrente, em ordem de preferência. A
        // assinatura inclui retângulos: mesma tela com itens
        // diferentes (agenda redesenhada) refaz o foco; mesma espera
        // mantém o foco onde a pessoa deixou (nome, listas).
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
        sysUtilCheckCallback();
        const uint32_t now = nowMs();
        const PadState st = readPad();
        const uint32_t pressed = st.buttons & ~prevButtons;
        prevButtons = st.buttons;
        if ((pressed || st.ax != 0 || st.ay != 0 || st.touch) && route &&
            !autopilotDone) {
            std::printf("[truelove-ps3] piloto cancelado por controle\n");
            route = nullptr;
        }
        refreshFocus();

        auto sendEventAt = [&](UiEventType type, int gx, int gy) {
            // Continuação de página do diálogo consome o clique,
            // igual ao app Linux.
            if (renderer.hasPendingWinctxPage() &&
                ui.state() == UiState::WaitingInput &&
                (type == UiEventType::MouseDownLeft ||
                 type == UiEventType::KeyEnter)) {
                for (const auto& line : renderer.advancePendingWinctxPage(&vm))
                    std::printf("[truelove-ps3] %s\n", line.c_str());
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
            // Botão só age numa espera real (poll ou clique estado 4).
            // Durante transição/animação o clique enfileiraria no
            // UiService e agiria na tela seguinte, fora do foco.
            if (!ui.pollWaiting() && !ui.waitingClickTarget() &&
                vm.clickInteractionMode() != 4 &&
                !renderer.hasPendingWinctxPage()) {
                std::printf("[truelove-ps3] BOTAO_IGNORADO action=%d "
                            "sem_espera sig=%s\n", action, waitSig.c_str());
                return;
            }
            // 1 X, 2 O, 3 triângulo, 4 quadrado — sempre no ponto do
            // foco (controle) ou do cursor (mouse suporte).
            const auto pt = ctl.actionPoint();
            if (action == 1) sendEventAt(UiEventType::MouseDownLeft, pt.first, pt.second);
            if (action == 2) sendEventAt(UiEventType::KeyEscape, pt.first, pt.second);
            if (action == 3) sendEventAt(UiEventType::MouseDownRight, pt.first, pt.second);
            if (action == 4) {
                // Enter usa o hover da posição: aponta o foco antes.
                UiEvent mv;
                mv.type = UiEventType::MouseMove;
                mv.windowX = pt.first * 2;
                mv.windowY = pt.second * 2;
                mv.nowMs = now;
                ui.handleEvent(mv);
                sendEventAt(UiEventType::KeyEnter, pt.first, pt.second);
            }
        };

        // Mouse suporte: mouse USB mostra o cursor; R3 alterna; D-pad
        // volta ao controle. Quem joga de controle nunca vê cursor.
        if (st.touch) {
            ctl.cursorX = st.touchX;
            ctl.cursorY = st.touchY;
            ctl.mouseByTouch = true;
            setMouseMode(true, "mouse_usb");
        }
        if (pressed & BTN_R3)
            setMouseMode(!ctl.mouseMode, "r3");
        if (pressed & (BTN_START | BTN_SELECT)) ctl.helpOpen = !ctl.helpOpen;
        if (ctl.mouseMode && !ctl.mouseByTouch) {
            ctl.cursorX = std::clamp(ctl.cursorX + st.ax * 6.0f, 0.0f, 624.0f);
            ctl.cursorY = std::clamp(ctl.cursorY + st.ay * 6.0f, 0.0f, 384.0f);
        }
        const bool dpadPressed = pressed & (BTN_UP |
            BTN_DOWN | BTN_LEFT |
            BTN_RIGHT);
        if (dpadPressed && ctl.mouseMode) setMouseMode(false, "dpad");
        if (!ctl.mouseMode && !ctl.helpOpen) {
            const auto dir = directionStep(st, now, true);
            if (dir.first != 0 || dir.second != 0)
                ctl.move(dir.first, dir.second);
        } else {
            dirRepeat = DirRepeat{};
        }
        if (ctl.mouseMode) {
            // Posição do cursor de suporte para highlight do engine.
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
            if (pressed & BTN_CROSS) pressButton(1);
            if (pressed & BTN_CIRCLE) pressButton(2);
            if (pressed & BTN_TRIANGLE) pressButton(3);
            if (pressed & BTN_SQUARE) pressButton(4);
        }
        // Piloto de prova SÓ por controle: navega o foco item a item
        // (um movimento de D-pad a cada 160 ms, logado), captura com
        // o destaque visível e aperta o botão. Nunca posiciona
        // cursor nem clica em coordenada livre: o ponto do passo só
        // diz QUAL item focar. Sem item enumerável e com alvo fora
        // da zona de diálogo, navega a grade de foco; diálogo avança
        // com X, como a pessoa faria.
        if (route && !autopilotDone && stepIdx < routeLen) {
            const Step& s = route[stepIdx];
            const bool ready = renderer.pendingOp() < 0 &&
                               (ui.pollWaiting() || ui.waitingClickTarget() ||
                                vm.clickInteractionMode() == 4);
            if (ready && now - stepSince >= uint32_t(s.dwellMs)) {
                bool navigated = true;
                bool advanceOnly = false;
                if (!ctl.items.empty() && s.action != 0 && s.action != 5) {
                    // Alvo dentro de um item (ou a até 30 px do centro)
                    // foca esse item. Alvo fora é passo de avanço
                    // (splash/diálogo): nunca foca o vizinho — foi
                    // assim que o piloto quase saiu pelo QUIT.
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
                            std::printf("[truelove-ps3] AUTOPILOT_FOCUS %s "
                                        "focus=%d target=%d/%lu\n",
                                        s.label, ctl.focusIdx, target,
                                        ctl.items.size());
                            if (ctl.focusIdx == before) {
                                // Geometria sem caminho direcional:
                                // foca direto e declara no log.
                                ctl.focusIdx = target;
                                ctl.lastCx = dst.cx();
                                ctl.lastCy = dst.cy();
                                std::printf("[truelove-ps3] AUTOPILOT_FOCUS "
                                            "%s salto_direto=%d\n",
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
                            std::printf("[truelove-ps3] AUTOPILOT_GRID %s "
                                        "celula=%d,%d alvo=%d,%d\n",
                                        s.label, ctl.gridCol, ctl.gridRow,
                                        wantCol, wantRow);
                        }
                    }
                }
                if (navigated) {
                    if (s.action == 5) {
                        ctl.helpOpen = !ctl.helpOpen;
                        std::printf("[truelove-ps3] AUTOPILOT_HELP open=%d\n",
                                    ctl.helpOpen ? 1 : 0);
                    }
                    const auto pt = ctl.actionPoint();
                    std::printf("[truelove-ps3] AUTOPILOT %lu %s member=%s "
                                "pc=0x%lx state=%s mode=controle focus=%d/%lu "
                                "grid=%d ponto=%d,%d audio_cb=%u\n",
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
                        std::snprintf(name, sizeof(name), "%s/%02lu_%s.png",
                                      captureDir.c_str(), stepIdx, s.label);
                        std::printf("[truelove-ps3] CAPTURE %s ok=%d "
                                    "hash=%llx\n",
                                    name, writePngSurface(shot, name) ? 1 : 0,
                                    (unsigned long long)renderer.frameHash());
                    }
                    if (s.action == 5) {
                        // já alternado antes da captura
                    } else if (s.action != 0 && advanceOnly) {
                        // Avanço sem item: X no ponto de diálogo, como
                        // a pessoa apertando X fora de um menu.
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
                        std::printf("[truelove-ps3] AUTOPILOT_DONE member=%s "
                                    "pc=0x%lx estado SAVE %ld END %ld\n",
                                    vm.currentMemberName().c_str(), vm.pc(),
                                    fileSize(savePath), fileSize(endPath));
                    }
                }
            }
        }

        VmStep r = ui.runUntilWait();
        for (const auto& line : renderer.tick(int64_t(now)))
            std::printf("[truelove-ps3] %s\n", line.c_str());
        for (const auto& line : audio.advance(0.016))
            std::printf("[truelove-ps3] %s\n", line.c_str());
        vm.setPcmBusy(audio.pcmBusy());
        if (ctl.collecting && ui.state() == UiState::WaitingInput) {
            // Regiões avaliadas após o clique: se a tela voltou à
            // mesma espera, elas viram foco; senão ficam guardadas
            // para quando a tela voltar.
            if (!ctl.pendingRegions.empty()) {
                // Descarta retângulo que contém vários outros (fundo
                // da tela), mantém os controles de verdade.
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
                std::printf("[truelove-ps3] FOCUS_REGIONS sig=%s itens=%lu\n",
                            ctl.collectSig.c_str(), kept.size());
                for (const auto& it : kept)
                    std::printf("[truelove-ps3] FOCUS_REGION rect=%d,%d-%d,%d\n",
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
            std::printf("[truelove-ps3] frame %u member=%s pc=0x%lx "
                        "state=%s mode=%s focus=%d/%lu audio_cb=%u bgm=%s\n",
                        frame, vm.currentMemberName().c_str(), vm.pc(),
                        uiStateName(ui.state()),
                        ctl.mouseMode ? "mouse_suporte" : "controle",
                        ctl.focusIdx, ctl.items.size(),
                        audioOut.callbacks.load(),
                        audio.musicName().c_str());
        if (r.kind == VmStepKind::Halted || r.kind == VmStepKind::Error) {
            std::printf("[truelove-ps3] VM parou: %s\n", r.detail.c_str());
            if (route && !autopilotDone)
                std::printf("[truelove-ps3] AUTOPILOT_DONE vm_parou=1\n");
            return r.kind == VmStepKind::Error ? 1 : 0;
        }
        sysUsleep(16000);
    }
}

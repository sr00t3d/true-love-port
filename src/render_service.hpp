// Decoupled 2D rendering (Phase H).
//
// The VM emits RenderRequest per draw opcode; this service resolves the
// MRS resource via ResourceService, composes into RGBA surfaces in the
// 640x400 game space and delivers the final framebuffer for presentation (SDL
// via the Phase G letterbox, or deterministic offscreen PNG).
//
// Semantics proven in the pseudos (docs/relatorio.md §21):
//- 0x33 loads the MRS into one of the two surfaces (flags&1) at x/y or at the
//   file's f1/f2 origin (FUN_0040af40/00413260/00402e80); pixel 0 is
//   the transparent marker (decoder mode 1: 0 -> 0xf7).
//- 0x36 copies the rectangle (op#1,op#2,op#3,op#4) to (op#5,op#6) with
//   an effect per subop (installer 0x410c70 + steppers 0x410d40,
//   docs/pseudos_parciais.md §7-8): b2=transparent index (0 becomes
//   0xf7; sub 1 with b2=0x10 becomes 0xff = always copy), b3=source
//   surface, b4=destination surface. Geometry of all steppers
//   read from the binary (fxPhaseRows/fxPhaseCols/fxPhaseTotal): 1
//   8-row interlace, 0x14/0x15 top/bottom rows, 0x16/0x17
//   edges/center, 0x18/0x19 left/right columns, 0x1a/0x1b
//   edges/center columns, 0x1c progressive, 0x1e/0x1f synchronous edges
//   (all phases in one tick), 0x20 stepper is a plain ret (never
//   copies nor completes). Since section 64 the phases are copied one
//   per display tick (>17 ms gate of OnIdle 0x401a30, delay
//   s3*17 ms between phases), with intermediate pixels visible; the
//   final state is byte-identical to the previous immediate union
//   (mirror overshoot included). A host that does not tick
//   (inspector/sweep/scripted) finishes the effect on the next
//   step/request, as it already did with the palette fade.
//- 0x3a draws a rectangle (x,y,w,h) with color/mode/flags (FUN_0040b9f0).
//- WINCTX text follows the FUN_00407bc0 mini-ISA in what the pseudo proves;
//   font/metrics are a documented approximation in font_data.hpp.
//
// Surface model: the display's five indexed surfaces (0=presented
// screen, 1=sprite staging, 2..4=composition); 0x36 copies
// b3->b4 (blit/effect subops) respecting the transparent index
// b2 (6 window, 14/16 character in the real flows).
// The palette used is the MRS's own — the original is indexed with a global
// palette (AnimatePalette 1..254), and that difference is a partial recorded
// in the ROADMAP. Color by index (0x3a rectangle, 0x36 sub9 fill) resolves
// in the palette of the last MRS loaded as a sprite: it is the palette the
// loader installed in the global one. With no sprite loaded, index 0 is black and
// the rest fall back to a deterministic ramp (model).
#pragma once
#include <algorithm>  // std::fill (libc++/Windows requires it)
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "resource_service.hpp"
#include "script_vm.hpp"


inline constexpr int kGameW = 640;
inline constexpr int kGameH = 400;

struct Rgba {
    uint8_t r{}, g{}, b{}, a{};
};

// RGBA surface in game space, with clipping on every write.
struct Surface {
    int w{kGameW}, h{kGameH};
    std::vector<Rgba> px;
    Surface() : px(size_t(w) * h) {}
    Surface(int width, int height) : w(width), h(height), px(size_t(w) * h) {}
    void clear(Rgba c = {}) { std::fill(px.begin(), px.end(), c); }
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h; }
    Rgba at(int x, int y) const { return inside(x, y) ? px[size_t(y) * w + x] : Rgba{}; }
    void put(int x, int y, Rgba c) {
        if (inside(x, y)) px[size_t(y) * w + x] = c;
    }
    // Blit with transparency: source pixels with a==0 do not write.
    void blit(const Surface& src, int sx, int sy, int sw, int sh, int dx, int dy);
    // Erasing write: a transparent source pixel clears the destination
    // (the MRS decoder writes the 0xf7 marker across the whole bitmap).
    void blitErase(const Surface& src, int sx, int sy, int sw, int sh, int dx, int dy);
    void fillRect(int x, int y, int rw, int rh, Rgba c);
    void frameRect(int x, int y, int rw, int rh, Rgba c);
};

// Geometry of the 0x36 steppers (docs/pseudos_parciais.md §8).
// p=(s1+1)%640, q=s2%640, delay=s3*17 ms per tick in installer
// 0x410c70. Indices are relative to the rectangle and may exceed
// h/w (faithful mirror overshoot with srcY/srcX>0) or repeat
// (inclusive q+1 intervals). Row subops: 1, 0x14-0x17,
// 0x1c, 0x1e. Column subops: 0x18, 0x19, 0x1a, 0x1b, 0x1f.
// 0x20 always returns empty (stepper 0x407170 is a plain ret).
// p==0 or q==0 in the interlaced steppers is division by zero in the
// original; here it returns empty (model, no crash).
std::vector<int> fxPhaseRows(int sub, int h, int p, int q, int phase,
                             int srcY = 0);
std::vector<int> fxPhaseCols(int sub, int w, int p, int q, int phase,
                             int srcX = 0);
// Total number of phases of the subop; -1 = never completes (0x20).
int fxPhaseTotal(int sub, int w, int h, int p, int q, int srcX, int srcY);
// Number of p/q interlace phases: ceil(p/q) (q>=1).
int fxPhaseCount(int p, int q);

struct RenderStats {
    int ticks{};         // display ticks executed (>17 ms gate)
    int tickConcludes{}; // async op=-1 resets by the tick
    int requests{};
    int spriteLoads{};
    int spriteFailures{};
    int groupCopies{};
    int rectangles{};
    int textsDrawn{};
    int ptbrFullTexts{};  // complete pt-br lines (section 66)
    int fxPasses{};
    int clears{};
    std::string lastError;
};

class RenderService {
  public:
    // mrs: sprite file (MRS container). Without it, sprite requests
    // fail in a typed, logged way, never with a crash.
    explicit RenderService(std::shared_ptr<ResourceService> mrs = nullptr)
        : mrs_(std::move(mrs)) { initPalette(); }

    // Observes one VM step: executes the RenderRequest, if any, and
    // draws the WINCTX text when 0x70/0x71/0x76 registers a window.
    // Returns deterministic log lines (RENDER prefix).
    std::vector<std::string> observeStep(const VmStep& step, const ScriptVM& vm);

    // Executes an isolated request (fixtures/tests and SDL host).
    std::vector<std::string> apply(const RenderRequest& req, const ScriptVM* vm = nullptr);

    // Host display/effect tick (phase 2): deterministic
    // model of OnIdle 0x401a30 + 0x406ba0 + 0x40f4a0.
    // tick(nowMs) only runs if nowMs > last+17 (proven gate);
    // advanceVirtual(ms) advances the virtual clock 1 ms at a time
    // (no wall clock: the inspector/sweep comparable trace
    // never calls tick). Order per tick, as in the binary: animated
    // cursor 0x407570, FX records 0x402850, counter +0x202c--,
    // switch of the pending opcode (fade 0x24/0x32/0x35/0x3c, stepper
    // 0x36, dissolve 0x3a mode 3, shake 0x3b, wait 0x83/0x8a).
    // 0x36 stepper: each tick copies the current phase (geometry
    // fxPhaseRows/fxPhaseCols) from the source photographed at install time
    // to the destination; on completion, a completeness pass reproduces
    // the exact final state from before section 64. The tick logs the
    // async reset (op=-1) that unfreezes the VM in the original. The
    // SDL host freezes the VM while pendingOp() >= 0 (gate in
    // UiService), like dispatcher 0x409430: a pending opcode does not
    // execute the next one until the tick completes. Without this, the CG ROOM
    // AUTO ran through all images in a single frame.
    std::vector<std::string> tick(int64_t nowMs);
    std::vector<std::string> advanceVirtual(int64_t ms);
    int64_t virtualNowMs() const { return virtualNowMs_; }
    int pendingOp() const { return pending_.op; } //-1 = none
    // Finishes a pending 0x36 stepper right away (remaining phases +
    // completeness), with no log or tick: deterministic path of
    // scripted/headless hosts before capture/hash and on the next
    // step (the original VM would be frozen until completion, so
    // any next step is already after the effect). Subop 0x20
    // copies nothing; it only clears the scripted pending.
    void finishPendingFx();
    bool fxAnimPending() const { return pending_.fxActive; }
    // Rectangle/subop of the pending stepper (phase capture).
    struct FxAnimInfo { int sub{}, sx{}, sy{}, sw{}, sh{}, dx{}, dy{},
                        total{}, phase{}; };
    FxAnimInfo fxAnimInfo() const {
        return {pending_.fxSub, pending_.fxSx, pending_.fxSy,
                pending_.fxSw, pending_.fxSh, pending_.fxDx,
                pending_.fxDy, pending_.total, pending_.phase};
    }
    int counter202c() const { return counter202c_; }
    // 0x3b shake: current window offset (0,0 outside it).
    std::pair<int, int> shakeOffset() const {
        return {pending_.offX, pending_.offY};
    }
    // Animated cursor 0xa9/0x407570 (base/frame/count/period).
    void setCursorAnim(int base, int count, int periodMs);
    int cursorFrame() const { return cursorFrame_; }
    int cursorSlot() const { return cursorBase_ + cursorFrame_; }
    // Current step of FX record i (tick 0x402850), -1 if absent.
    // Installs an already-resolved FX table (0x38 and fixtures): seeds the
    // runtime state rec[2]/rec[3] of each record.
    void installFxTable(std::string name,
                        std::shared_ptr<const MrsImage> img);
    int fxRecordStep(size_t i) const {
        return i < fxRuntime_.size() ? fxRuntime_[i].step : -1;
    }
    bool fxRecordEnabled(size_t i) const {
        return i < fxRuntime_.size() && fxRuntime_[i].enabled;
    }
    // FUN_00402c10: enable=1 turns the record on (step=limit-1,
    // delay=0); enable=0 turns it off and, if it was on and without
    // intersect, redraws the LUT[0] slice. The 0x39 render pass
    // (FUN_00402d00) calls disable on all records — it is not
    // just drawing: without turning off, tick 0x402850 kept
    // painting the FX slice over the CG ROOM list when returning from the
    // slideshow (duplicated/shifted portrait).
    // Returns true if it redrew the base slice.
    bool setFxRecordEnabled(size_t i, bool enable);

    // Display normalization of the PT-BR translation (apostrophe-accent,
    // audited glued words): only with pt-br language, so as never to
    // touch a legitimate English/German apostrophe.
    void setPortuguese(bool v) { portuguese_ = v; }
    bool portuguese() const { return portuguese_; }
    const Surface& frame() const { return screen_; }
    // Presented frame: in pt-br, labels drawn on the sprites
    // (status, date, schedule, menus, title, name, CG/music) get a
    // Portuguese overlay drawn by the port, without editing
    // any asset. Detection is by pixel probes of the panel on
    // screen + WINDOW atlas cutouts tracked in the 0x36 copies
    // (which panel, month/weekday/period). English/German:
    // byte-identical copy of the screen. The internal screen is never
    // touched, so the overlay does not leak into script copies.
    Surface presentedFrame() const;
    // Chart labels overlaid in the last presentedFrame
    // (tests/diagnostics); 0 outside pt-br.
    int graphicsOverlayLabels() const { return overlayLabels_; }
    const Surface& staging() const { return staging_; }
    const RenderStats& stats() const { return stats_; }
    bool bgVisible() const { return bgVisible_; }
    bool paletteBlack() const { return paletteBlack_; }
    const std::string& fxName() const { return fxName_; }
    // Decoded-surface cache, coherent with ResourceService:
    // invalidate(name) drops the surface and the cached resource.
    void invalidate(const std::string& name);
    void invalidateAll();
    size_t cachedSurfaces() const { return cache_.size(); }

    // FNV-1a 64 hash of the framebuffer (frame determinism).
    uint64_t frameHash() const;
    // Deterministic 640x400 RGB PNG (zlib stored, no dependencies).
    bool writePng(const std::string& path) const;
    // The port's own screen (language selector, section 47): not a
    // script screen; draws on the screen with the embedded font.
    void drawLanguageSelector(const std::vector<std::string>& labels,
                              int selected);
    std::vector<uint8_t> pngBytes() const;

    // Text: executes the WINCTX stream (mini-ISA) from the cursor.
    // phone=true uses the (+1,+2) indent and the pseudo's rightLimit wrap.
    std::vector<std::string> drawWinctx(const std::vector<uint8_t>& body,
                                        int cursorX, int cursorY, bool phone,
                                        const ScriptVM* vm);
    // Pending dialog page: when a word does not fit in the
    // phone box, the pseudo waits for a click and resumes the word on the
    // next page (FUN_00407bc0 + FUN_00408a00). With the larger
    // font (SemiBold 19), bodies drawn
    // for the original narrow metric overflow the page; without
    // resumption the tail of the text vanished. The host calls
    // advancePendingWinctxPage on the advance click, before
    // delivering the click to the VM.
    bool hasPendingWinctxPage() const { return !pendingWinctxBody_.empty(); }
    std::vector<std::string> advancePendingWinctxPage(const ScriptVM* vm);
    // Pending page belongs to the current phone body: a new sprite
    // or screen clear replaces it. Without this, the tail of the CG ROOM
    // mode text ("displays CG every 3 second.)") leaked into
    // the next click already inside the MANUAL slideshow.
    void clearPendingWinctxPage() { pendingWinctxBody_.clear(); }

  private:
    std::shared_ptr<const MrsImage> loadMrs(const std::string& name, std::string& err);
    const Surface* spriteSurface(const std::string& name, std::string& err);
    void drawTextRun(const std::string& text, int& cx, int cy, Rgba color,
                     int paletteIndex = 255);
    bool drawFxSlice(const MrsFxRecord& rec, int step);
    int textWidth(const std::string& text) const;
    // Index color from the current global palette (last MRS sprite).
    Rgba indexColor(int index) const;
    // Original's indexed global palette (section 60): banks per
    // sprite layer (display+0xc1c/+0x101c), saved bank
    // (+0x1828), fade source (+0x2034) and destination (+0x1c30).
    // The internal screen holds RGBA from the sprite palette and each
    // pixel's index; the presented frame resolves indices 1..247
    // in the active/interpolated palette, like AnimatePalette. Entries
    // 0 and 248..255 are not animated by fades/mode 1.
    using PaletteTable = std::array<std::array<uint8_t, 4>, 256>;
    void initPalette();
    void applyPaletteBank0();
    void startPaletteFade(const PaletteTable& dest, int durMs);
    void finishPaletteFade();
    PaletteTable currentPalette() const;

    // Indexed display surfaces (display+0xbd8+4*i): 0 is the
    // presented frame, 1 the sprite staging (0x33 flags&1) and
    // 2..4 are composition buffers that 0x36 copies between
    // (b3=source, b4=destination). The MUSIC ROOM composes CDPLAY1+digits
    // on surface 2 and the sub 0x16 effect copies 2->0; ignoring b3 and
    // always copying from staging put the CDPLAY2 atlas on screen
    // (reported bug).
    Surface& surfaceByIndex(int i);
    std::vector<uint8_t>& idxByIndex(int i);

    std::vector<uint8_t> pendingWinctxBody_;
    // Mini-ISA 0x04 loads the speaker id in the phone body
    // (0=protagonist; 1=Mikae, 10=Kazuhiko, 12=Toshio in scene
    // 701, checked against the lines). Distinct color only for id 0 and
    // in continuations without 0x04 of the same line; narration/prompt and
    // NPCs stay white. WINCTX text clipping: phone stays in the
    // dialog box, choice does not leak out of the bottom frame.
    int speakerId_{-1};
    bool protagonistText_{false};
    bool keepSpeakerOnce_{false};
    bool compactText_{false};
    bool portuguese_{false};
    // State of the pt-br chart overlay: last WINDOW atlas
    // panel copied to the screen (src x,y of the 0x36 sub=2
    // cutout), date-box variants (src x of the month/weekday/period
    // cutouts) and last loaded sprite
    // (schedule/name/CG/music). Only valid with a pixel probe matching
    // on the current screen; stale state does not paint over another screen.
    int panelSrcX_{-1}, panelSrcY_{-1};
    int dateMonthSrcX_{-1}, dateMonthSrcY_{-1};
    int dateWeekdaySrcX_{-1}, dateWeekdaySrcY_{-1};
    int datePeriodSrcX_{-1}, datePeriodSrcY_{-1};
    std::string lastSprite_;
    // Last 640x400 sprite loaded (scene background/CG), for
    // perspective signs; only valid with a pixel probe.
    std::string sceneSprite_;
    mutable int overlayLabels_{};
    int textClipX0_{0}, textClipY0_{0}, textClipX1_{kGameW}, textClipY1_{kGameH};
    std::shared_ptr<ResourceService> mrs_;
    Surface staging_;  // surface 1: last loaded sprite
    Surface screen_;   // surface 0: presented frame
    Surface backbuffer_;  // surface 2: composition (MUSIC ROOM)
    Surface surf3_;    // surface 3
    Surface surf4_;    // surface 4
    // Palette indices per surface: 0x36's b2 is the copy's
    // transparent index (0 background, 6 window, 14 character in the
    // real flows — DG010M/JG010 have the character background at
    // index 14). Copying between surfaces also copies the index.
    std::vector<uint8_t> stagingIdx_ = std::vector<uint8_t>(size_t(kGameW) * kGameH, 0);
    std::vector<uint8_t> screenIdx_ = std::vector<uint8_t>(size_t(kGameW) * kGameH, 0);
    std::vector<uint8_t> idx2_ = std::vector<uint8_t>(size_t(kGameW) * kGameH, 0);
    std::vector<uint8_t> idx3_ = std::vector<uint8_t>(size_t(kGameW) * kGameH, 0);
    std::vector<uint8_t> idx4_ = std::vector<uint8_t>(size_t(kGameW) * kGameH, 0);
    std::map<std::string, Surface> cache_;
    std::map<std::string, std::shared_ptr<const MrsImage>> images_;
    // Current global palette: that of the last MRS loaded as a sprite
    // (0x33). Index rectangle/fill resolves here — erasing a name
    // letter is rect color=5, which in the NAME3 palette is the panel's
    // peach background (255,204,187); without a palette, the fake ramp painted
    // yellowish-green (reported bug).
    std::array<std::array<uint8_t, 4>, 256> palette_{};
    bool paletteValid_{false};
    std::array<PaletteTable, 2> paletteBanks_{};
    std::array<bool, 2> paletteBankValid_{};
    PaletteTable paletteSaved_{};
    PaletteTable paletteActive_{};
    PaletteTable paletteOrigin_{};
    PaletteTable paletteDest_{};
    bool paletteFadeActive_{false};
    std::string fxName_;
    std::shared_ptr<const MrsImage> fxImage_;
    // Runtime state of the FX records (rec[2]/rec[3] of tick
    // 0x402850), parallel to fxImage_->fx; seeded on load.
    struct FxRuntime { int step{}; int delay{}; bool enabled{}; };
    std::vector<FxRuntime> fxRuntime_;
    uint32_t fxRandState_{1}; // MSVC CRT, default seed (model)
    // Virtual tick + pending async effect (original's curOp).
    int64_t virtualNowMs_{};
    int64_t lastTickMs_{};    // virtual clock anchored at 0
    int counter202c_{};       // display+0x202c
    struct Pending {
        int op{-1};           // frozen opcode, -1 = none
        int64_t startMs{};    // fade: start (display+0x1c28)
        int durMs{};          // fade: duration (display+0x2030)
        int phase{};          // stepper/dissolve: current phase
        int total{};          // stepper: phases; dissolve: 64 cells
        int delayTicks{};     // stepper: wait ticks between phases
        int wait{};           // current wait between phases
        int count{}, dx{}, dy{};      // 0x3b shake (+0x24dc/d4/d8)
        int counter{}, state{};       // shake (+0x24e0/+0x243c)
        int offX{}, offY{};           // shake: window offset
        // Animated 0x36 stepper (section 64): installer 0x410c70
        // parameters and a snapshot of the source surface (the frozen VM
        // does not change it between phases; source==destination does not smear) and of the
        // destination (restore touched rows before the 0x16/0x17
        // completeness, whose historical final state is the straight copy).
        bool fxActive{};
        int fxSub{}, fxB2{}, fxB3{}, fxB4{};
        int fxSx{}, fxSy{}, fxSw{}, fxSh{}, fxDx{}, fxDy{};
        int fxP{}, fxQ{}, fxTransp{};
        Surface fxSrcSnap, fxDstSnap;
        std::vector<uint8_t> fxSrcIdxSnap, fxDstIdxSnap;
    } pending_;
    void copyFxPhase(int phase);
    void completeFxAnim();
    int cursorBase_{}, cursorFrame_{}, cursorCount_{};
    int cursorPeriodMs_{-1};          // mouse+0x90 (-1 = static)
    int64_t cursorDeadlineMs_{};      // mouse+0x94
    void installPending(int op);
    bool bgVisible_{true};
    bool overlayEnabled_{false};
    bool paletteBlack_{false};
    int fadeMode_{-1};
    int fadeValue_{};
    std::array<int, 4> captureText_{};
    std::array<int, 4> captureOverlay_{};
    std::array<int, 4> windowRect_{};
    // Window skin (FUN_00402310/00401ca0): 96x40 image+mask
    // stored per layer; 9-slice drawing on flush/redraw when there is a
    // window rectangle. With no known rectangle it does not draw.
    std::shared_ptr<const MrsImage> skinText_;
    std::shared_ptr<const MrsImage> skinOverlay_;
    bool skinDrawn_{false};
    void drawSkin9Slice();
    RenderStats stats_;
};


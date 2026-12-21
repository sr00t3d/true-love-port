#pragma once
#include "dat_reader.hpp"
#include "save_reader.hpp"
#include "save_service.hpp"
#include <cstddef>
#include <cstdint>
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// TurnEnd: the handler set the current opcode to -1 (idle) and the dispatcher
// FUN_00409430 returns; the host calls again on the next turn/frame and
// execution resumes at the already-advanced PC (SAVE/LOAD C!=0, LOOP_JUMP,
// LOAD_PAGE). It is not end-of-script — that is Halted (flag [0x1048]/0xff).
enum class VmStepKind { Executed, TurnEnd, Halted, UiWait, ContextChange, PageLoadRequest, SaveLoadRequest, SaveWriteRequest, Error };
// Scripted input queue entry (deterministic mode).
// hover only moves the mouse (item selection in the 0xad poll); click/rclick are
// the left/right buttons; key is Enter/Space/Escape. Each entry is
// consumed by exactly one poll/wait that it resolves, and consumption is
// recorded in the step's uiTrace.
enum class InputKind { Hover, ClickLeft, ClickRight, KeyEnter, KeySpace, KeyEscape };
struct ScriptedInput {
    InputKind kind{InputKind::Hover};
    uint16_t x{};
    uint16_t y{};
    std::string label;  // optional queue-file label (e.g.: "presente")
};
// Clickable item in the current 0xad poll (additive exposure for control
// hosts): rectangle in game coordinates, jump anchor
// and the event that enables the item. enabled is the same event test as
// the hit-test (FUN_00404920/70) at poll time. Read-only:
// it changes neither semantics, trace, nor input consumption.
struct PollItemInfo {
    int x1{}, y1{}, x2{}, y2{};
    int anchor{};
    int index{};
    int type{};
    bool enabled{};
};
// Render request emitted by a drawing opcode (Phase H).
// The VM never draws: it decodes the operands faithfully to the handler and the
// runtime (RenderService) resolves the resource and composes the pixels. Fields
// unused by a kind stay zeroed. ops/extra are the 0x36 operands already
// dereferenced (FUN_0040eef0) and aligned as in the prologue
// (op#1/op#5 & ~7); b2/b3/b4 are the frame's scalar bytes.
enum class RenderKind {
    ClearScreens, ShowBg, PaletteFadeBlack, SpriteLoad, RefreshDisplay,
    DisplayGroup, FxTableLoad, FxRenderPass, Rectangle, AnimStart,
    FadeCtrl, ShowPageMember, GroupPageName, ChoiceItemNames,
    BgFrameCtrl, CaptureTextBg, CaptureOverlayBg, OverlayMember,
    OverlayEnable, OverlaySubConfig, WindowFlush, WindowRedraw,
    WindowResize
};
struct RenderRequest {
    RenderKind kind{RenderKind::RefreshDisplay};
    std::string name;          // MRS/skin member, when there is one
    int mode{};                // handler subop/mode
    int flags{};
    int color{};
    int x{}, y{}, w{}, h{};    // resolved rectangle/position
    std::array<int, 6> ops{};  // 0x36: op#1..op#6 dereferenced
    std::array<int, 3> extra{};// 0x36 22 B frames: s1/s2/s3
    int b2{}, b3{}, b4{};      // 0x36: scalar bytes (b3 is dead)
    std::vector<uint8_t> body; // raw body, for audit/fixtures
};
// Audio request emitted by a sound opcode (Phase I, pseudos
// 0x40c810..0x40cdf0). The VM never plays sound: it decodes operands and
// FLAG gates (store obj+0x14: 7=MIDI on, 10=MIDI suppressed,
// 14=PCM on, 4="SE" prefix bypass) and the AudioService executes.
// loopByte is the byte written to DAT+0xc8 before waveOutWrite
// (0x64 byte5, 0x65 byte4, 0x67 constant 1); that field's reader
// (waveOut callback) is not in the pseudos — "loop" is a model reading.
enum class AudioKind {
    MidiSetVolume, MidiLoad, MidiPlay, MidiStop,
    WavLoad, WavPlay, SeSetup, SeStart
};
struct AudioRequest {
    AudioKind kind{AudioKind::MidiStop};
    std::string name;       // MIDI/WAV/SE member, when there is one
    int slot{-1};           // WAV slot (0x64 byte6 / 0x65 byte5)
    int volume{};           // 0x60: the handler's constant 500
    int loopByte{};         // DAT+0xc8 (model: PCM loop)
    bool playNow{};         // 0x61 byte0==0 / 0x64 byte0==0
    bool enabled{true};     // the handler's FLAG gate passed
    std::vector<uint8_t> body; // raw operands after the name
};
struct VmStep {
    VmStepKind kind{VmStepKind::Executed};
    size_t pc{};
    size_t nextPc{};
    uint16_t bodyLength{};
    uint8_t opcode{};
    size_t stackDepth{};
    uint8_t saveSlot{};
    uint8_t pageIndex{};
    uint16_t choiceX{};
    uint16_t choiceY{};
    bool saveEndsTurn{};
    // The handler set op=-1 ([0x1044]) in this step (TurnEnd audit,
    // report §28). Independent of kind: a resolved ContextChange/UiWait
    // can end the turn without becoming kind TurnEnd.
    bool turnEnd{};
    bool saveShowsDialog{};
    // Member name consumed by the runtime's bounded name reader on context ops.
    std::string contextMember;
    std::string detail;
    // UI/mouse instrumentation: structured key=value line,
    // with no timestamp, for byte-identical deterministic replay. Empty on
    // steps that are not UI/mouse. member is the member at the start of the step.
    std::string member;
    std::string uiTrace;
    std::optional<RenderRequest> render;  // drawing opcode (Phase H)
    std::optional<AudioRequest> audio;    // sound opcode (Phase I)
    int inputConsumed{-1};  // index in the scripted queue, -1 = none
    bool uiMatch{};
};

// Partial script VM. It executes control flow plus a small set of state
// handlers whose effects are documented in the RE notes.
class ScriptVM {
public:
    ScriptVM(const DatScript& script, size_t entryEvent);
    // Member entry point (buffer + bytecodeBase, as the loader
    // FUN_00409c00 leaves [0x1054]): executes the prologue before anchor 0.
    explicit ScriptVM(const DatScript& script);
    VmStep step(bool skipUi = false);
private:
    VmStep stepImpl(bool skipUi);
public:
    // Pause snapshot (Phase K): complete VM state at a wait
    // point, so the host can pause/resume without losing context. It does not include
    // hooks (loaders/writers) or the host's input queue.
    struct Snapshot {
        DatScript script; std::string currentMember, mainMember, altMember;
        bool altActive{}; size_t pc{};
        std::vector<size_t> returns, parentReturns;
        std::vector<std::pair<std::string,size_t>> contextFrames;
        size_t savedReturnPc{}; bool hasSavedReturn{};
        std::array<uint8_t,256> sysvar1{}, sysvar2{}, stats{}, saveBuffer{};
        std::array<uint16_t,256> vars{}; std::array<uint8_t,16> flags{};
        SaveGameSlot savedContext{}; size_t loopPcA{}, loopPcB{};
        std::array<uint8_t,64*64> chains{};
        uint32_t randState{1};
        uint16_t clipMinX{}, clipMinY{}, boundsOriginX{}, boundsOriginY{};
        bool winctxActive{}, winctxPhoneMode{};
        int winctxCursorX{}, winctxCursorY{};
        std::string winctxText; std::vector<uint8_t> winctxBody;
        uint8_t displayMode88{}, windowPhase{}, activeWindow{};
        std::string pendingSeName;
        // Phase 1: the 7 previously unmodeled opcodes.
        std::array<uint8_t,3> textTriplet{};
        std::array<bool,256> windowEnable{}, windowDrawn{};
        std::array<std::array<int,3>,256> choiceLayout{};
        std::array<uint16_t,4> regionBounds2{};
        std::string cursorLoadName;
        int cursorLoadBase{}, cursorLoadCount{};
        int cursorBase{}, cursorFrame{}, cursorCount{};
        int cursorPeriodMs{-1};
    };
    Snapshot snapshot() const;
    void restoreSnapshot(const Snapshot& snap);
    // Stack safety cap (Phase K): the corpus never goes beyond
    // a few dozen; a hostile/corrupted script becomes an explicit error instead of
    // growing without limit. It is not engine semantics (fixed stack there).
    static constexpr size_t kMaxStackDepth = 4096;
    // Complete load of an already-read slot, like 0x24 with C==0: restores the
    // stores (without FLAG) and loads the selected member at its entry point, with
    // a nameA/pcC return context. Used by the inspector (--load-slot)
    // to re-derive chains from a SAVE with no calling script.
    VmStep loadSavedSlot(const SaveGameSlot& state, uint8_t slot);
    // Runtime/UI callback counterpart of the original parent-context push.
    // The parent stack is deliberately separate from CALL_EVENT returns.
    void pushParentContextReturn(size_t returnPc);
    // Deliver a resolved click to the two-target interaction installed by 0xa6.
    VmStep selectClickTarget(bool secondary = false);
    // Restores persistent stores from a SAVE slot, as FUN_0040a980 does.
    // Quirk verified in the pseudo: after reading VAR the handler seeks +0x10 and
    // skips the FLAG block — FLAG is written by 0x23 but NEVER restored
    // by 0x24; within a session it only changes via 0x4d. The tail (pcA/pcB/pcC,
    // names, selector) is also restored: pcA/pcB go back to the
    // loop addresses [0x105c]/[0x1060] and pcC/names stay in
    // savedContext_ for member/PC resumption (see applyLoadedSlot).
    void restoreSaveState(const SaveGameSlot& state);
    const SaveGameSlot& savedContext() const { return savedContext_; }
    // Snapshot of the current state to write a slot (0x23): stores + tail.
    // pcA/pcB are NOT the current PC: they are the loop addresses saved by
    // 0x14 (FUN_0040a160) at [0x105c]/[0x1060] — 0 when no 0x14
    // ran in the context. pcC is the 0x52 return PC ([0x1068]).
    SaveGameSlot snapshotSaveState() const;
    // Current loop addresses ([0x105c]/[0x1060], 0 = none).
    size_t loopPcA() const { return loopPcA_; }
    size_t loopPcB() const { return loopPcB_; }
    // SAVE service hooks (Phase E). The VM never opens files: the
    // runtime/CLI binds a SaveService here. Without hooks, 0x23/0x24
    // keep emitting SaveWriteRequest/SaveLoadRequest, as before.
    using SaveSlotLoader = std::function<std::optional<SaveGameSlot>(uint8_t slot)>;
    using SaveSlotWriter = std::function<bool(uint8_t slot, const SaveGameSlot& snap)>;
    void setSaveSlotLoader(SaveSlotLoader loader) { saveLoader_ = std::move(loader); }
    void setSaveSlotWriter(SaveSlotWriter writer) { saveWriter_ = std::move(writer); }
    // END/savebuf hooks (FUN_00409e00 refresh / FUN_00409f70 write).
    // Semantics pinned down in the pseudos + a scan of E8 callers in the
    // binary: refresh only in the VM ctor, in 0x53 with
    // mode!=1,2 and in 0x54 mode 0; write only at the end of 0x53 (all
    // modes, except a failed refresh on the mode!=1,2 path). SAVE_GAME
    // (0x23) never writes the END and LOAD_GAME (0x24) never refreshes.
    // Binding the loader does the initial refresh (the ctor calls FUN_00409e00
    // right after allocating the savebuf and ignores the return value; the port's buffer
    // starts zeroed, the original's is uninitialized malloc).
    // Without hooks, the savebuf lives only in memory: refresh is a no-op and
    // persistence does not happen (tracer/sweep partial mode).
    using EndLoader = std::function<bool(std::array<uint8_t, 256>& buf)>;
    using EndWriter = std::function<bool(const std::array<uint8_t, 256>& buf)>;
    bool setEndLoader(EndLoader loader) {
        endLoader_ = std::move(loader);
        return endLoader_ && endLoader_(saveBuffer_);
    }
    void setEndWriter(EndWriter writer) { endWriter_ = std::move(writer); }
    bool hasEndHooks() const { return bool(endLoader_) || bool(endWriter_); }
    // Injectable member loader (FUN_00409c00 counterpart): resolves a script
    // member name (without ".DAT") to its decoded DatScript. The VM never
    // opens files itself; the runtime/CLI binds this to the archive being
    // played. nullopt = member not found, which the original loader reports
    // as end-of-script. Without a loader, context opcodes keep returning a
    // ContextChange request, as before.
    using MemberLoader = std::function<std::optional<DatScript>(const std::string& name)>;
    void setMemberLoader(MemberLoader loader) { memberLoader_ = std::move(loader); }
    // Name of the member this VM started from (without ".DAT"). The runtime
    // sets it so RESTORE (0x92) can fall back to the original's single-slot
    // return context ([0x1074]/[0x1068]). Empty when unknown (raw .DAT file).
    void setCurrentMemberName(const std::string& name) { currentMemberName_ = name; mainMemberName_ = name; }
    const std::string& currentMemberName() const { return currentMemberName_; }
    bool altActive() const { return altActive_; }
    size_t contextDepth() const { return contextFrames_.size(); }
    size_t pc() const { return pc_; }
    size_t stackDepth() const { return returns_.size(); }
    const std::array<uint8_t, 256>& sysvar1() const { return sysvar1_; }
    const std::array<uint8_t, 256>& sysvar2() const { return sysvar2_; }
    const std::array<uint8_t, 256>& stats() const { return stats_; }
    const std::array<uint16_t, 256>& vars() const { return vars_; }
    const std::array<uint8_t, 16>& flags() const { return flags_; }
    // Host sound enable (Phase I): FLAG[7]=MIDI, FLAG[14]=PCM.
    // No corpus script sets those flags (only FLAG[10]=0 in
    // TITLE); in the original they are set by the application's sound
    // configuration/prompt before the VM. The port's host does the same here.
    void setAudioEnable(bool midi, bool pcm) {
        flags_[7]=midi?1:0; flags_[14]=pcm?1:0;
    }
    // PCM backend feedback for the pseudo-faithful gates: 0x66
    // waits (PC-=2, TurnEnd, retry) if waveOut is busy
    // (FUN_004149d0); 0x64/0x65/0x67 only avoid TurnEnd when
    // waveOutWrite queues (return != 0). Default: free and ok
    // (a silent/offline backend never blocks the VM).
    void setPcmBusy(bool busy) { pcmBusy_=busy; }
    bool pcmBusy() const { return pcmBusy_; }
    void setAudioPlayOk(bool ok) { audioPlayOk_=ok; }
    const std::string& pendingSeName() const { return pendingSeName_; }
    const std::array<uint8_t, 256>& saveBuffer() const { return saveBuffer_; }
    uint16_t clipMinX() const { return clipMinX_; }
    uint16_t clipMinY() const { return clipMinY_; }
    // Simulated mouse position for the 0xae hit-test (FUN_0040e8b0):
    // writes [0x1018]/[0x101c] (clip-min), the point tested against the region.
    void setMousePos(uint16_t x, uint16_t y) { clipMinX_=x; clipMinY_=y; mousePosSet_=true; }
    bool mousePosSet() const { return mousePosSet_; }
    // Simulated click queue: each 0xae match "consumes" the current
    // click and moves the mouse to the next one in the queue (modeling the player
    // clicking successive regions). With no match, the mouse stays put
    // (the script loop tests again, as the real game does every tick).
    void setMouseClicks(const std::vector<std::pair<uint16_t,uint16_t>>& clicks) {
        if(clicks.empty()) return;
        mouseClicks_=clicks; mouseClickIdx_=0;
        clipMinX_=clicks[0].first; clipMinY_=clicks[0].second; mousePosSet_=true;
    }
    // Scripted input queue: enables deterministic UI/mouse mode.
    // In this mode --skip-ui is not used: text windows (0x70/0x71, which in the
    // original handler return 1 and only record the window) advance with a structured
    // log, and each input poll (0xad) / region test (0xae without a
    // mouse) consumes exactly one queue entry. A queue exhausted at a poll
    // becomes UiWait with an exact diagnostic, never a blind advance.
    void setInputQueue(const std::vector<ScriptedInput>& inputs) {
        inputQueue_=inputs; inputIdx_=0; inputQueueMode_=true;
    }
    bool inputQueueMode() const { return inputQueueMode_; }
    // Interactive mode (Phase G): the UI layer delivers real events
    // one by one, through the same points the scripted queue feeds.
    // pushInput enables queue mode without erasing what was already consumed;
    // the consumption index stays monotonic so traces can be compared.
    void enableInputQueueMode() { inputQueueMode_=true; }
    void pushInput(const ScriptedInput& in) {
        inputQueueMode_=true;
        inputQueue_.push_back(in);
    }
    size_t parentDepth() const { return parentContextReturns_.size(); }
    const std::string& datafileRecord(size_t slot) const { return datafile_[slot & 0xff]; }
    int extraSurfaces() const { return extraSurfaces_; }
    const std::string& wavArchiveName() const { return wavArchiveName_; }
    uint16_t boundsOriginX() const { return boundsOriginX_; }
    uint16_t boundsOriginY() const { return boundsOriginY_; }
    // Modeled active WINCTX state (FUN_0040cf10/0040cf70): 0x70 sets
    // phoneMode=1, 0x71 phoneMode=0 and cursor (x, y-2); both activate the
    // window, zero the phase and transplant the continuation. The text is the
    // sanitized readable body, for the UI layer to display/collect.
    bool winctxActive() const { return winctxActive_; }
    bool winctxPhoneMode() const { return winctxPhoneMode_; }
    int winctxCursorX() const { return winctxCursorX_; }
    int winctxCursorY() const { return winctxCursorY_; }
    const std::string& winctxText() const { return winctxText_; }
    // Raw WINCTX stream body (mini-ISA FUN_00407bc0): for 0x70/0x76
    // it is the whole body; for 0x71, the body after x/y. The renderer
    // executes that stream; winctxText_ is only the trace's sanitized field.
    const std::vector<uint8_t>& winctxBody() const { return winctxBody_; }
    uint32_t winctxRegisterCount() const { return winctxRegisterCount_; }
    // Cursor warp request (0xab, FUN_0040e6c0: SetCursorPos at the
    // game window + x/y deref). The UI layer consumes and clears it.
    bool cursorWarpPending() const { return cursorWarpPending_; }
    uint16_t cursorWarpX() const { return cursorWarpX_; }
    uint16_t cursorWarpY() const { return cursorWarpY_; }
    void clearCursorWarp() { cursorWarpPending_=false; }
    // Items of the 0xad poll the VM is waiting on (queue exhausted).
    // currentPollWaiting() is only true during that exact wait; once the
    // poll resolves (confirm/cancel/item/fallthrough) it goes back to false, so the
    // host never draws focus for a screen that has already left.
    const std::vector<PollItemInfo>& currentPollItems() const {
        return currentPollItems_;
    }
    bool currentPollWaiting() const { return currentPollWaiting_; }
    bool currentPollState5() const { return currentPollState5_; }
    const std::string& currentPollMember() const { return currentPollMember_; }
    size_t currentPollPc() const { return currentPollPc_; }
    size_t inputsConsumed() const { return inputIdx_; }
    size_t inputsRemaining() const { return inputQueue_.size()-inputIdx_; }
    uint16_t mouseX() const { return clipMinX_; }
    uint16_t mouseY() const { return clipMinY_; }
    // SYSVAR1 bits used in the slot-2 chain (239: see report §19;
    // 250 is the gate for the MENU/MIKAE mouse regions).
    bool sysvar1Bit(unsigned bit) const {
        return bit<2048 && ((sysvar1_[bit/8]>>(bit%8))&1);
    }
    uint16_t displayField202C() const { return displayField202C_; }
    uint8_t displayMode88() const { return displayMode88_; }
    bool displayFlag28() const { return displayFlag28_; }
    const std::array<uint16_t, 4>& lastRectangle() const { return lastRectangle_; }
    uint8_t lastRectangleColor() const { return lastRectangleColor_; }
    uint8_t lastRectangleMode() const { return lastRectangleMode_; }
    uint8_t lastRectangleFlags() const { return lastRectangleFlags_; }
    uint32_t rectangleRequestCount() const { return rectangleRequestCount_; }
    uint32_t rectangleSecondaryCount() const { return rectangleSecondaryCount_; }
    const std::array<uint16_t, 3>& lastHotspotOperands() const { return lastHotspotOperands_; }
    uint8_t lastHotspotMode() const { return lastHotspotMode_; }
    uint32_t hotspotRequestCount() const { return hotspotRequestCount_; }
    uint8_t windowPhase() const { return windowPhase_; }
    bool groupFlagD0() const { return groupFlagD0_; }
    const std::array<uint8_t, 5>& textStyles() const { return textStyles_; }
    const std::array<uint8_t, 4>& windowColorTimers() const { return windowColorTimers_; }
    const std::array<uint8_t, 4>& windowTimers() const { return windowTimers_; }
    uint8_t displayTimer() const { return displayTimer_; }
    const std::array<std::array<uint16_t, 4>, 4>& windowRects() const { return windowRects_; }
    uint8_t activeWindow() const { return activeWindow_; }
    const std::array<uint16_t, 2>& clickJumpTargets() const { return clickJumpTargets_; }
    uint8_t clickInteractionMode() const { return clickInteractionMode_; }
    uint32_t pendingClickResult() const { return pendingClickResult_; }
    // Phase 1: state of the 7 opcodes modeled from the binary.
    const std::array<uint8_t,3>& textTriplet() const { return textTriplet_; }
    bool windowEnable(uint8_t slot) const { return windowEnable_[slot]; }
    bool windowDrawn(uint8_t slot) const { return windowDrawn_[slot]; }
    const std::array<int,3>& choiceLayout(uint8_t slot) const {
        return choiceLayout_[slot];
    }
    const std::array<uint16_t,4>& regionBounds2() const {
        return regionBounds2_;
    }
    const std::string& cursorLoadName() const { return cursorLoadName_; }
    int cursorLoadBase() const { return cursorLoadBase_; }
    int cursorLoadCount() const { return cursorLoadCount_; }
    int cursorBase() const { return cursorBase_; }
    int cursorFrame() const { return cursorFrame_; }
    int cursorCount() const { return cursorCount_; }
    int cursorPeriodMs() const { return cursorPeriodMs_; }
    uint32_t windowFlushCount() const { return windowFlushCount_; }
    uint32_t windowRedrawCount() const { return windowRedrawCount_; }
    uint8_t lastWindowFlush() const { return lastWindowFlush_; }
    uint8_t lastWindowRedraw() const { return lastWindowRedraw_; }
private:
    uint16_t nextRand15();
    DatScript script_;  // Active member, owned: context ops replace it (FUN_00409c00 loads into the VM script buffer).
    std::string currentMemberName_;
    std::string mainMemberName_;  // Loader name slot [0x1074]: recorded when selector [0x1064] is 0.
    std::string altMemberName_;   // Loader name slot [0x107d]: recorded when selector [0x1064] is 1.
    bool altActive_{};            // Selector [0x1064]: 1 while inside a 0x52 alt script.
    MemberLoader memberLoader_;
    // Typed frames for the 0x52/0x92 return context ([0x1068] return PC +
    // [0x1074] member name). The original keeps a single slot; this VM keeps
    // a stack so nested switches return correctly, and falls back to the
    // single-slot values when the stack is empty.
    struct ContextFrame { std::string returnMember; size_t returnPc; };
    std::vector<ContextFrame> contextFrames_;
    size_t savedReturnPc_{};
    bool hasSavedReturn_{};
    // Complete restoration of a loaded slot (0x24, C==0): loads the
    // selected member (selector 0 -> nameA; 1 -> nameB) and resumes
    // execution AT THE MEMBER ENTRY POINT (buffer + bytecodeBase, as the loader
    // FUN_00409c00 leaves [0x1054]) — NOT at pcA/pcB. The restored stores
    // guide the member's branches to the right scene; pcA/pcB become the
    // loop addresses again (restored by restoreSaveState) and pcC/nameA
    // become the 0x52 return context again (the next 0x92 returns
    // to nameA/pcC). It also clears the CALL_EVENT and context stacks —
    // the PCs stored in them point into the previous member, replaced
    // by the load (a documented deviation from the original, which does not touch the stacks;
    // see FINAL_STATUS.md).
    VmStep applyLoadedSlot(const SaveGameSlot& slot, VmStep r);
    // active script, records the name in the slot the original loader uses
    // and resets PC to bytecodeBase. Ok = loaded; NotFound = loader could not
    // resolve the name; NotAScript = member is empty or a nametable (e.g.
    // DATE/701.DAT), i.e. bytes the loader accepts but the dispatcher cannot
    // run as code. Members with scrambled records load normally: the reader
    // decodes them into DatScript::logical and translates the anchors, so
    // the VM executes from the logical buffer (see codeBytes/anchorPc).
    enum class LoadResult { Ok, NotFound, NotAScript };
    LoadResult loadMember(const std::string& name);
    // Bytes the VM executes: the logical buffer when present, raw otherwise
    // (hand-built scripts without a decoded copy).
    const std::vector<uint8_t>& codeBytes() const {
        return script_.logical.empty() ? script_.raw : script_.logical;
    }
    // PC for an anchor index, in logical space (logicalBase + translated
    // anchor; falls back to the raw table for hand-built scripts).
    size_t anchorPc(size_t index) const {
        if (index < script_.logicalAnchors.size())
            return size_t(script_.logicalBase) + script_.logicalAnchors[index];
        return size_t(script_.bytecodeBase) + script_.anchors[index];
    }
    size_t pc_{};
    std::vector<size_t> returns_;
    std::vector<size_t> parentContextReturns_;
    std::array<uint8_t, 256> sysvar1_{};
    std::array<uint8_t, 256> sysvar2_{};
    std::array<uint8_t, 256> stats_{};
    std::array<uint16_t, 256> vars_{};
    std::array<uint8_t, 16> flags_{};
    SaveGameSlot savedContext_{};
    std::array<uint8_t, 256> saveBuffer_{};
    EndLoader endLoader_;
    EndWriter endWriter_;
    // Loop addresses [0x105c] (context A) and [0x1060] (context B):
    // the 0x14's own PC, saved by FUN_0040a160; 0 = none. 0x29
    // jumps here; 0x50/0x51 zero them; 0x23 writes and 0x24 restores.
    size_t loopPcA_{};
    size_t loopPcB_{};
    // Saved 0x10/0xa0 anchor (FUN_0040a020/0040e010, extracted from the binary):
    // +0x1088 body PC, +0x108c text layer,
    // +0x1090 overlay layer. 0x15 reinstalls the saved list; completion
    // of choice state 1 pushes savedAnchorPc_-2 onto the parent stack.
    size_t savedAnchorPc_{};
    bool textAnchor_{};
    bool overlayAnchor_{};
    // 0x1b WRITE_DATAFILE_STRING (FUN_0040a600): records per slot.
    std::array<std::string, 256> datafile_{};
    // 0x9d DISPLAY_SURFACES_ALLOC (FUN_0040df80): extra surfaces.
    int extraSurfaces_{};
    // 0x97 WAV_ARCHIVE_OPEN (FUN_0040dac0): current WAV container.
    std::string wavArchiveName_;
    SaveSlotLoader saveLoader_;
    SaveSlotWriter saveWriter_;
    std::array<uint8_t, 64 * 64> chains_{};
    uint32_t msvcRandState_{1};
    uint16_t clipMinX_{};
    uint16_t clipMinY_{};
    bool mousePosSet_{false};
    std::vector<std::pair<uint16_t,uint16_t>> mouseClicks_{};
    size_t mouseClickIdx_{0};
    std::vector<ScriptedInput> inputQueue_{};
    size_t inputIdx_{0};
    std::vector<PollItemInfo> currentPollItems_;
    bool currentPollWaiting_{false};
    bool currentPollState5_{false};
    std::string currentPollMember_;
    size_t currentPollPc_{};
    bool inputQueueMode_{false};
    uint16_t boundsOriginX_{}; // [0x1034] (0xac SET_BOUNDS_MIN; 0 occurrences in the corpus)
    uint16_t boundsOriginY_{}; // [0x1038]
    bool winctxActive_{};
    bool winctxPhoneMode_{};
    int winctxCursorX_{};
    int winctxCursorY_{};
    std::string winctxText_;
    std::vector<uint8_t> winctxBody_;
    uint32_t winctxRegisterCount_{};
    bool cursorWarpPending_{};
    uint16_t cursorWarpX_{};
    uint16_t cursorWarpY_{};
    uint16_t displayField202C_{};
    uint8_t displayMode88_{};
    bool displayFlag28_{};
    std::array<uint16_t, 4> lastRectangle_{}; // x, y, width, height
    uint8_t lastRectangleColor_{};
    uint8_t lastRectangleMode_{};
    uint8_t lastRectangleFlags_{};
    uint32_t rectangleRequestCount_{};
    uint32_t rectangleSecondaryCount_{};
    std::array<uint16_t, 3> lastHotspotOperands_{};
    uint8_t lastHotspotMode_{};
    uint32_t hotspotRequestCount_{};
    uint8_t windowPhase_{};
    bool groupFlagD0_{};
    // Four WINCTX slots followed by the active display style.
    std::array<uint8_t, 5> textStyles_{};
    std::array<uint8_t, 4> windowColorTimers_{};
    std::array<uint8_t, 4> windowTimers_{};
    uint8_t displayTimer_{};
    std::array<std::array<uint16_t, 4>, 4> windowRects_{}; // x, y, width, height
    uint8_t activeWindow_{};
    std::array<uint16_t, 2> clickJumpTargets_{};
    uint8_t clickInteractionMode_{};
    uint32_t pendingClickResult_{};
    std::string pendingSeName_;   // [0x1094..0x109c] from 0x66
    std::array<bool, 256> wavSlotLoaded_{}; // handles this+0x10a0+slot*4
    bool pcmBusy_{false};
    bool audioPlayOk_{true};
    // 0x1a: bytes in text WINCTX (DAT+0xd8) +0x7c/+0x80/+0x84.
    std::array<uint8_t,3> textTriplet_{};
    // 0x85: WINCTX[slot]+0x28 enable; +0x2c drawn (flush 0x80/0x81).
    std::array<bool,256> windowEnable_{};
    std::array<bool,256> windowDrawn_{};
    // 0x86: WINCTX[slot]+0x58/+0x5c/+0x60 = x/y/mode (4084f0).
    std::array<std::array<int,3>,256> choiceLayout_{};
    // 0xaa: VM+0x103c..0x1042, no consumer in the binary (dead store).
    std::array<uint16_t,4> regionBounds2_{};
    // 0xa8/0xa9: mouse object (DAT+0x100) +0x84 base, +0x88 frame,
    // +0x8c count, +0x90 period ms (-1 = static, 4074e0).
    std::string cursorLoadName_;
    int cursorLoadBase_{}, cursorLoadCount_{};
    int cursorBase_{}, cursorFrame_{}, cursorCount_{};
    int cursorPeriodMs_{-1};
    uint32_t windowFlushCount_{};
    uint32_t windowRedrawCount_{};
    uint8_t lastWindowFlush_{};
    uint8_t lastWindowRedraw_{};
};

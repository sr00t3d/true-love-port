#pragma once
#include "script_vm.hpp"
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// Interactive UI service layer (Phase G).
//
// Decoupled from rendering and from any window library: it receives
// real mouse/keyboard events in WINDOW coordinates, converts them
// to the 640x400 game space (letterbox), and delivers them to the VM through the
// same points the scripted queue feeds (pushInput). The SDL adapter
// (src/ui_main.cpp) and the inspector's headless mode (--ui-events)
// are only event sources; the semantics live here, testable without a screen.
//
// Explicit states: Idle -> WaitingInput (VM stopped at a poll/region)
// -> Accepted/Cancelled (poll result) -> Idle/WaitingInput;
// Paused (focus lost or explicit pause: game events ignored,
// VM does not advance) and Timeout (wait too long: signals the host,
// does NOT invent a VM jump — the engine has no documented timeout).
enum class UiEventType {
    MouseMove, MouseDownLeft, MouseDownRight, MouseUpLeft, MouseUpRight,
    KeyEnter, KeySpace, KeyEscape, KeyOther, KeyUp, KeyDown,
    FocusGained, FocusLost, Resize, Quit, Tick
};
struct UiEvent {
    UiEventType type{UiEventType::Tick};
    int windowX{};      // window pixels (not drawable)
    int windowY{};
    int windowW{};      // Resize: new size
    int windowH{};
    int64_t nowMs{};    // host monotonic clock (0 = no clock)
};
enum class UiState { Idle, WaitingInput, DisplayWait, Paused, Accepted, Cancelled, Timeout, Quit };
struct ChoiceOption {
    int x{}; int y{};           // WINCTX cursor (x, y-2 from 0x71)
    std::string text;
    std::string member;
    size_t pc{};
};
struct Viewport {
    static constexpr int kGameW = 640;
    static constexpr int kGameH = 400;
    int windowW{1280};
    int windowH{800};
    double density{1.0};
    bool integerScale{};  // Phase K: integer scale (pixel-perfect)  // drawable/window (HiDPI); SDL events already arrive
                          // in window coordinates, drawing uses the
                          // drawable — the conversion stays explicit here.
    double scale() const;
    double offsetX() const;
    double offsetY() const;
    // Window -> game. nullopt outside the letterbox area (a click on the black
    // bar does not become a game click).
    std::optional<std::pair<int,int>> windowToGame(int wx, int wy) const;
    std::pair<int,int> gameToWindow(int gx, int gy) const;
    std::pair<int,int> gameToDrawable(int gx, int gy) const;
};
class UiService {
public:
    explicit UiService(ScriptVM& vm) : vm_(vm) { vm_.enableInputQueueMode(); }
    void setViewport(int w, int h, double density = 1.0);
    void setIntegerScale(bool v) { viewport_.integerScale=v; }
    const Viewport& viewport() const { return viewport_; }
    UiState state() const { return state_; }
    bool paused() const { return state_ == UiState::Paused; }
    bool quitRequested() const { return state_ == UiState::Quit; }
    void setWaitTimeoutMs(int64_t ms) { waitTimeoutMs_ = ms; }
    // Interactive dialogue: also stop when a 0xa6 click target
    // (state 4) is installed, waiting for the real click to dispatch it.
    // Off by default for a trace comparable to the scripted queue's
    // (which goes through the dialogue); the SDL app turns it on.
    void setWaitOnClickTargets(bool v) { waitOnClickTargets_ = v; }
    // CHOICE_WINDOW options collected since the last resolved poll:
    // each 0x71 records (x, y-2, text); the following 0xad poll is the
    // selection. The list is what a future renderer draws.
    const std::vector<ChoiceOption>& choiceOptions() const { return choices_; }
    // Clickable items in the current 0xad poll (a control host draws
    // focus and confirms at the center; see PollItemInfo). waitingClickTarget
    // is the 0xa6 state-4 wait (free click/dialogue).
    const std::vector<PollItemInfo>& pollItems() const {
        return vm_.currentPollItems();
    }
    bool pollWaiting() const { return vm_.currentPollWaiting(); }
    bool pollState5() const { return vm_.currentPollState5(); }
    bool waitingClickTarget() const { return waitingClickTarget_; }
    int lastChoiceItem() const { return lastChoiceItem_; }
    // Deterministic structured log (no wall clock; seq is the
    // event counter). The host prints or stores it.
    using Logger = std::function<void(const std::string&)>;
    void setLogger(Logger logger) { logger_ = std::move(logger); }
    // Step observer (Phase H): the SDL host binds the RenderService
    // here and receives each VmStep executed by runUntilWait/observeStep.
    using StepObserver = std::function<void(const VmStep&, const ScriptVM&)>;
    void setStepObserver(StepObserver observer) { observer_ = std::move(observer); }
    // Asynchronous display gate: the host binds it to the RenderService's
    // pendingOp(). While the gate is active the VM does not execute the
    // next opcode (dispatcher 0x409430 with op != -1); the display
    // tick completes the effect/wait and only then does runUntilWait
    // resume. It is the CG ROOM AUTO pacing (0x89/0x83 = 180 ticks
    // per image) and that of the steppers/fades.
    using StepGate = std::function<bool(const VmStep&)>;
    void setStepGate(StepGate gate) { stepGate_ = std::move(gate); }
    // Delivers a real event. Returns false if the event was ignored
    // (paused, outside the letterbox, key with no engine semantics).
    bool handleEvent(const UiEvent& ev);
    // Advances the VM until a UI wait, end, error, or step limit.
    // Observes each step: records options, pushes the parent return
    // on window callbacks and consumes cursor warp requests.
    // Returns the last step; the host calls again after each event.
    VmStep runUntilWait(size_t maxSteps = 40000);
    // Observes a step executed by the host (inspector): collects options,
    // pushes the parent return and consumes warp. runUntilWait already calls it.
    void observeStep(const VmStep& r);
    // Pending confirmation from the real click/Enter (bug):
    // only in the SYNCHRONOUS poll does the event first inject a synthetic
    // hover at the current position (hover selects the region, e.g.:
    // the schedule) and the confirmation is only delivered if the VM waits
    // again at the SAME poll; if the hover already navigated to another
    // screen, it is discarded — it never acts on the next screen.
    // In the state-5 poll the physical click is ONE selection (LUp jumps
    // to the item anchor, FUN_00403bb0): synthetic hover +
    // click selected twice (duplicated letter on the name
    // screen), so the click goes straight through, with no prelude.
    // Returns true if it delivered the pending confirmation.
    bool resolvePendingConfirm(const VmStep& waitStep);
    // External host (inspector) reports that the VM stopped at a wait.
    void noteWaiting() {
        if(waitSinceMs_<0) waitSinceMs_=lastEventMs_;
        setState(UiState::WaitingInput,"vm_ui_wait");
    }
    size_t eventsHandled() const { return eventsHandled_; }
    size_t eventsIgnored() const { return eventsIgnored_; }
    size_t parentPushes() const { return parentPushes_; }
    size_t cursorWarps() const { return cursorWarps_; }
private:
    void log(const std::string& line);
    void setState(UiState s, const char* why);
    ScriptVM& vm_;
    Viewport viewport_;
    UiState state_{UiState::Idle};
    UiState stateBeforePause_{UiState::Idle};
    std::vector<ChoiceOption> choices_;
    int lastChoiceItem_{-1};
    Logger logger_;
    StepObserver observer_;
    StepGate stepGate_;
    size_t eventSeq_{};
    size_t eventsHandled_{};
    size_t eventsIgnored_{};
    size_t parentPushes_{};
    size_t cursorWarps_{};
    int64_t waitTimeoutMs_{0};   // 0 = no timeout (faithful default)
    int64_t waitSinceMs_{-1};
    int64_t lastEventMs_{};
    bool waitOnClickTargets_{};
    bool waitingClickTarget_{};
    bool waitState5_{};  // current wait is a state-5 0xad poll
    std::optional<std::pair<int,int>> lastMouseGame_;
    std::optional<ScriptedInput> pendingConfirm_;
    bool pendingHoverConsumed_{};
    bool pendingHoverFallthrough_{};  // hover with no item: click confirms the same poll
    std::string pendingPollMember_;
    size_t pendingPollPc_{};
    bool mouseDownLeft_{};
    bool mouseDownRight_{};
};
const char* uiStateName(UiState s);
const char* uiEventName(UiEventType t);

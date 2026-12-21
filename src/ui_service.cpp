#include "ui_service.hpp"
#include <algorithm>
#include <cmath>

const char* uiStateName(UiState s) {
    switch(s) {
    case UiState::Idle: return "idle";
    case UiState::WaitingInput: return "waiting_input";
    case UiState::DisplayWait: return "display_wait";
    case UiState::Paused: return "paused";
    case UiState::Accepted: return "accepted";
    case UiState::Cancelled: return "cancelled";
    case UiState::Timeout: return "timeout";
    case UiState::Quit: return "quit";
    }
    return "unknown";
}
const char* uiEventName(UiEventType t) {
    switch(t) {
    case UiEventType::MouseMove: return "mouse_move";
    case UiEventType::MouseDownLeft: return "mouse_down_left";
    case UiEventType::MouseDownRight: return "mouse_down_right";
    case UiEventType::MouseUpLeft: return "mouse_up_left";
    case UiEventType::MouseUpRight: return "mouse_up_right";
    case UiEventType::KeyEnter: return "key_enter";
    case UiEventType::KeySpace: return "key_space";
    case UiEventType::KeyEscape: return "key_escape";
    case UiEventType::KeyOther: return "key_other";
    case UiEventType::KeyUp: return "key_up";
    case UiEventType::KeyDown: return "key_down";
    case UiEventType::FocusGained: return "focus_gained";
    case UiEventType::FocusLost: return "focus_lost";
    case UiEventType::Resize: return "resize";
    case UiEventType::Quit: return "quit";
    case UiEventType::Tick: return "tick";
    }
    return "unknown";
}

double Viewport::scale() const {
    if(windowW<=0 || windowH<=0) return 1.0;
    const double fit=std::min(double(windowW)/kGameW, double(windowH)/kGameH);
    if(integerScale && fit>=1.0) return std::floor(fit);
    return fit;
}
double Viewport::offsetX() const { return (windowW - kGameW*scale())/2.0; }
double Viewport::offsetY() const { return (windowH - kGameH*scale())/2.0; }
std::optional<std::pair<int,int>> Viewport::windowToGame(int wx, int wy) const {
    const double s=scale();
    if(s<=0) return std::nullopt;
    const double gx=(wx-offsetX())/s, gy=(wy-offsetY())/s;
    if(gx<0 || gy<0 || gx>=kGameW || gy>=kGameH) return std::nullopt;
    return std::make_pair(int(gx), int(gy));
}
std::pair<int,int> Viewport::gameToWindow(int gx, int gy) const {
    const double s=scale();
    return {int(std::lround(offsetX()+gx*s)), int(std::lround(offsetY()+gy*s))};
}
std::pair<int,int> Viewport::gameToDrawable(int gx, int gy) const {
    const auto w=gameToWindow(gx,gy);
    return {int(std::lround(w.first*density)), int(std::lround(w.second*density))};
}

void UiService::log(const std::string& line) {
    if(logger_) logger_("UI_SERVICE "+line);
}
void UiService::setState(UiState s, const char* why) {
    if(state_==s) return;
    log("state="+std::string(uiStateName(state_))+"->"+uiStateName(s)+
        " why="+why);
    state_=s;
}
void UiService::setViewport(int w, int h, double density) {
    viewport_.windowW=w; viewport_.windowH=h;
    viewport_.density=density>0?density:1.0;
    log("viewport window="+std::to_string(w)+"x"+std::to_string(h)+
        " scale="+std::to_string(viewport_.scale())+
        " offset="+std::to_string(int(viewport_.offsetX()))+","+
        std::to_string(int(viewport_.offsetY())));
}

bool UiService::handleEvent(const UiEvent& ev) {
    ++eventSeq_;
    if(ev.nowMs>lastEventMs_) lastEventMs_=ev.nowMs;
    auto ignored=[&](const char* why){
        ++eventsIgnored_;
        log("event seq="+std::to_string(eventSeq_)+" type="+uiEventName(ev.type)+
            " result=ignored why="+why+" state="+uiStateName(state_));
        return false;
    };
    if(ev.type==UiEventType::Quit) {
        setState(UiState::Quit,"quit_event");
        ++eventsHandled_;
        return true;
    }
    if(ev.type==UiEventType::Resize) {
        setViewport(ev.windowW, ev.windowH, viewport_.density);
        ++eventsHandled_;
        return true;
    }
    if(ev.type==UiEventType::FocusLost) {
        if(state_!=UiState::Paused) {
            stateBeforePause_=state_;
            setState(UiState::Paused,"focus_lost");
        }
        ++eventsHandled_;
        return true;
    }
    if(ev.type==UiEventType::FocusGained) {
        if(state_==UiState::Paused)
            setState(stateBeforePause_,"focus_gained");
        ++eventsHandled_;
        return true;
    }
    if(state_==UiState::Paused) {
        // Clicking the window is the gesture that returns focus in the WM; SDL
        // may deliver the button before FOCUS_GAINED. Ignoring that
        // click (and all of them, if the gained event got lost) left input
        // dead after alt-tab/capture — reported on the
        // name screen, log ending in focus_lost. A click
        // unpauses and follows the normal path; key/move stay
        // ignored while paused.
        if(ev.type==UiEventType::MouseDownLeft ||
           ev.type==UiEventType::MouseDownRight)
            setState(stateBeforePause_,"click_regains_focus");
        else
            return ignored("paused");
    }
    if(state_==UiState::Quit) return ignored("quit");
    if(ev.type==UiEventType::Tick) {
        if(waitTimeoutMs_>0 && state_==UiState::WaitingInput &&
           waitSinceMs_>=0 && ev.nowMs-waitSinceMs_>=waitTimeoutMs_) {
            // Timeout is a signal to the host, not a VM jump: the engine has no
            // documented wait timeout in the pseudos.
            setState(UiState::Timeout,"wait_timeout");
            ++eventsHandled_;
            return true;
        }
        return ignored("tick_no_effect");
    }
    // Keys with semantics in the synchronous poll/state 5 (FUN_00404550):
    // Enter/Space confirm, Esc cancels. Other keys have no
    // documented semantics and are ignored, never invented.
    if(ev.type==UiEventType::KeyEnter || ev.type==UiEventType::KeySpace ||
       ev.type==UiEventType::KeyEscape) {
        ScriptedInput in;
        in.kind = ev.type==UiEventType::KeyEnter ? InputKind::KeyEnter :
                  ev.type==UiEventType::KeySpace ? InputKind::KeySpace :
                                                   InputKind::KeyEscape;
        in.label="real_key";
        if(in.kind!=InputKind::KeyEscape && lastMouseGame_ && !waitState5_) {
            // Synchronous poll: Enter/Space confirms the selection under the
            // mouse: synthetic hover first, pending confirmation
            // (see header). State 5: the key goes straight through, one selection.
            ScriptedInput hover;
            hover.kind=InputKind::Hover;
            hover.x=uint16_t(lastMouseGame_->first);
            hover.y=uint16_t(lastMouseGame_->second);
            hover.label="real_hover_prelude";
            vm_.pushInput(hover);
            pendingConfirm_=in;
            pendingHoverConsumed_=false;
            pendingHoverFallthrough_=false;
            ++eventsHandled_;
            log("event seq="+std::to_string(eventSeq_)+" type="+uiEventName(ev.type)+
                " result=hover_prelude+pending_confirm state="+uiStateName(state_));
            return true;
        }
        vm_.pushInput(in);
        ++eventsHandled_;
        log("event seq="+std::to_string(eventSeq_)+" type="+uiEventName(ev.type)+
            " result=queued state="+uiStateName(state_));
        return true;
    }
    if(ev.type==UiEventType::KeyOther || ev.type==UiEventType::KeyUp ||
       ev.type==UiEventType::KeyDown)
        return ignored("key_no_semantics");
    // Mouse: converts window -> game; outside the letterbox it is not a click.
    const auto game=viewport_.windowToGame(ev.windowX, ev.windowY);
    if(!game) return ignored("outside_letterbox");
    const uint16_t gx=uint16_t(game->first), gy=uint16_t(game->second);
    ScriptedInput in;
    in.x=gx; in.y=gy; in.label="real_mouse";
    lastMouseGame_=std::make_pair(int(gx),int(gy));
    vm_.setMousePos(gx,gy);
    if(ev.type==UiEventType::MouseMove) {
        // Real movement only updates the position (highlight in the engine).
        // It NEVER enters the queue as Hover: in the deterministic queue, hover
        // over an item SELECTS it, so accumulated movements navigated
        // through the menus on their own after a click — on the title screen, moving the
        // mouse over QUIT and then over the "sim" closed the game with no
        // new click (reported bug).
        ++eventsHandled_;
        log("event seq="+std::to_string(eventSeq_)+" type=mouse_move window="+
            std::to_string(ev.windowX)+","+std::to_string(ev.windowY)+
            " game="+std::to_string(gx)+","+std::to_string(gy)+
            " result=mouse_pos state="+uiStateName(state_));
        return true;
    }
    switch(ev.type) {
    case UiEventType::MouseDownLeft:
        mouseDownLeft_=true;
        // 0xa6 state 4: the click dispatches the installed target
        // (selectClickTarget); it does not enter the poll queue.
        if(waitingClickTarget_ && vm_.clickInteractionMode()==4) {
            waitingClickTarget_=false;
            VmStep r=vm_.selectClickTarget(false);
            ++eventsHandled_;
            log("event seq="+std::to_string(eventSeq_)+
                " type=mouse_down_left game="+std::to_string(gx)+","+
                std::to_string(gy)+" result=click_jump_target detail="+r.detail);
            return true;
        }
        in.kind=InputKind::ClickLeft;
        break;
    case UiEventType::MouseDownRight:
        mouseDownRight_=true;
        if(waitingClickTarget_ && vm_.clickInteractionMode()==4) {
            waitingClickTarget_=false;
            VmStep r=vm_.selectClickTarget(true);
            ++eventsHandled_;
            log("event seq="+std::to_string(eventSeq_)+
                " type=mouse_down_right game="+std::to_string(gx)+","+
                std::to_string(gy)+" result=click_jump_target detail="+r.detail);
            return true;
        }
        in.kind=InputKind::ClickRight;
        break;
    case UiEventType::MouseUpLeft:
        mouseDownLeft_=false;
        return ignored("mouse_up_no_semantics");
    case UiEventType::MouseUpRight:
        mouseDownRight_=false;
        return ignored("mouse_up_no_semantics");
    default:
        return ignored("unhandled_type");
    }
    if(in.kind==InputKind::ClickLeft && !waitState5_) {
        // Synchronous poll: synthetic hover at the click position +
        // pending confirmation, without letting the click act on the next
        // screen (see header). State 5: direct click, a single
        // selection only — hover+click duplicated the name letter.
        ScriptedInput hover;
        hover.kind=InputKind::Hover;
        hover.x=gx; hover.y=gy;
        hover.label="real_hover_prelude";
        vm_.pushInput(hover);
        pendingConfirm_=in;
        pendingHoverConsumed_=false;
        pendingHoverFallthrough_=false;
        ++eventsHandled_;
        log("event seq="+std::to_string(eventSeq_)+" type="+uiEventName(ev.type)+
            " window="+std::to_string(ev.windowX)+","+std::to_string(ev.windowY)+
            " game="+std::to_string(gx)+","+std::to_string(gy)+
            " result=hover_prelude+pending_confirm state="+uiStateName(state_));
        return true;
    }
    vm_.pushInput(in);
    ++eventsHandled_;
    log("event seq="+std::to_string(eventSeq_)+" type="+uiEventName(ev.type)+
        " window="+std::to_string(ev.windowX)+","+std::to_string(ev.windowY)+
        " game="+std::to_string(gx)+","+std::to_string(gy)+
        " result=queued state="+uiStateName(state_));
    return true;
}

bool UiService::resolvePendingConfirm(const VmStep& waitStep) {
    if(!pendingConfirm_) return false;
    const bool samePoll = pendingHoverConsumed_ &&
        waitStep.member==pendingPollMember_ && waitStep.pc==pendingPollPc_;
    if(samePoll) {
        vm_.pushInput(*pendingConfirm_);
        log("pending_confirm result=delivered member="+waitStep.member+
            " pc="+std::to_string(waitStep.pc));
        pendingConfirm_.reset();
        pendingHoverConsumed_=false;
        pendingHoverFallthrough_=false;
        return true;
    }
    log("pending_confirm result=discarded member="+waitStep.member+
        " pc="+std::to_string(waitStep.pc)+
        " hover_consumed="+(pendingHoverConsumed_?"1":"0"));
    pendingConfirm_.reset();
    pendingHoverConsumed_=false;
    pendingHoverFallthrough_=false;
    return false;
}

void UiService::observeStep(const VmStep& r) {
    if(observer_) observer_(r, vm_);
    if(r.opcode==0xad &&
       r.uiTrace.find("result=queue_exhausted")!=std::string::npos)
        waitState5_ = r.uiTrace.find("path=state5")!=std::string::npos;
    if(pendingConfirm_ && r.opcode==0xad &&
       r.uiTrace.find("label=real_hover_prelude")!=std::string::npos) {
        pendingHoverConsumed_=true;
        pendingHoverFallthrough_=
            r.uiTrace.find("result=hover_miss_fallthrough")!=std::string::npos;
        pendingPollMember_=r.member;
        pendingPollPc_=r.pc;
    }
    if(r.opcode==0x71) {
        ChoiceOption opt;
        opt.x=vm_.winctxCursorX(); opt.y=vm_.winctxCursorY();
        opt.text=vm_.winctxText(); opt.member=r.member; opt.pc=r.pc;
        choices_.push_back(opt);
        log("choice_option index="+std::to_string(choices_.size()-1)+
            " x="+std::to_string(opt.x)+" y="+std::to_string(opt.y)+
            " text="+opt.text+" member="+opt.member);
    }
    if(r.opcode==0x70 || r.opcode==0x71 ||
       (r.opcode==0x76 && vm_.winctxActive())) {
        // The port's parent producer: the window callback pushes the
        // return (next instruction) onto the parent stack, so a later
        // 0x13 can come back here. Honestly: no pseudo in the
        // docs shows the original producer pushing to this+0x1070
        // (only the 0x13 pop and the resets); this is the port's model that
        // connects the callback, not proven engine semantics.
        vm_.pushParentContextReturn(r.nextPc);
        ++parentPushes_;
        log("parent_push return_pc="+std::to_string(r.nextPc)+
            " depth="+std::to_string(vm_.parentDepth())+
            " opcode="+std::to_string(r.opcode));
    }
    if(vm_.cursorWarpPending()) {
        ++cursorWarps_;
        log("cursor_warp game="+std::to_string(vm_.cursorWarpX())+","+
            std::to_string(vm_.cursorWarpY())+
            " window="+std::to_string(viewport_.gameToWindow(
                vm_.cursorWarpX(),vm_.cursorWarpY()).first)+","+
            std::to_string(viewport_.gameToWindow(
                vm_.cursorWarpX(),vm_.cursorWarpY()).second));
        vm_.clearCursorWarp();
    }
    if(r.opcode==0xad && !r.uiTrace.empty()) {
        if(r.uiTrace.find("result=confirm_p1")!=std::string::npos ||
           r.uiTrace.find("result=item_select")!=std::string::npos) {
            waitSinceMs_=-1; setState(UiState::Accepted,"poll_confirm");
            choices_.clear();
        } else if(r.uiTrace.find("result=cancel_p2")!=std::string::npos) {
            waitSinceMs_=-1; setState(UiState::Cancelled,"poll_cancel");
            choices_.clear();
        }
        const size_t pos=r.uiTrace.find(" item=");
        if(pos!=std::string::npos) {
            try { lastChoiceItem_=std::stoi(r.uiTrace.substr(pos+6)); }
            catch(...) { lastChoiceItem_=-1; }
        }
    }
}

VmStep UiService::runUntilWait(size_t maxSteps) {
    VmStep last;
    if(waitingClickTarget_) {
        last.kind=VmStepKind::UiWait;
        last.detail="UiService waiting for a click on target 0xa6 (state 4)";
        return last;
    }
    if(state_==UiState::Paused || state_==UiState::Quit) {
        last.kind=VmStepKind::UiWait;
        last.detail=std::string("UiService ")+uiStateName(state_)+
                    ": VM does not advance";
        return last;
    }
    if(state_==UiState::DisplayWait) {
        if(stepGate_ && stepGate_(last)) {
            last.kind=VmStepKind::UiWait;
            last.detail="UiService display_wait: pending asynchronous opcode";
            return last;
        }
        setState(UiState::Idle,"display_concluded");
    }
    for(size_t i=0;i<maxSteps;++i) {
        last=vm_.step(false);
        observeStep(last);
        // State-4 click target before the display gate: if the
        // pending effect returned DisplayWait here, the already-executed 0xa6
        // would never become a wait and the VM would spin in the screen
        // loop (MUSIC ROOM, proven) without accepting clicks.
        if(waitOnClickTargets_ && last.opcode==0xa6 &&
           vm_.clickInteractionMode()==4) {
            resolvePendingConfirm(last);
            waitingClickTarget_=true;
            setState(UiState::WaitingInput,"click_target_installed");
            return last;
        }
        if(stepGate_ && stepGate_(last) &&
           last.kind!=VmStepKind::UiWait &&
           last.kind!=VmStepKind::Halted &&
           last.kind!=VmStepKind::Error) {
            // Synchronous poll with no item (e.g.: SD studying, items=0) and an
            // animation loop: hover falls through, the next
            // step is display (0x8a) and the script returns to the SAME
            // poll. Discarding here ate the click forever
            // (reported hang); keep the confirmation
            // until the next wait: the same poll delivers it, another screen
            // discards it in resolvePendingConfirm.
            if(!pendingHoverFallthrough_) resolvePendingConfirm(last);
            setState(UiState::DisplayWait,"display_pending");
            return last;
        }
        if(last.kind==VmStepKind::UiWait) {
            if(resolvePendingConfirm(last)) continue;
            setState(UiState::WaitingInput,"vm_ui_wait");
            return last;
        }
        if(last.kind==VmStepKind::Halted || last.kind==VmStepKind::Error) {
            setState(UiState::Idle,"vm_terminal");
            return last;
        }
    }
    last.kind=VmStepKind::UiWait;
    last.detail="UiService step limit without a wait";
    setState(UiState::WaitingInput,"step_limit");
    return last;
}

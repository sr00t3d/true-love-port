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
        // Clique na janela é o gesto que devolve o foco no WM; o SDL
        // pode entregar o botão antes do FOCUS_GAINED. Ignorar esse
        // clique (e todos, se o gained se perder) deixava o input
        // morto depois de alt-tab/captura — relato na
        // tela de nome, log terminando em focus_lost. Clique
        // despausa e segue o caminho normal; tecla/move seguem
        // ignorados enquanto pausado.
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
            // Timeout é sinal ao host, não salto na VM: o engine não
            // tem timeout de espera documentado nos pseudos.
            setState(UiState::Timeout,"wait_timeout");
            ++eventsHandled_;
            return true;
        }
        return ignored("tick_sem_efeito");
    }
    // Teclas com semântica no poll síncrono/estado 5 (FUN_00404550):
    // Enter/Espaço confirmam, Esc cancela. Outras teclas não têm
    // semântica documentada e são ignoradas, nunca inventadas.
    if(ev.type==UiEventType::KeyEnter || ev.type==UiEventType::KeySpace ||
       ev.type==UiEventType::KeyEscape) {
        ScriptedInput in;
        in.kind = ev.type==UiEventType::KeyEnter ? InputKind::KeyEnter :
                  ev.type==UiEventType::KeySpace ? InputKind::KeySpace :
                                                   InputKind::KeyEscape;
        in.label="real_key";
        if(in.kind!=InputKind::KeyEscape && lastMouseGame_ && !waitState5_) {
            // Poll síncrono: Enter/Espaço confirma a seleção sob o
            // mouse: hover sintético primeiro, confirmação pendente
            // (ver header). Estado 5: tecla vai direto, uma seleção.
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
        return ignored("tecla_sem_semantica");
    // Mouse: converte janela -> jogo; fora do letterbox não é clique.
    const auto game=viewport_.windowToGame(ev.windowX, ev.windowY);
    if(!game) return ignored("fora_do_letterbox");
    const uint16_t gx=uint16_t(game->first), gy=uint16_t(game->second);
    ScriptedInput in;
    in.x=gx; in.y=gy; in.label="real_mouse";
    lastMouseGame_=std::make_pair(int(gx),int(gy));
    vm_.setMousePos(gx,gy);
    if(ev.type==UiEventType::MouseMove) {
        // Movimento real só atualiza a posição (highlight no engine).
        // NUNCA entra na fila como Hover: na fila determinística hover
        // sobre item SELECIONA, então movimentos acumulados navegavam
        // sozinhos pelos menus após um clique — no título, passar o
        // mouse sobre QUIT e depois sobre o "sim" fechava o jogo sem
        // clique novo (bug reportado).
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
        // Estado 4 do 0xa6: o clique despacha o alvo instalado
        // (selectClickTarget), não entra na fila do poll.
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
        return ignored("mouse_up_sem_semantica");
    case UiEventType::MouseUpRight:
        mouseDownRight_=false;
        return ignored("mouse_up_sem_semantica");
    default:
        return ignored("tipo_nao_tratado");
    }
    if(in.kind==InputKind::ClickLeft && !waitState5_) {
        // Poll síncrono: hover sintético na posição do clique +
        // confirmação pendente, sem deixar o clique agir na tela
        // seguinte (ver header). Estado 5: clique direto, uma
        // seleção só — hover+clique duplicava a letra do nome.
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
        // Produtor parental do port: o callback de janela empurra o
        // retorno (instrução seguinte) na pilha parental, para um
        // 0x13 posterior voltar aqui. Honestidade: nenhum pseudo nos
        // docs mostra o produtor original empurrando em this+0x1070
        // (só o pop 0x13 e os resets); isto é o modelo do port que
        // conecta o callback, não semântica provada do engine.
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
        last.detail="UiService aguardando clique no alvo 0xa6 (estado 4)";
        return last;
    }
    if(state_==UiState::Paused || state_==UiState::Quit) {
        last.kind=VmStepKind::UiWait;
        last.detail=std::string("UiService ")+uiStateName(state_)+
                    ": VM não avança";
        return last;
    }
    if(state_==UiState::DisplayWait) {
        if(stepGate_ && stepGate_(last)) {
            last.kind=VmStepKind::UiWait;
            last.detail="UiService display_wait: opcode assíncrono pendente";
            return last;
        }
        setState(UiState::Idle,"display_concluded");
    }
    for(size_t i=0;i<maxSteps;++i) {
        last=vm_.step(false);
        observeStep(last);
        // Alvo de clique estado 4 antes do gate de display: se o
        // efeito pendente retornasse DisplayWait aqui, o 0xa6 já
        // executado nunca viraria espera e a VM giraria no loop da
        // tela (MUSIC ROOM, provado) sem aceitar clique.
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
            // Poll sincrono sem item (ex.: SD estudando, items=0) e
            // loop de animacao: hover cai em fallthrough, o passo
            // seguinte e display (0x8a) e o script volta ao MESMO
            // poll. Descartar aqui comia o clique para sempre
            // (trava reportada); manter a confirmacao
            // ate a proxima espera: mesmo poll entrega, outra tela
            // descarta em resolvePendingConfirm.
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
    last.detail="UiService limite de passos sem espera";
    setState(UiState::WaitingInput,"step_limit");
    return last;
}

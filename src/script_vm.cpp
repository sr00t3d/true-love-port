#include "script_vm.hpp"
#include <stdexcept>
#include <cstdint>
#include <limits>

static uint16_t readBe16(const std::vector<uint8_t>& bytes, size_t at) {
    return uint16_t((uint16_t(bytes[at]) << 8) | bytes[at + 1]);
}

static int16_t wrapSigned16(int32_t value) {
    const uint16_t bits=uint16_t(uint32_t(value)&0xffffu);
    return bits<0x8000 ? int16_t(bits) : int16_t(int32_t(bits)-0x10000);
}

static bool fitsInt32(int64_t value) {
    return value>=std::numeric_limits<int32_t>::min() && value<=std::numeric_limits<int32_t>::max();
}

static std::string hex16(uint16_t value) {
    const char* digits="0123456789abcdef";
    std::string out="0x";
    bool started=false;
    for(int shift=12;shift>=0;shift-=4) {
        const char d=digits[(value>>shift)&0xf];
        if(d!='0' || shift==0) started=true;
        if(started) out.push_back(d);
    }
    return out;
}

static std::string inputKindName(InputKind kind) {
    switch(kind) {
    case InputKind::Hover: return "hover";
    case InputKind::ClickLeft: return "click";
    case InputKind::ClickRight: return "rclick";
    case InputKind::KeyEnter: return "key_enter";
    case InputKind::KeySpace: return "key_space";
    case InputKind::KeyEscape: return "key_escape";
    }
    return "unknown";
}

// Texto legível do corpo de uma instrução de janela, sanitizado para caber
// num campo key=value do uiTrace (sem espaços nem aspas).
static std::string bodyTextField(const std::vector<uint8_t>& b, size_t p, size_t len) {
    std::string cur, best;
    for(size_t i=p;i<p+len && i<b.size();++i) {
        const uint8_t c=b[i];
        if(c>=32 && c<127 && c!='"' && c!='=') cur.push_back(c==' ' ? '_' : char(c));
        else { if(cur.size()>best.size()) best=cur; cur.clear(); }
    }
    if(cur.size()>best.size()) best=cur;
    if(best.size()>48) best=best.substr(0,48);
    return best.empty() ? std::string("-") : best;
}

// Leitor de nome de membro FUN_00409d40: até 8 chars, para em
// NUL/CR/espaço consumindo o terminador. Retorna nome e bytes consumidos.
static std::pair<std::string,size_t> readMemberName(
        const std::vector<uint8_t>& b, size_t p, size_t len) {
    std::string name;
    size_t i=0;
    while(i<len && i<8) {
        const uint8_t c=b[p+i++];
        if(c==0 || c=='\r' || c==' ') break;
        name.push_back(char(c));
    }
    return {name, i};
}

ScriptVM::ScriptVM(const DatScript& script, size_t entryEvent) : script_(script) {
    if (entryEvent >= script.anchors.size()) throw std::runtime_error("índice de evento fora da tabela de âncoras");
    pc_ = anchorPc(entryEvent);
}

ScriptVM::ScriptVM(const DatScript& script) : script_(script) {
    // Mesma entrada de loadMember(): início do payload do 1º registro
    // (bytecodeBase para plain; após magic/chave para codificado).
    size_t entry = size_t(script_.logicalBase);
    if (!script_.records.empty()) {
        const auto& rec0 = script_.records[0];
        entry = rec0.fileOffset + (rec0.mode == "plain" ? 0
                   : rec0.mode == "xor" ? 3 : 2);
    }
    pc_ = entry;
}

VmStep ScriptVM::loadSavedSlot(const SaveGameSlot& state, uint8_t slot) {
    VmStep r;
    r.pc = pc_;
    r.member = currentMemberName_;
    r.saveSlot = slot;
    restoreSaveState(state);
    return applyLoadedSlot(state, r);
}

void ScriptVM::pushParentContextReturn(size_t returnPc) {
    if (returnPc >= codeBytes().size())
        throw std::runtime_error("PC de retorno do contexto fora do membro");
    if (parentContextReturns_.size() >= kMaxStackDepth)
        throw std::runtime_error("pilha de contexto parental excede o teto de segurança");
    parentContextReturns_.push_back(returnPc);
}

uint16_t ScriptVM::nextRand15() {
    // MSVC CRT rand(): estado isolado determinístico desde a seed padrão.
    msvcRandState_ = msvcRandState_*214013u + 2531011u;
    return uint16_t((msvcRandState_>>16) & 0x7fffu);
}

ScriptVM::Snapshot ScriptVM::snapshot() const {
    Snapshot s;
    s.script=script_; s.currentMember=currentMemberName_;
    s.mainMember=mainMemberName_; s.altMember=altMemberName_;
    s.altActive=altActive_; s.pc=pc_; s.returns=returns_;
    s.parentReturns=parentContextReturns_;
    for (const auto& f : contextFrames_)
        s.contextFrames.push_back({f.returnMember, f.returnPc});
    s.savedReturnPc=savedReturnPc_; s.hasSavedReturn=hasSavedReturn_;
    s.sysvar1=sysvar1_; s.sysvar2=sysvar2_; s.stats=stats_;
    s.saveBuffer=saveBuffer_; s.vars=vars_; s.flags=flags_;
    s.savedContext=savedContext_; s.loopPcA=loopPcA_; s.loopPcB=loopPcB_;
    s.chains=chains_; s.randState=msvcRandState_;
    s.clipMinX=clipMinX_; s.clipMinY=clipMinY_;
    s.boundsOriginX=boundsOriginX_; s.boundsOriginY=boundsOriginY_;
    s.winctxActive=winctxActive_; s.winctxPhoneMode=winctxPhoneMode_;
    s.winctxCursorX=winctxCursorX_; s.winctxCursorY=winctxCursorY_;
    s.winctxText=winctxText_; s.winctxBody=winctxBody_;
    s.displayMode88=displayMode88_; s.windowPhase=windowPhase_;
    s.activeWindow=activeWindow_; s.pendingSeName=pendingSeName_;
    s.textTriplet=textTriplet_; s.windowEnable=windowEnable_;
    s.windowDrawn=windowDrawn_; s.choiceLayout=choiceLayout_;
    s.regionBounds2=regionBounds2_; s.cursorLoadName=cursorLoadName_;
    s.cursorLoadBase=cursorLoadBase_; s.cursorLoadCount=cursorLoadCount_;
    s.cursorBase=cursorBase_; s.cursorFrame=cursorFrame_;
    s.cursorCount=cursorCount_; s.cursorPeriodMs=cursorPeriodMs_;
    return s;
}

void ScriptVM::restoreSnapshot(const Snapshot& s) {
    script_=s.script; currentMemberName_=s.currentMember;
    mainMemberName_=s.mainMember; altMemberName_=s.altMember;
    altActive_=s.altActive; pc_=s.pc; returns_=s.returns;
    parentContextReturns_=s.parentReturns;
    contextFrames_.clear();
    for (const auto& f : s.contextFrames)
        contextFrames_.push_back({f.first, f.second});
    savedReturnPc_=s.savedReturnPc; hasSavedReturn_=s.hasSavedReturn;
    sysvar1_=s.sysvar1; sysvar2_=s.sysvar2; stats_=s.stats;
    saveBuffer_=s.saveBuffer; vars_=s.vars; flags_=s.flags;
    savedContext_=s.savedContext; loopPcA_=s.loopPcA; loopPcB_=s.loopPcB;
    chains_=s.chains; msvcRandState_=s.randState;
    clipMinX_=s.clipMinX; clipMinY_=s.clipMinY;
    boundsOriginX_=s.boundsOriginX; boundsOriginY_=s.boundsOriginY;
    winctxActive_=s.winctxActive; winctxPhoneMode_=s.winctxPhoneMode;
    winctxCursorX_=s.winctxCursorX; winctxCursorY_=s.winctxCursorY;
    winctxText_=s.winctxText; winctxBody_=s.winctxBody;
    displayMode88_=s.displayMode88; windowPhase_=s.windowPhase;
    activeWindow_=s.activeWindow; pendingSeName_=s.pendingSeName;
    textTriplet_=s.textTriplet; windowEnable_=s.windowEnable;
    windowDrawn_=s.windowDrawn; choiceLayout_=s.choiceLayout;
    regionBounds2_=s.regionBounds2; cursorLoadName_=s.cursorLoadName;
    cursorLoadBase_=s.cursorLoadBase; cursorLoadCount_=s.cursorLoadCount;
    cursorBase_=s.cursorBase; cursorFrame_=s.cursorFrame;
    cursorCount_=s.cursorCount; cursorPeriodMs_=s.cursorPeriodMs;
    // Itens do poll são derivados da espera corrente, não do snapshot:
    // restaurar limpa para o host não focar retângulo de outra tela.
    currentPollItems_.clear(); currentPollWaiting_=false;
}

VmStep ScriptVM::selectClickTarget(bool secondary) {
    VmStep r;
    r.pc=pc_;
    r.nextPc=pc_;
    if(clickInteractionMode_!=4) {
        r.kind=VmStepKind::Error;
        r.detail="não há CLICK_JUMP_TARGETS aguardando clique";
        return r;
    }
    const size_t anchor=clickJumpTargets_[secondary ? 1 : 0];
    if(anchor>=script_.anchors.size()) {
        r.kind=VmStepKind::Error;
        r.detail="alvo de clique aponta para âncora inválida";
        return r;
    }
    pc_=anchorPc(anchor);
    clickInteractionMode_=0;
    pendingClickResult_=0;
    r.nextPc=pc_;
    r.detail="clique "+std::string(secondary ? "secundário" : "principal")+
             " selecionou anchor="+std::to_string(anchor)+"; WINCTX modo 4 limpo";
    return r;
}

void ScriptVM::restoreSaveState(const SaveGameSlot& state) {
    sysvar1_=state.sysvar1;
    sysvar2_=state.sysvar2;
    stats_=state.stats;
    vars_=state.vars;
    // FLAG não é restaurado: FUN_0040a980 lê SYSVAR1/SYSVAR2/STAT/VAR e dá
    // seek +0x10, pulando o bloco FLAG [1280..1295]. O 0x23 grava FLAG, mas
    // o 0x24 nunca o lê de volta — em sessão, FLAG só muda por 0x4d.
    // A cauda é restaurada antes mesmo do teste de C: pcA/pcB voltam para
    // os endereços de loop [0x105c]/[0x1060]; pcC/nomes/selector ficam em
    // savedContext_ (o 0x92 usa [0x1068]/[0x1074] depois do load).
    loopPcA_=state.pcA;
    loopPcB_=state.pcB;
    savedContext_=state;
    // FUN_0040a980 também restaura [0x1074]/[0x107d] (nomeA/nomeB),
    // [0x1064] (selector) e [0x1068] (pcC) ANTES do teste de C — mesmo
    // com C!=0. É isso que faz o 0x92 seguinte voltar para nomeA/pcC
    // do slot carregado (ex.: lista de LOAD do MENU carrega o slot 2 e
    // o 0x92 volta para MAIN 0x129f, o desvio do bit 239), e não para
    // o retorno do 0x52 que entrou no MENU. A pilha de frames do port
    // é substituída pelo contexto de slot único restaurado.
    mainMemberName_=state.nameA;
    altMemberName_=state.nameB;
    altActive_=state.selector!=0;
    savedReturnPc_=state.pcC;
    hasSavedReturn_=true;
    contextFrames_.clear();
    if(state.pcC!=0 && !state.nameA.empty())
        contextFrames_.push_back({state.nameA, state.pcC});
}

SaveGameSlot ScriptVM::snapshotSaveState() const {
    SaveGameSlot snap;
    snap.sysvar1=sysvar1_;
    snap.sysvar2=sysvar2_;
    snap.stats=stats_;
    snap.vars=vars_;
    snap.flags=flags_;
    snap.pcA=uint16_t(loopPcA_);
    snap.pcB=uint16_t(loopPcB_);
    snap.nameA=mainMemberName_;
    snap.nameB=altMemberName_;
    snap.selector=altActive_ ? uint16_t(1) : uint16_t(0);
    snap.pcC=uint16_t(contextFrames_.empty()
                       ? (hasSavedReturn_ ? savedReturnPc_ : 0)
                       : contextFrames_.back().returnPc);
    return snap;
}

VmStep ScriptVM::applyLoadedSlot(const SaveGameSlot& s, VmStep r) {
    const bool alt = s.selector != 0;
    const std::string& target = alt ? s.nameB : s.nameA;
    if (target.empty()) {
        r.kind=VmStepKind::Error;
        r.detail="LOAD_GAME slot "+std::to_string(unsigned(r.saveSlot))+
                 " vazio (sem membro salvo no SAVE)";
        return r;
    }
    if (!memberLoader_) {
        r.kind=VmStepKind::SaveLoadRequest;
        r.contextMember=target;
        r.detail="LOAD_GAME solicita slot "+std::to_string(unsigned(r.saveSlot))+
                 " -> membro "+target+"; carregador de membros não conectado";
        return r;
    }
    altActive_=alt;
    mainMemberName_=s.nameA;
    altMemberName_=s.nameB;
    returns_.clear();
    parentContextReturns_.clear();
    contextFrames_.clear();
    // Contexto de retorno do 0x52, no modelo de slot único do original
    // ([0x1068]/[0x1074]): o próximo 0x92 volta para nomeA/pcC. O frame
    // só é empilhado quando pcC != 0; com pcC == 0 o fallback de slot
    // único (hasSavedReturn_) ainda reproduz o original.
    savedReturnPc_=s.pcC;
    hasSavedReturn_=true;
    if (s.pcC != 0) contextFrames_.push_back({s.nameA, s.pcC});
    const LoadResult loaded=loadMember(target);
    if (loaded==LoadResult::NotFound) {
        r.kind=VmStepKind::Halted;
        r.detail="LOAD_GAME falhou ao carregar membro "+target+
                 "; fim de script (FUN_00409c00 retorna 0 -> flag de fim)";
        return r;
    }
    if (loaded==LoadResult::NotAScript) {
        r.kind=VmStepKind::Halted;
        r.detail="LOAD_GAME: membro "+target+
                 " é nametable ou vazio, não um script executável; fim de script";
        return r;
    }
    // O loader deixa [0x1054] = buffer + bytecodeBase (entrada do membro);
    // o 0x24 não desvia para pcA/pcB — esses são endereços de loop (0x14),
    // usados só pelo 0x29. A execução retoma na entrada, guiada pelos
    // stores restaurados; pc_ já está na entrada após loadMember.
    r.nextPc=pc_;
    r.kind=VmStepKind::Executed;
    r.detail="LOAD_GAME slot "+std::to_string(unsigned(r.saveSlot))+" -> "+target+
             " (entrada "+hex16(uint16_t(pc_))+"; selector "+std::to_string(s.selector)+
             "); stores restaurados; loopA="+hex16(s.pcA)+" loopB="+hex16(s.pcB)+
             "; retorno 0x52 restaurado para "+s.nameA+
             " pcC="+hex16(s.pcC);
    return r;
}

ScriptVM::LoadResult ScriptVM::loadMember(const std::string& name) {
    auto loaded = memberLoader_(name);
    if(!loaded) return LoadResult::NotFound;
    if(loaded->isEmpty || loaded->isNameTable) return LoadResult::NotAScript;
    // Registros codificados já chegam decodificados em loaded->logical, com
    // as âncoras traduzidas; a VM executa a partir do buffer lógico.
    script_ = std::move(*loaded);
    currentMemberName_ = name;
    if(altActive_) altMemberName_ = name;
    else mainMemberName_ = name;
    // Entrada: a primeira instrução do membro = o início do payload do
    // primeiro registro. Para um primeiro registro plain é o próprio
    // bytecodeBase (o "magic" do registro é o cabeçalho da primeira
    // instrução — ex.: TITLE começa com 0x70 PHONE_WINDOW "today the
    // [lottery..."); para um primeiro registro codificado é após o magic
    // (+ chave XOR). NÃO é a âncora 0: membros reais têm anchors[0] != 0
    // (TITLE 0xb8, MENU 0x147, GLBL2 0x276, MAYUMI 0x306) — a tabela de
    // âncoras lista pontos de entrada de eventos, e os bytes antes da
    // âncora 0 são código real (setup/intro). Entrar pela âncora 0 faz
    // MAYUMI.DAT entrar em loop (limite-5000) em vez de chegar ao
    // 0x52 -> 701. O loader original (FUN_00409c00) define PC = buffer +
    // bytecodeBase, que coincide com o início do payload para primeiros
    // registros plain.
    size_t entry = size_t(script_.logicalBase);
    if (!script_.records.empty()) {
        const auto& rec0 = script_.records[0];
        entry = rec0.fileOffset + (rec0.mode == "plain" ? 0
                   : rec0.mode == "xor" ? 3 : 2);
    }
    pc_ = entry;
    return LoadResult::Ok;
}

VmStep ScriptVM::step(bool skipUi) {
    VmStep r = stepImpl(skipUi);
    // Auditoria TurnEnd (relatorio §28): 99 opcodes conferidos contra
    // os pseudos. 76 põem op=-1 incondicionalmente, 16 condicionalmente
    // (ramo já resolvido no kind/detalhe do passo) e 7 nunca
    // (0x32/0x35/0x3b/0x60/0x83/0x8a/0xa6). UiWait/Error não executaram
    // o handler no host, logo não encerram turno.
    static const uint8_t kNever[] = {0x32,0x35,0x3b,0x60,0x83,0x8a,0xa6};
    static const uint8_t kConditional[] = {0x15,0x18,0x19,0x23,0x24,
        0x36,0x3a,0x3c,0x64,0x65,0x67,0x70,0x71,0x76,0x90,0xad};
    auto inList=[&](const uint8_t* list, size_t n){
        for(size_t i=0;i<n;++i) if(list[i]==r.opcode) return true;
        return false;
    };
    const bool executed = r.kind!=VmStepKind::UiWait &&
                          r.kind!=VmStepKind::Error &&
                          r.kind!=VmStepKind::Halted;
    if(executed && !inList(kNever,sizeof(kNever)) &&
       !inList(kConditional,sizeof(kConditional))) {
        r.turnEnd=true;
        if(r.kind==VmStepKind::Executed) r.kind=VmStepKind::TurnEnd;
    } else if(executed && r.opcode==0x76 &&
              r.detail.find("flag4 ativo")!=std::string::npos) {
        // 0x76 FLAG[4]!=0: flush + op=-1 direto (FUN_0040d1b0).
        r.turnEnd=true;
        if(r.kind==VmStepKind::Executed) r.kind=VmStepKind::TurnEnd;
    } else if(executed && r.opcode==0x90 && r.render &&
              r.render->mode==0 && r.render->body.size()>2 &&
              r.render->body[2]==8) {
        // 0x90 modo 0 submodo 8: único ramo do FUN_0040d710 com op=-1.
        r.turnEnd=true;
        if(r.kind==VmStepKind::Executed) r.kind=VmStepKind::TurnEnd;
    } else if(executed && r.opcode==0xad &&
              r.uiTrace.find("path=sync_poll")!=std::string::npos) {
        // 0xad síncrono põe op=-1; estado 5 não (FUN_0040e7b0).
        r.turnEnd=true;
        if(r.kind==VmStepKind::Executed) r.kind=VmStepKind::TurnEnd;
    } else if(r.kind==VmStepKind::TurnEnd) {
        r.turnEnd=true;
    }
    return r;
}

VmStep ScriptVM::stepImpl(bool skipUi) {
    const auto& b = codeBytes();
    VmStep r; r.pc = pc_; r.stackDepth = returns_.size(); r.member = currentMemberName_;
    // Sufixo comum do uiTrace: estado relevante para a cadeia do slot 2 no
    // momento do poll/teste (antes do salto), sem timestamp (replay).
    auto uiSuffix = [&]() {
        return " bit239=" + std::to_string(sysvar1Bit(239) ? 1 : 0) +
               " bit250=" + std::to_string(sysvar1Bit(250) ? 1 : 0) +
               " var230=" + std::to_string(vars_[230]) +
               " display88=" + std::to_string(displayMode88_) +
               " queue_left=" + std::to_string(inputsRemaining());
    };
    auto uiHead = [&](const char* kind) {
        return std::string("kind=") + kind + " member=" +
               (currentMemberName_.empty() ? std::string("-") : currentMemberName_) +
               " pc=" + hex16(uint16_t(r.pc)) +
               " opcode=0x" + hex16(r.opcode).substr(2);
    };
    if (pc_ >= b.size()) { r.kind=VmStepKind::Error; r.detail="PC fora do membro"; return r; }
    r.opcode=b[pc_];
    if (r.opcode==0xff) { r.kind=VmStepKind::Halted; r.detail="FF encerra o script"; return r; }
    if (pc_+1>=b.size()) { r.kind=VmStepKind::Error; r.detail="opcode truncado em EOF"; return r; }
    size_t header=2; uint16_t len=b[pc_+1];
    if (b[pc_+1]&0x80) {
        if(pc_+2>=b.size()) { r.kind=VmStepKind::Error; r.detail="operando u16 truncado"; return r; }
        len=uint16_t(((uint16_t(b[pc_+1])<<8)|b[pc_+2])&0x7fff); header=3;
    }
    r.bodyLength=len;
    if (len>b.size()-(pc_+header)) { r.kind=VmStepKind::Error; r.detail="corpo da instrução truncado"; return r; }
    const size_t next=pc_+header+len;
    r.nextPc=next;
    if(r.opcode==0x2b) {
        if(len<2) { r.kind=VmStepKind::Error; r.detail="CALL_EVENT sem índice de âncora"; return r; }
        const size_t anchor=(size_t(b[pc_+header])<<8)|b[pc_+header+1];
        if(anchor>=script_.anchors.size()) { r.kind=VmStepKind::Error; r.detail="CALL_EVENT aponta para âncora inválida"; return r; }
        if(returns_.size()>=kMaxStackDepth) { r.kind=VmStepKind::Error; r.detail="CALL_EVENT excede a profundidade máxima de segurança"; return r; }
        returns_.push_back(next);
        pc_=anchorPc(anchor);
        r.nextPc=pc_; r.stackDepth=returns_.size(); r.detail="CALL anchor="+std::to_string(anchor);
        return r;
    }
    if(r.opcode==0x28) {
        if(len<2) { r.kind=VmStepKind::Error; r.detail="JUMP_ANCHOR sem índice u16"; return r; }
        const size_t anchor=readBe16(b,pc_+header);
        if(anchor>=script_.anchors.size()) {
            r.kind=VmStepKind::Error; r.detail="JUMP_ANCHOR aponta para âncora inválida"; return r;
        }
        pc_=anchorPc(anchor);
        r.nextPc=pc_; r.detail="JUMP anchor="+std::to_string(anchor);
        return r;
    }
    if(r.opcode==0x2a) {
        if(len<5) { r.kind=VmStepKind::Error; r.detail="IF_RANDOM_CMP_JUMP requer divisor, modo, limite e âncora"; return r; }
        const size_t p=pc_+header;
        const uint8_t divisor=b[p], mode=b[p+1], threshold=b[p+2];
        if(divisor==0) { r.kind=VmStepKind::Error; r.detail="IF_RANDOM_CMP_JUMP com divisor zero"; return r; }
        const size_t anchor=readBe16(b,p+3);
        const uint32_t value=uint32_t(nextRand15())%divisor;
        const bool branch=mode==0 ? value<threshold : mode==1 ? value==threshold : value>threshold;
        if(branch) {
            if(anchor>=script_.anchors.size()) { r.kind=VmStepKind::Error; r.detail="IF_RANDOM_CMP_JUMP aponta para âncora inválida"; return r; }
            pc_=anchorPc(anchor);
            r.nextPc=pc_;
            r.detail="IF_RANDOM_CMP_JUMP rand="+std::to_string(value)+" passou; branch anchor="+std::to_string(anchor);
        } else {
            pc_=next;
            r.detail="IF_RANDOM_CMP_JUMP rand="+std::to_string(value)+" falso";
        }
        return r;
    }
    if(r.opcode==0x24) {
        if(len<3) { r.kind=VmStepKind::Error; r.detail="LOAD_GAME requer os operandos P/A/B/C"; return r; }
        const size_t p=pc_+header;
        const uint8_t page=b[p], position=b[p+1], endFlag=b[p+2];
        r.saveSlot=uint8_t((unsigned(page+0x54u)*3u+position)&0xffu);
        r.saveEndsTurn=endFlag!=0;
        if(!saveLoader_) {
            r.kind=VmStepKind::SaveLoadRequest;
            r.detail="LOAD_GAME solicita slot "+std::to_string(r.saveSlot)+
                     (r.saveEndsTurn ? "; após ler SAVE, encerra o turno" : "; após ler SAVE, restaura contexto")+
                     "; serviço SAVE não conectado";
            return r;
        }
        auto loaded=saveLoader_(r.saveSlot);
        if(!loaded) {
            r.kind=VmStepKind::Error;
            r.detail="LOAD_GAME não leu o slot "+std::to_string(r.saveSlot)+
                     " do SAVE (arquivo ausente, truncado ou slot inválido)";
            return r;
        }
        // FUN_0040a980 restaura os stores (sem FLAG — ver restoreSaveState)
        // e só depois decide o turno: com C!=0 encerra sem carregar membro.
        restoreSaveState(*loaded);
        if(r.saveEndsTurn) {
            pc_=next;
            r.nextPc=pc_;
            r.kind=VmStepKind::TurnEnd;
            r.detail="LOAD_GAME slot "+std::to_string(r.saveSlot)+
                     ": stores restaurados; encerra o turno (C!=0); membro não carregado";
            return r;
        }
        return applyLoadedSlot(*loaded, r);
    }
    if(r.opcode==0x18 || r.opcode==0x19) {
        if(len<2) { r.kind=VmStepKind::Error; r.detail="LOAD_PAGE requer índice e nome de recurso"; return r; }
        const size_t p=pc_+header;
        r.pageIndex=b[p];
        for(size_t i=1;i<std::min<size_t>(len,9);++i) {
            const uint8_t ch=b[p+i];
            if(ch==0 || ch=='\r' || ch==' ') break;
            r.contextMember.push_back(static_cast<char>(ch));
        }
        if(r.contextMember.empty()) { r.kind=VmStepKind::Error; r.detail="LOAD_PAGE sem nome de recurso"; return r; }
        // FUN_0040a430/0040a4e0: carrega/decodifica a página, põe o
        // opcode corrente em -1 e retorna 1; o dispatcher avança o PC
        // para a próxima instrução. É fim de turno, não parada: o
        // runtime resolve o pedido (ResourceService) e o próximo turno
        // retoma em next. Sem resolução, o pedido fica registrado.
        pc_=next;
        r.nextPc=pc_;
        r.kind=VmStepKind::TurnEnd;
        r.detail=std::string(r.opcode==0x18 ? "LOAD_PAGE_EN" : "LOAD_PAGE_DE")+
                 " page="+std::to_string(r.pageIndex)+" resource="+r.contextMember+
                 "; encerra o turno (op=-1)";
        return r;
    }
    if(r.opcode==0x23) {
        if(len<3) { r.kind=VmStepKind::Error; r.detail="SAVE_GAME requer os operandos P/A/B/C"; return r; }
        const size_t p=pc_+header;
        const uint8_t page=b[p], position=b[p+1], dialogFlag=b[p+2];
        r.saveSlot=uint8_t((unsigned(page+0x54u)*3u+position)&0xffu);
        r.saveShowsDialog=dialogFlag==0;
        if(!saveWriter_) {
            r.kind=VmStepKind::SaveWriteRequest;
            r.detail="SAVE_GAME solicita gravação no slot "+std::to_string(r.saveSlot)+
                     (r.saveShowsDialog ? "; mostra confirmação após salvar" : "; sem confirmação")+
                     "; serviço SAVE não conectado";
            return r;
        }
        const SaveGameSlot snap=snapshotSaveState();
        // FUN_0040a6b0 não chama FUN_00409f70: o 0x23 grava só o slot
        // do SAVE, nunca o END (ver save_service.hpp).
        if(!saveWriter_(r.saveSlot, snap)) {
            r.kind=VmStepKind::Error;
            r.detail="SAVE_GAME falhou ao gravar o slot "+std::to_string(r.saveSlot)+
                     "; arquivo original preservado";
            return r;
        }
        if(!r.saveShowsDialog) {
            // FUN_0040a6b0: C!=0 põe o opcode corrente em -1 após salvar
            // (não é a flag de fim [0x1048]); o dispatcher já avançou o
            // PC para a próxima instrução e o próximo turno retoma dali.
            pc_=next;
            r.nextPc=pc_;
            r.kind=VmStepKind::TurnEnd;
            r.detail="SAVE_GAME slot "+std::to_string(r.saveSlot)+
                     " gravado; encerra o turno (C!=0)";
            return r;
        }
        pc_=next;
        r.detail="SAVE_GAME slot "+std::to_string(r.saveSlot)+
                 " gravado (backup + substituição atômica); END não escrito pelo 0x23"+
                 "; mostra confirmação após salvar";
        return r;
    }
    if(r.opcode==0x17) {
        if(len<1) { r.kind=VmStepKind::Error; r.detail="DISPLAY_STATE_17 requer um byte"; return r; }
        uint8_t mode=b[pc_+header];
        if(mode==1) mode=3;
        displayMode88_=mode;
        displayFlag28_=(mode==0);
        pc_=next;
        r.detail="display[0x88] <- "+std::to_string(mode)+", display[0x28] <- "+
                 (displayFlag28_ ? "1" : "0");
        return r;
    }

    // ---- Opcodes de desenho (Fase H): a VM decodifica os operandos
    // fiéis ao handler e emite RenderRequest; quem desenha é o
    // RenderService. TurnEnd onde o pseudo põe [0x1044]=-1.
    {
        auto resolveVar=[&](uint16_t value, int& out) -> bool {
            if(value&0x8000) {
                const size_t index=value&0x7fff;
                if(index>=vars_.size()) return false;
                out=vars_[index];
            } else out=value;
            return true;
        };
        auto emit=[&](RenderKind kind, bool turnEnd, const std::string& detail) {
            RenderRequest req;
            req.kind=kind;
            req.body.assign(b.begin()+pc_+header, b.begin()+pc_+header+len);
            r.render=req;
            pc_=next; r.nextPc=pc_;
            if(turnEnd) r.kind=VmStepKind::TurnEnd;
            r.detail=detail;
            return r;
        };
        const size_t p=pc_+header;
        if(r.opcode==0x30) return emit(RenderKind::ClearScreens,true,
            "CLEAR_SCREENS (FUN_00406b70+004105a0); encerra o turno (op=-1)");
        if(r.opcode==0x31 || r.opcode==0x34) {
            auto step=emit(RenderKind::ShowBg,true,
                std::string(r.opcode==0x31?"SHOW_BG_ON":"SHOW_BG_OFF")+
                " display[0x1824]="+std::to_string(r.opcode==0x31?1:0)+
                "; encerra o turno (op=-1)");
            step.render->mode=r.opcode==0x31?1:0;
            return step;
        }
        if(r.opcode==0x32) return emit(RenderKind::PaletteFadeBlack,false,
            "PALETTE_FADE_BLACK: paleta 1..254 preta (FUN_0040aee0)");
        if(r.opcode==0x35) return emit(RenderKind::RefreshDisplay,false,
            "REFRESH_DISPLAY (FUN_004107b0)");
        if(r.opcode==0x33) {
            // FUN_0040af40: nome, byte flags, [x/y u16BE se flags&2];
            // FUN_00413260(display,nome,x,y,flags&1,flags): camada
            // flags&1, origem f1/f2 somada só sem flags&2 (FUN_00402e80).
            auto [name,used]=readMemberName(b,p,len);
            if(name.empty() || used>=len) {
                r.kind=VmStepKind::Error;
                r.detail="SPRITE_LOAD_CGR sem nome/flags válidos"; return r;
            }
            const uint8_t flags=b[p+used];
            int x=0,y=0;
            if(flags&2) {
                if(used+5>len) { r.kind=VmStepKind::Error;
                    r.detail="SPRITE_LOAD_CGR flags&2 sem x/y"; return r; }
                x=readBe16(b,p+used+1); y=readBe16(b,p+used+3);
            }
            auto step=emit(RenderKind::SpriteLoad,true,
                "SPRITE_LOAD_CGR "+name+" flags="+std::to_string(flags)+
                " camada="+std::to_string(flags&1)+
                ((flags&2)?" xy="+std::to_string(x)+","+std::to_string(y)
                          :" xy=origem")+
                "; encerra o turno (op=-1)");
            step.render->name=name; step.render->flags=flags;
            step.render->x=x; step.render->y=y;
            return step;
        }
        if(r.opcode==0x36) {
            // FUN_0040b070: frame de 16 B (subop,b2,b3,op#1..op#4,
            // b4,op#5,op#6) ou 22 B com s1/s2/s3. op#1/op#5 alinhados
            // &~7 no prólogo. b2=índice transparente, b3=superfície
            // origem, b4=superfície destino (instalador 0x410c70,
            // docs/pseudos_parciais.md). Subops síncronos (0,2,6-9,
            // 0x1d) caem no epílogo 0x40b8fc ([VM+0x1044]=-1:
            // TurnEnd); sub 1 e 0x14-0x20 (exceto 0x1d) só instalam
            // o efeito e retornam com [VM+0x1044]=0x36 — a VM fica
            // congelada até o stepper (0x410d40) concluir. O port
            // aplica o estado final de imediato, mas não finge o
            // TurnEnd: o passo é Executed.
            if(len<16) { r.kind=VmStepKind::Error;
                r.detail="DISPLAY_GROUP_CMD frame menor que 16 B"; return r; }
            RenderRequest req; req.kind=RenderKind::DisplayGroup;
            req.mode=b[p]; req.b2=b[p+1]; req.b3=b[p+2]; req.b4=b[p+11];
            const size_t offs[6]={3,5,7,9,12,14};
            for(int i=0;i<6;++i) {
                if(!resolveVar(readBe16(b,p+offs[i]),req.ops[i])) {
                    r.kind=VmStepKind::Error;
                    r.detail="referência VAR inválida em DISPLAY_GROUP_CMD";
                    return r;
                }
            }
            req.ops[0]&=~7; req.ops[4]&=~7;
            if(len>=22) {
                for(int i=0;i<3;++i)
                    if(!resolveVar(readBe16(b,p+16+2*i),req.extra[i])) {
                        r.kind=VmStepKind::Error;
                        r.detail="referência VAR inválida em DISPLAY_GROUP_CMD extra";
                        return r;
                    }
            }
            req.body.assign(b.begin()+p,b.begin()+p+len);
            r.render=req; pc_=next; r.nextPc=pc_;
            const bool asyncFx = req.mode==1 ||
                (req.mode>=0x14 && req.mode<=0x20 && req.mode!=0x1d);
            r.kind=asyncFx ? VmStepKind::Executed : VmStepKind::TurnEnd;
            r.detail="DISPLAY_GROUP_CMD sub=0x"+hex16(uint16_t(req.mode)).substr(2)+
                " b2="+std::to_string(req.b2)+" b3="+std::to_string(req.b3)+
                " b4="+std::to_string(req.b4)+
                " ops="+std::to_string(req.ops[0])+","+std::to_string(req.ops[1])+
                ","+std::to_string(req.ops[2])+","+std::to_string(req.ops[3])+
                ","+std::to_string(req.ops[4])+","+std::to_string(req.ops[5])+
                (len>=22?" extra="+std::to_string(req.extra[0])+","+
                    std::to_string(req.extra[1])+","+std::to_string(req.extra[2])
                        :"")+
                (asyncFx ? "; efeito assíncrono instalado (op=0x36, stepper)"
                         : "; encerra o turno (op=-1)");
            return r;
        }
        if(r.opcode==0x38 || r.opcode==0x16 || r.opcode==0xa3 ||
           r.opcode==0x84 || r.opcode==0x87) {
            auto [name,used]=readMemberName(b,p,len);
            (void)used;
            if(name.empty()) { r.kind=VmStepKind::Error;
                r.detail="opcode de desenho sem nome de membro"; return r; }
            const RenderKind kind=r.opcode==0x38?RenderKind::FxTableLoad:
                r.opcode==0x16?RenderKind::ShowPageMember:
                r.opcode==0xa3?RenderKind::OverlayMember:
                r.opcode==0x84?RenderKind::GroupPageName:
                               RenderKind::ChoiceItemNames;
            const char* label=r.opcode==0x38?"MRS_FX_TABLE_LOAD":
                r.opcode==0x16?"SHOW_PAGE_MEMBER":
                r.opcode==0xa3?"SHOW_OVERLAY_MEMBER":
                r.opcode==0x84?"GROUP_PAGE_NAME":"CHOICE_ITEM_NAMES";
            auto step=emit(kind,true,std::string(label)+" "+name+
                "; encerra o turno (op=-1)");
            step.render->name=name;
            return step;
        }
        if(r.opcode==0x39) return emit(RenderKind::FxRenderPass,true,
            "MRS_FX_RENDER_PASS (FUN_00402d00); encerra o turno (op=-1)");
        if(r.opcode==0x3b) {
            if(len<3) { r.kind=VmStepKind::Error;
                r.detail="ANIM_START requer id/dx/dy"; return r; }
            auto step=emit(RenderKind::AnimStart,false,
                "ANIM_START id="+std::to_string(b[p])+
                " dx="+std::to_string(int(int8_t(b[p+1])))+
                " dy="+std::to_string(int(int8_t(b[p+2]))));
            step.render->mode=b[p];
            step.render->x=int(int8_t(b[p+1]));
            step.render->y=int(int8_t(b[p+2]));
            return step;
        }
        if(r.opcode==0x3c) {
            // FUN_0040bd10: mode,v,b2,b3,b4; RGB=(b3,b4,b2)
            // (4133f0 grava R,G,B nessa ordem); v==0 e mode!=4 -> 0xf7;
            // modos 0,1,2,3,5 põem op=-1; 4 e 6 não.
            if(len<5) { r.kind=VmStepKind::Error;
                r.detail="FADE_CTRL requer 5 bytes"; return r; }
            const int mode=b[p];
            int v=b[p+1]; if(v==0 && mode!=4) v=0xf7;
            const bool turnEnd=mode==0||mode==1||mode==2||mode==3||mode==5;
            auto step=emit(RenderKind::FadeCtrl,turnEnd,
                "FADE_CTRL mode="+std::to_string(mode)+
                " v="+std::to_string(v)+
                " rgb="+std::to_string(b[p+4]*17)+","+
                std::to_string(b[p+3]*17)+","+std::to_string(b[p+2]*17)+
                (turnEnd?"; encerra o turno (op=-1)":""));
            step.render->mode=mode; step.render->color=v;
            step.render->ops={b[p+2],b[p+3],b[p+4],0,0,0};
            return step;
        }
        if(r.opcode==0x90) {
            if(len<1) { r.kind=VmStepKind::Error;
                r.detail="BG_FRAME_CTRL requer mode"; return r; }
            if(b[p]==1) {
                if(len<9) { r.kind=VmStepKind::Error;
                    r.detail="BG_FRAME_CTRL mode1 requer 4 u16"; return r; }
                auto step=emit(RenderKind::BgFrameCtrl,true,
                    "BG_FRAME_CTRL mode=1 frame="+std::to_string(readBe16(b,p+1))+
                    ","+std::to_string(readBe16(b,p+3))+","+
                    std::to_string(readBe16(b,p+5))+","+
                    std::to_string(readBe16(b,p+7))+"; encerra o turno (op=-1)");
                step.render->mode=1;
                step.render->x=readBe16(b,p+1); step.render->y=readBe16(b,p+3);
                step.render->w=readBe16(b,p+5); step.render->h=readBe16(b,p+7);
                return step;
            }
            auto step=emit(RenderKind::BgFrameCtrl,false,
                "BG_FRAME_CTRL mode="+std::to_string(b[p])+
                " (FUN_0040d710, sem pseudo)");
            step.render->mode=b[p];
            return step;
        }
        if(r.opcode==0x12 || r.opcode==0xa2) {
            // 0x12 FUN_0040a050: 3 u16 deref + h=0x3c fixo, camada de
            // texto. 0xa2 FUN_0040e040: 4 u16 crus, h alinhado >>4<<4,
            // camada overlay. Ambos só registram o retângulo de
            // captura no objeto (FUN_004022d0) e põem op=-1.
            if(len<(r.opcode==0x12?6u:8u)) { r.kind=VmStepKind::Error;
                r.detail="CAPTURE_BG requer retângulo"; return r; }
            int vals[4]={0,0,0,0x3c};
            for(int i=0;i<(r.opcode==0x12?3:4);++i) {
                if(r.opcode==0x12) {
                    if(!resolveVar(readBe16(b,p+2*i),vals[i])) {
                        r.kind=VmStepKind::Error;
                        r.detail="referência VAR inválida em CAPTURE_TEXT_BG";
                        return r;
                    }
                } else vals[i]=readBe16(b,p+2*i);
            }
            if(r.opcode==0xa2) vals[3]=(vals[3]>>4)<<4;
            auto step=emit(r.opcode==0x12?RenderKind::CaptureTextBg
                                         :RenderKind::CaptureOverlayBg,true,
                std::string(r.opcode==0x12?"CAPTURE_TEXT_BG":"CAPTURE_OVERLAY_BG")+
                " rect="+std::to_string(vals[0])+","+std::to_string(vals[1])+
                ","+std::to_string(vals[2])+","+std::to_string(vals[3])+
                "; encerra o turno (op=-1)");
            step.render->x=vals[0]; step.render->y=vals[1];
            step.render->w=vals[2]; step.render->h=vals[3];
            return step;
        }
        if(r.opcode==0xa4) {
            if(len<1) { r.kind=VmStepKind::Error;
                r.detail="OVERLAY_ENABLE requer um byte"; return r; }
            auto step=emit(RenderKind::OverlayEnable,true,
                "OVERLAY_ENABLE "+std::to_string(b[p]!=0?1:0)+
                "; encerra o turno (op=-1)");
            step.render->mode=b[p]!=0?1:0;
            return step;
        }
        if(r.opcode==0xa5) {
            // FUN_0040e1e0: 6 u16BE crus + nome -> FUN_00402680.
            if(len<13) { r.kind=VmStepKind::Error;
                r.detail="OVERLAY_SUB_CONFIG requer 6 u16 + nome"; return r; }
            auto [name,used]=readMemberName(b,p+12,len-12);
            (void)used;
            auto step=emit(RenderKind::OverlaySubConfig,true,
                "OVERLAY_SUB_CONFIG "+name+"; encerra o turno (op=-1)");
            step.render->name=name;
            for(int i=0;i<6;++i) step.render->ops[i]=readBe16(b,p+2*i);
            return step;
        }
    }
    // ---- Opcodes de áudio (Fase I): pseudos 0x40c810 (0x60),
    // 0x40c830 (0x61), 0x40c930 (0x62), 0x40c990 (0x63), 0x40c9c0
    // (0x64), 0x40cc30 (0x65), 0x40ccf0 (0x66), 0x40cdf0 (0x67).
    // A VM emite AudioRequest; quem toca é o AudioService.
    if(r.opcode>=0x60 && r.opcode<=0x67) {
        const size_t p=pc_+header;
        AudioRequest req;
        req.body.assign(b.begin()+p,b.begin()+p+len);
        auto finish=[&](bool turnEnd, const std::string& detail) {
            r.audio=req; pc_=next; r.nextPc=pc_;
            if(turnEnd) r.kind=VmStepKind::TurnEnd;
            r.detail=detail;
            return r;
        };
        const bool midiGate = flags_[7]!=0 && flags_[10]==0;
        const bool pcmGate = flags_[14]!=0;
        if(r.opcode==0x60) {
            // FUN_00407220(midi,500) incondicional, sem op=-1.
            req.kind=AudioKind::MidiSetVolume; req.volume=500;
            return finish(false,"MIDI_SET_VOLUME volume=500 (constante do handler)");
        }
        if(r.opcode==0x61) {
            // Nome (FUN_00409d40) + 2 bytes; byte0==0 toca após abrir.
            auto [name,used]=readMemberName(b,p,len);
            if(name.empty() || used+2>len) {
                r.kind=VmStepKind::Error;
                r.detail="LOAD_MIDI sem nome/bytes válidos"; return r;
            }
            req.kind=AudioKind::MidiLoad; req.name=name;
            req.playNow=b[p+used]==0; req.enabled=midiGate;
            req.body.assign(b.begin()+p+used,b.begin()+p+len);
            return finish(true,"LOAD_MIDI "+name+
                " play="+(req.playNow?"1":"0")+
                " gate="+(midiGate?"on":"off")+
                "; encerra o turno (op=-1)");
        }
        if(r.opcode==0x62) {
            req.kind=AudioKind::MidiPlay; req.enabled=midiGate;
            return finish(true,std::string("PLAY_MIDI gate=")+
                (midiGate?"on":"off")+"; encerra o turno (op=-1)");
        }
        if(r.opcode==0x63) {
            req.kind=AudioKind::MidiStop;
            return finish(true,"STOP_MIDI; encerra o turno (op=-1)");
        }
        if(r.opcode==0x64) {
            // Nome + 7 bytes: byte0==0 toca já, byte5=DAT+0xc8,
            // byte6=slot (handle em this+0x10a0+slot*4). Sem gate
            // PCM: só op=-1. Slot ocupado com PCM tocando: para e
            // libera antes de carregar (registado no pedido).
            auto [name,used]=readMemberName(b,p,len);
            if(name.empty() || used+7>len) {
                r.kind=VmStepKind::Error;
                r.detail="WAV_LOAD sem nome/7 bytes válidos"; return r;
            }
            req.kind=AudioKind::WavLoad; req.name=name;
            req.playNow=b[p+used]==0;
            req.loopByte=b[p+used+5]; req.slot=b[p+used+6];
            req.enabled=pcmGate;
            req.body.assign(b.begin()+p+used,b.begin()+p+used+7);
            const bool replaced=wavSlotLoaded_[uint8_t(req.slot)];
            if(pcmGate) wavSlotLoaded_[uint8_t(req.slot)]=true;
            // TurnEnd: load-only, gate off, falha, ou loopByte==0.
            // Sucesso com loopByte!=0 retorna sem op=-1 (pseudo).
            const bool turnEnd=!pcmGate || !req.playNow ||
                               !audioPlayOk_ || req.loopByte==0;
            return finish(turnEnd,"WAV_LOAD "+name+
                " slot="+std::to_string(req.slot)+
                " play="+(req.playNow?"1":"0")+
                " loop="+std::to_string(req.loopByte)+
                " gate="+(pcmGate?"on":"off")+
                (replaced?" substitui_slot=1":"")+
                (turnEnd?"; encerra o turno (op=-1)":""));
        }
        if(r.opcode==0x65) {
            // 6 bytes: byte4=DAT+0xc8, byte5=slot. Só toca com gate
            // PCM e handle presente; sucesso+loop!=0 sem op=-1.
            if(len<6) { r.kind=VmStepKind::Error;
                r.detail="WAV_PLAY requer 6 bytes"; return r; }
            req.kind=AudioKind::WavPlay;
            req.loopByte=b[p+4]; req.slot=b[p+5]; req.enabled=pcmGate;
            const bool loaded=wavSlotLoaded_[uint8_t(req.slot)];
            const bool turnEnd=!(pcmGate && loaded && audioPlayOk_ &&
                                 req.loopByte!=0);
            return finish(turnEnd,"WAV_PLAY slot="+
                std::to_string(req.slot)+
                " loop="+std::to_string(req.loopByte)+
                " gate="+(pcmGate?"on":"off")+
                " carregado="+(loaded?"1":"0")+
                (turnEnd?"; encerra o turno (op=-1)":""));
        }
        if(r.opcode==0x66) {
            // SE_SETUP: PCM ocupado -> PC-=2 + op=-1 + ret 0 (retry
            // no próximo turno; é a espera real do engine). Nome
            // exige prefixo "SE" salvo FLAG[4]; gate FLAG[14];
            // guarda pendente [0x1094] e prepara o PCM (0x40ce60).
            if(pcmBusy_) {
                r.kind=VmStepKind::TurnEnd;
                r.nextPc=pc_;
                r.detail="SE_SETUP espera: PCM ocupado (retry, PC-=2)";
                return r;
            }
            auto [name,used]=readMemberName(b,p,len);
            if(name.empty() || used+1>len) {
                r.kind=VmStepKind::Error;
                r.detail="SE_SETUP sem nome/byte válidos"; return r;
            }
            req.kind=AudioKind::SeSetup; req.name=name; req.enabled=pcmGate;
            req.body.assign(b.begin()+p+used,b.begin()+p+len);
            const bool prefixOk=name.size()>=2 && name[0]=='S' && name[1]=='E';
            if(!prefixOk && flags_[4]==0) {
                pendingSeName_.clear(); req.enabled=false;
                return finish(true,"SE_SETUP "+name+
                    " rejeitado: sem prefixo SE e FLAG[4]=0"+
                    "; encerra o turno (op=-1)");
            }
            if(pcmGate) pendingSeName_=name;
            return finish(true,"SE_SETUP "+name+
                " gate="+(pcmGate?"on":"off")+
                "; encerra o turno (op=-1)");
        }
        // 0x67 SE_START_POLL: gate + pendente -> DAT+0xc8=1 e
        // waveOutWrite; enfileirou (ret!=0) retorna sem op=-1 e
        // sem limpar o pendente; falha limpa e põe op=-1.
        req.kind=AudioKind::SeStart; req.name=pendingSeName_;
        req.loopByte=1; req.enabled=pcmGate && !pendingSeName_.empty();
        if(req.enabled && audioPlayOk_) {
            return finish(false,"SE_START_POLL "+req.name+
                " loop=1 enfileirado");
        }
        if(req.enabled && !audioPlayOk_) pendingSeName_.clear();
        return finish(true,"SE_START_POLL "+
            (req.name.empty()?std::string("(sem pendente)"):req.name)+
            " gate="+(pcmGate?"on":"off")+
            "; encerra o turno (op=-1)");
    }
    if(r.opcode==0x3a) {
        if(len<10) { r.kind=VmStepKind::Error; r.detail="PAGE_DRAW_RECTANGLE requer 10 bytes"; return r; }
        const size_t p=pc_+header;
        auto resolve=[&](uint16_t value, uint16_t& out, const char* field) -> bool {
            if(value&0x8000) {
                const size_t index=value&0x7fff;
                if(index>=vars_.size()) {
                    r.kind=VmStepKind::Error;
                    r.detail=std::string("referência VAR inválida em PAGE_DRAW_RECTANGLE.")+field;
                    return false;
                }
                out=vars_[index];
            } else out=value;
            return true;
        };
        const uint16_t encoded[4]={readBe16(b,p+2),readBe16(b,p+4),readBe16(b,p+6),readBe16(b,p+8)};
        for(size_t i=0;i<4;++i) {
            if(!resolve(encoded[i],lastRectangle_[i],i==0?"x":i==1?"y":i==2?"width":"height")) return r;
        }
        lastRectangleColor_=b[p];
        lastRectangleMode_=uint8_t(b[p+1]&3);
        lastRectangleFlags_=uint8_t(b[p+1]>>2);
        ++rectangleRequestCount_;
        // The original switch falls through from mode 2 into the auxiliary
        // rectangle routine (case 3). Record that second request, not pixels.
        if(lastRectangleMode_==2 || lastRectangleMode_==3) ++rectangleSecondaryCount_;
        {
            RenderRequest req; req.kind=RenderKind::Rectangle;
            req.mode=lastRectangleMode_; req.color=lastRectangleColor_;
            req.flags=lastRectangleFlags_;
            req.x=lastRectangle_[0]; req.y=lastRectangle_[1];
            req.w=lastRectangle_[2]; req.h=lastRectangle_[3];
            req.body.assign(b.begin()+p,b.begin()+p+len);
            r.render=req;
        }
        pc_=next; r.nextPc=pc_;
        // FUN_0040b9f0: modos 0,1,2 põem op=-1 (o 2 cai no 3 em
        // seguida); modo 3 não encerra o turno.
        if(lastRectangleMode_!=3) r.kind=VmStepKind::TurnEnd;
        r.detail="PAGE_DRAW_RECTANGLE mode="+std::to_string(lastRectangleMode_)+
                 " color="+std::to_string(lastRectangleColor_)+" flags="+std::to_string(lastRectangleFlags_)+
                 " rect="+std::to_string(lastRectangle_[0])+","+std::to_string(lastRectangle_[1])+","+
                 std::to_string(lastRectangle_[2])+","+std::to_string(lastRectangle_[3])+
                 (lastRectangleMode_!=3?"; encerra o turno (op=-1)":"");
        return r;
    }
    if(r.opcode==0xad) {
        if(len<7) { r.kind=VmStepKind::Error; r.detail="DEFINE_CLICK_HOTSPOT requer 7 bytes"; return r; }
        const size_t p=pc_+header;
        lastHotspotOperands_={readBe16(b,p),readBe16(b,p+2),readBe16(b,p+4)};
        lastHotspotMode_=b[p+6];
        ++hotspotRequestCount_;
        // Semântica real (FUN_0040e7b0 + FUN_00404550/FUN_004046f0, lidos):
        // os operandos NÃO são x/y. p1/p2 são âncoras de salto
        // (confirmar/cancelar), o 3º operando é a âncora da lista de itens
        // (FUN_00409dd0 = buffer+base+anchors[n]; itens de 15 bytes a partir
        // de âncora+2, ou seja, os corpos das instruções 0xae seguintes) e
        // o byte final é a CONTAGEM de itens. display[0x88]&4 escolhe o
        // caminho assíncrono estado 5 (FUN_004046f0); senão o poll síncrono
        // FUN_00404550: Enter/Espaço/clique esquerdo -> p1, Esc/clique
        // direito -> p2, hover sobre item -> âncora do item, senão retorna
        // 1 e o script segue para a sequência 0xae.
        const uint16_t p1=lastHotspotOperands_[0], p2=lastHotspotOperands_[1];
        const uint16_t listAnchor=lastHotspotOperands_[2];
        const unsigned itemCount=lastHotspotMode_;
        struct PollItem { uint16_t x1,y1,x2,y2,anchor,index; uint8_t type; };
        std::vector<PollItem> items;
        bool itemsOk = listAnchor < script_.anchors.size();
        if(itemsOk) {
            const size_t listPc = anchorPc(listAnchor) + 2;
            for(unsigned i=0;i<itemCount;++i) {
                const size_t q = listPc + size_t(i)*15;
                if(q+13 > b.size()) { itemsOk=false; break; }
                items.push_back({readBe16(b,q),readBe16(b,q+2),readBe16(b,q+4),
                                 readBe16(b,q+6),readBe16(b,q+8),readBe16(b,q+11),b[q+10]});
            }
        }
        auto eventValue = [&](uint8_t type, uint16_t index) -> int {
            if(type==0) return index<2048 ? ((sysvar1_[index/8]>>(index%8))&1) : 0;
            if(type==1) return index<2048 ? ((sysvar2_[index/8]>>(index%8))&1) : 0;
            if(type==2) return index<256 ? stats_[index] : 0;
            if(type==3) return index<256 ? vars_[index] : 0;
            return 0;
        };
        const bool state5 = (displayMode88_ & 4) != 0;
        const std::string pollHead = uiHead("input_poll") +
            " path=" + (state5 ? "state5" : "sync_poll") +
            " p1=" + std::to_string(p1) + " p2=" + std::to_string(p2) +
            " list_anchor=" + std::to_string(listAnchor) +
            " items=" + std::to_string(itemCount) +
            " items_ok=" + std::to_string(itemsOk ? 1 : 0);
        if(!inputQueueMode_) {
            pc_=next;
            r.detail="DEFINE_CLICK_HOTSPOT request x="+std::to_string(lastHotspotOperands_[0])+" y="+
                     std::to_string(lastHotspotOperands_[1])+" resource-ref="+
                     std::to_string(lastHotspotOperands_[2])+" mode="+std::to_string(lastHotspotMode_)+
                     " (UI pendente)";
            r.uiTrace = pollHead + " result=legacy_record" + uiSuffix();
            return r;
        }
        if(!itemsOk) {
            r.kind=VmStepKind::Error;
            r.detail="INPUT_POLL lista de itens inválida: list_anchor="+std::to_string(listAnchor)+
                     " items="+std::to_string(itemCount);
            r.uiTrace = pollHead + " result=items_invalid" + uiSuffix();
            return r;
        }
        // Exposição aditiva dos itens para host de controle: mesmo
        // hit-test/evento de baixo, sem tocar em trace nem semântica.
        currentPollItems_.clear();
        for(const auto& it : items) {
            PollItemInfo info;
            info.x1=it.x1; info.y1=it.y1; info.x2=it.x2; info.y2=it.y2;
            info.anchor=it.anchor; info.index=it.index; info.type=it.type;
            info.enabled = eventValue(it.type,it.index)!=0;
            currentPollItems_.push_back(info);
        }
        currentPollState5_ = state5;
        currentPollMember_ = r.member;
        currentPollPc_ = pc_;
        currentPollWaiting_ = inputIdx_ >= inputQueue_.size();
        if(inputIdx_ >= inputQueue_.size()) {
            r.kind=VmStepKind::UiWait;
            r.detail="INPUT_QUEUE_EXHAUSTED poll 0xad member="+r.member+
                     " pc="+hex16(uint16_t(pc_))+" p1="+std::to_string(p1)+
                     " p2="+std::to_string(p2)+" list_anchor="+std::to_string(listAnchor)+
                     " items="+std::to_string(itemCount)+
                     " path="+(state5?"state5":"sync_poll")+
                     "; fila esgotada, espera exata sem avanço";
            r.uiTrace = pollHead + " result=queue_exhausted input_idx=-1" + uiSuffix();
            return r;
        }
        const ScriptedInput in = inputQueue_[inputIdx_];
        r.inputConsumed = int(inputIdx_);
        ++inputIdx_;
        const bool hasPos = in.kind==InputKind::Hover || in.kind==InputKind::ClickLeft ||
                            in.kind==InputKind::ClickRight;
        if(hasPos) { clipMinX_=in.x; clipMinY_=in.y; mousePosSet_=true; }
        // Hit-test de item (FUN_00404920/FUN_00404970): PtInRect + evento.
        int hitItem=-1; int hitEvent=0;
        // Enter no estado 5 usa o hover do último MouseMove (a6).
        const bool enterHover = state5 && mousePosSet_ &&
            (in.kind==InputKind::KeyEnter || in.kind==InputKind::KeySpace);
        if(hasPos || enterHover) {
            const int hx = hasPos ? in.x : clipMinX_;
            const int hy = hasPos ? in.y : clipMinY_;
            for(size_t i=0;i<items.size();++i) {
                const auto& it=items[i];
                const bool inside = it.x1 < hx && hx < it.x2 && it.y1 < hy && hy < it.y2;
                if(inside && eventValue(it.type,it.index)!=0) {
                    hitItem=int(i); hitEvent=eventValue(it.type,it.index); break;
                }
            }
        }
        std::string result; int target=-1; bool fallthrough=false;
        if(!state5) {
            // FUN_00404550: teclas/botões têm prioridade sobre o hover.
            if(in.kind==InputKind::KeyEnter || in.kind==InputKind::KeySpace ||
               in.kind==InputKind::ClickLeft) { result="confirm_p1"; target=p1; }
            else if(in.kind==InputKind::KeyEscape || in.kind==InputKind::ClickRight) {
                result="cancel_p2"; target=p2;
            } else if(hitItem>=0) { result="hover_item"; target=items[hitItem].anchor; }
            else { result="hover_miss_fallthrough"; fallthrough=true; }
        } else {
            // Estado 5 assíncrono (FUN_004046f0 + conclusão extraída do
            // binário: LUp 403bb0/Enter 404190/RUp 403ec0/
            // Esc 404360, highlight XOR15 403930 sem som). Clique/Enter
            // sobre item salta p/ âncora do item; sem hover é
            // FALLTHROUGH (não confirma p1 — p1 é do poll síncrono e do
            // estado 4); Esc/clique direito sempre cancela p/ p2.
            if((in.kind==InputKind::ClickLeft || in.kind==InputKind::KeyEnter ||
                in.kind==InputKind::KeySpace) && hitItem>=0) {
                result="item_select"; target=items[hitItem].anchor;
            } else if(in.kind==InputKind::KeyEscape || in.kind==InputKind::ClickRight) {
                result="cancel_p2"; target=p2;
            } else if(in.kind==InputKind::Hover && hitItem>=0) {
                // No original o hover só faz highlight XOR15; na fila
                // determinística a entrada hover resolve a seleção.
                result="item_select"; target=items[hitItem].anchor;
            } else { result="miss_fallthrough"; fallthrough=true; }
        }
        std::string itemFields = " item=-1";
        if(hitItem>=0) {
            const auto& it=items[hitItem];
            itemFields = " item=" + std::to_string(hitItem) +
                " item_rect=" + std::to_string(it.x1)+","+std::to_string(it.y1)+"-"+
                std::to_string(it.x2)+","+std::to_string(it.y2) +
                " event_type=" + std::to_string(it.type) +
                " event_index=" + std::to_string(it.index) +
                " event_value=" + std::to_string(hitEvent);
        }
        r.uiTrace = pollHead +
            " input_idx=" + std::to_string(r.inputConsumed) +
            " input=" + inputKindName(in.kind) +
            (hasPos ? " input_xy=" + std::to_string(in.x)+","+std::to_string(in.y) : "") +
            (in.label.empty() ? "" : " label=" + in.label) +
            " result=" + result +
            " target_anchor=" + std::to_string(target) + itemFields +
            " mouse=" + std::to_string(clipMinX_)+","+std::to_string(clipMinY_) + uiSuffix();
        r.uiMatch = target>=0;
        if(result=="cancel_p2" && r.member=="MENU" && listAnchor==241 &&
           p1==242 && p2==243) {
            // Agenda -> menu (relatorio §40): o bit SYSVAR1 251 e a flag
            // "opcoes da agenda ja desenhadas" (MENU 0x3f5 seta apos
            // desenhar; entrada do MENU 0x213 limpa; 0x3c7 pula o desenho
            // se setado). Ao sair para o painel, a copia de fundo do menu
            // apaga as opcoes da tela, mas o retorno por TODAY'S ACTION
            // (ancora 7) nao passa pela limpeza da entrada: sem limpar a
            // flag aqui, o script pula o redesenho e a agenda volta sem
            // COLLEGE/ART LEARNING/PLEASURE. No original as opcoes
            // persistem (texto retido no WINCTX/paint); limpar a flag faz
            // o proprio script redesenha-las no retorno, mesmo resultado
            // visivel e clicavel.
            sysvar1_[31] = uint8_t(sysvar1_[31] & ~0x08);
        }
        if(fallthrough) {
            pc_=next; r.nextPc=pc_;
            r.detail="INPUT_POLL "+inputKindName(in.kind)+" sem item; segue para 0xae";
            return r;
        }
        if(target<0 || size_t(target)>=script_.anchors.size()) {
            r.kind=VmStepKind::Error;
            r.detail="INPUT_POLL alvo inválido anchor="+std::to_string(target);
            return r;
        }
        pc_=anchorPc(size_t(target)); r.nextPc=pc_;
        r.detail="INPUT_POLL "+inputKindName(in.kind)+" -> "+result+
                 " anchor="+std::to_string(target);
        return r;
    }
    if(r.opcode==0xae) {
        if(len<13) { r.kind=VmStepKind::Error; r.detail="MOUSE_REGION_MATCH requer 13 bytes"; return r; }
        const size_t p=pc_+header;
        const uint16_t x1=readBe16(b,p), y1=readBe16(b,p+2);
        const uint16_t x2=readBe16(b,p+4), y2=readBe16(b,p+6);
        const uint16_t anchor=readBe16(b,p+8);
        const uint8_t type=b[p+10];
        const uint16_t index=readBe16(b,p+11);
        if(inputQueueMode_ && !mousePosSet_) {
            // Sem mouse entregue ainda: esta espera consome a próxima
            // entrada posicional da fila; tecla não move o mouse.
            if(inputIdx_ >= inputQueue_.size() ||
               !(inputQueue_[inputIdx_].kind==InputKind::Hover ||
                 inputQueue_[inputIdx_].kind==InputKind::ClickLeft ||
                 inputQueue_[inputIdx_].kind==InputKind::ClickRight)) {
                r.kind=VmStepKind::UiWait;
                r.detail="INPUT_QUEUE_EXHAUSTED region 0xae member="+r.member+
                         " pc="+hex16(uint16_t(pc_))+
                         " rect="+std::to_string(x1)+","+std::to_string(y1)+"-"+
                         std::to_string(x2)+","+std::to_string(y2)+
                         " anchor="+std::to_string(anchor)+
                         "; sem entrada posicional na fila, espera exata sem avanço";
                r.uiTrace = uiHead("mouse_region") +
                    " rect="+std::to_string(x1)+","+std::to_string(y1)+"-"+
                    std::to_string(x2)+","+std::to_string(y2)+
                    " anchor="+std::to_string(anchor)+
                    " event_type="+std::to_string(type)+
                    " event_index="+std::to_string(index)+
                    " result=queue_exhausted input_idx=-1" + uiSuffix();
                return r;
            }
            const ScriptedInput in = inputQueue_[inputIdx_];
            r.inputConsumed = int(inputIdx_);
            ++inputIdx_;
            clipMinX_=in.x; clipMinY_=in.y; mousePosSet_=true;
        }
        if(mousePosSet_) {
            // Avaliação fiel a FUN_0040e8b0 (docs/pseudos/pseudo_0x40e8b0.c):
            // hit-test da região com o ponto do mouse ([0x1018]/[0x101c]) e,
            // dentro da região, teste do evento (tipo 0/1: bit SYSVAR1/2;
            // 2: STAT != 0; 3: VAR != 0). Em caso de match, salta para a
            // âncora do operando; senão, avança (o loop do script volta a
            // testar, como o jogo real faz a cada tick).
            const int ix = (int)x1 - (int)boundsOriginX_ < 0 ? 0 : (int)x1 - (int)boundsOriginX_;
            const int iy = (int)y1 - (int)boundsOriginY_ < 0 ? 0 : (int)y1 - (int)boundsOriginY_;
            const bool inside = (ix < (int)clipMinX_ && (int)clipMinX_ < (int)x2 &&
                                 iy < (int)clipMinY_ && (int)clipMinY_ < (int)y2);
            int ev=0;
            if(type==0) ev = index<2048 ? ((sysvar1_[index/8]>>(index%8))&1) : 0;
            else if(type==1) ev = index<2048 ? ((sysvar2_[index/8]>>(index%8))&1) : 0;
            else if(type==2) ev = index<256 ? stats_[index] : 0;
            else if(type==3) ev = index<256 ? vars_[index] : 0;
            const bool match = inside && ev!=0;
            r.uiMatch = match;
            r.uiTrace = uiHead("mouse_region") +
                " rect="+std::to_string(x1)+","+std::to_string(y1)+"-"+
                std::to_string(x2)+","+std::to_string(y2)+
                " anchor="+std::to_string(anchor)+
                " event_type="+std::to_string(type)+
                " event_index="+std::to_string(index)+
                " event_value="+std::to_string(ev)+
                " mouse="+std::to_string(clipMinX_)+","+std::to_string(clipMinY_)+
                " inside="+std::to_string(inside?1:0)+
                " match="+std::to_string(match?1:0)+
                " input_idx="+std::to_string(r.inputConsumed) + uiSuffix();
            if(match) {
                if(anchor>=script_.anchors.size()) { r.kind=VmStepKind::Error; r.detail="MOUSE_REGION_MATCH aponta para âncora inválida"; return r; }
                const uint16_t matchX=clipMinX_, matchY=clipMinY_;
                if(!inputQueueMode_ && mouseClickIdx_+1<mouseClicks_.size()) {
                    ++mouseClickIdx_;
                    clipMinX_=mouseClicks_[mouseClickIdx_].first;
                    clipMinY_=mouseClicks_[mouseClickIdx_].second;
                }
                pc_=anchorPc(anchor);
                r.nextPc=pc_;
                r.detail="MOUSE_REGION_MATCH mouse em ("+std::to_string(matchX)+","+std::to_string(matchY)+") na região; branch anchor="+std::to_string(anchor);
                return r;
            }
            pc_=next;
            r.detail="MOUSE_REGION_MATCH sem match (mouse fora da região ou evento falso); avança";
            return r;
        }
        if(!skipUi) {
            r.kind=VmStepKind::UiWait;
            r.detail="MOUSE_REGION_MATCH depende de posição/entrada do mouse";
            r.uiTrace = uiHead("mouse_region") + " result=ui_wait" + uiSuffix();
            return r;
        }
        pc_=next;
        r.detail="MOUSE_REGION_MATCH ignorado estruturalmente; branch/entrada não avaliados";
        r.uiTrace = uiHead("mouse_region") + " result=skip_ui" + uiSuffix();
        return r;
    }
    if(r.opcode==0x91) {
        // FUN_0040d820: FUN_0040eb40 desempilha; com pilha vazia o helper
        // não altera o PC (que já aponta para a próxima instrução) e o
        // handler põe op=-1 — fim de turno, não erro. O host pode
        // sobrescrever o PC pelo clique (estado 4) antes do próximo turno.
        if(returns_.empty()) {
            pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
            r.detail="VM_RETURN com pilha vazia; PC mantido na próxima instrução, encerra o turno (op=-1)";
            return r;
        }
        pc_=returns_.back(); returns_.pop_back(); r.nextPc=pc_; r.stackDepth=returns_.size(); r.detail="RETURN"; r.kind=VmStepKind::TurnEnd;
        return r;
    }
    if(r.opcode==0x13) {
        if(parentContextReturns_.empty()) {
            pc_=next;
            r.detail="POP_PARENT_CTX: pilha vazia; PC preservado pelo helper, instrução consumida";
        } else {
            pc_=parentContextReturns_.back();
            parentContextReturns_.pop_back();
            r.nextPc=pc_;
            r.detail="POP_PARENT_CTX: retorno restaurado; profundidade="+
                     std::to_string(parentContextReturns_.size());
        }
        r.stackDepth=returns_.size();
        return r;
    }
    if(r.opcode==0x94) {
        if(len<3) { r.kind=VmStepKind::Error; r.detail="VAR_SET_RANDOM requer mode/index/max"; return r; }
        const size_t p=pc_+header;
        const uint8_t mode=b[p], index=b[p+1], maximum=b[p+2];
        // MSVC CRT rand(): global state in the original process; this VM keeps
        // an isolated deterministic stream starting from the CRT default seed.
        const uint32_t value=uint32_t(nextRand15())%(uint32_t(maximum)+1u);
        if(mode==0) stats_[index]=uint8_t(value);
        else vars_[index]=uint16_t(value);
        pc_=next;
        r.detail=(mode==0 ? "STAT[" : "VAR[")+std::to_string(index)+"] random <- "+std::to_string(value);
        return r;
    }
    if(r.opcode==0x83 || r.opcode==0x89) {
        if(len<2) { r.kind=VmStepKind::Error; r.detail="SET_DISPLAY_FIELD_202C requer u16"; return r; }
        displayField202C_=readBe16(b,pc_+header);
        pc_=next;
        r.detail="display[0x202c] <- "+std::to_string(displayField202C_);
        return r;
    }
    if(r.opcode==0x72) {
        if(len<1) { r.kind=VmStepKind::Error; r.detail="WINDOW_SET_PHASE requer um byte"; return r; }
        windowPhase_=b[pc_+header]; pc_=next;
        r.detail="WINDOW_SET_PHASE <- "+std::to_string(windowPhase_);
        return r;
    }
    if(r.opcode==0x73) {
        if(len<1) { r.kind=VmStepKind::Error; r.detail="SET_TEXTSTYLE_ALL requer um byte"; return r; }
        const uint8_t style=b[pc_+header];
        textStyles_.fill(style); pc_=next;
        r.detail="SET_TEXTSTYLE_ALL <- "+std::to_string(style)+" (4 slots + display)";
        return r;
    }
    if(r.opcode==0x76) {
        if(flags_[4]==0) {
            winctxActive_=true; winctxPhoneMode_=true; windowPhase_=0;
            winctxText_=bodyTextField(b,pc_+header,len); ++winctxRegisterCount_;
            winctxBody_.assign(b.begin()+pc_+header,b.begin()+pc_+header+len);
            if(inputQueueMode_) {
                pc_=next;
                r.detail="PHONE_WINDOW_SOFT delega ao PHONE_WINDOW (handler retorna 1; janela registada)";
                r.uiTrace=uiHead("phone_soft")+" flag4=0 text="+
                    winctxText_+" result=window_registered"+uiSuffix();
                return r;
            }
            if(!skipUi) { r.kind=VmStepKind::UiWait; r.detail="PHONE_WINDOW_SOFT delega ao PHONE_WINDOW e aguarda UI"; return r; }
            pc_=next; r.detail="PHONE_WINDOW_SOFT delega ao PHONE_WINDOW (UI ignorada estruturalmente)";
            return r;
        }
        // FUN_00406b70 flushes the interactive window and all four text slots;
        // only the five text-style values are represented by this partial VM.
        textStyles_.fill(0); winctxActive_=false; pc_=next;
        r.detail="PHONE_WINDOW_SOFT flag4 ativo: flush representável dos estilos de janela";
        return r;
    }
    if(r.opcode==0x75) {
        if(len<3) { r.kind=VmStepKind::Error; r.detail="WINDOW_COLORTIMER requer três bytes"; return r; }
        const size_t p=pc_+header;
        const uint8_t color=b[p]==0 ? 0xf7 : b[p];
        displayTimer_=b[p+1];
        windowColorTimers_.fill(color);
        windowTimers_.fill(b[p+2]);
        pc_=next;
        r.detail="WINDOW_COLORTIMER color="+std::to_string(color)+" display-timer="+
                 std::to_string(displayTimer_)+" window-timer="+std::to_string(b[p+2])+" (4 slots)";
        return r;
    }
    if(r.opcode==0x80 || r.opcode==0x81) {
        if(len<1) { r.kind=VmStepKind::Error; r.detail="operação de janela requer índice de slot"; return r; }
        const uint8_t slot=b[pc_+header];
        if(slot>=4) { r.kind=VmStepKind::Error; r.detail="índice de slot de janela fora do intervalo 0..3"; return r; }
        if(r.opcode==0x80) { lastWindowFlush_=slot; ++windowFlushCount_; }
        else { lastWindowRedraw_=slot; ++windowRedrawCount_; }
        windowDrawn_[slot]=true;  // WINCTX+0x2c (alvo do flush do 0x85)
        {
            RenderRequest req;
            req.kind=r.opcode==0x80?RenderKind::WindowFlush
                                    :RenderKind::WindowRedraw;
            req.mode=slot;
            req.body.assign(b.begin()+pc_+header,b.begin()+pc_+header+len);
            r.render=req;
        }
        pc_=next;
        r.detail=(r.opcode==0x80 ? "WINCTX_FLUSH" : "WINDOW_REDRAW")+
                 std::string(" solicitado para slot ")+std::to_string(slot);
        return r;
    }
    if(r.opcode==0x88) {
        if(len<1) { r.kind=VmStepKind::Error; r.detail="GROUP_FLAG_D0 requer um byte"; return r; }
        groupFlagD0_=(b[pc_+header]==0); pc_=next;
        r.detail=std::string("GROUP_FLAG_D0 <- ")+(groupFlagD0_ ? "true" : "false");
        return r;
    }
    if(r.opcode==0x8a) {
        pc_=next; r.detail="NOP_SYNC_8A";
        return r;
    }
    if(r.opcode==0x95) {
        if(len<6) { r.kind=VmStepKind::Error; r.detail="MULTI_TARGET_WRITE requer seis bytes"; return r; }
        const size_t p=pc_+header;
        const uint8_t selector=b[p];
        const uint16_t start=readBe16(b,p+1), count=readBe16(b,p+3);
        const uint8_t value=b[p+5];
        // Seletores 0/1 escrevem nos bancos de bits SYSVAR1/SYSVAR2
        // (VM+0x04/VM+0x08, handler 0x40d960 -> FUN_00405440), nao em
        // bitsets separados: e assim que o script liga os bits de
        // evento dos itens de escolha (ex. SYSVAR2 200..203 na cena
        // 701). Limite dos bancos de bits e 2048; STAT/VAR, 256.
        if(size_t(start)+count>(selector<=1 ? 2048u : 256u)) {
            r.kind=VmStepKind::Error; r.detail="MULTI_TARGET_WRITE ultrapassa banco de estado"; return r;
        }
        if(selector<=1) {
            auto& bank=selector==0 ? sysvar1_ : sysvar2_;
            for(size_t i=0;i<count;++i) {
                const size_t bit=size_t(start)+i;
                const uint8_t mask=uint8_t(1u<<(bit&7));
                if(value) bank[bit>>3]|=mask;
                else bank[bit>>3]&=uint8_t(~mask);
            }
        } else if(selector==2 || selector==3) {
            for(size_t i=0;i<count;++i) {
                if(selector==2) stats_[size_t(start)+i]=value;
                else vars_[size_t(start)+i]=value;
            }
        } else {
            r.kind=VmStepKind::Error; r.detail="MULTI_TARGET_WRITE selector inválido"; return r;
        }
        pc_=next;
        r.detail=selector<=1 ? "MULTI_TARGET_WRITE SYSVAR"+std::to_string(selector+1)+"["+
                 std::to_string(start)+".."+std::to_string(size_t(start)+count)+") <- "+std::to_string(value) :
                 std::string(selector==2 ? "MULTI_TARGET_WRITE STAT[" : "MULTI_TARGET_WRITE VAR[")+ 
                 std::to_string(start)+".."+std::to_string(size_t(start)+count)+") <- "+std::to_string(value);
        return r;
    }
    if(r.opcode==0x53) {
        // FUN_0040c6d0, cravado no pseudo: mode 1 escreve
        // savebuf[index]=value sem refresh; mode 2 não toca na RAM
        // (commit-only); qualquer outro mode (incl. 0) faz refresh do
        // END (FUN_00409e00) antes de escrever — se o refresh falha,
        // op=-1 + [0x1048]=1 e o handler aborta SEM persistir. Em
        // todos os outros caminhos o handler termina com FUN_00409f70:
        // o END é (re)escrito a cada 0x53, não no SAVE_GAME. Não há
        // espera de UI em nenhum mode (o UiWait antigo do mode 0 era
        // invenção do port e foi removido).
        if(len<3) { r.kind=VmStepKind::Error; r.detail="SAVEBUF_WRITE_BYTE requer mode/index/value"; return r; }
        const size_t p=pc_+header;
        const uint8_t mode=b[p], index=b[p+1], value=b[p+2];
        const bool refreshNeeded = mode!=1 && mode!=2;
        bool refreshed=false;
        if(refreshNeeded && endLoader_) {
            refreshed=endLoader_(saveBuffer_);
            if(!refreshed) {
                pc_=next; r.nextPc=pc_;
                r.kind=VmStepKind::Halted;
                r.detail="SAVEBUF_WRITE_BYTE mode="+std::to_string(mode)+
                         ": refresh do END falhou (FUN_00409e00); aborta sem escrever nem persistir";
                if(inputQueueMode_)
                    r.uiTrace=uiHead("savebuf_write")+" mode="+std::to_string(mode)+
                        " index="+std::to_string(index)+" value="+std::to_string(value)+
                        " refresh=failed result=halted"+uiSuffix();
                return r;
            }
        }
        if(mode!=2) saveBuffer_[index]=value;
        const bool persisted = endWriter_ && endWriter_(saveBuffer_);
        pc_=next;
        r.detail="SAVEBUF_WRITE_BYTE mode="+std::to_string(mode)+
                 (refreshNeeded ? (endLoader_ ? " refresh=ok" : " refresh=sem-END-conectado") : " refresh=nao")+
                 (mode==2 ? " sem escrita na RAM (commit-only)"
                          : " SAVEBUF["+std::to_string(index)+"] <- "+std::to_string(value))+
                 (endWriter_ ? (persisted ? "; END persistido (FUN_00409f70)"
                                           : "; END não persistido (arquivo ausente, OPEN_EXISTING)")
                             : "; sem END conectado (só memória)");
        if(inputQueueMode_)
            r.uiTrace=uiHead("savebuf_write")+" mode="+std::to_string(mode)+
                " index="+std::to_string(index)+" value="+std::to_string(value)+
                " refresh="+(refreshNeeded ? (refreshed ? "ok" : "none") : "nao")+
                " persisted="+(persisted ? "1" : "0")+
                " result=advanced"+uiSuffix();
        return r;
    }
    if(r.opcode==0x54) {
        if(len<5) { r.kind=VmStepKind::Error; r.detail="IF_SAVEBUF_BYTE requer mode/index/value/âncora"; return r; }
        const size_t p=pc_+header;
        const uint8_t mode=b[p], index=b[p+1], value=b[p+2];
        const uint16_t target=readBe16(b,p+3);
        // FUN_0040c780: mode 0 faz refresh do END (FUN_00409e00) antes
        // de comparar e IGNORA o retorno — se o END não abre, compara
        // o buffer em memória mesmo assim. Outros modes comparam o
        // buffer como está (ctor/0x53 anteriores).
        bool refreshed=false;
        if(mode==0 && endLoader_) refreshed=endLoader_(saveBuffer_);
        const std::string refreshNote =
            mode!=0 ? " refresh=nao" :
            !endLoader_ ? " refresh=sem-END-conectado" :
            refreshed ? " refresh=ok" : " refresh=falhou-ignorado";
        if(saveBuffer_[index]==value) {
            if(target>=script_.anchors.size()) { r.kind=VmStepKind::Error; r.detail="IF_SAVEBUF_BYTE aponta para âncora inválida"; return r; }
            pc_=anchorPc(target);
            r.nextPc=pc_; r.detail="IF_SAVEBUF_BYTE passou; branch anchor="+std::to_string(target)+refreshNote;
        } else { pc_=next; r.detail="IF_SAVEBUF_BYTE falso"+refreshNote; }
        return r;
    }
    if(r.opcode==0x99) {
        const size_t p=pc_+header, end=p+len;
        size_t cursor=p;
        auto resolve=[&](uint16_t encoded, uint16_t& value, const char* field) -> bool {
            if((encoded&0xc000)==0xc000) {
                // FUN_0040ef20 (desmontado do EXE, Fase K): operando
                // 0xc000|n resolve para rand() % n. n==0 é divisão por
                // zero no original; aqui vira erro explícito.
                const uint16_t modulus=encoded&0x3fff;
                if(modulus==0) {
                    r.kind=VmStepKind::Error;
                    r.detail=std::string("WHILE_CMP_JUMP operando aleatório 0xc000 com módulo zero em ")+field;
                    return false;
                }
                value=uint16_t(nextRand15()%modulus);
                return true;
            }
            if(encoded&0x8000) {
                const size_t index=encoded&0x7fff;
                if(index>=vars_.size()) {
                    r.kind=VmStepKind::Error;
                    r.detail=std::string("referência VAR inválida em WHILE_CMP_JUMP.")+field;
                    return false;
                }
                value=vars_[index];
            } else value=encoded;
            return true;
        };
        unsigned clauses=0;
        while(cursor<end) {
            if(end-cursor<6) {
                r.kind=VmStepKind::Error; r.detail="WHILE_CMP_JUMP truncado antes de ação"; return r;
            }
            uint16_t lhs=readBe16(b,cursor), rhs=readBe16(b,cursor+3);
            const uint8_t mode=b[cursor+2];
            cursor+=5;
            uint16_t a=0, z=0;
            if(!resolve(lhs,a,"lhs") || !resolve(rhs,z,"rhs")) return r;
            const int16_t sl=wrapSigned16(a), sr=wrapSigned16(z);
            bool matches=false;
            switch(mode) {
            case 0: matches=a==z; break;
            case 1: matches=sl<sr; break;
            case 2: matches=sl<=sr; break;
            case 3: matches=sl>=sr; break;
            case 4: matches=sl>sr; break;
            case 5: matches=a!=z; break;
            default: matches=false; break;
            }
            if(!matches) {
                pc_=next;
                r.detail="WHILE_CMP_JUMP cláusula "+std::to_string(clauses)+" falsa";
                return r;
            }
            const uint8_t action=b[cursor++];
            if(action==0xff) {
                pc_=next; r.detail="WHILE_CMP_JUMP terminador"; return r;
            }
            if(action==0) {
                if(end-cursor<2) { r.kind=VmStepKind::Error; r.detail="WHILE_CMP_JUMP sem âncora após ação jump"; return r; }
                const uint16_t target=readBe16(b,cursor);
                if(target>=script_.anchors.size()) { r.kind=VmStepKind::Error; r.detail="WHILE_CMP_JUMP aponta para âncora inválida"; return r; }
                pc_=anchorPc(target);
                r.nextPc=pc_; r.detail="WHILE_CMP_JUMP passou; branch anchor="+std::to_string(target);
                return r;
            }
            if(action==1) {
                if(end-cursor<3) { r.kind=VmStepKind::Error; r.detail="WHILE_CMP_JUMP sem destino/valor após ação store"; return r; }
                const uint8_t destination=b[cursor++];
                uint16_t value=readBe16(b,cursor); cursor+=2;
                if(!resolve(value,z,"store")) return r;
                vars_[destination]=z;
                pc_=next;
                r.detail="WHILE_CMP_JUMP VAR["+std::to_string(destination)+"] <- "+std::to_string(z);
                return r;
            }
            ++clauses; // Outros códigos encadeiam outra comparação; documentado pelo handler.
        }
        r.kind=VmStepKind::Error; r.detail="WHILE_CMP_JUMP terminou sem ação ou 0xff"; return r;
    }
    if (r.opcode==0x9a) {
        if(len<4) { r.kind=VmStepKind::Error; r.detail="SET_CLIP_RECT_MIN requer dois u16"; return r; }
        const size_t p=pc_+header;
        uint16_t x=readBe16(b,p), y=readBe16(b,p+2);
        if(x&0x8000) {
            const uint16_t index=x&0x7fff;
            if(index>=vars_.size()) { r.kind=VmStepKind::Error; r.detail="referência VAR inválida em SET_CLIP_RECT_MIN.x"; return r; }
            x=vars_[index];
        }
        if(y&0x8000) {
            const uint16_t index=y&0x7fff;
            if(index>=vars_.size()) { r.kind=VmStepKind::Error; r.detail="referência VAR inválida em SET_CLIP_RECT_MIN.y"; return r; }
            y=vars_[index];
        }
        clipMinX_=x; clipMinY_=y; pc_=next;
        r.detail="clip-min= ("+std::to_string(x)+","+std::to_string(y)+")";
        return r;
    }
    if (r.opcode==0x9b) {
        // Pseudo 0x40ded0: corpo de 4 bytes, body[0] ignorado,
        // src=body[1], dst=body[2], count=body[3]; op=-1 no fim.
        if(len<4) { r.kind=VmStepKind::Error; r.detail="VAR_BLOCK_COPY requer corpo de 4 bytes"; return r; }
        const size_t p=pc_+header;
        const size_t source=b[p+1], destination=b[p+2], count=b[p+3];
        if(source+count>vars_.size() || destination+count>vars_.size()) {
            r.kind=VmStepKind::Error; r.detail="VAR_BLOCK_COPY ultrapassa o banco VAR de 256 words"; return r;
        }
        for(size_t i=0;i<count;++i) vars_[destination+i]=vars_[source+i];
        pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
        r.detail="VAR_BLOCK_COPY src="+std::to_string(source)+" dst="+std::to_string(destination)+" count="+std::to_string(count);
        return r;
    }
    if (r.opcode==0x4a) {
        if(len<2) { r.kind=VmStepKind::Error; r.detail="DEFINE_CHAIN sem slot/terminador"; return r; }
        const size_t p=pc_+header, end=p+len;
        const uint8_t slot=b[p];
        if(slot>=64) { r.kind=VmStepKind::Error; r.detail="slot DEFINE_CHAIN fora da tabela de 64 cadeias"; return r; }
        size_t src=p+1, used=0;
        bool terminated=false;
        while(src<end) {
            const uint8_t tag=b[src++];
            if(used>=64) { r.kind=VmStepKind::Error; r.detail="DEFINE_CHAIN excede 64 bytes"; return r; }
            chains_[size_t(slot)*64+used++]=tag;
            if(tag==0xff) { terminated=true; break; }
            if(src>=end) { r.kind=VmStepKind::Error; r.detail="DEFINE_CHAIN sem tamanho"; return r; }
            const uint8_t count=b[src++];
            if(used>=64 || size_t(count)>64-used-1 || size_t(count)>end-src) {
                r.kind=VmStepKind::Error; r.detail="registro DEFINE_CHAIN truncado ou maior que o slot"; return r;
            }
            chains_[size_t(slot)*64+used++]=count;
            for(size_t i=0;i<count;++i) chains_[size_t(slot)*64+used++]=b[src++];
        }
        if(!terminated || src!=end) { r.kind=VmStepKind::Error; r.detail="DEFINE_CHAIN sem terminador final válido"; return r; }
        pc_=next;
        r.detail="DEFINE_CHAIN slot="+std::to_string(slot)+" bytes="+std::to_string(used);
        return r;
    }
    if (r.opcode==0x98) {
        if(len<3) { r.kind=VmStepKind::Error; r.detail="VAR_ALU_CHAIN sem destino/terminador"; return r; }
        const size_t p=pc_+header, end=p+len;
        const uint16_t destination=readBe16(b,p)&0x7fff;
        if(destination>=vars_.size()) { r.kind=VmStepKind::Error; r.detail="destino VAR_ALU_CHAIN fora do banco de 256 words"; return r; }
        size_t src=p+2;
        int32_t product=0, sum=0;
        bool terminated=false;
        while(src<end) {
            uint8_t operation=b[src];
            if(operation==4) {
                if(src+1!=end) { r.kind=VmStepKind::Error; r.detail="VAR_ALU_CHAIN tem bytes após o terminador"; return r; }
                terminated=true;
                break;
            }
            if(src+3>=end) { r.kind=VmStepKind::Error; r.detail="VAR_ALU_CHAIN truncado antes do terminador"; return r; }
            const uint16_t encoded=readBe16(b,src+1);
            int32_t value=encoded;
            if(operation==8) operation=0;
            else if((encoded&0xc000)==0xc000) {
                // FUN_0040ef20: rand() % (encoded & 0x3fff); módulo
                // zero é divisão por zero no original, erro aqui.
                const uint16_t modulus=encoded&0x3fff;
                if(modulus==0) {
                    r.kind=VmStepKind::Error;
                    r.detail="VAR_ALU_CHAIN operando aleatório 0xc000 com módulo zero";
                    return r;
                }
                value=nextRand15()%modulus;
            } else if(encoded&0x8000) {
                const uint16_t source=encoded&0x7fff;
                if(source>=vars_.size()) { r.kind=VmStepKind::Error; r.detail="referência VAR_ALU_CHAIN fora do banco"; return r; }
                value=vars_[source];
            }
            const uint8_t lookahead=b[src+3];
            const bool continueProduct=(lookahead&2)!=0;
            int64_t result=0;
            if(continueProduct) {
                switch(operation) {
                case 0: product=value; break;
                case 1: product=-value; break;
                case 2:
                    result=int64_t(product)*value;
                    if(!fitsInt32(result)) { r.kind=VmStepKind::Error; r.detail="overflow 32-bit em VAR_ALU_CHAIN"; return r; }
                    product=int32_t(result); break;
                case 3: {
                    const int16_t denominator=wrapSigned16(value);
                    if(denominator==0) { r.kind=VmStepKind::Error; r.detail="divisão por zero em VAR_ALU_CHAIN"; return r; }
                    product=int32_t(wrapSigned16(product))/int32_t(denominator); break;
                }
                default: r.kind=VmStepKind::Error; r.detail="operador VAR_ALU_CHAIN desconhecido"; return r;
                }
            } else {
                switch(operation) {
                case 0: result=int64_t(sum)+value; break;
                case 1: result=int64_t(sum)-value; break;
                case 2: result=int64_t(sum)+int64_t(product)*value; product=0; break;
                case 3: {
                    const int16_t denominator=wrapSigned16(value);
                    if(denominator==0) { r.kind=VmStepKind::Error; r.detail="divisão por zero em VAR_ALU_CHAIN"; return r; }
                    result=int64_t(sum)+int32_t(wrapSigned16(product))/int32_t(denominator);
                    product=0; break;
                }
                default: r.kind=VmStepKind::Error; r.detail="operador VAR_ALU_CHAIN desconhecido"; return r;
                }
                if(!fitsInt32(result)) { r.kind=VmStepKind::Error; r.detail="overflow 32-bit em VAR_ALU_CHAIN"; return r; }
                sum=int32_t(result);
            }
            src+=3;
        }
        if(!terminated) { r.kind=VmStepKind::Error; r.detail="VAR_ALU_CHAIN sem terminador 0x04"; return r; }
        const int64_t result=int64_t(wrapSigned16(product))+sum;
        vars_[destination]=uint16_t(uint64_t(result)&0xffffu);
        pc_=next;
        r.detail="VAR["+std::to_string(destination)+"] ALU <- "+std::to_string(vars_[destination]);
        return r;
    }
    if (r.opcode==0x42) {
        if(len<3) { r.kind=VmStepKind::Error; r.detail="TEST_CHAIN sem slot/alvo"; return r; }
        const size_t p=pc_+header;
        const uint8_t slot=b[p];
        if(slot>=64) { r.kind=VmStepKind::Error; r.detail="slot TEST_CHAIN fora da tabela de 64 cadeias"; return r; }
        const uint16_t target=readBe16(b,p+1);
        const size_t begin=size_t(slot)*64, end=begin+64;
        size_t cursor=begin;
        bool match=true, terminated=false;
        while(cursor<end) {
            const uint8_t tag=chains_[cursor++];
            if(tag==0xff) { terminated=true; break; }
            if(cursor>=end) break;
            const uint8_t count=chains_[cursor++];
            if(size_t(count)>end-cursor || size_t(tag)+count>sysvar2_.size()) break;
            for(size_t i=0;i<count;++i) {
                const uint8_t required=chains_[cursor++];
                if((sysvar2_[size_t(tag)+i]&required)!=required) match=false;
            }
        }
        if(!terminated) { r.kind=VmStepKind::Error; r.detail="TEST_CHAIN encontrou cadeia sem terminador"; return r; }
        if(match) {
            if(target>=script_.anchors.size()) { r.kind=VmStepKind::Error; r.detail="TEST_CHAIN aponta para âncora inválida"; return r; }
            pc_=anchorPc(target);
            r.nextPc=pc_; r.detail="TEST_CHAIN passou; branch anchor="+std::to_string(target);
        } else {
            pc_=next; r.detail="TEST_CHAIN falhou";
        }
        return r;
    }
    if (r.opcode==0x40 || r.opcode==0x41 || r.opcode==0x43 || r.opcode==0x44 || r.opcode==0x45) {
        const size_t need=r.opcode==0x40 || r.opcode==0x41 || r.opcode==0x45 ? 4 : r.opcode==0x43 ? 5 : 6;
        if(len<need) { r.kind=VmStepKind::Error; r.detail="corpo curto para comparação condicional"; return r; }
        const size_t p=pc_+header;
        const uint8_t index=b[p];
        bool take=false;
        uint16_t target=0;
        if(r.opcode==0x40 || r.opcode==0x41) {
            const auto& bank=r.opcode==0x40 ? sysvar2_ : sysvar1_;
            take=(bank[index]&b[p+1])!=0;
            target=readBe16(b,p+2);
        } else if(r.opcode==0x43) {
            const int lhs=stats_[index]<0x80 ? int(stats_[index]) : int(stats_[index])-0x100;
            const int rhs=b[p+2]<0x80 ? int(b[p+2]) : int(b[p+2])-0x100;
            const uint8_t mode=b[p+1];
            take=mode==0 ? lhs<=rhs : mode==1 ? lhs==rhs : lhs>=rhs;
            target=readBe16(b,p+3);
        } else if(r.opcode==0x44) {
            const uint8_t mode=b[p+1];
            const uint16_t lhs=vars_[index];
            const uint16_t rhs=readBe16(b,p+2);
            take=mode==0 ? lhs<=rhs : mode==1 ? lhs==rhs : lhs>=rhs;
            target=readBe16(b,p+4);
        } else {
            if(index>=flags_.size()) { r.kind=VmStepKind::Error; r.detail="índice IF_FLAG_EQ fora do store de 16 bytes"; return r; }
            take=flags_[index]==b[p+1];
            target=readBe16(b,p+2);
        }
        if(take) {
            if(target>=script_.anchors.size()) { r.kind=VmStepKind::Error; r.detail="branch aponta para âncora inválida"; return r; }
            pc_=anchorPc(target);
            r.nextPc=pc_;
            r.detail="branch anchor="+std::to_string(target);
        } else {
            pc_=next;
            r.detail="condição falsa";
        }
        return r;
    }
    if (r.opcode==0x48 || r.opcode==0x49 || r.opcode==0x4b || r.opcode==0x4c || r.opcode==0x4d) {
        const size_t need = r.opcode==0x48 || r.opcode==0x4b || r.opcode==0x4d ? 2 : 3;
        if (len < need) {
            r.kind=VmStepKind::Error;
            r.detail="corpo curto para opcode de estado";
            return r;
        }
        const size_t p=pc_+header;
        const uint8_t index=b[p];
        if (r.opcode==0x48 || r.opcode==0x49) {
            auto& bank = r.opcode==0x48 ? sysvar2_ : sysvar1_;
            const uint8_t mask=b[p+1];
            if (r.opcode==0x48 || b[p+2]!=0) bank[index]=uint8_t(bank[index] | mask);
            else bank[index]=uint8_t(bank[index] & uint8_t(~mask));
            r.detail=std::string(r.opcode==0x48 ? "SYSVAR2" : "SYSVAR1")+
                     "["+std::to_string(index)+"] mask="+std::to_string(mask)+
                     " -> "+std::to_string(bank[index]);
        } else if (r.opcode==0x4b) {
            const uint8_t amount=b[p+1];
            if (amount==0) stats_[index]=0;
            else stats_[index]=uint8_t(unsigned(stats_[index])+unsigned(amount));
            r.detail="STAT["+std::to_string(index)+"] <- "+std::to_string(stats_[index]);
        } else if (r.opcode==0x4c) {
            const uint16_t raw=readBe16(b,p+1);
            if (raw==0) vars_[index]=0;
            else {
                const int16_t delta=static_cast<int16_t>(raw);
                vars_[index]=uint16_t(uint32_t(vars_[index])+uint32_t(int32_t(delta)));
            }
            r.detail="VAR["+std::to_string(index)+"] <- "+std::to_string(vars_[index]);
        } else {
            if(index>=flags_.size()) {
                r.kind=VmStepKind::Error;
                r.detail="índice SET_FLAG fora do store de 16 bytes";
                return r;
            }
            flags_[index]=b[p+1];
            r.detail="FLAG["+std::to_string(index)+"] <- "+std::to_string(flags_[index]);
        }
        pc_=next;
        return r;
    }
    if(r.opcode==0x14) {
        // SAVE_LOOP_ADDR (FUN_0040a160): salva o PC da própria instrução
        // ([0x1054]-2, i.e. pc_) em [0x105c] (selector 0) ou [0x1060]
        // (selector 1). Também zera [0x106c] (contador não modelado aqui).
        // O 0x23 grava esse endereço como pcA/pcB; o 0x29 salta para ele.
        const size_t loopAddr=pc_;
        if(altActive_) loopPcB_=loopAddr; else loopPcA_=loopAddr;
        pc_=next;
        r.detail="SAVE_LOOP_ADDR: loop "+std::string(altActive_ ? "B" : "A")+
                 " <- "+hex16(uint16_t(loopAddr));
        return r;
    }
    if(r.opcode==0x29) {
        // LOOP_JUMP (FUN_0040acd0): se há endereço de loop salvo no slot
        // corrente, limpa as duas pilhas (CALL_EVENT e contexto-pai) e
        // desvia para ele; sem endereço, só encerra o turno. Nos dois
        // casos põe o opcode corrente em -1 ([0x1044]=-1) — TurnEnd com
        // o PC já no alvo, para o próximo turno retomar dali.
        const size_t loop=altActive_ ? loopPcB_ : loopPcA_;
        returns_.clear();
        parentContextReturns_.clear();
        // Sem endereço: [0x1054] fica onde o dispatcher o deixou (após a
        // instrução); com endereço: PC = endereço de loop.
        pc_=loop!=0 ? loop : next;
        r.nextPc=pc_;
        r.kind=VmStepKind::TurnEnd;
        r.detail=loop!=0
            ? "LOOP_JUMP para "+hex16(uint16_t(loop))+
              " (slot "+std::string(altActive_ ? "B" : "A")+
              "); pilhas limpas; encerra o turno"
            : "LOOP_JUMP sem endereço de loop salvo; encerra o turno";
        return r;
    }
    if(r.opcode==0x50 || r.opcode==0x51 || r.opcode==0x52 || r.opcode==0x92) {
        const char* action=r.opcode==0x50 ? "RESET_SCRIPT_CONTEXT" :
                           r.opcode==0x51 ? "REPLACE_SCRIPT_CONTEXT" :
                           r.opcode==0x52 ? "SWITCH_ALT_SCRIPT" :
                           "RESTORE_NAMED_SCRIPT_CONTEXT";
        std::string targetName;
        size_t restorePc=0;
        bool restoreFromFrame=false;
        if(r.opcode==0x92) {
            // FUN_0040d850 reloads the member named in [0x1074] and restores
            // PC from [0x1068]. The frame stack below holds the same data;
            // the single-slot fallback reproduces the original when the
            // stack is empty (e.g. a second 0x92 after the return).
            if(!contextFrames_.empty()) {
                targetName=contextFrames_.back().returnMember;
                restorePc=contextFrames_.back().returnPc;
                restoreFromFrame=true;
            } else if(hasSavedReturn_ && !mainMemberName_.empty()) {
                targetName=mainMemberName_;
                restorePc=savedReturnPc_;
            } else {
                r.kind=VmStepKind::Error;
                r.detail="RESTORE_NAMED_SCRIPT_CONTEXT sem contexto salvo (nenhum 0x52 anterior)";
                return r;
            }
            r.contextMember=targetName;
        } else {
            // FUN_00409d40 consumes at most eight bytes and stops on NUL, CR or
            // space. Bound the read to this instruction body to avoid crossing opcodes.
            const size_t p=pc_+header;
            const size_t available=std::min<size_t>(len,8);
            for(size_t i=0;i<available;++i) {
                const uint8_t ch=b[p+i];
                if(ch==0 || ch=='\r' || ch==' ') break;
                r.contextMember.push_back(static_cast<char>(ch));
            }
            if(r.contextMember.empty()) {
                r.kind=VmStepKind::Error;
                r.detail="opcode de contexto sem nome de membro válido";
                return r;
            }
            targetName=r.contextMember;
        }
        if(!memberLoader_) {
            r.kind=VmStepKind::ContextChange;
            r.detail=std::string(action)+" solicita membro "+targetName+
                     "; carregador/contexto ainda não conectado";
            return r;
        }
        if(r.opcode==0x52) {
            // FUN_0040c670: selector [0x1064]=1, salva a próxima instrução
            // em [0x1068] e carrega o membro alternativo. A pilha CALL_EVENT
            // (0x1058) é preservada; a pilha de contexto-pai (0x1070) é limpa.
            if(contextFrames_.size()>=kMaxStackDepth) {
                r.kind=VmStepKind::Error;
                r.detail="troca de contexto excede a profundidade máxima de segurança";
                return r;
            }
            altActive_=true;
            const std::string returnMember=currentMemberName_;
            contextFrames_.push_back({returnMember, next});
            savedReturnPc_=next;
            hasSavedReturn_=true;
            parentContextReturns_.clear();
            const LoadResult loaded=loadMember(targetName);
            if(loaded==LoadResult::NotFound) {
                r.kind=VmStepKind::Halted;
                r.detail="SWITCH_ALT_SCRIPT falhou ao carregar membro "+targetName+
                         "; fim de script (FUN_00409c00 retorna 0 -> flag de fim)";
                return r;
            }
            if(loaded==LoadResult::NotAScript) {
                r.kind=VmStepKind::Halted;
                r.detail="SWITCH_ALT_SCRIPT: membro "+targetName+
                         " é nametable ou vazio, não um script executável; fim de script";
                return r;
            }
            r.nextPc=pc_;
            r.stackDepth=returns_.size();
            r.detail="SWITCH_ALT_SCRIPT -> "+targetName+
                     "; retorno para "+returnMember+" (frames="+std::to_string(contextFrames_.size())+")";
            return r;
        }
        if(r.opcode==0x92) {
            // FUN_0040d850: [0x1064]=0 antes do load; PC restaurado de [0x1068].
            altActive_=false;
            if(restoreFromFrame) contextFrames_.pop_back();
            parentContextReturns_.clear();
            const LoadResult loaded=loadMember(targetName);
            if(loaded==LoadResult::NotFound) {
                r.kind=VmStepKind::Halted;
                r.detail="RESTORE_NAMED_SCRIPT_CONTEXT falhou ao carregar membro "+targetName+
                         "; fim de script (FUN_00409c00 retorna 0 -> flag de fim)";
                return r;
            }
            if(loaded==LoadResult::NotAScript) {
                r.kind=VmStepKind::Halted;
                r.detail="RESTORE_NAMED_SCRIPT_CONTEXT: membro "+targetName+
                         " é nametable ou vazio, não um script executável; fim de script";
                return r;
            }
            if(restorePc>=codeBytes().size()) {
                r.kind=VmStepKind::Error;
                r.detail="RESTORE_NAMED_SCRIPT_CONTEXT com PC de retorno fora do membro";
                return r;
            }
            pc_=restorePc;
            altActive_=!contextFrames_.empty();
            r.nextPc=pc_;
            r.stackDepth=returns_.size();
            r.detail="RESTORE_NAMED_SCRIPT_CONTEXT -> "+targetName+
                     "; PC restaurado (frames restantes="+std::to_string(contextFrames_.size())+")";
            return r;
        }
        // 0x50/0x51 (FUN_0040c590/FUN_0040c610): carrega o membro e limpa as
        // duas pilhas (CALL_EVENT em 0x1058 e contexto-pai em 0x1070) e os
        // endereços de loop [0x105c]/[0x1060]. Os bancos de estado são
        // preservados. O contexto salvo de 0x52 não é tocado: os pseudos
        // não zeram [0x1064]/[0x1068]/[0x1074]. A diferença entre 0x50 e
        // 0x51 vive em estado de display não modelado (FUN_00405390 /
        // [0x108c] / [0x1090]), por isso ambos executam igual aqui.
        returns_.clear();
        parentContextReturns_.clear();
        loopPcA_=0;
        loopPcB_=0;
        const LoadResult loaded=loadMember(targetName);
        if(loaded==LoadResult::NotFound) {
            r.kind=VmStepKind::Halted;
            r.detail=std::string(action)+" falhou ao carregar membro "+targetName+
                     "; fim de script (FUN_00409c00 retorna 0 -> flag de fim)";
            return r;
        }
        if(loaded==LoadResult::NotAScript) {
            r.kind=VmStepKind::Halted;
            r.detail=std::string(action)+": membro "+targetName+
                     " é nametable ou vazio, não um script executável; fim de script";
            return r;
        }
        r.nextPc=pc_;
        r.stackDepth=returns_.size();
        r.detail=std::string(action)+" -> "+targetName+"; pilhas limpas";
        return r;
    }
    if(r.opcode==0x71) {
        if(len<4) { r.kind=VmStepKind::Error; r.detail="CHOICE_WINDOW requer x/y u16BE"; return r; }
        const size_t p=pc_+header;
        auto resolve=[&](uint16_t value, uint16_t& out) -> bool {
            if(value&0x8000) {
                const size_t index=value&0x7fff;
                if(index>=vars_.size()) { r.kind=VmStepKind::Error; r.detail="referência VAR inválida em CHOICE_WINDOW"; return false; }
                out=vars_[index];
            } else out=value;
            return true;
        };
        if(!resolve(readBe16(b,p),r.choiceX) || !resolve(readBe16(b,p+2),r.choiceY)) return r;
        // FUN_0040cf70: WINCTX cursor=(x, y-2), phoneMode=0, fase=0,
        // janela ativa; a janela imprime a opção e a seleção é o poll
        // 0xad / regiões 0xae seguintes (a camada de UI coleta as opções).
        winctxActive_=true; winctxPhoneMode_=false; windowPhase_=0;
        winctxCursorX_=r.choiceX; winctxCursorY_=int(r.choiceY)-2;
        winctxText_=bodyTextField(b,p+4,len>4?len-4:0); ++winctxRegisterCount_;
        winctxBody_.assign(b.begin()+p+4,b.begin()+p+len);
        if(inputQueueMode_) {
            // FUN_0040cf70 retorna 1: registra a janela de escolha; a
            // seleção em si acontece no poll 0xad / regiões 0xae seguintes.
            pc_=next;
            r.detail="CHOICE_WINDOW registada em x="+std::to_string(r.choiceX)+" y="+std::to_string(r.choiceY)+
                     "; seleção no poll seguinte";
            r.uiTrace=uiHead("choice_window")+" x="+std::to_string(r.choiceX)+
                " y="+std::to_string(r.choiceY)+" text="+
                bodyTextField(b,p+4,len>4?len-4:0)+" result=window_registered"+uiSuffix();
            return r;
        }
        r.kind=skipUi ? VmStepKind::Executed : VmStepKind::UiWait;
        if(skipUi) { pc_=next; r.detail="CHOICE_WINDOW ignorado estruturalmente em x="+std::to_string(r.choiceX)+" y="+std::to_string(r.choiceY); }
        else r.detail="CHOICE_WINDOW aguarda UI em x="+std::to_string(r.choiceX)+" y="+std::to_string(r.choiceY)+"; seleção não simulada";
        return r;
    }
    if(r.opcode==0x70) {
        // FUN_0040cf10: WINCTX phoneMode=1, fase=0, janela ativa; não
        // toca no cursor (posicionamento é 0x71/0x82/0x86).
        winctxActive_=true; winctxPhoneMode_=true; windowPhase_=0;
        winctxText_=bodyTextField(b,pc_+header,len); ++winctxRegisterCount_;
        winctxBody_.assign(b.begin()+pc_+header,b.begin()+pc_+header+len);
        if(inputQueueMode_) {
            // FUN_0040cf10 retorna 1: registra a janela de texto e o script
            // segue; o avanço de diálogo é o poll/clique assíncrono, não
            // esta instrução. Log explícito em vez de skip cego.
            pc_=next;
            r.detail="PHONE_WINDOW registada; texto="+winctxText_;
            r.uiTrace=uiHead("phone_window")+" text="+
                winctxText_+" result=window_registered"+uiSuffix();
            return r;
        }
        if(!skipUi) { r.kind=VmStepKind::UiWait; r.detail="operação de janela requer runtime UI"; return r; }
        r.detail="UI ignorada estruturalmente";
    }
    if(r.opcode==0x82) {
        if(len<9) { r.kind=VmStepKind::Error; r.detail="WINDOW_RESIZE_ACTIVATE requer 9 bytes"; return r; }
        const size_t p=pc_+header;
        const uint8_t slot=b[p+8];
        if(slot>=windowRects_.size()) { r.kind=VmStepKind::Error; r.detail="WINDOW_RESIZE_ACTIVATE com slot fora de 0..3"; return r; }
        const uint16_t x=readBe16(b,p), y=readBe16(b,p+2), width=readBe16(b,p+4);
        const uint16_t rawHeight=readBe16(b,p+6), height=uint16_t((rawHeight/0x14)*0x14);
        windowRects_[slot]={x,y,width,height};
        activeWindow_=slot;
        {
            RenderRequest req; req.kind=RenderKind::WindowResize;
            req.mode=slot; req.x=x; req.y=y; req.w=width; req.h=height;
            req.body.assign(b.begin()+p,b.begin()+p+len);
            r.render=req;
        }
        pc_=next;
        r.detail="WINDOW_RESIZE_ACTIVATE slot="+std::to_string(slot)+" rect="+
                 std::to_string(x)+","+std::to_string(y)+","+std::to_string(width)+","+
                 std::to_string(height);
        return r;
    }
    if(r.opcode==0xa6) {
        if(len<4) { r.kind=VmStepKind::Error; r.detail="CLICK_JUMP_TARGETS requer dois u16BE"; return r; }
        const size_t p=pc_+header;
        pendingClickResult_=0;
        clickJumpTargets_={readBe16(b,p),readBe16(b,p+2)};
        clickInteractionMode_=4;
        pc_=next;
        r.detail="CLICK_JUMP_TARGETS set left="+std::to_string(clickJumpTargets_[0])+" secondary="+
                 std::to_string(clickJumpTargets_[1])+"; click dispatch/UI pending";
        r.uiTrace=uiHead("click_jump_targets")+" left="+std::to_string(clickJumpTargets_[0])+
            " secondary="+std::to_string(clickJumpTargets_[1])+
            " result=state4_installed"+uiSuffix();
        return r;
    }
    if(r.opcode==0xac) {
        // FUN_0040e770: dois bytes únicos -> origem do hit-test
        // [0x1034]/[0x1038], op=-1 (fim de turno). Zero ocorrências no
        // corpus (opcode_coverage.md): a origem é 0 em todo fluxo real
        // conhecido; o handler é fiel para fixture e corpus futuro.
        if(len<2) { r.kind=VmStepKind::Error; r.detail="SET_BOUNDS_MIN requer 2 bytes"; return r; }
        boundsOriginX_=b[pc_+header];
        boundsOriginY_=b[pc_+header+1];
        pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
        r.detail="SET_BOUNDS_MIN origem="+std::to_string(boundsOriginX_)+","+
                 std::to_string(boundsOriginY_)+"; encerra o turno (op=-1)";
        r.uiTrace=uiHead("bounds_origin")+" origin="+
            std::to_string(boundsOriginX_)+","+std::to_string(boundsOriginY_)+
            " result=origin_set"+uiSuffix();
        return r;
    }
    if(r.opcode==0xab) {
        // FUN_0040e6c0: x/y u16BE deref (FUN_0040eef0) e SetCursorPos
        // na janela do jogo + x/y, op=-1. Zero ocorrências no corpus.
        // O port registra o pedido de warp; a camada de UI executa.
        if(len<4) { r.kind=VmStepKind::Error; r.detail="CURSOR_WARP requer x/y u16BE"; return r; }
        const size_t p=pc_+header;
        auto resolve=[&](uint16_t value, uint16_t& out) -> bool {
            if(value&0x8000) {
                const size_t index=value&0x7fff;
                if(index>=vars_.size()) { r.kind=VmStepKind::Error;
                    r.detail="referência VAR inválida em CURSOR_WARP"; return false; }
                out=vars_[index];
            } else out=value;
            return true;
        };
        if(!resolve(readBe16(b,p),cursorWarpX_) ||
           !resolve(readBe16(b,p+2),cursorWarpY_)) return r;
        cursorWarpPending_=true;
        clipMinX_=cursorWarpX_; clipMinY_=cursorWarpY_; mousePosSet_=true;
        pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
        r.detail="CURSOR_WARP pedido x="+std::to_string(cursorWarpX_)+
                 " y="+std::to_string(cursorWarpY_)+"; encerra o turno (op=-1)";
        r.uiTrace=uiHead("cursor_warp")+" xy="+
            std::to_string(cursorWarpX_)+","+std::to_string(cursorWarpY_)+
            " result=warp_requested"+uiSuffix();
        return r;
    }
    // ---- 9 opcodes extraídos do binário (docs/
    // pseudos_parciais.md): handlers próprios no dispatcher, antes
    // caíam no avanço genérico sem semântica.
    if(r.opcode==0x20 || r.opcode==0x21 || r.opcode==0x22) {
        // Handler comum 0x40a6a0: NOP puro, corpo pulado, TurnEnd.
        pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
        r.detail="NOP_RESERVADO op=0x"+hex16(r.opcode).substr(2)+
                 "; encerra o turno (op=-1)";
        return r;
    }
    if(r.opcode==0x10 || r.opcode==0xa0) {
        // 0x40a020/0x40e010: salva PC do corpo em +0x1088 e arma a
        // camada (texto p/ 0x10, overlay p/ 0xa0); corpo é dado p/ 0x15.
        savedAnchorPc_=pc_+header;
        textAnchor_=r.opcode==0x10;
        overlayAnchor_=r.opcode==0xa0;
        pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
        r.detail=std::string(r.opcode==0x10?"SET_TEXTSAVE_ANCHOR":"SET_OVERLAYSAVE_ANCHOR")+
                 " corpo@"+hex16(uint16_t(savedAnchorPc_))+
                 "; encerra o turno (op=-1)";
        return r;
    }
    if(r.opcode==0x15) {
        // 0x40a1b0: reinstala a lista salva pelo 0x10/0xa0 e congela
        // (choice estado 1); sem âncora armada é NOP TurnEnd. Com
        // âncora, emite espera: a conclusão (clique/Enter) empurra
        // savedAnchorPc_-2 na pilha parental e salta p/ âncora do item
        // (produtor parental provado, sites 403cc2/404251/405bbe/405f79).
        if(!textAnchor_ && !overlayAnchor_) {
            pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
            r.detail="RESTORE_SAVED_PAGE sem âncora armada; NOP, encerra o turno";
            return r;
        }
        const size_t p=savedAnchorPc_;
        if(p+4>b.size()) { r.kind=VmStepKind::Error;
            r.detail="RESTORE_SAVED_PAGE corpo salvo truncado"; return r; }
        const uint16_t listAnchor=readBe16(b,p);
        unsigned count=0;
        if(textAnchor_) {
            const uint16_t raw=readBe16(b,p+2);
            count=(raw&0x8000) ? vars_[raw&0x7fff] : raw;
        } else count=b[p+2];
        pc_=next; r.nextPc=pc_; r.kind=VmStepKind::UiWait;
        r.detail="RESTORE_SAVED_PAGE lista anchor="+std::to_string(listAnchor)+
                 " count="+std::to_string(count)+
                 (textAnchor_?" camada=texto":" camada=overlay")+
                 "; espera choice estado 1";
        r.uiTrace=uiHead("restore_saved_page")+" list_anchor="+
            std::to_string(listAnchor)+" count="+std::to_string(count)+
            " result=wait_state1"+uiSuffix();
        return r;
    }
    if(r.opcode==0x1b) {
        // 0x40a600: [slot][count i8][start] — string dos low bytes de
        // VAR[start..] gravada no registro do datafile (40ee00).
        if(len<3) { r.kind=VmStepKind::Error;
            r.detail="WRITE_DATAFILE_STRING requer 3 bytes"; return r; }
        const size_t p=pc_+header;
        const uint8_t slot=b[p];
        const int count=int8_t(b[p+1]);
        const uint8_t start=b[p+2];
        std::string value;
        if(count>0)
            for(int i=0;i<count && start+i<256;++i)
                value.push_back(char(vars_[start+i]&0xff));
        datafile_[slot]=value;
        pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
        r.detail="WRITE_DATAFILE_STRING slot="+std::to_string(slot)+
                 " len="+std::to_string(value.size())+
                 "; encerra o turno (op=-1)";
        return r;
    }
    if(r.opcode==0x97) {
        // 0x40dac0: troca o container WAV corrente p/ WCDFILE.F<nome>,
        // sem gate FLAG e sem tocar. TurnEnd.
        auto [name,used]=readMemberName(b,pc_+header,len);
        (void)used;
        if(name.empty()) { r.kind=VmStepKind::Error;
            r.detail="WAV_ARCHIVE_OPEN sem nome"; return r; }
        wavArchiveName_=name;
        pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
        r.detail="WAV_ARCHIVE_OPEN WCDFILE.F"+name+
                 "; encerra o turno (op=-1)";
        return r;
    }
    if(r.opcode==0x9d) {
        // 0x40df80: [count][enable] aloca/libera superfícies extras
        // 640x400 do display; falha de alocação no original é
        // MessageBox + fim (+0x1048). No port a alocação é registro.
        if(len<2) { r.kind=VmStepKind::Error;
            r.detail="DISPLAY_SURFACES_ALLOC requer 2 bytes"; return r; }
        const size_t p=pc_+header;
        extraSurfaces_=b[p+1] ? b[p] : 0;
        pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
        r.detail="DISPLAY_SURFACES_ALLOC count="+std::to_string(b[p])+
                 " enable="+std::to_string(b[p+1])+
                 "; encerra o turno (op=-1)";
        return r;
    }
    // ---- Fase 1: os 7 opcodes sem modelo semântico,
    // extraídos do binário (docs/pseudos_parciais.md §8). Todos põem
    // op=-1 (TurnEnd via step()).
    if(r.opcode==0x1a) {
        // 0x40a580: 3 bytes -> WINCTX-texto (DAT+0xd8) +0x7c/+0x80/
        // +0x84 como dwords. Na classe WINCTX esses campos são o
        // ponteiro/contador salvos do stream e o buffer (407bc0);
        // o propósito fino dos 3 bytes não tem consumidor que o
        // nomeie — store fiel e observável, nome mantido.
        if(len<3) { r.kind=VmStepKind::Error;
            r.detail="WINDOW_SET_CLICK_RESULT requer 3 bytes"; return r; }
        const size_t p=pc_+header;
        textTriplet_={b[p],b[p+1],b[p+2]};
        pc_=next; r.nextPc=pc_;
        r.detail="WINDOW_SET_CLICK_RESULT triplet="+
            std::to_string(b[p])+","+std::to_string(b[p+1])+","+
            std::to_string(b[p+2])+" (WINCTX-texto +0x7c/+0x80/+0x84)"+
            "; encerra o turno (op=-1)";
        if(inputQueueMode_)
            r.uiTrace=uiHead("window_click_result")+" triplet="+
                std::to_string(b[p])+","+std::to_string(b[p+1])+","+
                std::to_string(b[p+2])+" result=triplet_set"+uiSuffix();
        return r;
    }
    if(r.opcode==0x85) {
        // 0x40d410: [a][slot]; se WINCTX[slot]+0x2c (desenhado)
        // flush 4079b0 (estado 3/4 limpa +0x2c/+0x4c, senão
        // present 4022b0); depois +0x28=(a==0). +0x28 é o enable
        // do desenho de skin em 408730. Slot é índice cru em
        // DAT+0xdc+slot*4 no original (sem bound check).
        if(len<2) { r.kind=VmStepKind::Error;
            r.detail="WINDOW_SET_ENABLE requer 2 bytes"; return r; }
        const size_t p=pc_+header;
        const uint8_t slot=b[p+1];
        const bool flushed=windowDrawn_[slot];
        if(flushed) windowDrawn_[slot]=false;
        windowEnable_[slot]=(b[p]==0);
        pc_=next; r.nextPc=pc_;
        r.detail="WINDOW_SET_ENABLE slot="+std::to_string(slot)+
            " enable="+std::to_string(windowEnable_[slot]?1:0)+
            " flush="+std::to_string(flushed?1:0)+
            "; encerra o turno (op=-1)";
        if(inputQueueMode_)
            r.uiTrace=uiHead("window_enable")+" slot="+
                std::to_string(slot)+" enable="+
                std::to_string(windowEnable_[slot]?1:0)+" flush="+
                std::to_string(flushed?1:0)+
                " result=enable_set"+uiSuffix();
        return r;
    }
    if(r.opcode==0x86) {
        // 0x40d490: [x u16BE][y u16BE][modo][slot] crus (sem deref)
        // -> 4084f0: WINCTX[slot]+0x58=x, +0x5c=y, +0x60=modo.
        // x/y são o checkpoint de save/restore da região do cursor
        // (408510/408600); modo é copiado p/ +0x64 na entrada do
        // estado 2 (408714). Não move o cursor +0xa4/+0xa8.
        if(len<6) { r.kind=VmStepKind::Error;
            r.detail="CHOICE_LAYOUT requer 6 bytes"; return r; }
        const size_t p=pc_+header;
        const int x=readBe16(b,p), y=readBe16(b,p+2);
        const uint8_t mode=b[p+4], slot=b[p+5];
        choiceLayout_[slot]={x,y,mode};
        pc_=next; r.nextPc=pc_;
        r.detail="CHOICE_LAYOUT slot="+std::to_string(slot)+
            " xy="+std::to_string(x)+","+std::to_string(y)+
            " modo="+std::to_string(mode)+
            "; encerra o turno (op=-1)";
        if(inputQueueMode_)
            r.uiTrace=uiHead("choice_layout")+" slot="+
                std::to_string(slot)+" xy="+std::to_string(x)+","+
                std::to_string(y)+" modo="+std::to_string(mode)+
                " result=layout_set"+uiSuffix();
        return r;
    }
    if(r.opcode==0xa7) {
        // 0x40e330: [x0][y0][x1][y1][anchor] u16BE crus; zera
        // +0x1090 (âncora overlay); lo=max(0, x0-origemX) idem y
        // (origem +0x1034/+0x1038 do 0xac); se loX<mouseX<x1 e
        // loY<mouseY<y1 (estrito, mouse +0x1018/+0x101c) salta
        // p/ a âncora (409d90, retorno 0), senão avança.
        if(len<10) { r.kind=VmStepKind::Error;
            r.detail="IF_MOUSE_IN_RECT requer 10 bytes"; return r; }
        const size_t p=pc_+header;
        const int x0=readBe16(b,p), y0=readBe16(b,p+2);
        const int x1=readBe16(b,p+4), y1=readBe16(b,p+6);
        const uint16_t anchor=readBe16(b,p+8);
        overlayAnchor_=false;
        const int loX=x0<int(boundsOriginX_)?0:x0-int(boundsOriginX_);
        const int loY=y0<int(boundsOriginY_)?0:y0-int(boundsOriginY_);
        const bool inside=loX<int(clipMinX_) && int(clipMinX_)<x1 &&
                          loY<int(clipMinY_) && int(clipMinY_)<y1;
        r.uiMatch=inside;
        if(inside) {
            if(anchor>=script_.anchors.size()) {
                r.kind=VmStepKind::Error;
                r.detail="IF_MOUSE_IN_RECT aponta para âncora inválida";
                return r;
            }
            pc_=anchorPc(anchor); r.nextPc=pc_;
            r.detail="IF_MOUSE_IN_RECT mouse em ("+
                std::to_string(clipMinX_)+","+std::to_string(clipMinY_)+
                ") na região; branch anchor="+std::to_string(anchor)+
                "; encerra o turno (op=-1)";
        } else {
            pc_=next; r.nextPc=pc_;
            r.detail="IF_MOUSE_IN_RECT mouse fora da região; avança"+
                std::string("; encerra o turno (op=-1)");
        }
        if(inputQueueMode_)
            r.uiTrace=uiHead("mouse_in_rect")+" rect="+
                std::to_string(x0)+","+std::to_string(y0)+"-"+
                std::to_string(x1)+","+std::to_string(y1)+
                " anchor="+std::to_string(anchor)+" mouse="+
                std::to_string(clipMinX_)+","+std::to_string(clipMinY_)+
                " inside="+std::to_string(inside?1:0)+
                " result="+(inside?"branch":"fallthrough")+uiSuffix();
        return r;
    }
    if(r.opcode==0xa8) {
        // 0x40e460: [base][count][nome]; 407300 carrega count
        // cursores 32x32 do membro MRS (DAT+0xf8) a partir do slot
        // base do objeto mouse (pixel 1=AND, 2=XOR, CreateCursor;
        // avança 32 px por cursor); nome ausente é MessageBox
        // "Couldn't find mouse data" no original. A VM regista o
        // pedido; resolver o MRS é do runtime (como 0x33/0x97).
        if(len<3) { r.kind=VmStepKind::Error;
            r.detail="MOUSE_CURSOR_LOAD requer base/count/nome"; return r; }
        const size_t p=pc_+header;
        auto [name,used]=readMemberName(b,p+2,len-2);
        (void)used;
        if(name.empty()) { r.kind=VmStepKind::Error;
            r.detail="MOUSE_CURSOR_LOAD sem nome"; return r; }
        cursorLoadBase_=b[p]; cursorLoadCount_=b[p+1];
        cursorLoadName_=name;
        pc_=next; r.nextPc=pc_;
        r.detail="MOUSE_CURSOR_LOAD "+name+" base="+
            std::to_string(cursorLoadBase_)+" count="+
            std::to_string(cursorLoadCount_)+
            "; encerra o turno (op=-1)";
        if(inputQueueMode_)
            r.uiTrace=uiHead("cursor_load")+" name="+name+" base="+
                std::to_string(cursorLoadBase_)+" count="+
                std::to_string(cursorLoadCount_)+
                " result=load_requested"+uiSuffix();
        return r;
    }
    if(r.opcode==0xa9) {
        // 0x40e4f0: [base][modo][count][p u16BE]; modo!=0 ->
        // 407510: mouse+0x84=base, +0x88=0, +0x8c=count,
        // +0x90=p*17 ms, deadline=now+período, aplica cursor;
        // modo==0 -> 4074e0: +0x90=-1 (estático), base, frame 0.
        // Tick 407570 avança frame=(frame+1)%count no deadline.
        // (O handler põe PC+6; o dispatcher sobrescreve p/ next.)
        if(len<5) { r.kind=VmStepKind::Error;
            r.detail="MOUSE_CURSOR_CONFIG requer 5 bytes"; return r; }
        const size_t p=pc_+header;
        cursorBase_=b[p]; cursorFrame_=0;
        if(b[p+1]!=0) {
            cursorCount_=b[p+2];
            cursorPeriodMs_=int(readBe16(b,p+3))*17;
        } else {
            cursorCount_=0;
            cursorPeriodMs_=-1;
        }
        pc_=next; r.nextPc=pc_;
        r.detail="MOUSE_CURSOR_CONFIG base="+
            std::to_string(cursorBase_)+" modo="+
            std::to_string(b[p+1])+" count="+
            std::to_string(cursorCount_)+" periodo_ms="+
            std::to_string(cursorPeriodMs_)+
            "; encerra o turno (op=-1)";
        if(inputQueueMode_)
            r.uiTrace=uiHead("cursor_config")+" base="+
                std::to_string(cursorBase_)+" modo="+
                std::to_string(b[p+1])+" count="+
                std::to_string(cursorCount_)+" periodo_ms="+
                std::to_string(cursorPeriodMs_)+
                " result=config_set"+uiSuffix();
        return r;
    }
    if(r.opcode==0xaa) {
        // 0x40e5b0: 4 u16BE com deref VAR (40eef0) ->
        // VM+0x103c/+0x103e/+0x1040/+0x1042. Varredura do binário:
        // nenhum outro acesso a +0x103c..+0x1042 — dead store no
        // original; o port guarda o valor (observável na fixture).
        if(len<8) { r.kind=VmStepKind::Error;
            r.detail="SET_REGION_BOUNDS2 requer 4 u16"; return r; }
        const size_t p=pc_+header;
        for(int i=0;i<4;++i) {
            uint16_t v=readBe16(b,p+2*i);
            if(v&0x8000) {
                const size_t index=v&0x7fff;
                if(index>=vars_.size()) { r.kind=VmStepKind::Error;
                    r.detail="referência VAR inválida em SET_REGION_BOUNDS2";
                    return r; }
                v=vars_[index];
            }
            regionBounds2_[i]=v;
        }
        pc_=next; r.nextPc=pc_;
        r.detail="SET_REGION_BOUNDS2 rect="+
            std::to_string(regionBounds2_[0])+","+
            std::to_string(regionBounds2_[1])+"-"+
            std::to_string(regionBounds2_[2])+","+
            std::to_string(regionBounds2_[3])+
            " (dead store no original); encerra o turno (op=-1)";
        if(inputQueueMode_)
            r.uiTrace=uiHead("region_bounds2")+" rect="+
                std::to_string(regionBounds2_[0])+","+
                std::to_string(regionBounds2_[1])+"-"+
                std::to_string(regionBounds2_[2])+","+
                std::to_string(regionBounds2_[3])+
                " result=bounds_set"+uiSuffix();
        return r;
    }
    if(inputQueueMode_ && (r.opcode==0x84 || r.opcode==0x87)) {
        // Inalcançável: 0x84/0x87 têm handler de render acima.
        r.uiTrace=uiHead("ui_opcode_unmodeled")+" body="+std::to_string(len)+
            " result=advanced_unmodeled"+uiSuffix();
        r.detail="opcode UI/mouse não modelado; avanço registado";
    }
    pc_=next;
    return r;
}

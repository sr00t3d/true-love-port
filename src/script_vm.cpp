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

// Readable text from a window instruction body, sanitized to fit
// in a uiTrace key=value field (no spaces or quotes).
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

// Member-name reader FUN_00409d40: up to 8 chars, stops at
// NUL/CR/space, consuming the terminator. Returns the name and bytes consumed.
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
    if (entryEvent >= script.anchors.size()) throw std::runtime_error("event index outside the anchor table");
    pc_ = anchorPc(entryEvent);
}

ScriptVM::ScriptVM(const DatScript& script) : script_(script) {
    // Same entry point as loadMember(): start of the 1st record's payload
    // (bytecodeBase for plain; after magic/key for encoded).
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
        throw std::runtime_error("context return PC outside the member");
    if (parentContextReturns_.size() >= kMaxStackDepth)
        throw std::runtime_error("parent context stack exceeds the safety cap");
    parentContextReturns_.push_back(returnPc);
}

uint16_t ScriptVM::nextRand15() {
    // MSVC CRT rand(): isolated deterministic state from the default seed.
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
    // Poll items are derived from the current wait, not the snapshot:
    // restoring clears them so the host does not focus another screen's rectangle.
    currentPollItems_.clear(); currentPollWaiting_=false;
}

VmStep ScriptVM::selectClickTarget(bool secondary) {
    VmStep r;
    r.pc=pc_;
    r.nextPc=pc_;
    if(clickInteractionMode_!=4) {
        r.kind=VmStepKind::Error;
        r.detail="no CLICK_JUMP_TARGETS waiting for a click";
        return r;
    }
    const size_t anchor=clickJumpTargets_[secondary ? 1 : 0];
    if(anchor>=script_.anchors.size()) {
        r.kind=VmStepKind::Error;
        r.detail="click target points to an invalid anchor";
        return r;
    }
    pc_=anchorPc(anchor);
    clickInteractionMode_=0;
    pendingClickResult_=0;
    r.nextPc=pc_;
    r.detail="click "+std::string(secondary ? "secondary" : "primary")+
             " selected anchor="+std::to_string(anchor)+"; WINCTX mode 4 cleared";
    return r;
}

void ScriptVM::restoreSaveState(const SaveGameSlot& state) {
    sysvar1_=state.sysvar1;
    sysvar2_=state.sysvar2;
    stats_=state.stats;
    vars_=state.vars;
    // FLAG is not restored: FUN_0040a980 reads SYSVAR1/SYSVAR2/STAT/VAR and
    // seeks +0x10, skipping the FLAG block [1280..1295]. 0x23 writes FLAG, but
    // 0x24 never reads it back — within a session, FLAG only changes via 0x4d.
    // The tail is restored even before the C test: pcA/pcB go back to
    // the loop addresses [0x105c]/[0x1060]; pcC/names/selector stay in
    // savedContext_ (0x92 uses [0x1068]/[0x1074] after the load).
    loopPcA_=state.pcA;
    loopPcB_=state.pcB;
    savedContext_=state;
    // FUN_0040a980 also restores [0x1074]/[0x107d] (nameA/nameB),
    // [0x1064] (selector) and [0x1068] (pcC) BEFORE the C test — even
    // with C!=0. That is what makes the next 0x92 return to the loaded slot's
    // nameA/pcC (e.g.: the MENU LOAD list loads slot 2 and
    // 0x92 returns to MAIN 0x129f, the bit-239 branch), not to
    // the return of the 0x52 that entered MENU. The port's frame stack
    // is replaced by the restored single-slot context.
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
                 " empty (no member saved in the SAVE)";
        return r;
    }
    if (!memberLoader_) {
        r.kind=VmStepKind::SaveLoadRequest;
        r.contextMember=target;
        r.detail="LOAD_GAME requests slot "+std::to_string(unsigned(r.saveSlot))+
                 " -> member "+target+"; member loader not connected";
        return r;
    }
    altActive_=alt;
    mainMemberName_=s.nameA;
    altMemberName_=s.nameB;
    returns_.clear();
    parentContextReturns_.clear();
    contextFrames_.clear();
    // 0x52 return context, in the original's single-slot model
    // ([0x1068]/[0x1074]): the next 0x92 returns to nameA/pcC. The frame
    // is only pushed when pcC != 0; with pcC == 0 the single-slot
    // fallback (hasSavedReturn_) still reproduces the original.
    savedReturnPc_=s.pcC;
    hasSavedReturn_=true;
    if (s.pcC != 0) contextFrames_.push_back({s.nameA, s.pcC});
    const LoadResult loaded=loadMember(target);
    if (loaded==LoadResult::NotFound) {
        r.kind=VmStepKind::Halted;
        r.detail="LOAD_GAME failed to load member "+target+
                 "; end of script (FUN_00409c00 returns 0 -> end flag)";
        return r;
    }
    if (loaded==LoadResult::NotAScript) {
        r.kind=VmStepKind::Halted;
        r.detail="LOAD_GAME: member "+target+
                 " is a nametable or empty, not an executable script; end of script";
        return r;
    }
    // The loader leaves [0x1054] = buffer + bytecodeBase (member entry point);
    // 0x24 does not branch to pcA/pcB — those are loop addresses (0x14),
    // used only by 0x29. Execution resumes at the entry point, guided by the
    // restored stores; pc_ is already at the entry point after loadMember.
    r.nextPc=pc_;
    r.kind=VmStepKind::Executed;
    r.detail="LOAD_GAME slot "+std::to_string(unsigned(r.saveSlot))+" -> "+target+
             " (entry "+hex16(uint16_t(pc_))+"; selector "+std::to_string(s.selector)+
             "); stores restored; loopA="+hex16(s.pcA)+" loopB="+hex16(s.pcB)+
             "; 0x52 return restored to "+s.nameA+
             " pcC="+hex16(s.pcC);
    return r;
}

ScriptVM::LoadResult ScriptVM::loadMember(const std::string& name) {
    auto loaded = memberLoader_(name);
    if(!loaded) return LoadResult::NotFound;
    if(loaded->isEmpty || loaded->isNameTable) return LoadResult::NotAScript;
    // Encoded records already arrive decoded in loaded->logical, with
    // the anchors translated; the VM executes from the logical buffer.
    script_ = std::move(*loaded);
    currentMemberName_ = name;
    if(altActive_) altMemberName_ = name;
    else mainMemberName_ = name;
    // Entry point: the member's first instruction = the start of the first
    // record's payload. For a plain first record it is bytecodeBase itself
    // (the record's "magic" is the first instruction's header
    // — e.g.: TITLE starts with 0x70 PHONE_WINDOW "today the
    // [lottery..."); for an encoded first record it is after the magic
    // (+ XOR key). It is NOT anchor 0: real members have anchors[0] != 0
    // (TITLE 0xb8, MENU 0x147, GLBL2 0x276, MAYUMI 0x306) — the anchor
    // table lists event entry points, and the bytes before
    // anchor 0 are real code (setup/intro). Entering via anchor 0 makes
    // MAYUMI.DAT loop (5000 limit) instead of reaching
    // 0x52 -> 701. The original loader (FUN_00409c00) sets PC = buffer +
    // bytecodeBase, which matches the payload start for plain first
    // records.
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
    // TurnEnd audit (report §28): 99 opcodes checked against
    // the pseudos. 76 set op=-1 unconditionally, 16 conditionally
    // (branch already resolved in the step kind/detail) and 7 never
    // (0x32/0x35/0x3b/0x60/0x83/0x8a/0xa6). UiWait/Error did not run
    // the handler on the host, so they do not end the turn.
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
              r.detail.find("flag4 active")!=std::string::npos) {
        // 0x76 FLAG[4]!=0: flush + op=-1 directly (FUN_0040d1b0).
        r.turnEnd=true;
        if(r.kind==VmStepKind::Executed) r.kind=VmStepKind::TurnEnd;
    } else if(executed && r.opcode==0x90 && r.render &&
              r.render->mode==0 && r.render->body.size()>2 &&
              r.render->body[2]==8) {
        // 0x90 mode 0 submode 8: the only FUN_0040d710 branch with op=-1.
        r.turnEnd=true;
        if(r.kind==VmStepKind::Executed) r.kind=VmStepKind::TurnEnd;
    } else if(executed && r.opcode==0xad &&
              r.uiTrace.find("path=sync_poll")!=std::string::npos) {
        // synchronous 0xad sets op=-1; state 5 does not (FUN_0040e7b0).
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
    // Common uiTrace suffix: state relevant to the slot-2 chain at the
    // poll/test moment (before the jump), with no timestamp (replay).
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
    if (pc_ >= b.size()) { r.kind=VmStepKind::Error; r.detail="PC outside the member"; return r; }
    r.opcode=b[pc_];
    if (r.opcode==0xff) { r.kind=VmStepKind::Halted; r.detail="FF ends the script"; return r; }
    if (pc_+1>=b.size()) { r.kind=VmStepKind::Error; r.detail="truncated opcode at EOF"; return r; }
    size_t header=2; uint16_t len=b[pc_+1];
    if (b[pc_+1]&0x80) {
        if(pc_+2>=b.size()) { r.kind=VmStepKind::Error; r.detail="truncated u16 operand"; return r; }
        len=uint16_t(((uint16_t(b[pc_+1])<<8)|b[pc_+2])&0x7fff); header=3;
    }
    r.bodyLength=len;
    if (len>b.size()-(pc_+header)) { r.kind=VmStepKind::Error; r.detail="truncated instruction body"; return r; }
    const size_t next=pc_+header+len;
    r.nextPc=next;
    if(r.opcode==0x2b) {
        if(len<2) { r.kind=VmStepKind::Error; r.detail="CALL_EVENT without an anchor index"; return r; }
        const size_t anchor=(size_t(b[pc_+header])<<8)|b[pc_+header+1];
        if(anchor>=script_.anchors.size()) { r.kind=VmStepKind::Error; r.detail="CALL_EVENT points to an invalid anchor"; return r; }
        if(returns_.size()>=kMaxStackDepth) { r.kind=VmStepKind::Error; r.detail="CALL_EVENT exceeds the maximum safety depth"; return r; }
        returns_.push_back(next);
        pc_=anchorPc(anchor);
        r.nextPc=pc_; r.stackDepth=returns_.size(); r.detail="CALL anchor="+std::to_string(anchor);
        return r;
    }
    if(r.opcode==0x28) {
        if(len<2) { r.kind=VmStepKind::Error; r.detail="JUMP_ANCHOR without a u16 index"; return r; }
        const size_t anchor=readBe16(b,pc_+header);
        if(anchor>=script_.anchors.size()) {
            r.kind=VmStepKind::Error; r.detail="JUMP_ANCHOR points to an invalid anchor"; return r;
        }
        pc_=anchorPc(anchor);
        r.nextPc=pc_; r.detail="JUMP anchor="+std::to_string(anchor);
        return r;
    }
    if(r.opcode==0x2a) {
        if(len<5) { r.kind=VmStepKind::Error; r.detail="IF_RANDOM_CMP_JUMP requires divisor, mode, limit and anchor"; return r; }
        const size_t p=pc_+header;
        const uint8_t divisor=b[p], mode=b[p+1], threshold=b[p+2];
        if(divisor==0) { r.kind=VmStepKind::Error; r.detail="IF_RANDOM_CMP_JUMP with a zero divisor"; return r; }
        const size_t anchor=readBe16(b,p+3);
        const uint32_t value=uint32_t(nextRand15())%divisor;
        const bool branch=mode==0 ? value<threshold : mode==1 ? value==threshold : value>threshold;
        if(branch) {
            if(anchor>=script_.anchors.size()) { r.kind=VmStepKind::Error; r.detail="IF_RANDOM_CMP_JUMP points to an invalid anchor"; return r; }
            pc_=anchorPc(anchor);
            r.nextPc=pc_;
            r.detail="IF_RANDOM_CMP_JUMP rand="+std::to_string(value)+" passed; branch anchor="+std::to_string(anchor);
        } else {
            pc_=next;
            r.detail="IF_RANDOM_CMP_JUMP rand="+std::to_string(value)+" false";
        }
        return r;
    }
    if(r.opcode==0x24) {
        if(len<3) { r.kind=VmStepKind::Error; r.detail="LOAD_GAME requires operands P/A/B/C"; return r; }
        const size_t p=pc_+header;
        const uint8_t page=b[p], position=b[p+1], endFlag=b[p+2];
        r.saveSlot=uint8_t((unsigned(page+0x54u)*3u+position)&0xffu);
        r.saveEndsTurn=endFlag!=0;
        if(!saveLoader_) {
            r.kind=VmStepKind::SaveLoadRequest;
            r.detail="LOAD_GAME requests slot "+std::to_string(r.saveSlot)+
                     (r.saveEndsTurn ? "; after reading SAVE, ends the turn" : "; after reading SAVE, restores the context")+
                     "; SAVE service not connected";
            return r;
        }
        auto loaded=saveLoader_(r.saveSlot);
        if(!loaded) {
            r.kind=VmStepKind::Error;
            r.detail="LOAD_GAME did not read slot "+std::to_string(r.saveSlot)+
                     " from the SAVE (file missing, truncated or invalid slot)";
            return r;
        }
        // FUN_0040a980 restores the stores (without FLAG — see restoreSaveState)
        // and only then decides the turn: with C!=0 it ends without loading a member.
        restoreSaveState(*loaded);
        if(r.saveEndsTurn) {
            pc_=next;
            r.nextPc=pc_;
            r.kind=VmStepKind::TurnEnd;
            r.detail="LOAD_GAME slot "+std::to_string(r.saveSlot)+
                     ": stores restored; ends the turn (C!=0); member not loaded";
            return r;
        }
        return applyLoadedSlot(*loaded, r);
    }
    if(r.opcode==0x18 || r.opcode==0x19) {
        if(len<2) { r.kind=VmStepKind::Error; r.detail="LOAD_PAGE requires an index and a resource name"; return r; }
        const size_t p=pc_+header;
        r.pageIndex=b[p];
        for(size_t i=1;i<std::min<size_t>(len,9);++i) {
            const uint8_t ch=b[p+i];
            if(ch==0 || ch=='\r' || ch==' ') break;
            r.contextMember.push_back(static_cast<char>(ch));
        }
        if(r.contextMember.empty()) { r.kind=VmStepKind::Error; r.detail="LOAD_PAGE without a resource name"; return r; }
        // FUN_0040a430/0040a4e0: loads/decodes the page, sets the
        // current opcode to -1 and returns 1; the dispatcher advances the PC
        // to the next instruction. It is end-of-turn, not a halt: the
        // runtime resolves the request (ResourceService) and the next turn
        // resumes at next. Without resolution, the request stays recorded.
        pc_=next;
        r.nextPc=pc_;
        r.kind=VmStepKind::TurnEnd;
        r.detail=std::string(r.opcode==0x18 ? "LOAD_PAGE_EN" : "LOAD_PAGE_DE")+
                 " page="+std::to_string(r.pageIndex)+" resource="+r.contextMember+
                 "; ends the turn (op=-1)";
        return r;
    }
    if(r.opcode==0x23) {
        if(len<3) { r.kind=VmStepKind::Error; r.detail="SAVE_GAME requires operands P/A/B/C"; return r; }
        const size_t p=pc_+header;
        const uint8_t page=b[p], position=b[p+1], dialogFlag=b[p+2];
        r.saveSlot=uint8_t((unsigned(page+0x54u)*3u+position)&0xffu);
        r.saveShowsDialog=dialogFlag==0;
        if(!saveWriter_) {
            r.kind=VmStepKind::SaveWriteRequest;
            r.detail="SAVE_GAME requests writing slot "+std::to_string(r.saveSlot)+
                     (r.saveShowsDialog ? "; shows confirmation after saving" : "; no confirmation")+
                     "; SAVE service not connected";
            return r;
        }
        const SaveGameSlot snap=snapshotSaveState();
        // FUN_0040a6b0 does not call FUN_00409f70: 0x23 writes only the SAVE
        // slot, never the END (see save_service.hpp).
        if(!saveWriter_(r.saveSlot, snap)) {
            r.kind=VmStepKind::Error;
            r.detail="SAVE_GAME failed to write slot "+std::to_string(r.saveSlot)+
                     "; original file preserved";
            return r;
        }
        if(!r.saveShowsDialog) {
            // FUN_0040a6b0: C!=0 sets the current opcode to -1 after saving
            // (it is not the end flag [0x1048]); the dispatcher has already advanced the
            // PC to the next instruction and the next turn resumes from there.
            pc_=next;
            r.nextPc=pc_;
            r.kind=VmStepKind::TurnEnd;
            r.detail="SAVE_GAME slot "+std::to_string(r.saveSlot)+
                     " written; ends the turn (C!=0)";
            return r;
        }
        pc_=next;
        r.detail="SAVE_GAME slot "+std::to_string(r.saveSlot)+
                 " written (backup + atomic replacement); END not written by 0x23"+
                 "; shows confirmation after saving";
        return r;
    }
    if(r.opcode==0x17) {
        if(len<1) { r.kind=VmStepKind::Error; r.detail="DISPLAY_STATE_17 requires one byte"; return r; }
        uint8_t mode=b[pc_+header];
        if(mode==1) mode=3;
        displayMode88_=mode;
        displayFlag28_=(mode==0);
        pc_=next;
        r.detail="display[0x88] <- "+std::to_string(mode)+", display[0x28] <- "+
                 (displayFlag28_ ? "1" : "0");
        return r;
    }

    // ---- Drawing opcodes (Phase H): the VM decodes the operands
    // faithfully to the handler and emits a RenderRequest; the RenderService
    // does the drawing. TurnEnd where the pseudo sets [0x1044]=-1.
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
            "CLEAR_SCREENS (FUN_00406b70+004105a0); ends the turn (op=-1)");
        if(r.opcode==0x31 || r.opcode==0x34) {
            auto step=emit(RenderKind::ShowBg,true,
                std::string(r.opcode==0x31?"SHOW_BG_ON":"SHOW_BG_OFF")+
                " display[0x1824]="+std::to_string(r.opcode==0x31?1:0)+
                "; ends the turn (op=-1)");
            step.render->mode=r.opcode==0x31?1:0;
            return step;
        }
        if(r.opcode==0x32) return emit(RenderKind::PaletteFadeBlack,false,
            "PALETTE_FADE_BLACK: palette 1..254 black (FUN_0040aee0)");
        if(r.opcode==0x35) return emit(RenderKind::RefreshDisplay,false,
            "REFRESH_DISPLAY (FUN_004107b0)");
        if(r.opcode==0x33) {
            // FUN_0040af40: name, flags byte, [x/y u16BE if flags&2];
            // FUN_00413260(display,name,x,y,flags&1,flags): layer
            // flags&1, f1/f2 origin added only without flags&2 (FUN_00402e80).
            auto [name,used]=readMemberName(b,p,len);
            if(name.empty() || used>=len) {
                r.kind=VmStepKind::Error;
                r.detail="SPRITE_LOAD_CGR without a valid name/flags"; return r;
            }
            const uint8_t flags=b[p+used];
            int x=0,y=0;
            if(flags&2) {
                if(used+5>len) { r.kind=VmStepKind::Error;
                    r.detail="SPRITE_LOAD_CGR flags&2 without x/y"; return r; }
                x=readBe16(b,p+used+1); y=readBe16(b,p+used+3);
            }
            auto step=emit(RenderKind::SpriteLoad,true,
                "SPRITE_LOAD_CGR "+name+" flags="+std::to_string(flags)+
                " layer="+std::to_string(flags&1)+
                ((flags&2)?" xy="+std::to_string(x)+","+std::to_string(y)
                          :" xy=origin")+
                "; ends the turn (op=-1)");
            step.render->name=name; step.render->flags=flags;
            step.render->x=x; step.render->y=y;
            return step;
        }
        if(r.opcode==0x36) {
            // FUN_0040b070: 16 B frame (subop,b2,b3,op#1..op#4,
            // b4,op#5,op#6) or 22 B with s1/s2/s3. op#1/op#5 aligned
            // &~7 in the prologue. b2=transparent index, b3=source
            // surface, b4=destination surface (installer 0x410c70,
            // docs/pseudos_parciais.md). Synchronous subops (0,2,6-9,
            // 0x1d) fall into the 0x40b8fc epilogue ([VM+0x1044]=-1:
            // TurnEnd); sub 1 and 0x14-0x20 (except 0x1d) only install
            // the effect and return with [VM+0x1044]=0x36 — the VM stays
            // frozen until the stepper (0x410d40) finishes. The port
            // applies the final state immediately, but does not fake the
            // TurnEnd: the step is Executed.
            if(len<16) { r.kind=VmStepKind::Error;
                r.detail="DISPLAY_GROUP_CMD frame smaller than 16 B"; return r; }
            RenderRequest req; req.kind=RenderKind::DisplayGroup;
            req.mode=b[p]; req.b2=b[p+1]; req.b3=b[p+2]; req.b4=b[p+11];
            const size_t offs[6]={3,5,7,9,12,14};
            for(int i=0;i<6;++i) {
                if(!resolveVar(readBe16(b,p+offs[i]),req.ops[i])) {
                    r.kind=VmStepKind::Error;
                    r.detail="invalid VAR reference in DISPLAY_GROUP_CMD";
                    return r;
                }
            }
            req.ops[0]&=~7; req.ops[4]&=~7;
            if(len>=22) {
                for(int i=0;i<3;++i)
                    if(!resolveVar(readBe16(b,p+16+2*i),req.extra[i])) {
                        r.kind=VmStepKind::Error;
                        r.detail="invalid VAR reference in DISPLAY_GROUP_CMD extra";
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
                (asyncFx ? "; asynchronous effect installed (op=0x36, stepper)"
                         : "; ends the turn (op=-1)");
            return r;
        }
        if(r.opcode==0x38 || r.opcode==0x16 || r.opcode==0xa3 ||
           r.opcode==0x84 || r.opcode==0x87) {
            auto [name,used]=readMemberName(b,p,len);
            (void)used;
            if(name.empty()) { r.kind=VmStepKind::Error;
                r.detail="drawing opcode without a member name"; return r; }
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
                "; ends the turn (op=-1)");
            step.render->name=name;
            return step;
        }
        if(r.opcode==0x39) return emit(RenderKind::FxRenderPass,true,
            "MRS_FX_RENDER_PASS (FUN_00402d00); ends the turn (op=-1)");
        if(r.opcode==0x3b) {
            if(len<3) { r.kind=VmStepKind::Error;
                r.detail="ANIM_START requires id/dx/dy"; return r; }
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
            // (4133f0 writes R,G,B in that order); v==0 and mode!=4 -> 0xf7;
            // modes 0,1,2,3,5 set op=-1; 4 and 6 do not.
            if(len<5) { r.kind=VmStepKind::Error;
                r.detail="FADE_CTRL requires 5 bytes"; return r; }
            const int mode=b[p];
            int v=b[p+1]; if(v==0 && mode!=4) v=0xf7;
            const bool turnEnd=mode==0||mode==1||mode==2||mode==3||mode==5;
            auto step=emit(RenderKind::FadeCtrl,turnEnd,
                "FADE_CTRL mode="+std::to_string(mode)+
                " v="+std::to_string(v)+
                " rgb="+std::to_string(b[p+4]*17)+","+
                std::to_string(b[p+3]*17)+","+std::to_string(b[p+2]*17)+
                (turnEnd?"; ends the turn (op=-1)":""));
            step.render->mode=mode; step.render->color=v;
            step.render->ops={b[p+2],b[p+3],b[p+4],0,0,0};
            return step;
        }
        if(r.opcode==0x90) {
            if(len<1) { r.kind=VmStepKind::Error;
                r.detail="BG_FRAME_CTRL requires mode"; return r; }
            if(b[p]==1) {
                if(len<9) { r.kind=VmStepKind::Error;
                    r.detail="BG_FRAME_CTRL mode1 requires 4 u16"; return r; }
                auto step=emit(RenderKind::BgFrameCtrl,true,
                    "BG_FRAME_CTRL mode=1 frame="+std::to_string(readBe16(b,p+1))+
                    ","+std::to_string(readBe16(b,p+3))+","+
                    std::to_string(readBe16(b,p+5))+","+
                    std::to_string(readBe16(b,p+7))+"; ends the turn (op=-1)");
                step.render->mode=1;
                step.render->x=readBe16(b,p+1); step.render->y=readBe16(b,p+3);
                step.render->w=readBe16(b,p+5); step.render->h=readBe16(b,p+7);
                return step;
            }
            auto step=emit(RenderKind::BgFrameCtrl,false,
                "BG_FRAME_CTRL mode="+std::to_string(b[p])+
                " (FUN_0040d710, without pseudo)");
            step.render->mode=b[p];
            return step;
        }
        if(r.opcode==0x12 || r.opcode==0xa2) {
            // 0x12 FUN_0040a050: 3 u16 deref + fixed h=0x3c, text
            // layer. 0xa2 FUN_0040e040: 4 raw u16, h aligned >>4<<4,
            // overlay layer. Both only record the capture
            // rectangle on the object (FUN_004022d0) and set op=-1.
            if(len<(r.opcode==0x12?6u:8u)) { r.kind=VmStepKind::Error;
                r.detail="CAPTURE_BG requires a rectangle"; return r; }
            int vals[4]={0,0,0,0x3c};
            for(int i=0;i<(r.opcode==0x12?3:4);++i) {
                if(r.opcode==0x12) {
                    if(!resolveVar(readBe16(b,p+2*i),vals[i])) {
                        r.kind=VmStepKind::Error;
                        r.detail="invalid VAR reference in CAPTURE_TEXT_BG";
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
                "; ends the turn (op=-1)");
            step.render->x=vals[0]; step.render->y=vals[1];
            step.render->w=vals[2]; step.render->h=vals[3];
            return step;
        }
        if(r.opcode==0xa4) {
            if(len<1) { r.kind=VmStepKind::Error;
                r.detail="OVERLAY_ENABLE requires one byte"; return r; }
            auto step=emit(RenderKind::OverlayEnable,true,
                "OVERLAY_ENABLE "+std::to_string(b[p]!=0?1:0)+
                "; ends the turn (op=-1)");
            step.render->mode=b[p]!=0?1:0;
            return step;
        }
        if(r.opcode==0xa5) {
            // FUN_0040e1e0: 6 raw u16BE + name -> FUN_00402680.
            if(len<13) { r.kind=VmStepKind::Error;
                r.detail="OVERLAY_SUB_CONFIG requires 6 u16 + name"; return r; }
            auto [name,used]=readMemberName(b,p+12,len-12);
            (void)used;
            auto step=emit(RenderKind::OverlaySubConfig,true,
                "OVERLAY_SUB_CONFIG "+name+"; ends the turn (op=-1)");
            step.render->name=name;
            for(int i=0;i<6;++i) step.render->ops[i]=readBe16(b,p+2*i);
            return step;
        }
    }
    // ---- Audio opcodes (Phase I): pseudos 0x40c810 (0x60),
    // 0x40c830 (0x61), 0x40c930 (0x62), 0x40c990 (0x63), 0x40c9c0
    // (0x64), 0x40cc30 (0x65), 0x40ccf0 (0x66), 0x40cdf0 (0x67).
    // The VM emits an AudioRequest; the AudioService does the playing.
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
            // FUN_00407220(midi,500) unconditional, without op=-1.
            req.kind=AudioKind::MidiSetVolume; req.volume=500;
            return finish(false,"MIDI_SET_VOLUME volume=500 (handler constant)");
        }
        if(r.opcode==0x61) {
            // Name (FUN_00409d40) + 2 bytes; byte0==0 plays after opening.
            auto [name,used]=readMemberName(b,p,len);
            if(name.empty() || used+2>len) {
                r.kind=VmStepKind::Error;
                r.detail="LOAD_MIDI without a valid name/bytes"; return r;
            }
            req.kind=AudioKind::MidiLoad; req.name=name;
            req.playNow=b[p+used]==0; req.enabled=midiGate;
            req.body.assign(b.begin()+p+used,b.begin()+p+len);
            return finish(true,"LOAD_MIDI "+name+
                " play="+(req.playNow?"1":"0")+
                " gate="+(midiGate?"on":"off")+
                "; ends the turn (op=-1)");
        }
        if(r.opcode==0x62) {
            req.kind=AudioKind::MidiPlay; req.enabled=midiGate;
            return finish(true,std::string("PLAY_MIDI gate=")+
                (midiGate?"on":"off")+"; ends the turn (op=-1)");
        }
        if(r.opcode==0x63) {
            req.kind=AudioKind::MidiStop;
            return finish(true,"STOP_MIDI; ends the turn (op=-1)");
        }
        if(r.opcode==0x64) {
            // Name + 7 bytes: byte0==0 plays right away, byte5=DAT+0xc8,
            // byte6=slot (handle at this+0x10a0+slot*4). Without the PCM
            // gate: op=-1 only. Slot busy with PCM playing: stop and
            // free it before loading (recorded in the request).
            auto [name,used]=readMemberName(b,p,len);
            if(name.empty() || used+7>len) {
                r.kind=VmStepKind::Error;
                r.detail="WAV_LOAD without a valid name/7 bytes"; return r;
            }
            req.kind=AudioKind::WavLoad; req.name=name;
            req.playNow=b[p+used]==0;
            req.loopByte=b[p+used+5]; req.slot=b[p+used+6];
            req.enabled=pcmGate;
            req.body.assign(b.begin()+p+used,b.begin()+p+used+7);
            const bool replaced=wavSlotLoaded_[uint8_t(req.slot)];
            if(pcmGate) wavSlotLoaded_[uint8_t(req.slot)]=true;
            // TurnEnd: load-only, gate off, failure, or loopByte==0.
            // Success with loopByte!=0 returns without op=-1 (pseudo).
            const bool turnEnd=!pcmGate || !req.playNow ||
                               !audioPlayOk_ || req.loopByte==0;
            return finish(turnEnd,"WAV_LOAD "+name+
                " slot="+std::to_string(req.slot)+
                " play="+(req.playNow?"1":"0")+
                " loop="+std::to_string(req.loopByte)+
                " gate="+(pcmGate?"on":"off")+
                (replaced?" replaces_slot=1":"")+
                (turnEnd?"; ends the turn (op=-1)":""));
        }
        if(r.opcode==0x65) {
            // 6 bytes: byte4=DAT+0xc8, byte5=slot. Only plays with the PCM
            // gate and a handle present; success+loop!=0 without op=-1.
            if(len<6) { r.kind=VmStepKind::Error;
                r.detail="WAV_PLAY requires 6 bytes"; return r; }
            req.kind=AudioKind::WavPlay;
            req.loopByte=b[p+4]; req.slot=b[p+5]; req.enabled=pcmGate;
            const bool loaded=wavSlotLoaded_[uint8_t(req.slot)];
            const bool turnEnd=!(pcmGate && loaded && audioPlayOk_ &&
                                 req.loopByte!=0);
            return finish(turnEnd,"WAV_PLAY slot="+
                std::to_string(req.slot)+
                " loop="+std::to_string(req.loopByte)+
                " gate="+(pcmGate?"on":"off")+
                " loaded="+(loaded?"1":"0")+
                (turnEnd?"; ends the turn (op=-1)":""));
        }
        if(r.opcode==0x66) {
            // SE_SETUP: PCM busy -> PC-=2 + op=-1 + ret 0 (retry
            // next turn; that is the engine's real wait). The name
            // requires the "SE" prefix unless FLAG[4]; gate FLAG[14];
            // stores the pending [0x1094] and prepares the PCM (0x40ce60).
            if(pcmBusy_) {
                r.kind=VmStepKind::TurnEnd;
                r.nextPc=pc_;
                r.detail="SE_SETUP waits: PCM busy (retry, PC-=2)";
                return r;
            }
            auto [name,used]=readMemberName(b,p,len);
            if(name.empty() || used+1>len) {
                r.kind=VmStepKind::Error;
                r.detail="SE_SETUP without a valid name/byte"; return r;
            }
            req.kind=AudioKind::SeSetup; req.name=name; req.enabled=pcmGate;
            req.body.assign(b.begin()+p+used,b.begin()+p+len);
            const bool prefixOk=name.size()>=2 && name[0]=='S' && name[1]=='E';
            if(!prefixOk && flags_[4]==0) {
                pendingSeName_.clear(); req.enabled=false;
                return finish(true,"SE_SETUP "+name+
                    " rejected: no SE prefix and FLAG[4]=0"+
                    "; ends the turn (op=-1)");
            }
            if(pcmGate) pendingSeName_=name;
            return finish(true,"SE_SETUP "+name+
                " gate="+(pcmGate?"on":"off")+
                "; ends the turn (op=-1)");
        }
        // 0x67 SE_START_POLL: gate + pending -> DAT+0xc8=1 and
        // waveOutWrite; if queued (ret!=0) it returns without op=-1 and
        // without clearing the pending item; failure clears it and sets op=-1.
        req.kind=AudioKind::SeStart; req.name=pendingSeName_;
        req.loopByte=1; req.enabled=pcmGate && !pendingSeName_.empty();
        if(req.enabled && audioPlayOk_) {
            return finish(false,"SE_START_POLL "+req.name+
                " loop=1 enfileirado");
        }
        if(req.enabled && !audioPlayOk_) pendingSeName_.clear();
        return finish(true,"SE_START_POLL "+
            (req.name.empty()?std::string("(none pending)"):req.name)+
            " gate="+(pcmGate?"on":"off")+
            "; ends the turn (op=-1)");
    }
    if(r.opcode==0x3a) {
        if(len<10) { r.kind=VmStepKind::Error; r.detail="PAGE_DRAW_RECTANGLE requires 10 bytes"; return r; }
        const size_t p=pc_+header;
        auto resolve=[&](uint16_t value, uint16_t& out, const char* field) -> bool {
            if(value&0x8000) {
                const size_t index=value&0x7fff;
                if(index>=vars_.size()) {
                    r.kind=VmStepKind::Error;
                    r.detail=std::string("invalid VAR reference in PAGE_DRAW_RECTANGLE.")+field;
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
        // FUN_0040b9f0: modes 0,1,2 set op=-1 (2 then falls through into 3);
        // mode 3 does not end the turn.
        if(lastRectangleMode_!=3) r.kind=VmStepKind::TurnEnd;
        r.detail="PAGE_DRAW_RECTANGLE mode="+std::to_string(lastRectangleMode_)+
                 " color="+std::to_string(lastRectangleColor_)+" flags="+std::to_string(lastRectangleFlags_)+
                 " rect="+std::to_string(lastRectangle_[0])+","+std::to_string(lastRectangle_[1])+","+
                 std::to_string(lastRectangle_[2])+","+std::to_string(lastRectangle_[3])+
                 (lastRectangleMode_!=3?"; ends the turn (op=-1)":"");
        return r;
    }
    if(r.opcode==0xad) {
        if(len<7) { r.kind=VmStepKind::Error; r.detail="DEFINE_CLICK_HOTSPOT requires 7 bytes"; return r; }
        const size_t p=pc_+header;
        lastHotspotOperands_={readBe16(b,p),readBe16(b,p+2),readBe16(b,p+4)};
        lastHotspotMode_=b[p+6];
        ++hotspotRequestCount_;
        // Real semantics (FUN_0040e7b0 + FUN_00404550/FUN_004046f0, read):
        // the operands are NOT x/y. p1/p2 are jump anchors
        // (confirm/cancel), the 3rd operand is the item-list anchor
        // (FUN_00409dd0 = buffer+base+anchors[n]; 15-byte items starting
        // at anchor+2, i.e. the bodies of the following 0xae instructions) and
        // the final byte is the item COUNT. display[0x88]&4 selects the
        // asynchronous state-5 path (FUN_004046f0); otherwise the synchronous poll
        // FUN_00404550: Enter/Space/left click -> p1, Esc/right
        // click -> p2, hover over an item -> the item's anchor, otherwise it returns
        // 1 and the script continues to the 0xae sequence.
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
                     " (UI pending)";
            r.uiTrace = pollHead + " result=legacy_record" + uiSuffix();
            return r;
        }
        if(!itemsOk) {
            r.kind=VmStepKind::Error;
            r.detail="INPUT_POLL invalid item list: list_anchor="+std::to_string(listAnchor)+
                     " items="+std::to_string(itemCount);
            r.uiTrace = pollHead + " result=items_invalid" + uiSuffix();
            return r;
        }
        // Additive exposure of the items for a control host: the same
        // hit-test/event as below, without touching the trace or semantics.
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
                     "; queue exhausted, exact wait without advancing";
            r.uiTrace = pollHead + " result=queue_exhausted input_idx=-1" + uiSuffix();
            return r;
        }
        const ScriptedInput in = inputQueue_[inputIdx_];
        r.inputConsumed = int(inputIdx_);
        ++inputIdx_;
        const bool hasPos = in.kind==InputKind::Hover || in.kind==InputKind::ClickLeft ||
                            in.kind==InputKind::ClickRight;
        if(hasPos) { clipMinX_=in.x; clipMinY_=in.y; mousePosSet_=true; }
        // Item hit-test (FUN_00404920/FUN_00404970): PtInRect + event.
        int hitItem=-1; int hitEvent=0;
        // Enter in state 5 uses the hover from the last MouseMove (a6).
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
            // FUN_00404550: keys/buttons take priority over hover.
            if(in.kind==InputKind::KeyEnter || in.kind==InputKind::KeySpace ||
               in.kind==InputKind::ClickLeft) { result="confirm_p1"; target=p1; }
            else if(in.kind==InputKind::KeyEscape || in.kind==InputKind::ClickRight) {
                result="cancel_p2"; target=p2;
            } else if(hitItem>=0) { result="hover_item"; target=items[hitItem].anchor; }
            else { result="hover_miss_fallthrough"; fallthrough=true; }
        } else {
            // Asynchronous state 5 (FUN_004046f0 + completion extracted from the
            // binary: LUp 403bb0/Enter 404190/RUp 403ec0/
            // Esc 404360, XOR15 highlight 403930 with no sound). Click/Enter
            // over an item jumps to the item's anchor; with no hover it is
            // FALLTHROUGH (it does not confirm p1 — p1 belongs to the synchronous poll and to
            // state 4); Esc/right click always cancels to p2.
            if((in.kind==InputKind::ClickLeft || in.kind==InputKind::KeyEnter ||
                in.kind==InputKind::KeySpace) && hitItem>=0) {
                result="item_select"; target=items[hitItem].anchor;
            } else if(in.kind==InputKind::KeyEscape || in.kind==InputKind::ClickRight) {
                result="cancel_p2"; target=p2;
            } else if(in.kind==InputKind::Hover && hitItem>=0) {
                // In the original, hover only does the XOR15 highlight; in the deterministic
                // queue, a hover entry resolves the selection.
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
            // Schedule -> menu (report §40): SYSVAR1 bit 251 is the
            // "schedule options already drawn" flag (MENU 0x3f5 sets it after
            // drawing; MENU entry 0x213 clears it; 0x3c7 skips drawing
            // if set). When leaving for the panel, the menu background copy
            // erases the options from the screen, but returning via TODAY'S ACTION
            // (anchor 7) does not go through the entry cleanup: without clearing the
            // flag here, the script skips the redraw and the schedule comes back without
            // COLLEGE/ART LEARNING/PLEASURE. In the original the options
            // persist (text retained in WINCTX/paint); clearing the flag makes
            // the script itself redraw them on return, the same visible and
            // clickable result.
            sysvar1_[31] = uint8_t(sysvar1_[31] & ~0x08);
        }
        if(fallthrough) {
            pc_=next; r.nextPc=pc_;
            r.detail="INPUT_POLL "+inputKindName(in.kind)+" no item; continues to 0xae";
            return r;
        }
        if(target<0 || size_t(target)>=script_.anchors.size()) {
            r.kind=VmStepKind::Error;
            r.detail="INPUT_POLL invalid target anchor="+std::to_string(target);
            return r;
        }
        pc_=anchorPc(size_t(target)); r.nextPc=pc_;
        r.detail="INPUT_POLL "+inputKindName(in.kind)+" -> "+result+
                 " anchor="+std::to_string(target);
        return r;
    }
    if(r.opcode==0xae) {
        if(len<13) { r.kind=VmStepKind::Error; r.detail="MOUSE_REGION_MATCH requires 13 bytes"; return r; }
        const size_t p=pc_+header;
        const uint16_t x1=readBe16(b,p), y1=readBe16(b,p+2);
        const uint16_t x2=readBe16(b,p+4), y2=readBe16(b,p+6);
        const uint16_t anchor=readBe16(b,p+8);
        const uint8_t type=b[p+10];
        const uint16_t index=readBe16(b,p+11);
        if(inputQueueMode_ && !mousePosSet_) {
            // No mouse delivered yet: this wait consumes the next
            // positional queue entry; a key does not move the mouse.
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
                         "; no positional entry in the queue, exact wait without advancing";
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
            // Faithful evaluation of FUN_0040e8b0 (docs/pseudos/pseudo_0x40e8b0.c):
            // region hit-test with the mouse point ([0x1018]/[0x101c]) and,
            // inside the region, the event test (type 0/1: SYSVAR1/2 bit;
            // 2: STAT != 0; 3: VAR != 0). On a match, it jumps to the
            // operand anchor; otherwise it advances (the script loop tests
            // again, as the real game does every tick).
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
                if(anchor>=script_.anchors.size()) { r.kind=VmStepKind::Error; r.detail="MOUSE_REGION_MATCH points to an invalid anchor"; return r; }
                const uint16_t matchX=clipMinX_, matchY=clipMinY_;
                if(!inputQueueMode_ && mouseClickIdx_+1<mouseClicks_.size()) {
                    ++mouseClickIdx_;
                    clipMinX_=mouseClicks_[mouseClickIdx_].first;
                    clipMinY_=mouseClicks_[mouseClickIdx_].second;
                }
                pc_=anchorPc(anchor);
                r.nextPc=pc_;
                r.detail="MOUSE_REGION_MATCH mouse at ("+std::to_string(matchX)+","+std::to_string(matchY)+") in the region; branch anchor="+std::to_string(anchor);
                return r;
            }
            pc_=next;
            r.detail="MOUSE_REGION_MATCH no match (mouse outside the region or false event); advances";
            return r;
        }
        if(!skipUi) {
            r.kind=VmStepKind::UiWait;
            r.detail="MOUSE_REGION_MATCH depends on mouse position/input";
            r.uiTrace = uiHead("mouse_region") + " result=ui_wait" + uiSuffix();
            return r;
        }
        pc_=next;
        r.detail="MOUSE_REGION_MATCH structurally ignored; branch/input not evaluated";
        r.uiTrace = uiHead("mouse_region") + " result=skip_ui" + uiSuffix();
        return r;
    }
    if(r.opcode==0x91) {
        // FUN_0040d820: FUN_0040eb40 pops; with an empty stack the helper
        // does not change the PC (which already points to the next instruction) and the
        // handler sets op=-1 — end of turn, not an error. The host may
        // overwrite the PC via the click (state 4) before the next turn.
        if(returns_.empty()) {
            pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
            r.detail="VM_RETURN with an empty stack; PC kept at the next instruction, ends the turn (op=-1)";
            return r;
        }
        pc_=returns_.back(); returns_.pop_back(); r.nextPc=pc_; r.stackDepth=returns_.size(); r.detail="RETURN"; r.kind=VmStepKind::TurnEnd;
        return r;
    }
    if(r.opcode==0x13) {
        if(parentContextReturns_.empty()) {
            pc_=next;
            r.detail="POP_PARENT_CTX: empty stack; PC preserved by the helper, instruction consumed";
        } else {
            pc_=parentContextReturns_.back();
            parentContextReturns_.pop_back();
            r.nextPc=pc_;
            r.detail="POP_PARENT_CTX: return restored; depth="+
                     std::to_string(parentContextReturns_.size());
        }
        r.stackDepth=returns_.size();
        return r;
    }
    if(r.opcode==0x94) {
        if(len<3) { r.kind=VmStepKind::Error; r.detail="VAR_SET_RANDOM requires mode/index/max"; return r; }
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
        if(len<2) { r.kind=VmStepKind::Error; r.detail="SET_DISPLAY_FIELD_202C requires u16"; return r; }
        displayField202C_=readBe16(b,pc_+header);
        pc_=next;
        r.detail="display[0x202c] <- "+std::to_string(displayField202C_);
        return r;
    }
    if(r.opcode==0x72) {
        if(len<1) { r.kind=VmStepKind::Error; r.detail="WINDOW_SET_PHASE requires one byte"; return r; }
        windowPhase_=b[pc_+header]; pc_=next;
        r.detail="WINDOW_SET_PHASE <- "+std::to_string(windowPhase_);
        return r;
    }
    if(r.opcode==0x73) {
        if(len<1) { r.kind=VmStepKind::Error; r.detail="SET_TEXTSTYLE_ALL requires one byte"; return r; }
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
                r.detail="PHONE_WINDOW_SOFT delegates to PHONE_WINDOW (handler returns 1; window recorded)";
                r.uiTrace=uiHead("phone_soft")+" flag4=0 text="+
                    winctxText_+" result=window_registered"+uiSuffix();
                return r;
            }
            if(!skipUi) { r.kind=VmStepKind::UiWait; r.detail="PHONE_WINDOW_SOFT delegates to PHONE_WINDOW and waits for UI"; return r; }
            pc_=next; r.detail="PHONE_WINDOW_SOFT delegates to PHONE_WINDOW (UI structurally ignored)";
            return r;
        }
        // FUN_00406b70 flushes the interactive window and all four text slots;
        // only the five text-style values are represented by this partial VM.
        textStyles_.fill(0); winctxActive_=false; pc_=next;
        r.detail="PHONE_WINDOW_SOFT flag4 active: representable flush of the window styles";
        return r;
    }
    if(r.opcode==0x75) {
        if(len<3) { r.kind=VmStepKind::Error; r.detail="WINDOW_COLORTIMER requires three bytes"; return r; }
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
        if(len<1) { r.kind=VmStepKind::Error; r.detail="window operation requires a slot index"; return r; }
        const uint8_t slot=b[pc_+header];
        if(slot>=4) { r.kind=VmStepKind::Error; r.detail="window slot index outside the range 0..3"; return r; }
        if(r.opcode==0x80) { lastWindowFlush_=slot; ++windowFlushCount_; }
        else { lastWindowRedraw_=slot; ++windowRedrawCount_; }
        windowDrawn_[slot]=true;  // WINCTX+0x2c (target of the 0x85 flush)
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
                 std::string(" requested for slot ")+std::to_string(slot);
        return r;
    }
    if(r.opcode==0x88) {
        if(len<1) { r.kind=VmStepKind::Error; r.detail="GROUP_FLAG_D0 requires one byte"; return r; }
        groupFlagD0_=(b[pc_+header]==0); pc_=next;
        r.detail=std::string("GROUP_FLAG_D0 <- ")+(groupFlagD0_ ? "true" : "false");
        return r;
    }
    if(r.opcode==0x8a) {
        pc_=next; r.detail="NOP_SYNC_8A";
        return r;
    }
    if(r.opcode==0x95) {
        if(len<6) { r.kind=VmStepKind::Error; r.detail="MULTI_TARGET_WRITE requires six bytes"; return r; }
        const size_t p=pc_+header;
        const uint8_t selector=b[p];
        const uint16_t start=readBe16(b,p+1), count=readBe16(b,p+3);
        const uint8_t value=b[p+5];
        // Selectors 0/1 write to the SYSVAR1/SYSVAR2 bit banks
        // (VM+0x04/VM+0x08, handler 0x40d960 -> FUN_00405440), not to
        // separate bitsets: that is how the script sets the choice-item
        // event bits (e.g. SYSVAR2 200..203 in scene
        // 701). The bit-bank limit is 2048; STAT/VAR, 256.
        if(size_t(start)+count>(selector<=1 ? 2048u : 256u)) {
            r.kind=VmStepKind::Error; r.detail="MULTI_TARGET_WRITE goes past the state bank"; return r;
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
            r.kind=VmStepKind::Error; r.detail="MULTI_TARGET_WRITE invalid selector"; return r;
        }
        pc_=next;
        r.detail=selector<=1 ? "MULTI_TARGET_WRITE SYSVAR"+std::to_string(selector+1)+"["+
                 std::to_string(start)+".."+std::to_string(size_t(start)+count)+") <- "+std::to_string(value) :
                 std::string(selector==2 ? "MULTI_TARGET_WRITE STAT[" : "MULTI_TARGET_WRITE VAR[")+ 
                 std::to_string(start)+".."+std::to_string(size_t(start)+count)+") <- "+std::to_string(value);
        return r;
    }
    if(r.opcode==0x53) {
        // FUN_0040c6d0, pinned down in the pseudo: mode 1 writes
        // savebuf[index]=value without a refresh; mode 2 does not touch RAM
        // (commit-only); any other mode (incl. 0) refreshes the
        // END (FUN_00409e00) before writing — if the refresh fails,
        // op=-1 + [0x1048]=1 and the handler aborts WITHOUT persisting. On
        // every other path the handler ends with FUN_00409f70:
        // the END is (re)written on every 0x53, not on SAVE_GAME. There is no
        // UI wait in any mode (the old mode-0 UiWait was a
        // port invention and was removed).
        if(len<3) { r.kind=VmStepKind::Error; r.detail="SAVEBUF_WRITE_BYTE requires mode/index/value"; return r; }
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
                         ": END refresh failed (FUN_00409e00); aborts without writing or persisting";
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
                 (refreshNeeded ? (endLoader_ ? " refresh=ok" : " refresh=no-END-connected") : " refresh=no")+
                 (mode==2 ? " no RAM write (commit-only)"
                          : " SAVEBUF["+std::to_string(index)+"] <- "+std::to_string(value))+
                 (endWriter_ ? (persisted ? "; END persisted (FUN_00409f70)"
                                           : "; END not persisted (file missing, OPEN_EXISTING)")
                             : "; no END connected (memory only)");
        if(inputQueueMode_)
            r.uiTrace=uiHead("savebuf_write")+" mode="+std::to_string(mode)+
                " index="+std::to_string(index)+" value="+std::to_string(value)+
                " refresh="+(refreshNeeded ? (refreshed ? "ok" : "none") : "no")+
                " persisted="+(persisted ? "1" : "0")+
                " result=advanced"+uiSuffix();
        return r;
    }
    if(r.opcode==0x54) {
        if(len<5) { r.kind=VmStepKind::Error; r.detail="IF_SAVEBUF_BYTE requires mode/index/value/anchor"; return r; }
        const size_t p=pc_+header;
        const uint8_t mode=b[p], index=b[p+1], value=b[p+2];
        const uint16_t target=readBe16(b,p+3);
        // FUN_0040c780: mode 0 refreshes the END (FUN_00409e00) before
        // comparing and IGNORES the return value — if the END does not open, it compares
        // the in-memory buffer anyway. Other modes compare the
        // buffer as it is (previous ctor/0x53).
        bool refreshed=false;
        if(mode==0 && endLoader_) refreshed=endLoader_(saveBuffer_);
        const std::string refreshNote =
            mode!=0 ? " refresh=no" :
            !endLoader_ ? " refresh=no-END-connected" :
            refreshed ? " refresh=ok" : " refresh=failed-ignored";
        if(saveBuffer_[index]==value) {
            if(target>=script_.anchors.size()) { r.kind=VmStepKind::Error; r.detail="IF_SAVEBUF_BYTE points to an invalid anchor"; return r; }
            pc_=anchorPc(target);
            r.nextPc=pc_; r.detail="IF_SAVEBUF_BYTE passed; branch anchor="+std::to_string(target)+refreshNote;
        } else { pc_=next; r.detail="IF_SAVEBUF_BYTE false"+refreshNote; }
        return r;
    }
    if(r.opcode==0x99) {
        const size_t p=pc_+header, end=p+len;
        size_t cursor=p;
        auto resolve=[&](uint16_t encoded, uint16_t& value, const char* field) -> bool {
            if((encoded&0xc000)==0xc000) {
                // FUN_0040ef20 (disassembled from the EXE, Phase K): operand
                // 0xc000|n resolves to rand() % n. n==0 is division by
                // zero in the original; here it becomes an explicit error.
                const uint16_t modulus=encoded&0x3fff;
                if(modulus==0) {
                    r.kind=VmStepKind::Error;
                    r.detail=std::string("WHILE_CMP_JUMP random 0xc000 operand with zero modulus in ")+field;
                    return false;
                }
                value=uint16_t(nextRand15()%modulus);
                return true;
            }
            if(encoded&0x8000) {
                const size_t index=encoded&0x7fff;
                if(index>=vars_.size()) {
                    r.kind=VmStepKind::Error;
                    r.detail=std::string("invalid VAR reference in WHILE_CMP_JUMP.")+field;
                    return false;
                }
                value=vars_[index];
            } else value=encoded;
            return true;
        };
        unsigned clauses=0;
        while(cursor<end) {
            if(end-cursor<6) {
                r.kind=VmStepKind::Error; r.detail="WHILE_CMP_JUMP truncated before an action"; return r;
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
                r.detail="WHILE_CMP_JUMP clause "+std::to_string(clauses)+" false";
                return r;
            }
            const uint8_t action=b[cursor++];
            if(action==0xff) {
                pc_=next; r.detail="WHILE_CMP_JUMP terminator"; return r;
            }
            if(action==0) {
                if(end-cursor<2) { r.kind=VmStepKind::Error; r.detail="WHILE_CMP_JUMP without an anchor after a jump action"; return r; }
                const uint16_t target=readBe16(b,cursor);
                if(target>=script_.anchors.size()) { r.kind=VmStepKind::Error; r.detail="WHILE_CMP_JUMP points to an invalid anchor"; return r; }
                pc_=anchorPc(target);
                r.nextPc=pc_; r.detail="WHILE_CMP_JUMP passed; branch anchor="+std::to_string(target);
                return r;
            }
            if(action==1) {
                if(end-cursor<3) { r.kind=VmStepKind::Error; r.detail="WHILE_CMP_JUMP without destination/value after a store action"; return r; }
                const uint8_t destination=b[cursor++];
                uint16_t value=readBe16(b,cursor); cursor+=2;
                if(!resolve(value,z,"store")) return r;
                vars_[destination]=z;
                pc_=next;
                r.detail="WHILE_CMP_JUMP VAR["+std::to_string(destination)+"] <- "+std::to_string(z);
                return r;
            }
            ++clauses; // Other codes chain another comparison; documented by the handler.
        }
        r.kind=VmStepKind::Error; r.detail="WHILE_CMP_JUMP ended without an action or 0xff"; return r;
    }
    if (r.opcode==0x9a) {
        if(len<4) { r.kind=VmStepKind::Error; r.detail="SET_CLIP_RECT_MIN requires two u16"; return r; }
        const size_t p=pc_+header;
        uint16_t x=readBe16(b,p), y=readBe16(b,p+2);
        if(x&0x8000) {
            const uint16_t index=x&0x7fff;
            if(index>=vars_.size()) { r.kind=VmStepKind::Error; r.detail="invalid VAR reference in SET_CLIP_RECT_MIN.x"; return r; }
            x=vars_[index];
        }
        if(y&0x8000) {
            const uint16_t index=y&0x7fff;
            if(index>=vars_.size()) { r.kind=VmStepKind::Error; r.detail="invalid VAR reference in SET_CLIP_RECT_MIN.y"; return r; }
            y=vars_[index];
        }
        clipMinX_=x; clipMinY_=y; pc_=next;
        r.detail="clip-min= ("+std::to_string(x)+","+std::to_string(y)+")";
        return r;
    }
    if (r.opcode==0x9b) {
        // Pseudo 0x40ded0: 4-byte body, body[0] ignored,
        // src=body[1], dst=body[2], count=body[3]; op=-1 at the end.
        if(len<4) { r.kind=VmStepKind::Error; r.detail="VAR_BLOCK_COPY requires a 4-byte body"; return r; }
        const size_t p=pc_+header;
        const size_t source=b[p+1], destination=b[p+2], count=b[p+3];
        if(source+count>vars_.size() || destination+count>vars_.size()) {
            r.kind=VmStepKind::Error; r.detail="VAR_BLOCK_COPY goes past the 256-word VAR bank"; return r;
        }
        for(size_t i=0;i<count;++i) vars_[destination+i]=vars_[source+i];
        pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
        r.detail="VAR_BLOCK_COPY src="+std::to_string(source)+" dst="+std::to_string(destination)+" count="+std::to_string(count);
        return r;
    }
    if (r.opcode==0x4a) {
        if(len<2) { r.kind=VmStepKind::Error; r.detail="DEFINE_CHAIN without slot/terminator"; return r; }
        const size_t p=pc_+header, end=p+len;
        const uint8_t slot=b[p];
        if(slot>=64) { r.kind=VmStepKind::Error; r.detail="DEFINE_CHAIN slot outside the 64-chain table"; return r; }
        size_t src=p+1, used=0;
        bool terminated=false;
        while(src<end) {
            const uint8_t tag=b[src++];
            if(used>=64) { r.kind=VmStepKind::Error; r.detail="DEFINE_CHAIN exceeds 64 bytes"; return r; }
            chains_[size_t(slot)*64+used++]=tag;
            if(tag==0xff) { terminated=true; break; }
            if(src>=end) { r.kind=VmStepKind::Error; r.detail="DEFINE_CHAIN without a size"; return r; }
            const uint8_t count=b[src++];
            if(used>=64 || size_t(count)>64-used-1 || size_t(count)>end-src) {
                r.kind=VmStepKind::Error; r.detail="DEFINE_CHAIN record truncated or larger than the slot"; return r;
            }
            chains_[size_t(slot)*64+used++]=count;
            for(size_t i=0;i<count;++i) chains_[size_t(slot)*64+used++]=b[src++];
        }
        if(!terminated || src!=end) { r.kind=VmStepKind::Error; r.detail="DEFINE_CHAIN without a valid final terminator"; return r; }
        pc_=next;
        r.detail="DEFINE_CHAIN slot="+std::to_string(slot)+" bytes="+std::to_string(used);
        return r;
    }
    if (r.opcode==0x98) {
        if(len<3) { r.kind=VmStepKind::Error; r.detail="VAR_ALU_CHAIN without destination/terminator"; return r; }
        const size_t p=pc_+header, end=p+len;
        const uint16_t destination=readBe16(b,p)&0x7fff;
        if(destination>=vars_.size()) { r.kind=VmStepKind::Error; r.detail="VAR_ALU_CHAIN destination outside the 256-word bank"; return r; }
        size_t src=p+2;
        int32_t product=0, sum=0;
        bool terminated=false;
        while(src<end) {
            uint8_t operation=b[src];
            if(operation==4) {
                if(src+1!=end) { r.kind=VmStepKind::Error; r.detail="VAR_ALU_CHAIN has bytes after the terminator"; return r; }
                terminated=true;
                break;
            }
            if(src+3>=end) { r.kind=VmStepKind::Error; r.detail="VAR_ALU_CHAIN truncated before the terminator"; return r; }
            const uint16_t encoded=readBe16(b,src+1);
            int32_t value=encoded;
            if(operation==8) operation=0;
            else if((encoded&0xc000)==0xc000) {
                // FUN_0040ef20: rand() % (encoded & 0x3fff); a zero
                // modulus is division by zero in the original, an error here.
                const uint16_t modulus=encoded&0x3fff;
                if(modulus==0) {
                    r.kind=VmStepKind::Error;
                    r.detail="VAR_ALU_CHAIN random 0xc000 operand with zero modulus";
                    return r;
                }
                value=nextRand15()%modulus;
            } else if(encoded&0x8000) {
                const uint16_t source=encoded&0x7fff;
                if(source>=vars_.size()) { r.kind=VmStepKind::Error; r.detail="VAR_ALU_CHAIN reference outside the bank"; return r; }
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
                    if(!fitsInt32(result)) { r.kind=VmStepKind::Error; r.detail="32-bit overflow in VAR_ALU_CHAIN"; return r; }
                    product=int32_t(result); break;
                case 3: {
                    const int16_t denominator=wrapSigned16(value);
                    if(denominator==0) { r.kind=VmStepKind::Error; r.detail="division by zero in VAR_ALU_CHAIN"; return r; }
                    product=int32_t(wrapSigned16(product))/int32_t(denominator); break;
                }
                default: r.kind=VmStepKind::Error; r.detail="unknown VAR_ALU_CHAIN operator"; return r;
                }
            } else {
                switch(operation) {
                case 0: result=int64_t(sum)+value; break;
                case 1: result=int64_t(sum)-value; break;
                case 2: result=int64_t(sum)+int64_t(product)*value; product=0; break;
                case 3: {
                    const int16_t denominator=wrapSigned16(value);
                    if(denominator==0) { r.kind=VmStepKind::Error; r.detail="division by zero in VAR_ALU_CHAIN"; return r; }
                    result=int64_t(sum)+int32_t(wrapSigned16(product))/int32_t(denominator);
                    product=0; break;
                }
                default: r.kind=VmStepKind::Error; r.detail="unknown VAR_ALU_CHAIN operator"; return r;
                }
                if(!fitsInt32(result)) { r.kind=VmStepKind::Error; r.detail="32-bit overflow in VAR_ALU_CHAIN"; return r; }
                sum=int32_t(result);
            }
            src+=3;
        }
        if(!terminated) { r.kind=VmStepKind::Error; r.detail="VAR_ALU_CHAIN without a 0x04 terminator"; return r; }
        const int64_t result=int64_t(wrapSigned16(product))+sum;
        vars_[destination]=uint16_t(uint64_t(result)&0xffffu);
        pc_=next;
        r.detail="VAR["+std::to_string(destination)+"] ALU <- "+std::to_string(vars_[destination]);
        return r;
    }
    if (r.opcode==0x42) {
        if(len<3) { r.kind=VmStepKind::Error; r.detail="TEST_CHAIN without slot/target"; return r; }
        const size_t p=pc_+header;
        const uint8_t slot=b[p];
        if(slot>=64) { r.kind=VmStepKind::Error; r.detail="TEST_CHAIN slot outside the 64-chain table"; return r; }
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
        if(!terminated) { r.kind=VmStepKind::Error; r.detail="TEST_CHAIN found a chain without a terminator"; return r; }
        if(match) {
            if(target>=script_.anchors.size()) { r.kind=VmStepKind::Error; r.detail="TEST_CHAIN points to an invalid anchor"; return r; }
            pc_=anchorPc(target);
            r.nextPc=pc_; r.detail="TEST_CHAIN passed; branch anchor="+std::to_string(target);
        } else {
            pc_=next; r.detail="TEST_CHAIN failed";
        }
        return r;
    }
    if (r.opcode==0x40 || r.opcode==0x41 || r.opcode==0x43 || r.opcode==0x44 || r.opcode==0x45) {
        const size_t need=r.opcode==0x40 || r.opcode==0x41 || r.opcode==0x45 ? 4 : r.opcode==0x43 ? 5 : 6;
        if(len<need) { r.kind=VmStepKind::Error; r.detail="body too short for a conditional comparison"; return r; }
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
            if(index>=flags_.size()) { r.kind=VmStepKind::Error; r.detail="IF_FLAG_EQ index outside the 16-byte store"; return r; }
            take=flags_[index]==b[p+1];
            target=readBe16(b,p+2);
        }
        if(take) {
            if(target>=script_.anchors.size()) { r.kind=VmStepKind::Error; r.detail="branch points to an invalid anchor"; return r; }
            pc_=anchorPc(target);
            r.nextPc=pc_;
            r.detail="branch anchor="+std::to_string(target);
        } else {
            pc_=next;
            r.detail="false condition";
        }
        return r;
    }
    if (r.opcode==0x48 || r.opcode==0x49 || r.opcode==0x4b || r.opcode==0x4c || r.opcode==0x4d) {
        const size_t need = r.opcode==0x48 || r.opcode==0x4b || r.opcode==0x4d ? 2 : 3;
        if (len < need) {
            r.kind=VmStepKind::Error;
            r.detail="body too short for a state opcode";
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
                r.detail="SET_FLAG index outside the 16-byte store";
                return r;
            }
            flags_[index]=b[p+1];
            r.detail="FLAG["+std::to_string(index)+"] <- "+std::to_string(flags_[index]);
        }
        pc_=next;
        return r;
    }
    if(r.opcode==0x14) {
        // SAVE_LOOP_ADDR (FUN_0040a160): saves the PC of the instruction itself
        // ([0x1054]-2, i.e. pc_) at [0x105c] (selector 0) or [0x1060]
        // (selector 1). It also zeroes [0x106c] (a counter not modeled here).
        // 0x23 writes that address as pcA/pcB; 0x29 jumps to it.
        const size_t loopAddr=pc_;
        if(altActive_) loopPcB_=loopAddr; else loopPcA_=loopAddr;
        pc_=next;
        r.detail="SAVE_LOOP_ADDR: loop "+std::string(altActive_ ? "B" : "A")+
                 " <- "+hex16(uint16_t(loopAddr));
        return r;
    }
    if(r.opcode==0x29) {
        // LOOP_JUMP (FUN_0040acd0): if there is a saved loop address in the current
        // slot, it clears both stacks (CALL_EVENT and parent context) and
        // branches to it; with no address, it only ends the turn. In both
        // cases it sets the current opcode to -1 ([0x1044]=-1) — TurnEnd with
        // the PC already at the target, so the next turn resumes from there.
        const size_t loop=altActive_ ? loopPcB_ : loopPcA_;
        returns_.clear();
        parentContextReturns_.clear();
        // With no address: [0x1054] stays where the dispatcher left it (after the
        // instruction); with an address: PC = loop address.
        pc_=loop!=0 ? loop : next;
        r.nextPc=pc_;
        r.kind=VmStepKind::TurnEnd;
        r.detail=loop!=0
            ? "LOOP_JUMP to "+hex16(uint16_t(loop))+
              " (slot "+std::string(altActive_ ? "B" : "A")+
              "); stacks cleared; ends the turn"
            : "LOOP_JUMP without a saved loop address; ends the turn";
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
                r.detail="RESTORE_NAMED_SCRIPT_CONTEXT without a saved context (no previous 0x52)";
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
                r.detail="context opcode without a valid member name";
                return r;
            }
            targetName=r.contextMember;
        }
        if(!memberLoader_) {
            r.kind=VmStepKind::ContextChange;
            r.detail=std::string(action)+" requests member "+targetName+
                     "; loader/context not yet connected";
            return r;
        }
        if(r.opcode==0x52) {
            // FUN_0040c670: selector [0x1064]=1, saves the next instruction
            // at [0x1068] and loads the alternate member. The CALL_EVENT stack
            // (0x1058) is preserved; the parent-context stack (0x1070) is cleared.
            if(contextFrames_.size()>=kMaxStackDepth) {
                r.kind=VmStepKind::Error;
                r.detail="context switch exceeds the maximum safety depth";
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
                r.detail="SWITCH_ALT_SCRIPT failed to load member "+targetName+
                         "; end of script (FUN_00409c00 returns 0 -> end flag)";
                return r;
            }
            if(loaded==LoadResult::NotAScript) {
                r.kind=VmStepKind::Halted;
                r.detail="SWITCH_ALT_SCRIPT: member "+targetName+
                         " is a nametable or empty, not an executable script; end of script";
                return r;
            }
            r.nextPc=pc_;
            r.stackDepth=returns_.size();
            r.detail="SWITCH_ALT_SCRIPT -> "+targetName+
                     "; return to "+returnMember+" (frames="+std::to_string(contextFrames_.size())+")";
            return r;
        }
        if(r.opcode==0x92) {
            // FUN_0040d850: [0x1064]=0 before the load; PC restored from [0x1068].
            altActive_=false;
            if(restoreFromFrame) contextFrames_.pop_back();
            parentContextReturns_.clear();
            const LoadResult loaded=loadMember(targetName);
            if(loaded==LoadResult::NotFound) {
                r.kind=VmStepKind::Halted;
                r.detail="RESTORE_NAMED_SCRIPT_CONTEXT failed to load member "+targetName+
                         "; end of script (FUN_00409c00 returns 0 -> end flag)";
                return r;
            }
            if(loaded==LoadResult::NotAScript) {
                r.kind=VmStepKind::Halted;
                r.detail="RESTORE_NAMED_SCRIPT_CONTEXT: member "+targetName+
                         " is a nametable or empty, not an executable script; end of script";
                return r;
            }
            if(restorePc>=codeBytes().size()) {
                r.kind=VmStepKind::Error;
                r.detail="RESTORE_NAMED_SCRIPT_CONTEXT with return PC outside the member";
                return r;
            }
            pc_=restorePc;
            altActive_=!contextFrames_.empty();
            r.nextPc=pc_;
            r.stackDepth=returns_.size();
            r.detail="RESTORE_NAMED_SCRIPT_CONTEXT -> "+targetName+
                     "; PC restored (frames remaining="+std::to_string(contextFrames_.size())+")";
            return r;
        }
        // 0x50/0x51 (FUN_0040c590/FUN_0040c610): loads the member and clears
        // both stacks (CALL_EVENT at 0x1058 and parent context at 0x1070) and the
        // loop addresses [0x105c]/[0x1060]. The state banks are
        // preserved. The saved 0x52 context is untouched: the pseudos
        // do not zero [0x1064]/[0x1068]/[0x1074]. The difference between 0x50 and
        // 0x51 lives in unmodeled display state (FUN_00405390 /
        // [0x108c] / [0x1090]), so both execute the same here.
        returns_.clear();
        parentContextReturns_.clear();
        loopPcA_=0;
        loopPcB_=0;
        const LoadResult loaded=loadMember(targetName);
        if(loaded==LoadResult::NotFound) {
            r.kind=VmStepKind::Halted;
            r.detail=std::string(action)+" failed to load member "+targetName+
                     "; end of script (FUN_00409c00 returns 0 -> end flag)";
            return r;
        }
        if(loaded==LoadResult::NotAScript) {
            r.kind=VmStepKind::Halted;
            r.detail=std::string(action)+": member "+targetName+
                     " is a nametable or empty, not an executable script; end of script";
            return r;
        }
        r.nextPc=pc_;
        r.stackDepth=returns_.size();
        r.detail=std::string(action)+" -> "+targetName+"; stacks cleared";
        return r;
    }
    if(r.opcode==0x71) {
        if(len<4) { r.kind=VmStepKind::Error; r.detail="CHOICE_WINDOW requires x/y u16BE"; return r; }
        const size_t p=pc_+header;
        auto resolve=[&](uint16_t value, uint16_t& out) -> bool {
            if(value&0x8000) {
                const size_t index=value&0x7fff;
                if(index>=vars_.size()) { r.kind=VmStepKind::Error; r.detail="invalid VAR reference in CHOICE_WINDOW"; return false; }
                out=vars_[index];
            } else out=value;
            return true;
        };
        if(!resolve(readBe16(b,p),r.choiceX) || !resolve(readBe16(b,p+2),r.choiceY)) return r;
        // FUN_0040cf70: WINCTX cursor=(x, y-2), phoneMode=0, phase=0,
        // active window; the window prints the option and selection is the following
        // 0xad poll / 0xae regions (the UI layer collects the options).
        winctxActive_=true; winctxPhoneMode_=false; windowPhase_=0;
        winctxCursorX_=r.choiceX; winctxCursorY_=int(r.choiceY)-2;
        winctxText_=bodyTextField(b,p+4,len>4?len-4:0); ++winctxRegisterCount_;
        winctxBody_.assign(b.begin()+p+4,b.begin()+p+len);
        if(inputQueueMode_) {
            // FUN_0040cf70 returns 1: it records the choice window; the
            // selection itself happens in the following 0xad poll / 0xae regions.
            pc_=next;
            r.detail="CHOICE_WINDOW recorded at x="+std::to_string(r.choiceX)+" y="+std::to_string(r.choiceY)+
                     "; selection on the next poll";
            r.uiTrace=uiHead("choice_window")+" x="+std::to_string(r.choiceX)+
                " y="+std::to_string(r.choiceY)+" text="+
                bodyTextField(b,p+4,len>4?len-4:0)+" result=window_registered"+uiSuffix();
            return r;
        }
        r.kind=skipUi ? VmStepKind::Executed : VmStepKind::UiWait;
        if(skipUi) { pc_=next; r.detail="CHOICE_WINDOW structurally ignored at x="+std::to_string(r.choiceX)+" y="+std::to_string(r.choiceY); }
        else r.detail="CHOICE_WINDOW waits for UI at x="+std::to_string(r.choiceX)+" y="+std::to_string(r.choiceY)+"; selection not simulated";
        return r;
    }
    if(r.opcode==0x70) {
        // FUN_0040cf10: WINCTX phoneMode=1, phase=0, active window; it does not
        // touch the cursor (positioning is 0x71/0x82/0x86).
        winctxActive_=true; winctxPhoneMode_=true; windowPhase_=0;
        winctxText_=bodyTextField(b,pc_+header,len); ++winctxRegisterCount_;
        winctxBody_.assign(b.begin()+pc_+header,b.begin()+pc_+header+len);
        if(inputQueueMode_) {
            // FUN_0040cf10 returns 1: it records the text window and the script
            // continues; dialogue advance is the asynchronous poll/click, not
            // this instruction. Explicit log instead of a blind skip.
            pc_=next;
            r.detail="PHONE_WINDOW recorded; text="+winctxText_;
            r.uiTrace=uiHead("phone_window")+" text="+
                winctxText_+" result=window_registered"+uiSuffix();
            return r;
        }
        if(!skipUi) { r.kind=VmStepKind::UiWait; r.detail="window operation requires a UI runtime"; return r; }
        r.detail="UI structurally ignored";
    }
    if(r.opcode==0x82) {
        if(len<9) { r.kind=VmStepKind::Error; r.detail="WINDOW_RESIZE_ACTIVATE requires 9 bytes"; return r; }
        const size_t p=pc_+header;
        const uint8_t slot=b[p+8];
        if(slot>=windowRects_.size()) { r.kind=VmStepKind::Error; r.detail="WINDOW_RESIZE_ACTIVATE with slot outside 0..3"; return r; }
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
        if(len<4) { r.kind=VmStepKind::Error; r.detail="CLICK_JUMP_TARGETS requires two u16BE"; return r; }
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
        // FUN_0040e770: two unique bytes -> hit-test origin
        // [0x1034]/[0x1038], op=-1 (end of turn). Zero occurrences in the
        // corpus (opcode_coverage.md): the origin is 0 in every known real
        // flow; the handler is faithful for fixtures and future corpora.
        if(len<2) { r.kind=VmStepKind::Error; r.detail="SET_BOUNDS_MIN requires 2 bytes"; return r; }
        boundsOriginX_=b[pc_+header];
        boundsOriginY_=b[pc_+header+1];
        pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
        r.detail="SET_BOUNDS_MIN origin="+std::to_string(boundsOriginX_)+","+
                 std::to_string(boundsOriginY_)+"; ends the turn (op=-1)";
        r.uiTrace=uiHead("bounds_origin")+" origin="+
            std::to_string(boundsOriginX_)+","+std::to_string(boundsOriginY_)+
            " result=origin_set"+uiSuffix();
        return r;
    }
    if(r.opcode==0xab) {
        // FUN_0040e6c0: x/y u16BE deref (FUN_0040eef0) and SetCursorPos
        // at the game window + x/y, op=-1. Zero occurrences in the corpus.
        // The port records the warp request; the UI layer executes it.
        if(len<4) { r.kind=VmStepKind::Error; r.detail="CURSOR_WARP requires x/y u16BE"; return r; }
        const size_t p=pc_+header;
        auto resolve=[&](uint16_t value, uint16_t& out) -> bool {
            if(value&0x8000) {
                const size_t index=value&0x7fff;
                if(index>=vars_.size()) { r.kind=VmStepKind::Error;
                    r.detail="invalid VAR reference in CURSOR_WARP"; return false; }
                out=vars_[index];
            } else out=value;
            return true;
        };
        if(!resolve(readBe16(b,p),cursorWarpX_) ||
           !resolve(readBe16(b,p+2),cursorWarpY_)) return r;
        cursorWarpPending_=true;
        clipMinX_=cursorWarpX_; clipMinY_=cursorWarpY_; mousePosSet_=true;
        pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
        r.detail="CURSOR_WARP request x="+std::to_string(cursorWarpX_)+
                 " y="+std::to_string(cursorWarpY_)+"; ends the turn (op=-1)";
        r.uiTrace=uiHead("cursor_warp")+" xy="+
            std::to_string(cursorWarpX_)+","+std::to_string(cursorWarpY_)+
            " result=warp_requested"+uiSuffix();
        return r;
    }
    // ---- 9 opcodes extracted from the binary (docs/
    // pseudos_parciais.md): their own dispatcher handlers; previously they
    // fell into the generic advance with no semantics.
    if(r.opcode==0x20 || r.opcode==0x21 || r.opcode==0x22) {
        // Common handler 0x40a6a0: pure NOP, body skipped, TurnEnd.
        pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
        r.detail="NOP_RESERVED op=0x"+hex16(r.opcode).substr(2)+
                 "; ends the turn (op=-1)";
        return r;
    }
    if(r.opcode==0x10 || r.opcode==0xa0) {
        // 0x40a020/0x40e010: saves the body PC at +0x1088 and arms the
        // layer (text for 0x10, overlay for 0xa0); the body is data for 0x15.
        savedAnchorPc_=pc_+header;
        textAnchor_=r.opcode==0x10;
        overlayAnchor_=r.opcode==0xa0;
        pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
        r.detail=std::string(r.opcode==0x10?"SET_TEXTSAVE_ANCHOR":"SET_OVERLAYSAVE_ANCHOR")+
                 " body@"+hex16(uint16_t(savedAnchorPc_))+
                 "; ends the turn (op=-1)";
        return r;
    }
    if(r.opcode==0x15) {
        // 0x40a1b0: reinstalls the list saved by 0x10/0xa0 and freezes
        // (choice state 1); with no armed anchor it is a NOP TurnEnd. With an
        // anchor, it emits a wait: completion (click/Enter) pushes
        // savedAnchorPc_-2 onto the parent stack and jumps to the item anchor
        // (proven parent producer, sites 403cc2/404251/405bbe/405f79).
        if(!textAnchor_ && !overlayAnchor_) {
            pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
            r.detail="RESTORE_SAVED_PAGE without an armed anchor; NOP, ends the turn";
            return r;
        }
        const size_t p=savedAnchorPc_;
        if(p+4>b.size()) { r.kind=VmStepKind::Error;
            r.detail="RESTORE_SAVED_PAGE truncated saved body"; return r; }
        const uint16_t listAnchor=readBe16(b,p);
        unsigned count=0;
        if(textAnchor_) {
            const uint16_t raw=readBe16(b,p+2);
            count=(raw&0x8000) ? vars_[raw&0x7fff] : raw;
        } else count=b[p+2];
        pc_=next; r.nextPc=pc_; r.kind=VmStepKind::UiWait;
        r.detail="RESTORE_SAVED_PAGE list anchor="+std::to_string(listAnchor)+
                 " count="+std::to_string(count)+
                 (textAnchor_?" layer=text":" layer=overlay")+
                 "; waits for choice state 1";
        r.uiTrace=uiHead("restore_saved_page")+" list_anchor="+
            std::to_string(listAnchor)+" count="+std::to_string(count)+
            " result=wait_state1"+uiSuffix();
        return r;
    }
    if(r.opcode==0x1b) {
        // 0x40a600: [slot][count i8][start] — string from the low bytes of
        // VAR[start..] written to the datafile record (40ee00).
        if(len<3) { r.kind=VmStepKind::Error;
            r.detail="WRITE_DATAFILE_STRING requires 3 bytes"; return r; }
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
                 "; ends the turn (op=-1)";
        return r;
    }
    if(r.opcode==0x97) {
        // 0x40dac0: switches the current WAV container to WCDFILE.F<name>,
        // with no FLAG gate and no playback. TurnEnd.
        auto [name,used]=readMemberName(b,pc_+header,len);
        (void)used;
        if(name.empty()) { r.kind=VmStepKind::Error;
            r.detail="WAV_ARCHIVE_OPEN without a name"; return r; }
        wavArchiveName_=name;
        pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
        r.detail="WAV_ARCHIVE_OPEN WCDFILE.F"+name+
                 "; ends the turn (op=-1)";
        return r;
    }
    if(r.opcode==0x9d) {
        // 0x40df80: [count][enable] allocates/frees extra 640x400
        // display surfaces; allocation failure in the original is a
        // MessageBox + end (+0x1048). In the port, allocation is just a record.
        if(len<2) { r.kind=VmStepKind::Error;
            r.detail="DISPLAY_SURFACES_ALLOC requires 2 bytes"; return r; }
        const size_t p=pc_+header;
        extraSurfaces_=b[p+1] ? b[p] : 0;
        pc_=next; r.nextPc=pc_; r.kind=VmStepKind::TurnEnd;
        r.detail="DISPLAY_SURFACES_ALLOC count="+std::to_string(b[p])+
                 " enable="+std::to_string(b[p+1])+
                 "; ends the turn (op=-1)";
        return r;
    }
    // ---- Phase 1: the 7 opcodes with no semantic model,
    // extracted from the binary (docs/pseudos_parciais.md §8). All set
    // op=-1 (TurnEnd via step()).
    if(r.opcode==0x1a) {
        // 0x40a580: 3 bytes -> text WINCTX (DAT+0xd8) +0x7c/+0x80/
        // +0x84 as dwords. In the WINCTX class those fields are the
        // saved stream pointer/counter and the buffer (407bc0);
        // the fine purpose of the 3 bytes has no consumer that
        // names it — a faithful, observable store, name kept.
        if(len<3) { r.kind=VmStepKind::Error;
            r.detail="WINDOW_SET_CLICK_RESULT requires 3 bytes"; return r; }
        const size_t p=pc_+header;
        textTriplet_={b[p],b[p+1],b[p+2]};
        pc_=next; r.nextPc=pc_;
        r.detail="WINDOW_SET_CLICK_RESULT triplet="+
            std::to_string(b[p])+","+std::to_string(b[p+1])+","+
            std::to_string(b[p+2])+" (WINCTX-text +0x7c/+0x80/+0x84)"+
            "; ends the turn (op=-1)";
        if(inputQueueMode_)
            r.uiTrace=uiHead("window_click_result")+" triplet="+
                std::to_string(b[p])+","+std::to_string(b[p+1])+","+
                std::to_string(b[p+2])+" result=triplet_set"+uiSuffix();
        return r;
    }
    if(r.opcode==0x85) {
        // 0x40d410: [a][slot]; if WINCTX[slot]+0x2c (drawn)
        // flush 4079b0 (state 3/4 clears +0x2c/+0x4c, otherwise
        // present 4022b0); then +0x28=(a==0). +0x28 is the skin-drawing
        // enable in 408730. Slot is a raw index into
        // DAT+0xdc+slot*4 in the original (no bound check).
        if(len<2) { r.kind=VmStepKind::Error;
            r.detail="WINDOW_SET_ENABLE requires 2 bytes"; return r; }
        const size_t p=pc_+header;
        const uint8_t slot=b[p+1];
        const bool flushed=windowDrawn_[slot];
        if(flushed) windowDrawn_[slot]=false;
        windowEnable_[slot]=(b[p]==0);
        pc_=next; r.nextPc=pc_;
        r.detail="WINDOW_SET_ENABLE slot="+std::to_string(slot)+
            " enable="+std::to_string(windowEnable_[slot]?1:0)+
            " flush="+std::to_string(flushed?1:0)+
            "; ends the turn (op=-1)";
        if(inputQueueMode_)
            r.uiTrace=uiHead("window_enable")+" slot="+
                std::to_string(slot)+" enable="+
                std::to_string(windowEnable_[slot]?1:0)+" flush="+
                std::to_string(flushed?1:0)+
                " result=enable_set"+uiSuffix();
        return r;
    }
    if(r.opcode==0x86) {
        // 0x40d490: raw [x u16BE][y u16BE][mode][slot] (no deref)
        // -> 4084f0: WINCTX[slot]+0x58=x, +0x5c=y, +0x60=mode.
        // x/y are the cursor-region save/restore checkpoint
        // (408510/408600); mode is copied to +0x64 on entry to
        // state 2 (408714). It does not move the cursor +0xa4/+0xa8.
        if(len<6) { r.kind=VmStepKind::Error;
            r.detail="CHOICE_LAYOUT requires 6 bytes"; return r; }
        const size_t p=pc_+header;
        const int x=readBe16(b,p), y=readBe16(b,p+2);
        const uint8_t mode=b[p+4], slot=b[p+5];
        choiceLayout_[slot]={x,y,mode};
        pc_=next; r.nextPc=pc_;
        r.detail="CHOICE_LAYOUT slot="+std::to_string(slot)+
            " xy="+std::to_string(x)+","+std::to_string(y)+
            " mode="+std::to_string(mode)+
            "; ends the turn (op=-1)";
        if(inputQueueMode_)
            r.uiTrace=uiHead("choice_layout")+" slot="+
                std::to_string(slot)+" xy="+std::to_string(x)+","+
                std::to_string(y)+" mode="+std::to_string(mode)+
                " result=layout_set"+uiSuffix();
        return r;
    }
    if(r.opcode==0xa7) {
        // 0x40e330: raw [x0][y0][x1][y1][anchor] u16BE; zeroes
        // +0x1090 (overlay anchor); lo=max(0, x0-originX), same for y
        // (origin +0x1034/+0x1038 from 0xac); if loX<mouseX<x1 and
        // loY<mouseY<y1 (strict, mouse +0x1018/+0x101c) it jumps
        // to the anchor (409d90, return 0), otherwise it advances.
        if(len<10) { r.kind=VmStepKind::Error;
            r.detail="IF_MOUSE_IN_RECT requires 10 bytes"; return r; }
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
                r.detail="IF_MOUSE_IN_RECT points to an invalid anchor";
                return r;
            }
            pc_=anchorPc(anchor); r.nextPc=pc_;
            r.detail="IF_MOUSE_IN_RECT mouse at ("+
                std::to_string(clipMinX_)+","+std::to_string(clipMinY_)+
                ") in the region; branch anchor="+std::to_string(anchor)+
                "; ends the turn (op=-1)";
        } else {
            pc_=next; r.nextPc=pc_;
            r.detail="IF_MOUSE_IN_RECT mouse outside the region; advances"+
                std::string("; ends the turn (op=-1)");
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
        // 0x40e460: [base][count][name]; 407300 loads count
        // 32x32 cursors from the MRS member (DAT+0xf8) starting at the mouse
        // object's base slot (pixel 1=AND, 2=XOR, CreateCursor;
        // advances 32 px per cursor); a missing name is a
        // "Couldn't find mouse data" MessageBox in the original. The VM records the
        // request; resolving the MRS is the runtime's job (as with 0x33/0x97).
        if(len<3) { r.kind=VmStepKind::Error;
            r.detail="MOUSE_CURSOR_LOAD requires base/count/name"; return r; }
        const size_t p=pc_+header;
        auto [name,used]=readMemberName(b,p+2,len-2);
        (void)used;
        if(name.empty()) { r.kind=VmStepKind::Error;
            r.detail="MOUSE_CURSOR_LOAD without a name"; return r; }
        cursorLoadBase_=b[p]; cursorLoadCount_=b[p+1];
        cursorLoadName_=name;
        pc_=next; r.nextPc=pc_;
        r.detail="MOUSE_CURSOR_LOAD "+name+" base="+
            std::to_string(cursorLoadBase_)+" count="+
            std::to_string(cursorLoadCount_)+
            "; ends the turn (op=-1)";
        if(inputQueueMode_)
            r.uiTrace=uiHead("cursor_load")+" name="+name+" base="+
                std::to_string(cursorLoadBase_)+" count="+
                std::to_string(cursorLoadCount_)+
                " result=load_requested"+uiSuffix();
        return r;
    }
    if(r.opcode==0xa9) {
        // 0x40e4f0: [base][mode][count][p u16BE]; mode!=0 ->
        // 407510: mouse+0x84=base, +0x88=0, +0x8c=count,
        // +0x90=p*17 ms, deadline=now+period, applies the cursor;
        // mode==0 -> 4074e0: +0x90=-1 (static), base, frame 0.
        // Tick 407570 advances frame=(frame+1)%count at the deadline.
        // (The handler sets PC+6; the dispatcher overwrites it with next.)
        if(len<5) { r.kind=VmStepKind::Error;
            r.detail="MOUSE_CURSOR_CONFIG requires 5 bytes"; return r; }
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
            std::to_string(cursorBase_)+" mode="+
            std::to_string(b[p+1])+" count="+
            std::to_string(cursorCount_)+" period_ms="+
            std::to_string(cursorPeriodMs_)+
            "; ends the turn (op=-1)";
        if(inputQueueMode_)
            r.uiTrace=uiHead("cursor_config")+" base="+
                std::to_string(cursorBase_)+" mode="+
                std::to_string(b[p+1])+" count="+
                std::to_string(cursorCount_)+" period_ms="+
                std::to_string(cursorPeriodMs_)+
                " result=config_set"+uiSuffix();
        return r;
    }
    if(r.opcode==0xaa) {
        // 0x40e5b0: 4 u16BE with VAR deref (40eef0) ->
        // VM+0x103c/+0x103e/+0x1040/+0x1042. Binary scan:
        // no other access to +0x103c..+0x1042 — a dead store in the
        // original; the port keeps the value (observable in the fixture).
        if(len<8) { r.kind=VmStepKind::Error;
            r.detail="SET_REGION_BOUNDS2 requires 4 u16"; return r; }
        const size_t p=pc_+header;
        for(int i=0;i<4;++i) {
            uint16_t v=readBe16(b,p+2*i);
            if(v&0x8000) {
                const size_t index=v&0x7fff;
                if(index>=vars_.size()) { r.kind=VmStepKind::Error;
                    r.detail="invalid VAR reference in SET_REGION_BOUNDS2";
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
            " (dead store in the original); ends the turn (op=-1)";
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
        // Unreachable: 0x84/0x87 have a render handler above.
        r.uiTrace=uiHead("ui_opcode_unmodeled")+" body="+std::to_string(len)+
            " result=advanced_unmodeled"+uiSuffix();
        r.detail="unmodeled UI/mouse opcode; advance recorded";
    }
    pc_=next;
    return r;
}

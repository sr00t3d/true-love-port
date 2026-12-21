#include "dat_reader.hpp"
#include "opcode_names.hpp"
#include "audio_service.hpp"
#include "render_service.hpp"
#include "resource_service.hpp"
#include "save_service.hpp"
#include "script_vm.hpp"
#include "ui_service.hpp"
#include <iostream>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <sstream>
#include <vector>
#include <algorithm>
#include <chrono>
#include <memory>
#include <thread>
static uint16_t be16(const std::vector<uint8_t>& b, size_t p) { return uint16_t((b[p] << 8) | b[p+1]); }
// Bytes inspecionados/executados: o buffer lógico quando presente (membros
// com registros codificados já decodificados), raw caso contrário.
static const std::vector<uint8_t>& codeBytes(const DatScript& s) {
    return s.logical.empty() ? s.raw : s.logical;
}
static size_t anchorPc(const DatScript& s, size_t i) {
    if (i < s.logicalAnchors.size()) return size_t(s.logicalBase) + s.logicalAnchors[i];
    return size_t(s.bytecodeBase) + s.anchors[i];
}
static void printBodyHints(const std::vector<uint8_t>& b, size_t p, size_t len, uint8_t op) {
    std::vector<std::string> strings;
    std::string cur;
    for (size_t i=p; i<p+len; ++i) {
        uint8_t c=b[i];
        if (c>=32 && c<127) cur.push_back(char(c));
        else { if(cur.size()>=4) strings.push_back(cur); cur.clear(); }
    }
    if(cur.size()>=4) strings.push_back(cur);
    if(!strings.empty()) {
        std::cout << " txt=[";
        for(size_t i=0;i<strings.size() && i<3;++i) { if(i) std::cout << " | "; std::cout << strings[i].substr(0,40); }
        std::cout << "]";
    }
    if(op==0x71 && len>=4) std::cout << " [w1=0x" << std::hex << be16(b,p) << " w2=0x" << be16(b,p+2) << std::dec << "]";
    if (len && strings.empty() && !(op==0x71 && len>=4)) {
        std::cout << " data=";
        const size_t count=std::min<size_t>(len,16);
        for(size_t i=0;i<count;++i) std::cout << std::hex << (b[p+i]>>4) << (b[p+i]&15) << ' ';
        if(count<len) std::cout << "…";
        std::cout << std::dec;
    }
}
static void dumpEvent(const DatScript& s, size_t event, unsigned depth=0, std::set<std::pair<size_t,size_t>>* active=nullptr) {
    std::set<std::pair<size_t,size_t>> local;
    if (!active) active=&local;
    size_t pc = anchorPc(s, event);
    const auto& b = codeBytes(s);
    std::string indent(depth*2, ' ');
    std::cout << indent << "evento " << event << " @0x" << std::hex << pc << std::dec << ":\n";
    size_t n=0;
    for (; n<80 && pc+1<b.size(); ++n) {
        uint8_t op=b[pc], first=b[pc+1];
        if (op==0xff) { std::cout << indent << "  0x" << std::hex << pc << " FF fim\n" << std::dec; return; }
        size_t h=2; uint16_t len=first;
        if (first&0x80) {
            if(pc+2>=b.size()) { std::cout << indent << "  operando u16 truncado em 0x" << std::hex << pc << std::dec << "\n"; return; }
            len=uint16_t(((first<<8)|b[pc+2])&0x7fff); h=3;
        }
        if (pc+h+len>b.size()) { std::cout << indent << "  instrução truncada em 0x" << std::hex << pc << std::dec << "\n"; return; }
        auto it=opcodeNames.find(op);
        std::cout << indent << "  0x" << std::hex << pc << " op=" << unsigned(op) << std::dec
                  << " " << (it==opcodeNames.end()?"UNKNOWN":it->second) << " body=" << len;
        printBodyHints(b,pc+h,len,op);
        std::cout << "\n";
        size_t next=pc+h+len;
        if(op==0x2b && len>=2) {
            uint16_t target=be16(b,pc+h);
            std::cout << indent << "    CALL anchor=" << target;
            if(target<s.anchors.size()) std::cout << " -> 0x" << std::hex << anchorPc(s,target) << std::dec;
            std::cout << "\n";
            if(target<s.anchors.size() && depth<2 && active->insert({event,pc}).second)
                dumpEvent(s,target,depth+1,active);
            return;
        }
        pc=next;
    }
    if (n==80) std::cout << indent << "  limite de 80 instruções atingido; trace parcial\n";
}
static void dumpCallGraph(const DatScript& s) {
    const auto& b=codeBytes(s);
    for(size_t ev=0; ev<s.anchors.size(); ++ev) {
        size_t pc=anchorPc(s,ev);
        bool found=false;
        for(size_t step=0; step<160 && pc+1<b.size(); ++step) {
            uint8_t op=b[pc], first=b[pc+1];
            if(op==0xff) break;
            size_t h=2; uint16_t len=first;
            if(first&0x80) { if(pc+2>=b.size()) break; len=uint16_t(((first<<8)|b[pc+2])&0x7fff); h=3; }
            if(pc+h+len>b.size()) break;
            if(op==0x2b && len>=2) {
                uint16_t target=be16(b,pc+h);
                std::cout << ev << " @0x" << std::hex << pc << std::dec << " -> ";
                if(target<s.anchors.size()) std::cout << target << " @0x" << std::hex << anchorPc(s,target) << std::dec;
                else std::cout << "invalid-anchor-" << target;
                std::cout << "\n"; found=true; break;
            }
            pc+=h+len;
        }
        if(!found) std::cout << ev << " -> nenhuma chamada encontrada (trace até 160 instruções)\n";
    }
}
static void dumpFinalState(const ScriptVM& vm) {
    const auto& ctx=vm.savedContext();
    std::cout << "estado final: membro=" << vm.currentMemberName()
              << " pc=0x" << std::hex << vm.pc() << std::dec
              << " alt=" << (vm.altActive() ? 1 : 0)
              << " frames=" << vm.contextDepth() << "\n";
    auto printBank=[&](const char* label, auto& bank, size_t n) {
        std::cout << "  " << label << "=[";
        for(size_t i=0;i<n;++i) { if(i) std::cout << ", "; std::cout << unsigned(bank[i]); }
        std::cout << "]\n";
    };
    printBank("var", vm.vars(), 16);
    printBank("stat", vm.stats(), 16);
    printBank("flag", vm.flags(), 16);
    printBank("sysvar1", vm.sysvar1(), 8);
    printBank("sysvar2", vm.sysvar2(), 8);
    printBank("savebuf", vm.saveBuffer(), 16);
    std::cout << "  salvo: pcA=0x" << std::hex << ctx.pcA << " pcB=0x" << ctx.pcB
              << " pcC=0x" << ctx.pcC << std::dec
              << " nomeA=\"" << ctx.nameA << "\" nomeB=\"" << ctx.nameB
              << "\" selector=" << ctx.selector << "\n";
    std::cout << "  loopA=0x" << std::hex << vm.loopPcA()
              << " loopB=0x" << vm.loopPcB() << std::dec << "\n";
}


// Rótulos dos sítios conhecidos da cadeia do slot 2, para o log UI_TRACE
// identificar explicitamente a janela de escolha do presente, a do 930 e
// o loop de agenda do MENU (membro+PC conferidos nos traces; nomes
// corrigidos com o container start_abs, relatorio §18).
static std::string uiSiteLabel(const std::string& member, size_t pc) {
    // Nomes corrigidos (container start_abs, relatorio §18):
    // o presente é na cena MAYUMI, a lista é no MAIN e o loop de agenda é
    // no MENU. Os PCs são os mesmos dos traces, que
    // rodaram com os nomes deslocados de um membro.
    if(member=="MAYUMI" && (pc==0x1c6 || pc==0x20f)) return "present_choice_window";
    if(member=="MAYUMI" && pc==0x2e0) return "present_poll";
    if(member=="929" && pc==0x39) return "choice_929_window";
    if(member=="MAIN" && pc==0x7c6f) return "system_menu_window";
    if(member=="MAIN" && pc==0x82d7) return "main_list_poll";
    if(member=="MENU" && pc==0x312) return "menu_entry_poll";
    if(member=="MENU" && pc==0x193b) return "menu_agenda_loop_poll";
    if(member=="MENU" && pc>=0x1944 && pc<=0x198f && (pc-0x1944)%15==0)
        return "menu_agenda_region_" + std::to_string((pc-0x1944)/15 + 1);
    return "";
}

// Fila de input scriptado: uma entrada por linha,
//   hover X,Y [rótulo] | click X,Y [rótulo] | rclick X,Y [rótulo]
//   key enter|space|escape [rótulo]
// Linhas vazias e comentários com # são ignorados.
static ScriptedInput parseScriptedInput(const std::string& line) {
    std::istringstream iss(line);
    std::string kind, arg, label;
    iss >> kind;
    ScriptedInput in;
    auto parseXY = [&](const std::string& v) {
        const size_t comma=v.find(',');
        if(comma==std::string::npos) throw std::runtime_error("input exige X,Y: "+line);
        in.x=uint16_t(std::stoi(v.substr(0,comma)));
        in.y=uint16_t(std::stoi(v.substr(comma+1)));
    };
    if(kind=="hover" || kind=="click" || kind=="rclick") {
        if(!(iss >> arg)) throw std::runtime_error("input sem X,Y: "+line);
        parseXY(arg);
        in.kind = kind=="hover" ? InputKind::Hover :
                  kind=="click" ? InputKind::ClickLeft : InputKind::ClickRight;
    } else if(kind=="key") {
        if(!(iss >> arg)) throw std::runtime_error("key sem tecla: "+line);
        if(arg=="enter") in.kind=InputKind::KeyEnter;
        else if(arg=="space") in.kind=InputKind::KeySpace;
        else if(arg=="escape" || arg=="esc") in.kind=InputKind::KeyEscape;
        else throw std::runtime_error("tecla desconhecida no input: "+line);
    } else if(kind.find(',')!=std::string::npos) {
        parseXY(kind);
        in.kind=InputKind::ClickLeft;
    } else {
        throw std::runtime_error("linha de input desconhecida: "+line);
    }
    if(iss >> label) in.label=label;
    return in;
}
static std::vector<ScriptedInput> readInputFile(const std::string& path) {
    std::ifstream f(path);
    if(!f) throw std::runtime_error("não foi possível abrir --input-file "+path);
    std::vector<ScriptedInput> out;
    std::string line;
    while(std::getline(f,line)) {
        const size_t hash=line.find('#');
        if(hash!=std::string::npos) line=line.substr(0,hash);
        std::istringstream probe(line);
        std::string first;
        if(!(probe >> first)) continue;
        out.push_back(parseScriptedInput(line));
    }
    return out;
}

// Eventos reais da camada de UI (Fase G): coordenadas de JANELA,
// convertidas pelo UiService (letterbox 640x400). Uma linha por evento:
//   window W H [densidade]   (define a janela inicial)
//   move X Y | click X Y | rclick X Y | key enter|space|escape|other
//   resize W H | focus lost|gained | tick MS | quit
struct UiEventFile { std::vector<UiEvent> events; int windowW=1280; int windowH=800; double density=1.0; };
static UiEventFile readUiEventFile(const std::string& path) {
    std::ifstream f(path);
    if(!f) throw std::runtime_error("não foi possível abrir --ui-events "+path);
    UiEventFile out;
    std::string line;
    int64_t clockMs=0;
    while(std::getline(f,line)) {
        const size_t hash=line.find('#');
        if(hash!=std::string::npos) line=line.substr(0,hash);
        std::istringstream iss(line);
        std::string kind; if(!(iss>>kind)) continue;
        UiEvent ev; ev.nowMs=clockMs;
        if(kind=="window") { iss>>out.windowW>>out.windowH>>out.density; continue; }
        else if(kind=="move"||kind=="click"||kind=="rclick") {
            iss>>ev.windowX>>ev.windowY;
            ev.type=kind=="move"?UiEventType::MouseMove:
                    kind=="click"?UiEventType::MouseDownLeft:UiEventType::MouseDownRight;
        } else if(kind=="key") {
            std::string k; iss>>k;
            ev.type=k=="enter"?UiEventType::KeyEnter:k=="space"?UiEventType::KeySpace:
                    (k=="escape"||k=="esc")?UiEventType::KeyEscape:UiEventType::KeyOther;
        } else if(kind=="resize") { iss>>ev.windowW>>ev.windowH; ev.type=UiEventType::Resize; }
        else if(kind=="focus") { std::string k; iss>>k;
            ev.type=k=="lost"?UiEventType::FocusLost:UiEventType::FocusGained; }
        else if(kind=="tick") { int64_t ms=0; iss>>ms; clockMs+=ms; ev.nowMs=clockMs; ev.type=UiEventType::Tick; }
        else if(kind=="quit") ev.type=UiEventType::Quit;
        else throw std::runtime_error("evento UI desconhecido: "+line);
        out.events.push_back(ev);
    }
    return out;
}
static int traceControlFlow(const DatScript& s, size_t event, bool skipUi=false,
                             ScriptVM::MemberLoader loader=nullptr,
                             const std::string& initialMember="",
                             const std::string& savePath="",
                             const std::string& endPath="",
                             int restoreSlot=-1,
                             const std::vector<std::pair<int,int>>& clicks={},
                             const std::vector<ScriptedInput>& inputs={},
                             bool uiTrace=false,
                             size_t maxSteps=5000,
                             bool entry=false,
                             int loadSlot=-1,
                             const std::string& archivePath="",
                             const UiEventFile* uiEvents=nullptr, int64_t uiTimeoutMs=0,
                             const std::string& mrsPath="",
                             const std::string& capturePrefix="",
                             const std::string& midiPath="",
                             const std::string& effPath="",
                             const std::string& audioRender="",
                             const std::string& soundfontPath="",
                             const std::string& timbreName="",
                             const std::string& fxCapturePrefix="",
                             bool portuguese=false) {
    std::cout << "flow parcial: CALL/RETURN/JUMP, condicionais/estores, pedidos SAVE/LOAD/página, savebuf, cadeias, random/branch aleatório, MULTI_TARGET_WRITE, pedidos de retângulo/hotspot, fronteira de input do mouse, estado de display/janelas, VAR_ALU_CHAIN, WHILE_CMP_JUMP, clip-min e cópia VAR, troca de membro (0x50/0x51/0x52/0x92 com carregador de archive); demais handlers não são executados\n";
    // --entry: prólogo do membro (bytecodeBase), como o loader deixa o
    // PC; sem ele, --flow N começa na âncora N (evento).
    ScriptVM vm = entry ? ScriptVM(s) : ScriptVM(s,event);
    if(entry) std::cout << "entrada do membro (bytecodeBase) pc=0x"
                        << std::hex << vm.pc() << std::dec << "\n";
    if(uiTrace) {
        vm.setInputQueue(inputs);
        std::cout << "modo UI determinístico: fila de input com " << inputs.size()
                  << " entradas; sem --skip-ui\n";
    }
    if(!clicks.empty()) {
        std::vector<std::pair<uint16_t,uint16_t>> pts;
        for(const auto& c : clicks) pts.emplace_back(uint16_t(c.first), uint16_t(c.second));
        vm.setMouseClicks(pts);
        std::cout << "cliques simulados:";
        for(const auto& c : clicks) std::cout << " (" << c.first << "," << c.second << ")";
        std::cout << "\n";
    }
    if(loader) vm.setMemberLoader(loader);
    if(!initialMember.empty()) vm.setCurrentMemberName(initialMember);
    // Serviço de SAVE (Fase E): com --save-file, 0x23 grava e 0x24 restaura
    // de verdade (backup + escrita atômica); sem ele, continuam pedidos.
    // O END é independente (FUN_00409e00/FUN_00409f70): --save-end pode
    // ser usado sozinho. Ligar o loader faz o refresh inicial do
    // savebuf, como o ctor da VM (FUN_00408ed0 -> FUN_00409e00).
    std::optional<SaveService> service;
    if(!savePath.empty() || !endPath.empty()) {
        service.emplace(savePath, endPath);
        if(!savePath.empty()) {
            vm.setSaveSlotLoader([&service](uint8_t slot) {
                return service->loadSlot(slot);
            });
            vm.setSaveSlotWriter([&service](uint8_t slot, const SaveGameSlot& snap) {
                return service->storeSlot(slot, snap);
            });
        }
        bool endLoaded=false;
        if(!endPath.empty()) {
            endLoaded=vm.setEndLoader([&service](std::array<uint8_t,256>& buf) {
                return service->loadEnd(buf);
            });
            vm.setEndWriter([&service](const std::array<uint8_t,256>& buf) {
                return service->storeEnd(buf);
            });
        }
        std::cout << "serviço SAVE ligado: "
                  << (savePath.empty() ? std::string("(sem SAVE)") : savePath)
                  << (endPath.empty() ? " (sem END)"
                                      : " + END " + endPath +
                                        (endLoaded ? " (savebuf carregado no boot)"
                                                   : " (END ausente/não abriu; savebuf zerado)"))
                  << "\n";
    }
    if(restoreSlot>=0) {
        if(!service) throw std::runtime_error("--restore-slot exige --save-file");
        auto loaded=service->loadSlot(uint8_t(restoreSlot));
        if(!loaded) throw std::runtime_error("slot vazio ou inválido para --restore-slot");
        vm.restoreSaveState(*loaded);
        std::cout << "stores restaurados do slot " << restoreSlot << " (\"" << loaded->nameA << "\"/\"" << loaded->nameB << "\", sel=" << loaded->selector << ")\n";
    }
    if(loadSlot>=0) {
        // Load completo como o 0x24 C==0, sem script chamador: stores +
        // membro selecionado na entrada + contexto de retorno. É o
        // ponto de partida fiel para re-derivar uma cadeia de SAVE.
        if(!service) throw std::runtime_error("--load-slot exige --save-file");
        if(!loader) throw std::runtime_error("--load-slot exige archive (--member)");
        auto loaded=service->loadSlot(uint8_t(loadSlot));
        if(!loaded) throw std::runtime_error("slot vazio ou inválido para --load-slot");
        VmStep r=vm.loadSavedSlot(*loaded, uint8_t(loadSlot));
        std::cout << r.detail << "\n";
        if(r.kind==VmStepKind::Error || r.kind==VmStepKind::Halted) {
            dumpFinalState(vm);
            return r.kind==VmStepKind::Error ? 1 : 0;
        }
    }
    // Renderização (Fase H): com --mrs-archive, cada pedido de desenho
    // compõe pixels; com --render-capture PREFIXO, frames PNG são
    // gravados nos polls/telefone e no fim, com hash do framebuffer.
    std::optional<RenderService> renderer;
    if(!mrsPath.empty() || !capturePrefix.empty() ||
       !fxCapturePrefix.empty()) {
        auto resources=std::make_shared<ResourceService>(
            ResourceService::Archives{mrsPath,"","",""});
        renderer.emplace(resources);
        // --pt-br: sobreposicao de graficos/placas em portugues
        // nas capturas do inspetor (padrao: ingles, como antes).
        renderer->setPortuguese(portuguese);
        std::cout << "renderização ligada: MRS=" << (mrsPath.empty()?"(nenhum)":mrsPath)
                  << (capturePrefix.empty()?"":" captura="+capturePrefix) << "\n";
    }
    // Áudio (Fase I): com --midi-archive/--eff-archive, pedidos
    // 0x60-0x67 resolvem via AudioService (backend offline, sem
    // dispositivo) e o host liga FLAG[7]/FLAG[14] como a config de
    // som do aplicativo original. --audio-render ARQ:SEG grava o
    // mix offline determinístico no fim.
    std::optional<AudioService> audio;
    if(!midiPath.empty() || !effPath.empty() || !audioRender.empty()) {
        auto resources=std::make_shared<ResourceService>(
            ResourceService::Archives{"",midiPath,effPath,""});
        audio.emplace(resources);
        if(!soundfontPath.empty())
            audio->setSoundfontOverride(soundfontPath);
        if(!timbreName.empty() && !audio->setTimbre(timbreName))
            throw std::runtime_error("--timbre inválido: "+timbreName);
        vm.setAudioEnable(true,true);
        std::cout << "áudio ligado: MIDI=" << (midiPath.empty()?"(nenhum)":midiPath)
                  << " EFF=" << (effPath.empty()?"(nenhum)":effPath)
                  << " backend=offline timbre="
                  << audio->soundfontStatus() << "\n";
    }
    size_t captureCount=0;
    auto captureFrame=[&](const std::string& why) {
        if(!renderer || capturePrefix.empty()) return;
        renderer->finishPendingFx();
        ++captureCount;
        char suffix[64];
        std::snprintf(suffix,sizeof(suffix),"_%03zu_%s.png",captureCount,why.c_str());
        const std::string path=capturePrefix+suffix;
        const bool ok=renderer->writePng(path);
        std::cout << "RENDER_CAPTURE path=" << path << " ok=" << (ok?1:0)
                  << " hash=" << std::hex << renderer->frameHash() << std::dec
                  << " member=" << vm.currentMemberName()
                  << " pc=0x" << std::hex << vm.pc() << std::dec << "\n";
    };
    std::optional<UiService> uiService;
    size_t uiEventIdx=0;
    if(uiEvents) {
        uiService.emplace(vm);
        uiService->setLogger([](const std::string& l){ std::cout<<l<<"\n"; });
        uiService->setViewport(uiEvents->windowW, uiEvents->windowH, uiEvents->density);
        if(uiTimeoutMs>0) uiService->setWaitTimeoutMs(uiTimeoutMs);
        std::cout << "modo UI interativo headless: " << uiEvents->events.size()
                  << " eventos reais em coordenadas de janela\n";
    }
    size_t agendaPolls=0, agendaSelects=0, agendaConfirm=0, agendaCancel=0, turns=0;
    std::string lastUiSignature;
    size_t sameUiStreak=0;
    auto printUiSummary = [&]() {
        captureFrame("final_"+vm.currentMemberName());
        if(audio) {
            const auto& st=audio->stats();
            std::cout << "AUDIO_SUMMARY requests=" << st.requests
                      << " midi_loads=" << st.midiLoads
                      << " midi_plays=" << st.midiPlays
                      << " midi_stops=" << st.midiStops
                      << " wav_loads=" << st.wavLoads
                      << " wav_plays=" << st.wavPlays
                      << " se_setups=" << st.seSetups
                      << " se_starts=" << st.seStarts
                      << " failures=" << st.failures
                      << " gated_off=" << st.gatedOff
                      << " music=" << (audio->musicName().empty()?"-":audio->musicName())
                      << " playing=" << (audio->musicPlaying()?1:0)
                      << " volume=" << audio->volume() << "\n";
            if(!audioRender.empty()) {
                const size_t colon=audioRender.rfind(':');
                const std::string path=audioRender.substr(0,colon);
                const double secs=colon==std::string::npos?5.0:
                    std::stod(audioRender.substr(colon+1));
                const auto pcm=audio->renderMix(secs);
                const bool ok=audio->writeMixWav(path,secs);
                std::cout << "AUDIO_RENDER path=" << path
                          << " ok=" << (ok?1:0)
                          << " seconds=" << secs
                          << " frames=" << pcm.size()
                          << " backend=" << audio->backendName()
                          << " hash=" << std::hex << pcmHash(pcm)
                          << std::dec << "\n";
            }
        }
        if(renderer) {
            const auto& st=renderer->stats();
            std::cout << "RENDER_SUMMARY requests=" << st.requests
                      << " sprites=" << st.spriteLoads
                      << " sprite_failures=" << st.spriteFailures
                      << " group_copies=" << st.groupCopies
                      << " rectangles=" << st.rectangles
                      << " texts=" << st.textsDrawn
                      << " fx_passes=" << st.fxPasses
                      << " clears=" << st.clears
                      << " cached=" << renderer->cachedSurfaces()
                      << " hash=" << std::hex << renderer->frameHash() << std::dec << "\n";
        }
        if(!uiTrace) return;
        std::cout << "UI_SUMMARY inputs_consumed=" << vm.inputsConsumed()
                  << " inputs_left=" << vm.inputsRemaining()
                  << " agenda_polls=" << agendaPolls
                  << " agenda_selects=" << agendaSelects
                  << " agenda_confirm=" << agendaConfirm
                  << " agenda_cancel=" << agendaCancel
                  << " turns=" << turns
                  << " member=" << vm.currentMemberName()
                  << " pc=0x" << std::hex << vm.pc() << std::dec
                  << " var230=" << vm.vars()[230]
                  << " bit239=" << (vm.sysvar1Bit(239)?1:0)
                  << " bit250=" << (vm.sysvar1Bit(250)?1:0) << "\n";
    };
    for(size_t step=0;step<maxSteps;++step) {
        VmStep r=vm.step(skipUi);
        if(uiService) uiService->observeStep(r);
        if(audio) {
            for(const auto& line : audio->observeStep(r))
                std::cout << line << "\n";
            // Tick virtual do host (modelo do tracer): 100 ms por
            // passo avança música/efeitos e resolve a espera do
            // 0x66 sem relógio de parede.
            for(const auto& line : audio->advance(0.1))
                std::cout << line << "\n";
            vm.setPcmBusy(audio->pcmBusy());
        }
        if(renderer) {
            for(const auto& line : renderer->observeStep(r,vm))
                std::cout << line << "\n";
            if(r.opcode==0xad || r.opcode==0x70) captureFrame(vm.currentMemberName());
            // --fx-phase-capture PREFIXO (secao 64, opt-in): na
            // primeira ocorrencia de cada subop 0x16/0x17, captura
            // o frame antes do efeito e apos cada tick de fase no
            // relogio virtual (18 ms/tick, gate >17 ms), ate
            // concluir. Sem a opcao, o fluxo scripted nao ticka e
            // o resultado final e o de sempre.
            if(!fxCapturePrefix.empty() && renderer->fxAnimPending()) {
                const auto info=renderer->fxAnimInfo();
                static std::set<int> fxCaptured;
                if((info.sub==0x16 || info.sub==0x17) &&
                   !fxCaptured.count(info.sub)) {
                    fxCaptured.insert(info.sub);
                    auto snap=[&](const std::string& tag) {
                        const std::string path=fxCapturePrefix+"_sub"+
                            std::to_string(info.sub)+"_"+tag+".png";
                        const bool ok=renderer->writePng(path);
                        std::cout << "FX_PHASE sub=" << info.sub
                                  << " fase=" << tag
                                  << " total=" << info.total
                                  << " rect=" << info.dx << "," << info.dy
                                  << "," << info.sw << "," << info.sh
                                  << " path=" << path
                                  << " ok=" << (ok?1:0)
                                  << " hash=" << std::hex
                                  << renderer->frameHash() << std::dec
                                  << " member=" << vm.currentMemberName()
                                  << "\n";
                    };
                    snap("pre");
                    for(int tick=0; tick<200 && renderer->fxAnimPending();
                        ++tick) {
                        for(const auto& line :
                                renderer->advanceVirtual(18))
                            std::cout << line << "\n";
                        snap(renderer->fxAnimPending()
                                 ? "fase"+std::to_string(
                                       renderer->fxAnimInfo().phase)
                                 : "final");
                    }
                }
            }
        }
        if(uiTrace && !r.uiTrace.empty()) {
            std::cout << "UI_TRACE " << r.uiTrace;
            const std::string site=uiSiteLabel(r.member, r.pc);
            if(!site.empty()) std::cout << " site=" << site;
            std::cout << "\n";
            if(site=="menu_agenda_loop_poll" &&
               r.uiTrace.find("result=queue_exhausted")==std::string::npos) {
                ++agendaPolls;
                if(r.uiTrace.find("result=hover_item")!=std::string::npos) ++agendaSelects;
                if(r.uiTrace.find("result=confirm_p1")!=std::string::npos) ++agendaConfirm;
                if(r.uiTrace.find("result=cancel_p2")!=std::string::npos) ++agendaCancel;
            }
            // Loop de região sem progresso e sem consumir input: para com
            // diagnóstico em vez de girar até o limite de passos.
            if(r.inputConsumed<0 && r.opcode==0xae && !r.uiMatch) {
                if(r.uiTrace==lastUiSignature) {
                    if(++sameUiStreak>=200) {
                        std::cout << "UI_LOOP_NO_PROGRESS member=" << r.member
                                  << " pc=0x" << std::hex << r.pc << std::dec
                                  << " repetições=" << sameUiStreak
                                  << "; mouse não casa e nenhum input é consumido\n";
                        printUiSummary(); dumpFinalState(vm); return 4;
                    }
                } else { lastUiSignature=r.uiTrace; sameUiStreak=0; }
            }
        }
        std::cout << "0x" << std::hex << r.pc << " op=" << unsigned(r.opcode) << std::dec << " body=" << r.bodyLength;
        auto it=opcodeNames.find(r.opcode); if(it!=opcodeNames.end()) std::cout << " " << it->second;
        std::cout << "\n";
        if(r.turnEnd) {
            // Multi-turno: o dispatcher retorna com op=-1 e o host chama
            // de novo; o tracer continua no PC já avançado, contando o
            // turno. LOAD_PAGE é resolvido pelo ResourceService (Fase F)
            // no archive em uso, sem renderizar.
            ++turns;
            std::cout << "  [TURN_END " << turns << " " << r.detail
                      << " -> membro=" << vm.currentMemberName()
                      << " pc=0x" << std::hex << vm.pc() << std::dec << "]\n";
            if(r.detail.rfind("CALL ",0)==0 || r.detail.rfind("JUMP ",0)==0 ||
               r.detail.rfind("RESTORE_NAMED_SCRIPT_CONTEXT",0)==0 ||
               r.detail.rfind("SWITCH_ALT_SCRIPT",0)==0 ||
               r.detail.find("branch anchor=")!=std::string::npos)
                std::cout << "  -> " << r.detail << " @0x" << std::hex
                          << r.nextPc << std::dec << "\n";
            if((r.opcode==0x18 || r.opcode==0x19) && !archivePath.empty()) {
                ResourceService resources({"", "", "", archivePath});
                auto page=resources.loadPage(r.contextMember);
                if(page.ok()) {
                    const auto& pg=**page.value;
                    std::cout << "  [PAGE_RESOLVED resource=" << pg.name
                              << " page=" << unsigned(r.pageIndex)
                              << " nametable=" << (pg.isNameTable?1:0)
                              << " labels=" << pg.labels.size()
                              << " bytes=" << pg.bytes.size() << "]\n";
                } else {
                    std::cout << "  [PAGE_UNRESOLVED resource=" << r.contextMember
                              << " erro=" << page.error->message << "]\n";
                }
            }
            continue;
        }
        if(r.kind==VmStepKind::UiWait && uiService &&
           uiService->resolvePendingConfirm(r)) {
            continue;
        }
        if(r.kind==VmStepKind::UiWait && uiService && uiEvents &&
           uiEventIdx<uiEvents->events.size()) {
            uiService->noteWaiting();
            // Espera de UI com eventos reais restantes: entrega eventos
            // até um ser aceito (ou quit/pausa resolver), sem avançar a
            // VM enquanto pausado. Opções coletadas são impressas.
            if(uiService->pollWaiting()) {
                std::cout << "UI_POLL_ITEMS count="
                          << uiService->pollItems().size()
                          << " state5=" << (uiService->pollState5() ? 1 : 0);
                for(const auto& it : uiService->pollItems())
                    std::cout << " [" << it.x1 << "," << it.y1 << "-"
                              << it.x2 << "," << it.y2
                              << " anchor=" << it.anchor
                              << " enabled=" << (it.enabled ? 1 : 0) << "]";
                std::cout << "\n";
            }
            if(!uiService->choiceOptions().empty()) {
                std::cout << "UI_CHOICES count=" << uiService->choiceOptions().size();
                for(const auto& o : uiService->choiceOptions())
                    std::cout << " [" << o.x << "," << o.y << " " << o.text << "]";
                std::cout << "\n";
            }
            bool resumed=false;
            while(uiEventIdx<uiEvents->events.size()) {
                const UiEvent ev=uiEvents->events[uiEventIdx++];
                const bool handled=uiService->handleEvent(ev);
                if(uiService->quitRequested()) break;
                if(uiService->paused()) continue;
                if(handled) { resumed=true; break; }
            }
            if(uiService->quitRequested()) {
                std::cout << "UI_QUIT eventos=" << uiService->eventsHandled()
                          << " ignorados=" << uiService->eventsIgnored() << "\n";
                printUiSummary(); dumpFinalState(vm); return 0;
            }
            if(resumed) continue;
        }
        if(r.kind==VmStepKind::Halted || r.kind==VmStepKind::Error || r.kind==VmStepKind::UiWait || r.kind==VmStepKind::ContextChange || r.kind==VmStepKind::PageLoadRequest || r.kind==VmStepKind::SaveLoadRequest || r.kind==VmStepKind::SaveWriteRequest) {
            std::cout << r.detail << " em 0x" << std::hex << r.pc << std::dec << "\n";
            printUiSummary(); dumpFinalState(vm);
            return r.kind==VmStepKind::UiWait ? 3 : r.kind==VmStepKind::Error ? 1 : 0;
        }
        if(r.detail.rfind("CALL ",0)==0 || r.detail.rfind("JUMP ",0)==0 || r.detail=="RETURN")
            std::cout << "  -> " << r.detail << " @0x" << std::hex << r.nextPc << std::dec
                      << " (stack=" << r.stackDepth << ")\n";
        else if(r.detail.rfind("branch ",0)==0 || r.detail.find("; branch ")!=std::string::npos || r.detail.rfind("TEST_CHAIN passou; branch ",0)==0 || r.detail.rfind("WHILE_CMP_JUMP passou; branch ",0)==0)
            std::cout << "  -> " << r.detail << " @0x" << std::hex << r.nextPc << std::dec << "\n";
        else if((r.opcode==0x40 || r.opcode==0x41 || r.opcode==0x43 || r.opcode==0x44 || r.opcode==0x45) && r.detail=="condição falsa")
            std::cout << "  [" << r.detail << "]\n";
        else if(r.opcode==0x4a || r.opcode==0x95 || r.opcode==0x98 || r.opcode==0x99 || r.opcode==0x9a || r.opcode==0x9b || (r.opcode==0x42 && r.detail=="TEST_CHAIN falhou"))
            std::cout << "  [" << r.detail << "]\n";
        else if(r.detail=="UI ignorada estruturalmente") std::cout << "  [" << r.detail << "]\n";
        else if(r.detail.rfind("SWITCH_ALT_SCRIPT",0)==0 || r.detail.rfind("RESTORE_NAMED_SCRIPT_CONTEXT",0)==0 ||
                r.detail.rfind("RESET_SCRIPT_CONTEXT",0)==0 || r.detail.rfind("REPLACE_SCRIPT_CONTEXT",0)==0)
            std::cout << "  -> " << r.detail << " @0x" << std::hex << r.nextPc << std::dec
                      << " (membro=" << vm.currentMemberName() << " frames=" << vm.contextDepth() << ")\n";
        else if(r.opcode==0x14 || r.opcode==0x17 || r.opcode==0x23 || r.opcode==0x24 || r.opcode==0x29 || r.opcode==0x2a || r.opcode==0x3a || r.opcode==0x71 || r.opcode==0xad || r.opcode==0xae || r.opcode==0x48 || r.opcode==0x49 || r.opcode==0x4b || r.opcode==0x4c || r.opcode==0x4d || r.opcode==0x53 || r.opcode==0x54 || r.opcode==0x83 || r.opcode==0x89 || r.opcode==0x94)
            std::cout << "  [" << r.detail << "]\n";
    }
    std::cout << "limite de " << maxSteps << " passos atingido\n";
    printUiSummary();
    dumpFinalState(vm);
    return 5;
}

// Prova headless do BGM assíncrono (§30): sem dispositivo de áudio.
// --bgm-async MIDI FAIXA [--soundfont X|none] [--timbre auto|soundfont|modelo|fm-opl]
//   Renderiza o loop da faixa em fundo (poll de 1 ms simulando o
//   frame do host: mede bloqueio do start, bloqueio máximo de cada
//   poll, tempo até o PCM pronto) e, num serviço novo, o render
//   síncrono anterior; hashes/frames têm de ser idênticos.
// --bgm-async-stress MIDI A B C [--soundfont X|none] [--timbre auto|soundfont|modelo|fm-opl]
//   Troca rápida A->B->C (só C pode ser entregue), stop durante o
//   render e destruição do serviço durante o render (quit).
static VmStep audioStep(AudioKind kind, const std::string& name,
                        bool playNow) {
    VmStep step;
    AudioRequest req;
    req.kind=kind; req.name=name; req.playNow=playNow; req.enabled=true;
    step.audio=req;
    return step;
}
static double msSince(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double,std::milli>(
        std::chrono::steady_clock::now()-t0).count();
}
static int bgmAsyncMain(int argc, char** argv, bool stress) {
    try {
        const std::string midiArchive=argv[2];
        std::vector<std::string> tracks;
        std::string soundfontPath, timbreName;
        for(int i=3;i<argc;++i) {
            if(std::string(argv[i])=="--soundfont" && i+1<argc)
                soundfontPath=argv[++i];
            else if(std::string(argv[i])=="--timbre" && i+1<argc)
                timbreName=argv[++i];
            else tracks.push_back(argv[i]);
        }
        auto makeAudio=[&]() {
            auto resources=std::make_shared<ResourceService>(
                ResourceService::Archives{"",midiArchive,"",""});
            auto audio=std::make_unique<AudioService>(resources);
            if(!soundfontPath.empty())
                audio->setSoundfontOverride(soundfontPath);
            if(!timbreName.empty() && !audio->setTimbre(timbreName))
                throw std::runtime_error("--timbre inválido: "+timbreName);
            return audio;
        };
        if(!stress) {
            if(tracks.size()!=1) return 2;
            auto audio=makeAudio();
            audio->observeStep(audioStep(AudioKind::MidiLoad,
                                         tracks[0],true));
            const std::string backend=audio->backendName();
            auto t0=std::chrono::steady_clock::now();
            audio->startMusicLoopRenderAsync();
            const double startMs=msSince(t0);
            double maxPollMs=0; size_t polls=0;
            std::optional<std::vector<int16_t>> pcm;
            while(msSince(t0)<180000) {
                auto tp=std::chrono::steady_clock::now();
                pcm=audio->takeMusicLoopPcmIfReady();
                maxPollMs=std::max(maxPollMs,msSince(tp));
                ++polls;
                if(pcm) break;
                if(!audio->musicLoopRenderPending()) break;
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(1));
            }
            const double readyMs=msSince(t0);
            if(!pcm) { std::cerr<<"bgm-async: sem PCM\n"; return 1; }
            const uint64_t asyncHash=pcmHash(*pcm);
            const size_t asyncFrames=pcm->size();
            audio.reset();
            auto syncAudio=makeAudio();
            syncAudio->observeStep(audioStep(AudioKind::MidiLoad,
                                             tracks[0],true));
            auto ts=std::chrono::steady_clock::now();
            auto syncPcm=syncAudio->renderMusicLoopPcm();
            const double syncMs=msSince(ts);
            const uint64_t syncHash=pcmHash(syncPcm);
            const bool igual=asyncHash==syncHash &&
                             asyncFrames==syncPcm.size();
            std::cout<<"BGM_ASYNC track="<<tracks[0]
                     <<" backend="<<backend
                     <<" start_ms="<<startMs
                     <<" max_poll_ms="<<maxPollMs
                     <<" ready_ms="<<readyMs
                     <<" polls="<<polls
                     <<" frames="<<asyncFrames
                     <<" hash="<<std::hex<<asyncHash<<std::dec
                     <<" sync_ms="<<syncMs
                     <<" sync_hash="<<std::hex<<syncHash<<std::dec
                     <<" igual="<<(igual?1:0)<<"\n";
            return igual?0:1;
        }
        if(tracks.size()!=3) return 2;
        double maxSwitchMs=0;
        std::string delivered;
        {
            auto audio=makeAudio();
            audio->backendName(); // carga da soundfont é do arranque
            for(const auto& t: tracks) {
                auto t0=std::chrono::steady_clock::now();
                audio->observeStep(audioStep(AudioKind::MidiLoad,t,true));
                audio->startMusicLoopRenderAsync();
                maxSwitchMs=std::max(maxSwitchMs,msSince(t0));
            }
            auto t0=std::chrono::steady_clock::now();
            while(msSince(t0)<180000) {
                if(auto pcm=audio->takeMusicLoopPcmIfReady()) {
                    delivered=audio->musicName();
                    break;
                }
                if(!audio->musicLoopRenderPending()) break;
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(1));
            }
            // Stop durante o render: nada pode ser entregue depois.
            audio->observeStep(audioStep(AudioKind::MidiLoad,
                                         tracks[0],true));
            audio->startMusicLoopRenderAsync();
            audio->observeStep(audioStep(AudioKind::MidiStop,"",false));
            const bool stopOk=!audio->musicLoopRenderPending() &&
                              !audio->takeMusicLoopPcmIfReady();
            // Quit durante o render: destrutor cancela e faz join.
            audio->observeStep(audioStep(AudioKind::MidiLoad,
                                         tracks[1],true));
            audio->startMusicLoopRenderAsync();
            auto td=std::chrono::steady_clock::now();
            audio.reset();
            const double dtorMs=msSince(td);
            const bool ok=delivered==tracks[2] && stopOk;
            std::cout<<"BGM_ASYNC_STRESS tracks="<<tracks[0]<<","
                     <<tracks[1]<<","<<tracks[2]
                     <<" delivered="<<delivered
                     <<" max_switch_ms="<<maxSwitchMs
                     <<" stop_ok="<<(stopOk?1:0)
                     <<" dtor_ms="<<dtorMs
                     <<" ok="<<(ok?1:0)<<"\n";
            return ok?0:1;
        }
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<"\n"; return 1;
    }
}


// Prova headless do BGM em streaming (§62): sem dispositivo.
// --bgm-stream MIDI FAIXA [--soundfont X|none] [--timbre auto|soundfont|modelo|fm-opl]
//   Mede tempo até o primeiro pedaço (primeiro som), margem do
//   produtor sobre consumo em tempo real, consome o stream em
//   fatias irregulares de callback (incl. wrap do loop) e compara
//   hash/frames com o render inteiro síncrono de um serviço novo;
//   depois repete a faixa no mesmo serviço (cache de sessão).
// --bgm-stream-stress MIDI A B C [--soundfont X|none] [--timbre auto|soundfont|modelo|fm-opl]
//   Troca rápida A->B->C (só C entrega, prefixo conferido), stop
//   durante o stream e destruição durante o stream (quit).
static int bgmStreamMain(int argc, char** argv, bool stress) {
    try {
        const std::string midiArchive=argv[2];
        std::vector<std::string> tracks;
        std::string soundfontPath, timbreName;
        for(int i=3;i<argc;++i) {
            if(std::string(argv[i])=="--soundfont" && i+1<argc)
                soundfontPath=argv[++i];
            else if(std::string(argv[i])=="--timbre" && i+1<argc)
                timbreName=argv[++i];
            else tracks.push_back(argv[i]);
        }
        auto makeAudio=[&]() {
            auto resources=std::make_shared<ResourceService>(
                ResourceService::Archives{"",midiArchive,"",""});
            auto audio=std::make_unique<AudioService>(resources);
            if(!soundfontPath.empty())
                audio->setSoundfontOverride(soundfontPath);
            if(!timbreName.empty() && !audio->setTimbre(timbreName))
                throw std::runtime_error("--timbre inválido: "+timbreName);
            return audio;
        };
        if(!stress) {
            if(tracks.size()!=1) return 2;
            auto audio=makeAudio();
            audio->observeStep(audioStep(AudioKind::MidiLoad,
                                         tracks[0],true));
            const std::string backend=audio->backendName();
            auto t0=std::chrono::steady_clock::now();
            audio->startMusicStream();
            const double startMs=msSince(t0);
            double firstMs=-1; size_t firstFrames=0;
            while(msSince(t0)<180000) {
                if(audio->musicStreamAvailableFrames()>0) {
                    firstMs=msSince(t0);
                    firstFrames=audio->musicStreamAvailableFrames();
                    break;
                }
                std::this_thread::sleep_for(
                    std::chrono::microseconds(100));
            }
            if(firstMs<0) { std::cerr<<"bgm-stream: sem PCM\n"; return 1; }
            const size_t total=audio->musicStreamTotalFrames();
            const size_t extra=12345; // além do fim: prova o wrap
            std::vector<int16_t> consumed;
            consumed.reserve(total+extra);
            double maxReadMs=0;
            std::thread consumer([&]() {
                const size_t slices[]={1024,777,4096,1,2048,333};
                size_t si=0;
                std::vector<int16_t> buf(4096);
                while(consumed.size()<total+extra) {
                    const size_t want=std::min(
                        slices[si++%6], total+extra-consumed.size());
                    auto tr=std::chrono::steady_clock::now();
                    const size_t got=audio->readMusicStream(
                        buf.data(),want,1.0);
                    maxReadMs=std::max(maxReadMs,msSince(tr));
                    consumed.insert(consumed.end(),buf.begin(),
                                    buf.begin()+got);
                    if(got<want)
                        std::this_thread::sleep_for(
                            std::chrono::microseconds(500));
                }
            });
            // Margem do produtor sobre um consumidor em tempo real
            // a partir do primeiro som: available(t) menos o que o
            // relógio de reprodução já teria consumido.
            double minAhead=double(firstFrames);
            double completeMs=-1;
            while(msSince(t0)<180000) {
                const double elapsed=(msSince(t0)-firstMs)/1000.0;
                const double ahead=
                    double(audio->musicStreamAvailableFrames())-
                    elapsed*kAudioRate;
                if(!audio->musicStreamComplete())
                    minAhead=std::min(minAhead,ahead);
                if(audio->musicStreamComplete()) {
                    completeMs=msSince(t0);
                    break;
                }
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(1));
            }
            consumer.join();
            if(completeMs<0 || consumed.size()!=total+extra) {
                std::cerr<<"bgm-stream: incompleto\n"; return 1;
            }
            const uint64_t streamHash=pcmHash(std::vector<int16_t>(
                consumed.begin(),consumed.begin()+total));
            bool loopOk=true;
            for(size_t i=0;i<extra;++i)
                if(consumed[total+i]!=consumed[i]) loopOk=false;
            int overallMax=0, boundaryMax=0;
            for(size_t i=1;i<total;++i) {
                const int d=std::abs(int(consumed[i])-consumed[i-1]);
                overallMax=std::max(overallMax,d);
                if(i%1024==0)
                    boundaryMax=std::max(boundaryMax,d);
            }
            const int loopSeam=total?std::abs(
                int(consumed[0])-consumed[total-1]):0;
            const uint64_t underrun=audio->musicStreamUnderrunFrames();
            // Cache de sessão: mesma faixa de novo, primeiro pedaço
            // sem re-renderizar.
            audio->observeStep(audioStep(AudioKind::MidiLoad,
                                         tracks[0],true));
            auto tc=std::chrono::steady_clock::now();
            audio->startMusicStream();
            double cacheFirstMs=-1;
            while(msSince(tc)<180000) {
                if(audio->musicStreamAvailableFrames()>0) {
                    cacheFirstMs=msSince(tc); break;
                }
                std::this_thread::sleep_for(
                    std::chrono::microseconds(100));
            }
            audio.reset();
            auto syncAudio=makeAudio();
            syncAudio->observeStep(audioStep(AudioKind::MidiLoad,
                                             tracks[0],true));
            auto ts=std::chrono::steady_clock::now();
            auto syncPcm=syncAudio->renderMusicLoopPcm();
            const double syncMs=msSince(ts);
            const uint64_t syncHash=pcmHash(syncPcm);
            const bool igual=streamHash==syncHash &&
                             total==syncPcm.size();
            std::cout<<"BGM_STREAM track="<<tracks[0]
                     <<" backend="<<backend
                     <<" start_ms="<<startMs
                     <<" first_ms="<<firstMs
                     <<" first_frames="<<firstFrames
                     <<" complete_ms="<<completeMs
                     <<" min_ahead_frames="<<minAhead
                     <<" frames="<<total
                     <<" hash="<<std::hex<<streamHash<<std::dec
                     <<" sync_ms="<<syncMs
                     <<" sync_hash="<<std::hex<<syncHash<<std::dec
                     <<" igual="<<(igual?1:0)
                     <<" loop_ok="<<(loopOk?1:0)
                     <<" loop_seam_diff="<<loopSeam
                     <<" boundary_max_diff="<<boundaryMax
                     <<" overall_max_diff="<<overallMax
                     <<" max_read_ms="<<maxReadMs
                     <<" consumer_underrun_silence="<<underrun
                     <<" cache_first_ms="<<cacheFirstMs<<"\n";
            return igual&&loopOk?0:1;
        }
        if(tracks.size()!=3) return 2;
        double maxSwitchMs=0, firstMs=-1;
        std::string delivered;
        bool prefixOk=false, stopOk=false;
        double dtorMs=0;
        {
            auto audio=makeAudio();
            audio->backendName(); // carga da soundfont é do arranque
            for(const auto& t: tracks) {
                auto t0=std::chrono::steady_clock::now();
                audio->observeStep(audioStep(AudioKind::MidiLoad,t,true));
                audio->startMusicStream();
                maxSwitchMs=std::max(maxSwitchMs,msSince(t0));
            }
            delivered=audio->musicName();
            auto t0=std::chrono::steady_clock::now();
            std::vector<int16_t> prefix;
            while(msSince(t0)<180000 && prefix.size()<8192) {
                if(firstMs<0 && audio->musicStreamAvailableFrames()>0)
                    firstMs=msSince(t0);
                int16_t buf[1024];
                const size_t got=audio->readMusicStream(buf,1024,1.0);
                prefix.insert(prefix.end(),buf,buf+got);
                if(got<1024)
                    std::this_thread::sleep_for(
                        std::chrono::microseconds(200));
            }
            // Prefixo entregue é o da última faixa (referência:
            // trecho inicial de um serviço novo). Cancela o stream
            // antes da referência: no host há um synth só,
            // serializado; dois synths renderizando ao mesmo tempo
            // não é caminho do produto.
            audio->cancelMusicStream();
            auto ref=makeAudio();
            std::string error;
            auto refPcm=ref->renderTrackPcm(tracks[2],1.0,error);
            prefixOk=refPcm && prefix.size()>=8192 &&
                std::equal(prefix.begin(),prefix.begin()+8192,
                           refPcm->begin());
            if(!prefixOk && refPcm) {
                size_t fd=0;
                while(fd<8192 && fd<prefix.size() &&
                      fd<refPcm->size() && prefix[fd]==(*refPcm)[fd])
                    ++fd;
                std::cout<<"BGM_STREAM_PREFIX_DIFF first_diff="<<fd
                         <<" stream_val="
                         <<(fd<prefix.size()?prefix[fd]:0)
                         <<" ref_val="
                         <<(fd<refPcm->size()?(*refPcm)[fd]:0)
                         <<" prefix_frames="<<prefix.size()
                         <<" ref_frames="<<refPcm->size()<<"\n";
            }
            // Stop durante o stream: nada mais é entregue.
            audio->observeStep(audioStep(AudioKind::MidiLoad,
                                         tracks[0],true));
            audio->startMusicStream();
            while(audio->musicStreamAvailableFrames()==0)
                std::this_thread::sleep_for(
                    std::chrono::microseconds(100));
            audio->observeStep(audioStep(AudioKind::MidiStop,"",false));
            int16_t buf[1024];
            const size_t got=audio->readMusicStream(buf,1024,1.0);
            stopOk=got==0 && !audio->musicStreamActive() &&
                std::all_of(buf,buf+1024,
                            [](int16_t v){ return v==0; });
            // Quit durante o stream: destrutor cancela e faz join.
            audio->observeStep(audioStep(AudioKind::MidiLoad,
                                         tracks[1],true));
            audio->startMusicStream();
            auto td=std::chrono::steady_clock::now();
            audio.reset();
            dtorMs=msSince(td);
        }
        const bool ok=delivered==tracks[2] && prefixOk && stopOk;
        std::cout<<"BGM_STREAM_STRESS tracks="<<tracks[0]<<","
                 <<tracks[1]<<","<<tracks[2]
                 <<" delivered="<<delivered
                 <<" max_switch_ms="<<maxSwitchMs
                 <<" first_ms="<<firstMs
                 <<" prefix_ok="<<(prefixOk?1:0)
                 <<" stop_ok="<<(stopOk?1:0)
                 <<" dtor_ms="<<dtorMs
                 <<" ok="<<(ok?1:0)<<"\n";
        return ok?0:1;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<"\n"; return 1;
    }
}

int main(int argc, char** argv) {
    if(argc>=4 && std::string(argv[1])=="--bgm-async")
        return bgmAsyncMain(argc,argv,false);
    if(argc>=6 && std::string(argv[1])=="--bgm-async-stress")
        return bgmAsyncMain(argc,argv,true);
    if(argc>=4 && std::string(argv[1])=="--bgm-stream")
        return bgmStreamMain(argc,argv,false);
    if(argc>=6 && std::string(argv[1])=="--bgm-stream-stress")
        return bgmStreamMain(argc,argv,true);
    if(argc>=5 && std::string(argv[1])=="--midi-render") {
        // Prova offline de timbre (§29): renderiza [0,SEG) de uma
        // faixa do archive MIDI no backend vigente (soundfont GM do
        // sistema ou modelo) e grava WAV mono; nenhum dispositivo
        // de áudio é aberto. Uso:
        //   --midi-render MIDI M011.MID saida.wav:15 [--soundfont X|none] [--timbre auto|soundfont|modelo|fm-opl]
        try {
            const std::string midiArchive=argv[2], track=argv[3];
            const std::string spec=argv[4];
            std::string soundfontPath, timbreName;
            for(int i=5;i<argc;++i) {
                if(std::string(argv[i])=="--soundfont" && i+1<argc)
                    soundfontPath=argv[++i];
                else if(std::string(argv[i])=="--timbre" && i+1<argc)
                    timbreName=argv[++i];
                else throw std::runtime_error(
                    std::string("opção desconhecida: ")+argv[i]);
            }
            const size_t colon=spec.rfind(':');
            const std::string path=spec.substr(0,colon);
            const double secs=colon==std::string::npos?15.0:
                std::stod(spec.substr(colon+1));
            auto resources=std::make_shared<ResourceService>(
                ResourceService::Archives{"",midiArchive,"",""});
            AudioService audio(resources);
            if(!soundfontPath.empty())
                audio.setSoundfontOverride(soundfontPath);
            if(!timbreName.empty() && !audio.setTimbre(timbreName))
                throw std::runtime_error("--timbre inválido: "+timbreName);
            std::string error;
            auto pcm=audio.renderTrackPcm(track,secs,error);
            if(!pcm) { std::cerr << error << "\n"; return 1; }
            const bool ok=writePcmWav(path,*pcm);
            std::cout << "MIDI_RENDER track=" << audio.musicName()
                      << " path=" << path << " ok=" << (ok?1:0)
                      << " seconds=" << secs
                      << " frames=" << pcm->size()
                      << " duration_s=" << audio.musicDurationSec()
                      << " backend=" << audio.backendName()
                      << " timbre=" << audio.soundfontStatus()
                      << " hash=" << std::hex << pcmHash(*pcm)
                      << std::dec << "\n";
            return ok?0:1;
        } catch(const std::exception& e) {
            std::cerr << e.what() << "\n"; return 1;
        }
    }
    if(argc==4 && std::string(argv[1])=="--save-slot") {
        try {
            const size_t slot=std::stoul(argv[3]);
            std::ifstream f(argv[2],std::ios::binary);
            if(!f) throw std::runtime_error("não foi possível abrir o SAVE");
            const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)),{});
            const auto s=parseSaveGameSlot(bytes,slot);
            std::cout << "slot=" << slot << " sys1=" << unsigned(s.sysvar1[0])
                      << " sys2=" << unsigned(s.sysvar2[0]) << " stat0=" << unsigned(s.stats[0])
                      << " var0=" << s.vars[0] << " flag0=" << unsigned(s.flags[0])
                      << " pcA=0x" << std::hex << s.pcA << " pcB=0x" << s.pcB << " pcC=0x" << s.pcC
                      << std::dec << " nameA=\"" << s.nameA << "\" nameB=\"" << s.nameB
                      << "\" selector=" << s.selector << "\n";
            return 0;
        } catch(const std::exception& e) { std::cerr << e.what() << "\n"; return 1; }
    }
    if (argc < 2 || argc > 64) { std::cerr << "uso: truelove_dat_inspect --save-slot SAVE slot | arquivo.DAT [índice|--calls|--flow índice [--skip-ui] [--save-file SAVE [--save-end END] [--restore-slot N|--load-slot N] [--entry] [--click X,Y ... | --ui-trace --input-file fila.txt [--input 'hover X,Y rotulo'] [--max-steps N]]]] | archive --list | archive --member nome.DAT [índice|--calls|--flow índice [--skip-ui] [--save-file SAVE [--save-end END] [--restore-slot N|--load-slot N] [--entry] [--click X,Y ... | --ui-trace --input-file fila.txt [--input 'hover X,Y rotulo'] [--max-steps N]]]]\n"; return 2; }
    try {
        if(argc==4 && std::string(argv[2])=="--resource") {
            // Fase F: resolve um recurso do archive e imprime metadados
            // verificados (sem renderizar nem tocar áudio).
            const std::string archivePath=argv[1], memberName=argv[3];
            ResourceService service({archivePath, archivePath, archivePath, archivePath});
            auto ext=[&](const char* e) {
                const std::string n=memberName, x=e;
                return n.size()>=x.size() &&
                    n.compare(n.size()-x.size(), x.size(), x)==0;
            };
            if(ext(".MRS")) {
                auto r=service.loadMrs(memberName);
                if(!r.ok()) { std::cerr << r.error->message << "\n"; return 1; }
                const auto& im=**r.value;
                std::cout << "resource=" << im.name << " kind=mrs"
                          << " width=" << im.width << " height=" << im.height
                          << " origin=" << im.originX << "," << im.originY
                          << " colors=" << im.colorsUsed
                          << " transparent=" << im.transparentPixels
                          << " consumed=" << im.consumedBytes
                          << " bytes=" << im.memberBytes
                          << " fx_records=" << im.fx.size() << "\n";
                return 0;
            }
            if(ext(".MID")) {
                auto r=service.loadMidi(memberName);
                if(!r.ok()) { std::cerr << r.error->message << "\n"; return 1; }
                const auto& mi=**r.value;
                std::cout << "resource=" << mi.name << " kind=midi"
                          << " format=" << mi.format << " tracks=" << mi.tracks
                          << " chunk_tracks=" << mi.chunkTracks
                          << " division=" << mi.division
                          << " bytes=" << mi.memberBytes << "\n";
                return 0;
            }
            if(ext(".WAV")) {
                auto r=service.loadWav(memberName);
                if(!r.ok()) { std::cerr << r.error->message << "\n"; return 1; }
                const auto& w=**r.value;
                std::cout << "resource=" << w.name << " kind=wav"
                          << " channels=" << w.channels
                          << " sample_rate=" << w.sampleRate
                          << " bits=" << w.bitsPerSample
                          << " data_bytes=" << w.dataBytes
                          << " duration_s=" << w.durationSeconds << "\n";
                return 0;
            }
            if(ext(".DAT")) {
                auto r=service.loadPage(memberName);
                if(!r.ok()) { std::cerr << r.error->message << "\n"; return 1; }
                const auto& pg=**r.value;
                std::cout << "resource=" << pg.name << " kind=page"
                          << " nametable=" << (pg.isNameTable?1:0)
                          << " labels=" << pg.labels.size()
                          << " bytes=" << pg.bytes.size() << "\n";
                return 0;
            }
            std::cerr << "--resource exige membro .MRS/.MID/.WAV/.DAT\n";
            return 2;
        }
        if(argc==3 && std::string(argv[2])=="--list") {
            for(const auto& m:listDatArchiveMembers(argv[1]))
                std::cout << m.name << "\t" << (m.end-m.begin) << " bytes" << (m.end==m.begin?" [vazio]":"") << "\n";
            return 0;
        }
        DatScript s;
        if(argc>=4 && std::string(argv[2])=="--member") s=readDatScript(argv[1],argv[3]);
        else s=readDatScript(argv[1]);
        if(s.isEmpty) { std::cout << "membro vazio (entrada de índice do archive)\n"; return 0; }
        if (s.isNameTable) {
            std::cout << "nametable ROR-2 labels=" << s.labels.size() << "\n";
            for (size_t i=0; i<s.labels.size(); ++i) std::cout << i << ": " << s.labels[i] << "\n";
            return 0;
        }
        std::cout << "base=0x" << std::hex << s.bytecodeBase << std::dec
                  << " version=\"" << s.version << "\""
                  << " anchors=" << s.anchors.size() << " records=" << s.records.size() << "\n";
        for (size_t i=0; i<s.records.size(); ++i) {
            std::cout << i << " file+0x" << std::hex << s.records[i].fileOffset << std::dec
                      << " mode=" << s.records[i].mode << " bytes=" << s.records[i].bytes.size() << "\n";
        }
        size_t encodedRecords=0;
        for (const auto& r : s.records) if (r.mode != "plain") ++encodedRecords;
        if (encodedRecords) std::cout << "buffer lógico ativo: " << encodedRecords
                  << " registro(s) codificado(s); âncoras traduzidas para o buffer lógico\n";
        if((argc==3 && std::string(argv[2])=="--calls") ||
                (argc==5 && std::string(argv[2])=="--member" && std::string(argv[4])=="--calls")) {
            dumpCallGraph(s);
        }
        else if((argc>=4 && std::string(argv[2])=="--flow") ||
                (argc>=6 && std::string(argv[2])=="--member" && std::string(argv[4])=="--flow")) {
            bool fromArchive=std::string(argv[2])=="--member";
            size_t event=std::stoul(fromArchive ? argv[5] : argv[3]);
            if(event>=s.anchors.size()) throw std::runtime_error("índice de evento fora da tabela de âncoras");
            // Opções após o índice, em qualquer ordem: --skip-ui,
            // --save-file SAVE [--save-end END] (Fase E: liga o serviço de
            // SAVE; sem --save-file, 0x23/0x24 continuam emitindo pedidos).
            bool skipUi=false;
            bool portuguese=false;
            std::string savePath, endPath;
            int restoreSlot=-1;
            int loadSlot=-1;
            bool entry=false;
            std::vector<std::pair<int,int>> clicks;
            std::vector<ScriptedInput> inputs;
            std::optional<UiEventFile> uiEvents;
            int64_t uiTimeoutMs=0;
            bool uiTrace=false;
            size_t maxSteps=5000;
            std::string mrsPath, capturePrefix, midiPath, effPath, audioRender, soundfontPath, timbreName, fxCapturePrefix;
            const int firstOpt=fromArchive ? 6 : 4;
            for(int i=firstOpt;i<argc;++i) {
                const std::string arg=argv[i];
                if(arg=="--skip-ui") skipUi=true;
                else if(arg=="--pt-br") portuguese=true;
                else if(arg=="--save-file" && i+1<argc) savePath=argv[++i];
                else if(arg=="--save-end" && i+1<argc) endPath=argv[++i];
                else if(arg=="--restore-slot" && i+1<argc) restoreSlot=std::stoi(argv[++i]);
                else if(arg=="--load-slot" && i+1<argc) loadSlot=std::stoi(argv[++i]);
                else if(arg=="--entry") entry=true;
                else if(arg=="--ui-trace") uiTrace=true;
                else if(arg=="--input-file" && i+1<argc) {
                    auto fromFile=readInputFile(argv[++i]);
                    inputs.insert(inputs.end(), fromFile.begin(), fromFile.end());
                    uiTrace=true;
                }
                else if(arg=="--input" && i+1<argc) {
                    inputs.push_back(parseScriptedInput(argv[++i]));
                    uiTrace=true;
                }
                else if(arg=="--ui-events" && i+1<argc) {
                    uiEvents=readUiEventFile(argv[++i]);
                    uiTrace=true;
                }
                else if(arg=="--ui-timeout-ms" && i+1<argc) uiTimeoutMs=std::stoll(argv[++i]);
                else if(arg=="--max-steps" && i+1<argc) maxSteps=std::stoul(argv[++i]);
                else if(arg=="--mrs-archive" && i+1<argc) mrsPath=argv[++i];
                else if(arg=="--render-capture" && i+1<argc) capturePrefix=argv[++i];
                else if(arg=="--fx-phase-capture" && i+1<argc) fxCapturePrefix=argv[++i];
                else if(arg=="--midi-archive" && i+1<argc) midiPath=argv[++i];
                else if(arg=="--eff-archive" && i+1<argc) effPath=argv[++i];
                else if(arg=="--audio-render" && i+1<argc) audioRender=argv[++i];
                else if(arg=="--soundfont" && i+1<argc) soundfontPath=argv[++i];
                else if(arg=="--timbre" && i+1<argc) timbreName=argv[++i];
                else if(arg=="--click" && i+1<argc) {
                    const std::string v=argv[++i];
                    const size_t comma=v.find(',');
                    if(comma==std::string::npos) throw std::runtime_error("--click exige X,Y");
                    clicks.emplace_back(std::stoi(v.substr(0,comma)), std::stoi(v.substr(comma+1)));
                }
                else throw std::runtime_error("opção desconhecida no --flow: "+arg);
            }
            // --save-end sozinho é válido: o END é arquivo independente
            // do SAVE no original (FUN_00409e00/FUN_00409f70).
            if(restoreSlot>=0 && savePath.empty())
                throw std::runtime_error("--restore-slot exige --save-file");
            if(loadSlot>=0 && savePath.empty())
                throw std::runtime_error("--load-slot exige --save-file");
            if(loadSlot>=0 && restoreSlot>=0)
                throw std::runtime_error("--load-slot e --restore-slot são exclusivos");
            if(uiTrace && skipUi)
                throw std::runtime_error("--ui-trace/--input não combinam com --skip-ui (sem avanço cego)");
            if(uiTrace && !clicks.empty())
                throw std::runtime_error("--click legado não combina com --input-file/--input");
            ScriptVM::MemberLoader loader;
            std::string initialMember;
            if(fromArchive) {
                const std::string archivePath=argv[1];
                std::string memberArg=argv[3];
                if(memberArg.size()>4 && memberArg.substr(memberArg.size()-4)==".DAT")
                    initialMember=memberArg.substr(0,memberArg.size()-4);
                else
                    initialMember=memberArg;
                // Nomes nos scripts não têm extensão; o archive guarda
                // "NOME.DAT". Tenta com a extensão e, por segurança, sem ela.
                loader=[archivePath](const std::string& name) -> std::optional<DatScript> {
                    for(const std::string& candidate : {name+".DAT", name}) {
                        try {
                            return readDatScript(archivePath,candidate);
                        } catch(const std::exception&) { /* tenta o próximo candidato */ }
                    }
                    return std::nullopt;
                };
            }
            return traceControlFlow(s,event,skipUi,loader,initialMember,savePath,endPath,restoreSlot,clicks,inputs,uiTrace,maxSteps,entry,loadSlot,fromArchive?std::string(argv[1]):std::string(""),uiEvents?&*uiEvents:nullptr,uiTimeoutMs,mrsPath,capturePrefix,midiPath,effPath,audioRender,soundfontPath,timbreName,fxCapturePrefix,portuguese);
        }
        else if (argc == 3 || argc == 5) {
            size_t event=std::stoul(argc==5 ? argv[4] : argv[2]);
            if(event>=s.anchors.size()) throw std::runtime_error("índice de evento fora da tabela de âncoras");
            dumpEvent(s,event);
        } else for(size_t i=0; i<s.anchors.size(); ++i) dumpEvent(s,i);
    } catch (const std::exception& e) { std::cerr << e.what() << "\n"; return 1; }
}

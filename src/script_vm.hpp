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

// TurnEnd: o handler pôs o opcode corrente em -1 (idle) e o dispatcher
// FUN_00409430 retorna; o host chama de novo no próximo turno/frame e a
// execução retoma no PC já avançado (SAVE/LOAD C!=0, LOOP_JUMP,
// LOAD_PAGE). Não é fim de script — esse é Halted (flag [0x1048]/0xff).
enum class VmStepKind { Executed, TurnEnd, Halted, UiWait, ContextChange, PageLoadRequest, SaveLoadRequest, SaveWriteRequest, Error };
// Entrada da fila de input scriptado (modo determinístico).
// hover só move o mouse (seleção por item no poll 0xad); click/rclick são
// botões esquerdo/direito; key é Enter/Space/Escape. Cada entrada é
// consumida por exatamente um poll/espera que ela resolve, e o consumo é
// registrado no uiTrace do passo.
enum class InputKind { Hover, ClickLeft, ClickRight, KeyEnter, KeySpace, KeyEscape };
struct ScriptedInput {
    InputKind kind{InputKind::Hover};
    uint16_t x{};
    uint16_t y{};
    std::string label;  // rótulo opcional do arquivo de fila (ex.: "presente")
};
// Item clicável do poll 0xad corrente (exposição aditiva para hosts
// de controle): retângulo em coordenadas de jogo, âncora
// de salto e evento que habilita o item. enabled é o mesmo teste de
// evento do hit-test (FUN_00404920/70) no momento do poll. Só leitura:
// não muda semântica, trace nem consumo de entrada.
struct PollItemInfo {
    int x1{}, y1{}, x2{}, y2{};
    int anchor{};
    int index{};
    int type{};
    bool enabled{};
};
// Pedido de renderização emitido por um opcode de desenho (Fase H).
// A VM nunca desenha: ela decodifica os operandos fiéis ao handler e o
// runtime (RenderService) resolve o recurso e compõe os pixels. Campos
// não usados por um kind ficam zerados. ops/extra são os operandos do
// 0x36 já dereferenciados (FUN_0040eef0) e alinhados como no prólogo
// (op#1/op#5 & ~7); b2/b3/b4 são os bytes escalares do frame.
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
    std::string name;          // membro MRS/skin, quando há
    int mode{};                // subop/modo do handler
    int flags{};
    int color{};
    int x{}, y{}, w{}, h{};    // retângulo/posição resolvidos
    std::array<int, 6> ops{};  // 0x36: op#1..op#6 dereferenciados
    std::array<int, 3> extra{};// 0x36 frames de 22 B: s1/s2/s3
    int b2{}, b3{}, b4{};      // 0x36: bytes escalares (b3 é morto)
    std::vector<uint8_t> body; // corpo cru, p/ auditoria/fixtures
};
// Pedido de áudio emitido por um opcode de som (Fase I, pseudos
// 0x40c810..0x40cdf0). A VM nunca toca som: decodifica operandos e
// gates FLAG (store obj+0x14: 7=MIDI ligado, 10=MIDI suprimido,
// 14=PCM ligado, 4=bypass do prefixo "SE") e o AudioService executa.
// loopByte é o byte gravado em DAT+0xc8 antes do waveOutWrite
// (0x64 byte5, 0x65 byte4, 0x67 constante 1); o leitor desse campo
// (callback waveOut) não está nos pseudos — "loop" é leitura modelo.
enum class AudioKind {
    MidiSetVolume, MidiLoad, MidiPlay, MidiStop,
    WavLoad, WavPlay, SeSetup, SeStart
};
struct AudioRequest {
    AudioKind kind{AudioKind::MidiStop};
    std::string name;       // membro MIDI/WAV/SE, quando há
    int slot{-1};           // slot WAV (0x64 byte6 / 0x65 byte5)
    int volume{};           // 0x60: constante 500 do handler
    int loopByte{};         // DAT+0xc8 (modelo: loop do PCM)
    bool playNow{};         // 0x61 byte0==0 / 0x64 byte0==0
    bool enabled{true};     // gate FLAG do handler passou
    std::vector<uint8_t> body; // operandos crus após o nome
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
    // Handler pôs op=-1 ([0x1044]) neste passo (auditoria TurnEnd,
    // relatorio §28). Independente de kind: ContextChange/UiWait
    // resolvido podem encerrar o turno sem virar kind TurnEnd.
    bool turnEnd{};
    bool saveShowsDialog{};
    // Member name consumed by the runtime's bounded name reader on context ops.
    std::string contextMember;
    std::string detail;
    // Instrumentação UI/mouse: linha estruturada key=value,
    // sem timestamp, para replay determinístico byte-idêntico. Vazia em
    // passos que não são de UI/mouse. member é o membro no início do passo.
    std::string member;
    std::string uiTrace;
    std::optional<RenderRequest> render;  // opcode de desenho (Fase H)
    std::optional<AudioRequest> audio;    // opcode de som (Fase I)
    int inputConsumed{-1};  // índice na fila scriptada, -1 = nenhum
    bool uiMatch{};
};

// Partial script VM. It executes control flow plus a small set of state
// handlers whose effects are documented in the RE notes.
class ScriptVM {
public:
    ScriptVM(const DatScript& script, size_t entryEvent);
    // Entrada do membro (buffer + bytecodeBase, como o loader
    // FUN_00409c00 deixa [0x1054]): executa o prólogo antes da âncora 0.
    explicit ScriptVM(const DatScript& script);
    VmStep step(bool skipUi = false);
private:
    VmStep stepImpl(bool skipUi);
public:
    // Snapshot de pausa (Fase K): estado completo da VM num ponto de
    // espera, para o host pausar/retomar sem perder contexto. Não inclui
    // hooks (loaders/writers) nem a fila de input do host.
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
        // Fase 1: os 7 opcodes antes sem modelo.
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
    // Teto de segurança das pilhas (Fase K): o corpus nunca passa de
    // dezenas; script hostil/corrompido vira erro explícito em vez de
    // crescer sem limite. Não é semântica do engine (pilha fixa lá).
    static constexpr size_t kMaxStackDepth = 4096;
    // Load completo de um slot já lido, como o 0x24 com C==0: restaura
    // stores (sem FLAG) e carrega o membro selecionado na entrada, com
    // contexto de retorno nomeA/pcC. Usado pelo inspetor (--load-slot)
    // para re-derivar cadeias a partir de um SAVE sem script chamador.
    VmStep loadSavedSlot(const SaveGameSlot& state, uint8_t slot);
    // Runtime/UI callback counterpart of the original parent-context push.
    // The parent stack is deliberately separate from CALL_EVENT returns.
    void pushParentContextReturn(size_t returnPc);
    // Deliver a resolved click to the two-target interaction installed by 0xa6.
    VmStep selectClickTarget(bool secondary = false);
    // Restores persistent stores from a SAVE slot, como FUN_0040a980.
    // Quirk verificado no pseudo: após ler VAR o handler dá seek +0x10 e
    // pula o bloco FLAG — FLAG é gravado pelo 0x23 mas NUNCA restaurado
    // pelo 0x24; em sessão ele só muda por 0x4d. A cauda (pcA/pcB/pcC,
    // nomes, selector) também é restaurada: pcA/pcB voltam para os
    // endereços de loop [0x105c]/[0x1060] e pcC/nomes ficam em
    // savedContext_ para a retomada de membro/PC (ver applyLoadedSlot).
    void restoreSaveState(const SaveGameSlot& state);
    const SaveGameSlot& savedContext() const { return savedContext_; }
    // Snapshot do estado atual para gravar um slot (0x23): stores + cauda.
    // pcA/pcB NÃO são o PC corrente: são os endereços de loop salvos por
    // 0x14 (FUN_0040a160) em [0x105c]/[0x1060] — 0 quando nenhum 0x14
    // rodou no contexto. pcC é o PC de retorno do 0x52 ([0x1068]).
    SaveGameSlot snapshotSaveState() const;
    // Endereços de loop correntes ([0x105c]/[0x1060], 0 = nenhum).
    size_t loopPcA() const { return loopPcA_; }
    size_t loopPcB() const { return loopPcB_; }
    // Hooks do serviço de SAVE (Fase E). A VM nunca abre arquivos: o
    // runtime/CLI liga um SaveService aqui. Sem hooks, 0x23/0x24
    // continuam emitindo SaveWriteRequest/SaveLoadRequest, como antes.
    using SaveSlotLoader = std::function<std::optional<SaveGameSlot>(uint8_t slot)>;
    using SaveSlotWriter = std::function<bool(uint8_t slot, const SaveGameSlot& snap)>;
    void setSaveSlotLoader(SaveSlotLoader loader) { saveLoader_ = std::move(loader); }
    void setSaveSlotWriter(SaveSlotWriter writer) { saveWriter_ = std::move(writer); }
    // Hooks do END/savebuf (FUN_00409e00 refresh / FUN_00409f70 escrita).
    // Semântica cravada nos pseudos + varredura de chamadores E8 no
    // binário: refresh só no ctor da VM, no 0x53 com
    // mode!=1,2 e no 0x54 mode 0; escrita só no fim do 0x53 (todos os
    // modos, exceto refresh falho no caminho mode!=1,2). SAVE_GAME
    // (0x23) nunca escreve o END e LOAD_GAME (0x24) nunca faz refresh.
    // Ligar o loader faz o refresh inicial (o ctor chama FUN_00409e00
    // logo após alocar o savebuf e ignora o retorno; buffer do port
    // nasce zerado, o do original é malloc sem inicializar).
    // Sem hooks, o savebuf vive só em memória: refresh é no-op e a
    // persistência não acontece (modo parcial do tracer/sweep).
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
    // Enable de som do host (Fase I): FLAG[7]=MIDI, FLAG[14]=PCM.
    // Nenhum script do corpus liga esses flags (só FLAG[10]=0 no
    // TITLE); no original quem liga é a configuração/prompt de som
    // do aplicativo antes da VM. O host do port faz o mesmo aqui.
    void setAudioEnable(bool midi, bool pcm) {
        flags_[7]=midi?1:0; flags_[14]=pcm?1:0;
    }
    // Feedback do backend PCM para os gates fiéis ao pseudo: 0x66
    // espera (PC-=2, TurnEnd, retry) se o waveOut está ocupado
    // (FUN_004149d0); 0x64/0x65/0x67 só evitam o TurnEnd quando o
    // waveOutWrite enfileira (retorno != 0). Default: livre e ok
    // (backend silencioso/offline nunca bloqueia a VM).
    void setPcmBusy(bool busy) { pcmBusy_=busy; }
    bool pcmBusy() const { return pcmBusy_; }
    void setAudioPlayOk(bool ok) { audioPlayOk_=ok; }
    const std::string& pendingSeName() const { return pendingSeName_; }
    const std::array<uint8_t, 256>& saveBuffer() const { return saveBuffer_; }
    uint16_t clipMinX() const { return clipMinX_; }
    uint16_t clipMinY() const { return clipMinY_; }
    // Posição simulada do mouse para o hit-test do 0xae (FUN_0040e8b0):
    // grava [0x1018]/[0x101c] (clip-min), o ponto testado contra a região.
    void setMousePos(uint16_t x, uint16_t y) { clipMinX_=x; clipMinY_=y; mousePosSet_=true; }
    bool mousePosSet() const { return mousePosSet_; }
    // Fila de cliques simulados: cada match do 0xae "consome" o clique
    // atual e move o mouse para o próximo da fila (modela o jogador
    // clicando em regiões sucessivas). Sem match, o mouse fica parado
    // (o loop do script volta a testar, como o jogo real a cada tick).
    void setMouseClicks(const std::vector<std::pair<uint16_t,uint16_t>>& clicks) {
        if(clicks.empty()) return;
        mouseClicks_=clicks; mouseClickIdx_=0;
        clipMinX_=clicks[0].first; clipMinY_=clicks[0].second; mousePosSet_=true;
    }
    // Fila de input scriptado: liga o modo determinístico de UI/mouse.
    // Nesse modo --skip-ui não é usado: janelas de texto (0x70/0x71, que no
    // handler original retornam 1 e só registram a janela) avançam com log
    // estruturado, e cada poll de input (0xad) / teste de região (0xae sem
    // mouse) consome exatamente uma entrada da fila. Fila esgotada num poll
    // vira UiWait com diagnóstico exato, nunca avanço cego.
    void setInputQueue(const std::vector<ScriptedInput>& inputs) {
        inputQueue_=inputs; inputIdx_=0; inputQueueMode_=true;
    }
    bool inputQueueMode() const { return inputQueueMode_; }
    // Modo interativo (Fase G): a camada de UI entrega eventos
    // reais um a um, pelos mesmos pontos que a fila scriptada alimenta.
    // pushInput liga o modo de fila sem apagar o que já foi consumido;
    // o índice de consumo continua monotônico para o trace comparar.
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
    // Estado WINCTX ativo modelado (FUN_0040cf10/0040cf70): 0x70 marca
    // phoneMode=1, 0x71 phoneMode=0 e cursor (x, y-2); ambos ativam a
    // janela, zeram a fase e transplantam a continuação. Texto é o
    // corpo legível sanitizado, para a camada de UI exibir/coletar.
    bool winctxActive() const { return winctxActive_; }
    bool winctxPhoneMode() const { return winctxPhoneMode_; }
    int winctxCursorX() const { return winctxCursorX_; }
    int winctxCursorY() const { return winctxCursorY_; }
    const std::string& winctxText() const { return winctxText_; }
    // Corpo cru do stream WINCTX (mini-ISA FUN_00407bc0): para 0x70/0x76
    // é o corpo inteiro; para 0x71, o corpo após x/y. O renderizador
    // executa esse stream; winctxText_ é só o campo sanitizado do trace.
    const std::vector<uint8_t>& winctxBody() const { return winctxBody_; }
    uint32_t winctxRegisterCount() const { return winctxRegisterCount_; }
    // Pedido de warp do cursor (0xab, FUN_0040e6c0: SetCursorPos na
    // janela do jogo + x/y deref). A camada de UI consome e limpa.
    bool cursorWarpPending() const { return cursorWarpPending_; }
    uint16_t cursorWarpX() const { return cursorWarpX_; }
    uint16_t cursorWarpY() const { return cursorWarpY_; }
    void clearCursorWarp() { cursorWarpPending_=false; }
    // Itens do poll 0xad em que a VM está esperando (fila esgotada).
    // currentPollWaiting() só é true nessa espera exata; ao resolver o
    // poll (confirmar/cancelar/item/fallthrough) volta a false, para o
    // host nunca desenhar foco de uma tela que já saiu.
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
    // Bits SYSVAR1 usados na cadeia do slot 2 (239: ver relatorio §19;
    // 250 é o gate das regiões de mouse do MENU/MIKAE).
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
    // Fase 1: estado dos 7 opcodes modelados do binário.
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
    // Restauração completa de um slot carregado (0x24, C==0): carrega o
    // membro selecionado (selector 0 -> nomeA; 1 -> nomeB) e retoma a
    // execução NA ENTRADA do membro (buffer + bytecodeBase, como o loader
    // FUN_00409c00 deixa [0x1054]) — NÃO em pcA/pcB. Os stores restaurados
    // guiam os desvios do membro até a cena certa; pcA/pcB voltam a ser os
    // endereços de loop (restaurados por restoreSaveState) e pcC/nomeA
    // voltam a ser o contexto de retorno do 0x52 (o próximo 0x92 volta
    // para nomeA/pcC). Também limpa as pilhas CALL_EVENT e de contexto —
    // os PCs guardados nelas apontam para o membro anterior, substituído
    // pelo load (desvio documentado do original, que não toca nas pilhas;
    // ver FINAL_STATUS.md).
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
    // Endereços de loop [0x105c] (contexto A) e [0x1060] (contexto B):
    // o PC do próprio 0x14, salvo por FUN_0040a160; 0 = nenhum. O 0x29
    // salta para cá; 0x50/0x51 zeram; 0x23 grava e 0x24 restaura.
    size_t loopPcA_{};
    size_t loopPcB_{};
    // Âncora salva 0x10/0xa0 (FUN_0040a020/0040e010, extraído do binário):
    // +0x1088 PC do corpo, +0x108c camada texto,
    // +0x1090 camada overlay. O 0x15 reinstala a lista salva; a conclusão
    // da choice estado 1 empurra savedAnchorPc_-2 na pilha parental.
    size_t savedAnchorPc_{};
    bool textAnchor_{};
    bool overlayAnchor_{};
    // 0x1b WRITE_DATAFILE_STRING (FUN_0040a600): registros por slot.
    std::array<std::string, 256> datafile_{};
    // 0x9d DISPLAY_SURFACES_ALLOC (FUN_0040df80): superfícies extras.
    int extraSurfaces_{};
    // 0x97 WAV_ARCHIVE_OPEN (FUN_0040dac0): container WAV corrente.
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
    uint16_t boundsOriginX_{}; // [0x1034] (0xac SET_BOUNDS_MIN; 0 ocorrências no corpus)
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
    std::string pendingSeName_;   // [0x1094..0x109c] do 0x66
    std::array<bool, 256> wavSlotLoaded_{}; // handles this+0x10a0+slot*4
    bool pcmBusy_{false};
    bool audioPlayOk_{true};
    // 0x1a: bytes em WINCTX-texto (DAT+0xd8) +0x7c/+0x80/+0x84.
    std::array<uint8_t,3> textTriplet_{};
    // 0x85: WINCTX[slot]+0x28 enable; +0x2c desenhado (flush 0x80/0x81).
    std::array<bool,256> windowEnable_{};
    std::array<bool,256> windowDrawn_{};
    // 0x86: WINCTX[slot]+0x58/+0x5c/+0x60 = x/y/modo (4084f0).
    std::array<std::array<int,3>,256> choiceLayout_{};
    // 0xaa: VM+0x103c..0x1042, sem consumidor no binário (dead store).
    std::array<uint16_t,4> regionBounds2_{};
    // 0xa8/0xa9: objeto mouse (DAT+0x100) +0x84 base, +0x88 frame,
    // +0x8c contagem, +0x90 período ms (-1 = estático, 4074e0).
    std::string cursorLoadName_;
    int cursorLoadBase_{}, cursorLoadCount_{};
    int cursorBase_{}, cursorFrame_{}, cursorCount_{};
    int cursorPeriodMs_{-1};
    uint32_t windowFlushCount_{};
    uint32_t windowRedrawCount_{};
    uint8_t lastWindowFlush_{};
    uint8_t lastWindowRedraw_{};
};

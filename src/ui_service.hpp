#pragma once
#include "script_vm.hpp"
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// Camada de serviço de UI interativa (Fase G).
//
// Desacoplada de renderização e de qualquer lib de janela: recebe
// eventos reais de mouse/teclado em coordenadas de JANELA, converte
// para o espaço de jogo 640x400 (letterbox), e entrega à VM pelos
// mesmos pontos que a fila scriptada alimenta (pushInput). O adaptador
// SDL (src/ui_main.cpp) e o modo headless do inspetor (--ui-events)
// são só fontes de eventos; a semântica fica aqui, testável sem tela.
//
// Estados explícitos: Idle -> WaitingInput (VM parada num poll/região)
// -> Accepted/Cancelled (resultado do poll) -> Idle/WaitingInput;
// Paused (foco perdido ou pausa explícita: eventos de jogo ignorados,
// VM não avança) e Timeout (espera longa demais: sinaliza ao host,
// NÃO inventa salto na VM — o engine não tem timeout documentado).
enum class UiEventType {
    MouseMove, MouseDownLeft, MouseDownRight, MouseUpLeft, MouseUpRight,
    KeyEnter, KeySpace, KeyEscape, KeyOther, KeyUp, KeyDown,
    FocusGained, FocusLost, Resize, Quit, Tick
};
struct UiEvent {
    UiEventType type{UiEventType::Tick};
    int windowX{};      // pixels de janela (não drawable)
    int windowY{};
    int windowW{};      // Resize: novo tamanho
    int windowH{};
    int64_t nowMs{};    // relógio monotônico do host (0 = sem relógio)
};
enum class UiState { Idle, WaitingInput, DisplayWait, Paused, Accepted, Cancelled, Timeout, Quit };
struct ChoiceOption {
    int x{}; int y{};           // cursor WINCTX (x, y-2 do 0x71)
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
    bool integerScale{};  // Fase K: escala inteira (pixel perfeito)  // drawable/window (HiDPI); eventos SDL já vêm
                          // em coordenadas de janela, o desenho usa
                          // drawable — a conversão fica explícita aqui.
    double scale() const;
    double offsetX() const;
    double offsetY() const;
    // Janela -> jogo. nullopt fora da área letterbox (clique na barra
    // preta não vira clique de jogo).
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
    // Diálogo interativo: parar também quando um alvo de clique 0xa6
    // (estado 4) é instalado, esperando o clique real despachar.
    // Default desligado para o trace comparável ao da fila scriptada
    // (que atravessa o diálogo); o app SDL liga.
    void setWaitOnClickTargets(bool v) { waitOnClickTargets_ = v; }
    // Opções CHOICE_WINDOW coletadas desde o último poll resolvido:
    // cada 0x71 registra (x, y-2, texto); o poll 0xad seguinte é a
    // seleção. A lista é o que uma renderização futura desenha.
    const std::vector<ChoiceOption>& choiceOptions() const { return choices_; }
    // Itens clicáveis do poll 0xad corrente (host de controle desenha
    // foco e confirma no centro; ver PollItemInfo). waitingClickTarget
    // é a espera estado 4 do 0xa6 (clique livre/diálogo).
    const std::vector<PollItemInfo>& pollItems() const {
        return vm_.currentPollItems();
    }
    bool pollWaiting() const { return vm_.currentPollWaiting(); }
    bool pollState5() const { return vm_.currentPollState5(); }
    bool waitingClickTarget() const { return waitingClickTarget_; }
    int lastChoiceItem() const { return lastChoiceItem_; }
    // Log estruturado determinístico (sem relógio de parede; seq é o
    // contador de eventos). O host imprime ou guarda.
    using Logger = std::function<void(const std::string&)>;
    void setLogger(Logger logger) { logger_ = std::move(logger); }
    // Observador de passos (Fase H): o host SDL liga o RenderService
    // aqui e recebe cada VmStep executado por runUntilWait/observeStep.
    using StepObserver = std::function<void(const VmStep&, const ScriptVM&)>;
    void setStepObserver(StepObserver observer) { observer_ = std::move(observer); }
    // Gate de display assíncrono: o host liga ao pendingOp() do
    // RenderService. Enquanto o gate está ativo a VM não executa o
    // próximo opcode (dispatcher 0x409430 com op != -1); o tick de
    // display conclui o efeito/espera e só então runUntilWait
    // retoma. É o pacing do AUTO da CG ROOM (0x89/0x83 = 180 ticks
    // por imagem) e dos steppers/fades.
    using StepGate = std::function<bool(const VmStep&)>;
    void setStepGate(StepGate gate) { stepGate_ = std::move(gate); }
    // Entrega um evento real. Retorna false se o evento foi ignorado
    // (pausado, fora do letterbox, tecla sem semântica no engine).
    bool handleEvent(const UiEvent& ev);
    // Avança a VM até uma espera de UI, fim, erro ou limite de passos.
    // Observa cada passo: registra opções, empurra retorno parental
    // nos callbacks de janela e consome pedidos de warp do cursor.
    // Retorna o último passo; o host chama de novo após cada evento.
    VmStep runUntilWait(size_t maxSteps = 40000);
    // Observa um passo executado pelo host (inspetor): coleta opções,
    // empurra retorno parental e consome warp. runUntilWait já chama.
    void observeStep(const VmStep& r);
    // Confirmação pendente do clique/Enter real (bug):
    // só no poll SÍNCRONO o evento injeta primeiro um hover
    // sintético na posição atual (hover seleciona a região, ex.:
    // agenda) e a confirmação só é entregue se a VM voltar a
    // esperar no MESMO poll; se o hover já navegou para outra
    // tela, é descartada — nunca age na tela seguinte.
    // No poll estado 5 o clique físico é UMA seleção (LUp salta
    // para a âncora do item, FUN_00403bb0): hover sintético +
    // clique selecionava duas vezes (letra duplicada na tela de
    // nome), então o clique vai direto, sem prelude.
    // Retorna true se entregou a confirmação pendente.
    bool resolvePendingConfirm(const VmStep& waitStep);
    // Host externo (inspetor) avisa que a VM parou numa espera.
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
    int64_t waitTimeoutMs_{0};   // 0 = sem timeout (default fiel)
    int64_t waitSinceMs_{-1};
    int64_t lastEventMs_{};
    bool waitOnClickTargets_{};
    bool waitingClickTarget_{};
    bool waitState5_{};  // espera atual é poll 0xad estado 5
    std::optional<std::pair<int,int>> lastMouseGame_;
    std::optional<ScriptedInput> pendingConfirm_;
    bool pendingHoverConsumed_{};
    bool pendingHoverFallthrough_{};  // hover sem item: clique confirma o mesmo poll
    std::string pendingPollMember_;
    size_t pendingPollPc_{};
    bool mouseDownLeft_{};
    bool mouseDownRight_{};
};
const char* uiStateName(UiState s);
const char* uiEventName(UiEventType t);

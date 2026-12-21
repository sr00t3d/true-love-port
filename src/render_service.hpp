// Renderização 2D desacoplada (Fase H).
//
// A VM emite RenderRequest por opcode de desenho; este serviço resolve o
// recurso MRS via ResourceService, compõe em superfícies RGBA no espaço
// de jogo 640x400 e entrega o framebuffer final para apresentação (SDL
// pelo letterbox da Fase G, ou PNG offscreen determinístico).
//
// Semântica provada nos pseudos (docs/relatorio.md §21):
// - 0x33 carrega o MRS numa das duas superfícies (flags&1) em x/y ou na
//   origem f1/f2 do arquivo (FUN_0040af40/00413260/00402e80); pixel 0 é
//   o marcador transparente (mode 1 do decoder: 0 -> 0xf7).
// - 0x36 copia o retângulo (op#1,op#2,op#3,op#4) para (op#5,op#6) com
//   efeito por subop (instalador 0x410c70 + steppers 0x410d40,
//   docs/pseudos_parciais.md §7-8): b2=índice transparente (0 vira
//   0xf7; sub 1 com b2=0x10 vira 0xff = copia sempre), b3=superfície
//   origem, b4=superfície destino. Geometria de todos os steppers
//   lida do binário (fxPhaseRows/fxPhaseCols/fxPhaseTotal): 1
//   interlace de 8 linhas, 0x14/0x15 linhas cima/baixo, 0x16/0x17
//   bordas/centro, 0x18/0x19 colunas esq/dir, 0x1a/0x1b colunas
//   bordas/centro, 0x1c progressivo, 0x1e/0x1f bordas síncrono
//   (todas as fases num tick), 0x20 stepper é um ret puro (nunca
//   copia nem conclui). Desde a secao 64 as fases sao copiadas uma
//   por tick de display (gate >17 ms do OnIdle 0x401a30, delay
//   s3*17 ms entre fases), com pixels intermediarios visiveis; o
//   estado final e byte-identico ao da uniao imediata anterior
//   (overshoot dos espelhos incluido). Host que nao ticka
//   (inspetor/sweep/scripted) finaliza o efeito no passo/pedido
//   seguinte, como ja fazia com o fade de paleta.
// - 0x3a desenha retângulo (x,y,w,h) com cor/modo/flags (FUN_0040b9f0).
// - Texto WINCTX segue a mini-ISA FUN_00407bc0 no que o pseudo prova;
//   fonte/métricas são aproximação documentada em font_data.hpp.
//
// Modelo de superfícies: as cinco indexadas do display (0=screen
// apresentado, 1=staging dos sprites, 2..4=composição); 0x36 copia
// b3->b4 (subops de blit/efeito) respeitando o índice transparente
// b2 (6 janela, 14/16 personagem nos fluxos reais).
// A paleta usada é a do próprio MRS — o original é indexado com paleta
// global (AnimatePalette 1..254), e essa diferença é parcial registada
// no ROADMAP. Cor por índice (retângulo 0x3a, fill 0x36 sub9) resolve
// na paleta do último MRS carregado como sprite: é a paleta que o
// loader instalou na global. Sem sprite carregado, índice 0 é preto e
// os demais caem numa rampa determinística (modelo).
#pragma once
#include <algorithm>  // std::fill (libc++/Windows exige)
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

// Superfície RGBA em espaço de jogo, com clipping em toda escrita.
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
    // Blit com transparência: pixels de origem com a==0 não escrevem.
    void blit(const Surface& src, int sx, int sy, int sw, int sh, int dx, int dy);
    // Escrita que apaga: pixel transparente da origem limpa o destino
    // (decoder MRS escreve o marcador 0xf7 em todo o bitmap).
    void blitErase(const Surface& src, int sx, int sy, int sw, int sh, int dx, int dy);
    void fillRect(int x, int y, int rw, int rh, Rgba c);
    void frameRect(int x, int y, int rw, int rh, Rgba c);
};

// Geometria dos steppers 0x36 (docs/pseudos_parciais.md §8).
// p=(s1+1)%640, q=s2%640, delay=s3*17 ms por tick no instalador
// 0x410c70. Índices são relativos ao retângulo e podem exceder
// h/w (overshoot fiel dos espelhos com srcY/srcX>0) ou repetir
// (intervalos inclusivos de q+1). Subops de linha: 1, 0x14-0x17,
// 0x1c, 0x1e. Subops de coluna: 0x18, 0x19, 0x1a, 0x1b, 0x1f.
// 0x20 devolve vazio sempre (stepper 0x407170 é ret puro).
// p==0 ou q==0 nos steppers interlaçados é divisão por zero no
// original; aqui devolve vazio (modelo, sem crash).
std::vector<int> fxPhaseRows(int sub, int h, int p, int q, int phase,
                             int srcY = 0);
std::vector<int> fxPhaseCols(int sub, int w, int p, int q, int phase,
                             int srcX = 0);
// Nº total de fases do subop; -1 = nunca conclui (0x20).
int fxPhaseTotal(int sub, int w, int h, int p, int q, int srcX, int srcY);
// Nº de fases do interlace p/q: ceil(p/q) (q>=1).
int fxPhaseCount(int p, int q);

struct RenderStats {
    int ticks{};         // ticks de display executados (gate >17 ms)
    int tickConcludes{}; // resets assíncronos op=-1 pelo tick
    int requests{};
    int spriteLoads{};
    int spriteFailures{};
    int groupCopies{};
    int rectangles{};
    int textsDrawn{};
    int ptbrFullTexts{};  // falas completas pt-br (secao 66)
    int fxPasses{};
    int clears{};
    std::string lastError;
};

class RenderService {
  public:
    // mrs: arquivo de sprites (container MRS). Sem ele, pedidos de
    // sprite falham de forma tipada e registada, nunca com crash.
    explicit RenderService(std::shared_ptr<ResourceService> mrs = nullptr)
        : mrs_(std::move(mrs)) { initPalette(); }

    // Observa um passo da VM: executa o RenderRequest, se houver, e
    // desenha o texto WINCTX quando 0x70/0x71/0x76 regista janela.
    // Devolve linhas de log determinísticas (prefixo RENDER).
    std::vector<std::string> observeStep(const VmStep& step, const ScriptVM& vm);

    // Executa um pedido isolado (fixtures/testes e host SDL).
    std::vector<std::string> apply(const RenderRequest& req, const ScriptVM* vm = nullptr);

    // Tick de display/efeito do host (fase 2): modelo
    // determinístico do OnIdle 0x401a30 + 0x406ba0 + 0x40f4a0.
    // tick(nowMs) só executa se nowMs > último+17 (gate provado);
    // advanceVirtual(ms) avança o relógio virtual 1 ms de cada vez
    // (sem relógio de parede: o trace comparável do inspetor/sweep
    // nunca chama tick). Ordem por tick, como no binário: cursor
    // animado 0x407570, registros FX 0x402850, contador +0x202c--,
    // switch do opcode pendente (fade 0x24/0x32/0x35/0x3c, stepper
    // 0x36, dissolve 0x3a modo 3, shake 0x3b, espera 0x83/0x8a).
    // Stepper 0x36: cada tick copia a fase corrente (geometria
    // fxPhaseRows/fxPhaseCols) da origem fotografada na instalacao
    // para o destino; ao concluir, um passe de completude reproduz
    // o estado final exato de antes da secao 64. O tick regista o
    // reset assíncrono (op=-1) que no original descongela a VM. O
    // host SDL congela a VM enquanto pendingOp() >= 0 (gate no
    // UiService), como o dispatcher 0x409430: opcode pendente não
    // executa o próximo até o tick concluir. Sem isso o AUTO da
    // CG ROOM atravessava todas as imagens num frame só.
    std::vector<std::string> tick(int64_t nowMs);
    std::vector<std::string> advanceVirtual(int64_t ms);
    int64_t virtualNowMs() const { return virtualNowMs_; }
    int pendingOp() const { return pending_.op; } // -1 = nenhum
    // Finaliza ja um stepper 0x36 pendente (fases restantes +
    // completude), sem log nem tick: caminho deterministico dos
    // hosts scripted/headless antes de capturar/hash e no passo
    // seguinte (a VM original estaria congelada ate concluir, logo
    // qualquer passo seguinte ja e depois do efeito). Subop 0x20
    // nao copia nada; so limpa o pendente scripted.
    void finishPendingFx();
    bool fxAnimPending() const { return pending_.fxActive; }
    // Retangulo/subop do stepper pendente (captura de fases).
    struct FxAnimInfo { int sub{}, sx{}, sy{}, sw{}, sh{}, dx{}, dy{},
                        total{}, phase{}; };
    FxAnimInfo fxAnimInfo() const {
        return {pending_.fxSub, pending_.fxSx, pending_.fxSy,
                pending_.fxSw, pending_.fxSh, pending_.fxDx,
                pending_.fxDy, pending_.total, pending_.phase};
    }
    int counter202c() const { return counter202c_; }
    // Shake 0x3b: deslocamento corrente da janela (0,0 fora dele).
    std::pair<int, int> shakeOffset() const {
        return {pending_.offX, pending_.offY};
    }
    // Cursor animado 0xa9/0x407570 (base/frame/count/período).
    void setCursorAnim(int base, int count, int periodMs);
    int cursorFrame() const { return cursorFrame_; }
    int cursorSlot() const { return cursorBase_ + cursorFrame_; }
    // Passo corrente do registro FX i (tick 0x402850), -1 se ausente.
    // Instala tabela FX já resolvida (0x38 e fixtures): semeia o
    // estado runtime rec[2]/rec[3] de cada registro.
    void installFxTable(std::string name,
                        std::shared_ptr<const MrsImage> img);
    int fxRecordStep(size_t i) const {
        return i < fxRuntime_.size() ? fxRuntime_[i].step : -1;
    }
    bool fxRecordEnabled(size_t i) const {
        return i < fxRuntime_.size() && fxRuntime_[i].enabled;
    }
    // FUN_00402c10: enable=1 liga o registro (step=limit-1,
    // delay=0); enable=0 desliga e, se estava ligado e sem
    // intersect, redesenha a fatia LUT[0]. O render pass 0x39
    // (FUN_00402d00) chama disable em todos os registros — não é
    // só desenhar: sem desligar, o tick 0x402850 continuava
    // pintando a fatia FX sobre a lista da CG ROOM ao voltar do
    // slideshow (retrato duplicado/deslocado).
    // Retorna true se redesenhou a fatia base.
    bool setFxRecordEnabled(size_t i, bool enable);

    // Normalizacao de exibicao da traducao PT-BR (apostrofo-acento,
    // palavras coladas auditadas): so com idioma pt-br, para nunca
    // tocar apostrofo legitimo do ingles/alemao.
    void setPortuguese(bool v) { portuguese_ = v; }
    bool portuguese() const { return portuguese_; }
    const Surface& frame() const { return screen_; }
    // Frame apresentado: em pt-br, rotulos desenhados nos sprites
    // (status, data, agenda, menus, titulo, nome, CG/musica) ganham
    // sobreposicao em portugues desenhada pelo port, sem editar
    // asset nenhum. A deteccao e por sondas de pixel do painel na
    // tela + recortes do atlas WINDOW rastreados nas copias 0x36
    // (qual painel, mes/dia da semana/periodo). Ingles/alemao:
    // copia byte-identica da screen. A screen interna nunca e
    // tocada, para a sobreposicao nao vazar para copias do script.
    Surface presentedFrame() const;
    // Rotulos de grafico sobrepostos no ultimo presentedFrame
    // (testes/diagnostico); 0 fora de pt-br.
    int graphicsOverlayLabels() const { return overlayLabels_; }
    const Surface& staging() const { return staging_; }
    const RenderStats& stats() const { return stats_; }
    bool bgVisible() const { return bgVisible_; }
    bool paletteBlack() const { return paletteBlack_; }
    const std::string& fxName() const { return fxName_; }
    // Cache de superfícies decodificadas, coerente com o ResourceService:
    // invalidate(name) derruba a superfície e o recurso em cache.
    void invalidate(const std::string& name);
    void invalidateAll();
    size_t cachedSurfaces() const { return cache_.size(); }

    // Hash FNV-1a 64 do framebuffer (determinismo de frame).
    uint64_t frameHash() const;
    // PNG RGB 640x400 determinístico (zlib stored, sem dependências).
    bool writePng(const std::string& path) const;
    // Tela própria do port (seletor de idioma, seção 47): não é
    // tela do script; desenha na screen com a fonte embutida.
    void drawLanguageSelector(const std::vector<std::string>& labels,
                              int selected);
    std::vector<uint8_t> pngBytes() const;

    // Texto: executa o stream WINCTX (mini-ISA) a partir do cursor.
    // phone=true usa o recuo (+1,+2) e a quebra por rightLimit do pseudo.
    std::vector<std::string> drawWinctx(const std::vector<uint8_t>& body,
                                        int cursorX, int cursorY, bool phone,
                                        const ScriptVM* vm);
    // Página de diálogo pendente: quando uma palavra não cabe na
    // caixa phone, o pseudo espera clique e retoma a palavra na
    // página seguinte (FUN_00407bc0 + FUN_00408a00). Com a fonte
    // maior (SemiBold 19) corpos desenhados
    // para a métrica estreita original estouram a página; sem
    // retomada a cauda do texto sumia. O host chama
    // advancePendingWinctxPage no clique de avanço, antes de
    // entregar o clique à VM.
    bool hasPendingWinctxPage() const { return !pendingWinctxBody_.empty(); }
    std::vector<std::string> advancePendingWinctxPage(const ScriptVM* vm);
    // Página pendente pertence ao corpo phone corrente: sprite novo
    // ou clear de tela a substitui. Sem isto a cauda do texto de
    // modo da CG ROOM ("displays CG every 3 second.)") vazava para
    // o clique seguinte já dentro do slideshow MANUAL.
    void clearPendingWinctxPage() { pendingWinctxBody_.clear(); }

  private:
    std::shared_ptr<const MrsImage> loadMrs(const std::string& name, std::string& err);
    const Surface* spriteSurface(const std::string& name, std::string& err);
    void drawTextRun(const std::string& text, int& cx, int cy, Rgba color,
                     int paletteIndex = 255);
    bool drawFxSlice(const MrsFxRecord& rec, int step);
    int textWidth(const std::string& text) const;
    // Cor de índice da paleta global corrente (último sprite MRS).
    Rgba indexColor(int index) const;
    // Paleta global indexada do original (secao 60): bancos por
    // camada do sprite (display+0xc1c/+0x101c), banco salvo
    // (+0x1828), origem (+0x2034) e destino (+0x1c30) do fade.
    // A screen interna guarda RGBA da paleta do sprite e o indice
    // de cada pixel; o frame apresentado resolve indices 1..247
    // na paleta ativa/interpolada, como AnimatePalette. Entradas
    // 0 e 248..255 nao sao animadas pelos fades/modo 1.
    using PaletteTable = std::array<std::array<uint8_t, 4>, 256>;
    void initPalette();
    void applyPaletteBank0();
    void startPaletteFade(const PaletteTable& dest, int durMs);
    void finishPaletteFade();
    PaletteTable currentPalette() const;

    // Superfícies indexadas do display (display+0xbd8+4*i): 0 é o
    // frame apresentado, 1 a staging dos sprites (0x33 flags&1) e
    // 2..4 são buffers de composição que o 0x36 copia entre si
    // (b3=origem, b4=destino). A MUSIC ROOM compõe CDPLAY1+dígitos
    // na superfície 2 e o efeito sub 0x16 copia 2->0; ignorar b3 e
    // copiar sempre da staging punha o atlas CDPLAY2 na tela
    // (bug reportado).
    Surface& surfaceByIndex(int i);
    std::vector<uint8_t>& idxByIndex(int i);

    std::vector<uint8_t> pendingWinctxBody_;
    // Mini-ISA 0x04 carrega o id de quem fala no corpo phone
    // (0=protagonista; 1=Mikae, 10=Kazuhiko, 12=Toshio na cena
    // 701, conferido contra as falas). Cor distinta so no id 0 e
    // nas continuacoes sem 0x04 da mesma fala; narracao/prompt e
    // NPC seguem brancos. Recorte do texto WINCTX: phone fica na
    // caixa de dialogo, escolha nao vaza da moldura inferior.
    int speakerId_{-1};
    bool protagonistText_{false};
    bool keepSpeakerOnce_{false};
    bool compactText_{false};
    bool portuguese_{false};
    // Estado da sobreposicao de graficos pt-br: ultimo painel do
    // atlas WINDOW copiado para a tela (src x,y do recorte 0x36
    // sub=2), variantes da caixa de data (src x dos recortes de
    // mes/dia da semana/periodo) e ultimo sprite carregado
    // (agenda/nome/CG/musica). So vale com sonda de pixel casando
    // na tela corrente; estado velho nao pinta sobre outra tela.
    int panelSrcX_{-1}, panelSrcY_{-1};
    int dateMonthSrcX_{-1}, dateMonthSrcY_{-1};
    int dateWeekdaySrcX_{-1}, dateWeekdaySrcY_{-1};
    int datePeriodSrcX_{-1}, datePeriodSrcY_{-1};
    std::string lastSprite_;
    // Ultimo sprite 640x400 carregado (fundo/CG da cena), p/
    // placas em perspectiva; so vale com sonda de pixel.
    std::string sceneSprite_;
    mutable int overlayLabels_{};
    int textClipX0_{0}, textClipY0_{0}, textClipX1_{kGameW}, textClipY1_{kGameH};
    std::shared_ptr<ResourceService> mrs_;
    Surface staging_;  // superfície 1: último sprite carregado
    Surface screen_;   // superfície 0: frame apresentado
    Surface backbuffer_;  // superfície 2: composição (MUSIC ROOM)
    Surface surf3_;    // superfície 3
    Surface surf4_;    // superfície 4
    // Índices de paleta por superfície: o b2 do 0x36 é o índice
    // transparente da cópia (0 fundo, 6 janela, 14 personagem nos
    // fluxos reais — DG010M/JG010 têm o fundo do personagem no
    // índice 14). Copiar entre superfícies copia também o índice.
    std::vector<uint8_t> stagingIdx_ = std::vector<uint8_t>(size_t(kGameW) * kGameH, 0);
    std::vector<uint8_t> screenIdx_ = std::vector<uint8_t>(size_t(kGameW) * kGameH, 0);
    std::vector<uint8_t> idx2_ = std::vector<uint8_t>(size_t(kGameW) * kGameH, 0);
    std::vector<uint8_t> idx3_ = std::vector<uint8_t>(size_t(kGameW) * kGameH, 0);
    std::vector<uint8_t> idx4_ = std::vector<uint8_t>(size_t(kGameW) * kGameH, 0);
    std::map<std::string, Surface> cache_;
    std::map<std::string, std::shared_ptr<const MrsImage>> images_;
    // Paleta global corrente: a do último MRS carregado como sprite
    // (0x33). Retângulo/fill por índice resolve aqui — apagar letra
    // do nome é rect cor=5, que na paleta do NAME3 é o fundo pêssego
    // do painel (255,204,187); sem paleta, a rampa falsa pintava
    // verde-amarelado (bug reportado).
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
    // Estado runtime dos registros FX (rec[2]/rec[3] do tick
    // 0x402850), paralelo a fxImage_->fx; semeado no load.
    struct FxRuntime { int step{}; int delay{}; bool enabled{}; };
    std::vector<FxRuntime> fxRuntime_;
    uint32_t fxRandState_{1}; // CRT MSVC, seed default (modelo)
    // Tick virtual + efeito assíncrono pendente (curOp do original).
    int64_t virtualNowMs_{};
    int64_t lastTickMs_{};    // relógio virtual ancorado em 0
    int counter202c_{};       // display+0x202c
    struct Pending {
        int op{-1};           // opcode congelado, -1 = nenhum
        int64_t startMs{};    // fade: início (display+0x1c28)
        int durMs{};          // fade: duração (display+0x2030)
        int phase{};          // stepper/dissolve: fase corrente
        int total{};          // stepper: fases; dissolve: 64 células
        int delayTicks{};     // stepper: ticks de espera entre fases
        int wait{};           // espera corrente entre fases
        int count{}, dx{}, dy{};      // shake 0x3b (+0x24dc/d4/d8)
        int counter{}, state{};       // shake (+0x24e0/+0x243c)
        int offX{}, offY{};           // shake: offset da janela
        // Stepper 0x36 animado (secao 64): parametros do instalador
        // 0x410c70 e fotografia da superficie origem (a VM congelada
        // nao a altera entre fases; origem==destino nao borra) e do
        // destino (restaurar linhas tocadas antes da completude
        // 0x16/0x17, cujo estado final historico e a copia reta).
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
    int cursorPeriodMs_{-1};          // mouse+0x90 (-1 = estático)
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
    // Skin de janela (FUN_00402310/00401ca0): imagem+ máscara 96x40
    // guardada por camada; desenho 9-slice no flush/redraw quando há
    // retângulo de janela. Sem retângulo conhecido não desenha.
    std::shared_ptr<const MrsImage> skinText_;
    std::shared_ptr<const MrsImage> skinOverlay_;
    bool skinDrawn_{false};
    void drawSkin9Slice();
    RenderStats stats_;
};


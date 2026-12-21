// Áudio desacoplado (Fase I).
//
// A VM emite AudioRequest por opcode de som (0x60-0x67, pseudos
// 0x40c810..0x40cdf0); este serviço resolve MIDI/WAV via
// ResourceService, mantém o estado (faixa atual, tocando/parado,
// volume, slots WAV, SE pendente, efeitos ativos) e produz log
// determinístico AUDIO ... sem relógio de parede: o tempo é um
// relógio virtual avançado explicitamente pelo host (advance()).
//
// Backend: o serviço é independente de dispositivo. O backend
// silencioso/offline agenda e renderiza PCM determinístico para
// prova (hash/WAV); os adaptadores SDL apresentam o mesmo PCM via
// SDL2_mixer quando disponível. Timbre MIDI (§29): com libfluidsynth
// no build e uma soundfont GM do sistema detectada (FluidR3_GM.sf2
// nos caminhos padrão, --soundfont ou TRUELOVE_SOUNDFONT), a música
// é renderizada pela soundfont (SMF original via fluid_player, sem
// dispositivo de áudio); sem soundfont/lib, cai para o sintetizador
// modelo documentado (seno+harmónico, envelope), que continua sendo
// o fallback exato. O original tocava pelo sintetizador MCI do
// Windows de 1995: a GM aproxima o timbre, não o reproduz bit a bit.
// Semântica de eventos/tempo/loop é a mesma nos backends; o log
// AUDIO indica backend=soundfont|modelo|fm-opl em cada midi_play.
// Timbre fm-opl (frente timbre): o original abria o
// sequenciador MCI (MCI_DEVTYPE_SEQUENCER) sobre um .MID temporário
// e quem soava era o mapper/driver do Windows do jogador — em
// 1995, tipicamente FM OPL2/OPL3 da placa ou wavetable/MPU-401.
// Não há um timbre único a reproduzir; fm-opl é uma aproximação
// de classe (FM 2 operadores estilo OPL3, parâmetros próprios,
// nenhum banco de terceiros), não o som exato de um driver.
//
// BGM sem congelar (§30): o host interativo não chama mais o render
// síncrono da faixa inteira na troca de faixa. startMusicLoopRenderAsync
// renderiza o loop em thread de fundo (os dois backends), o host
// continua desenhando/respondendo e apresentando efeitos, e recolhe o
// PCM pronto com takeMusicLoopPcmIfReady num poll por frame. Troca
// rápida/stop/quit cancelam por geração (checks por chunk no
// FluidSynth e por bloco no modelo); resultado obsoleto é descartado,
// nunca apresentado. O PCM final é byte-idêntico ao de
// renderMusicLoopPcm síncrono (mesmo código de render), que continua
// existindo como prova offline determinística (inspetor/testes) e
// pode esperar um render assíncrono em curso serializar no synth.
//
// BGM em streaming (§62): o primeiro som não espera mais a faixa
// inteira. startMusicStream renderiza em pedaços (os dois backends)
// para um buffer crescente; o callback de áudio do host
// (Mix_HookMusic, ver music_player.hpp) consome com
// readMusicStream assim que o primeiro pedaço existe. Não há
// chunks enfileirados no SDL2_mixer: um único callback copia
// amostras contíguas do buffer, inclusive através do wrap do loop
// (fim da faixa -> início no mesmo buffer de saída), então não há
// emenda de chunk para clicar/engasgar. O PCM concatenado do
// stream é byte-idêntico ao render inteiro (renderMusicLoopPcm):
// soundfont publica os mesmos chunks de 1024 do fluid_player com a
// mesma escala de volume; o modelo usa render incremental por
// bloco com fase/envelope/LCG por nota idênticos ao render inteiro
// (nunca renderMidiPcm por trecho, que reiniciaria fase/envelope).
// Underrun (produtor atrasado) emite silêncio sem avançar a
// posição: nenhuma amostra é pulada ou repetida, e o contador de
// underrun fica exposto para prova. Troca rápida/stop/quit
// cancelam por geração como no §30; parcial nunca entra em cache.
#pragma once
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "resource_service.hpp"
#include "thread_compat.hpp"
#include "script_vm.hpp"

inline constexpr int kAudioRate = 22050; // taxa dos WAV do corpus

struct MidiNote {
    double startSec{};
    double durSec{};
    int channel{};
    int note{};
    int velocity{};
    int program{};
    // Estado do canal no note-on (frente timbre): o modelo antigo
    // ignora estes campos (hash inalterado); o fm-opl usa volume/
    // expressão/modulação/bend capturados. Automação de CC durante
    // a nota não é capturada (limite documentado do protótipo).
    int channelVolume{100}; // CC7
    int expression{127};    // CC11
    int pan{64};            // CC10 (pipeline mono: só ganho leve)
    int modulation{0};      // CC1
    double bendSemitones{0.0};
};

// Escolha de timbre MIDI. Auto = comportamento histórico
// (soundfont do sistema se houver, senão modelo).
enum class MidiTimbre { Auto, Soundfont, Modelo, FmOpl };

struct MidiSong {
    std::string name;
    std::vector<uint8_t> bytes; // SMF original (render via soundfont)
    int format{};
    int division{};
    int tracks{};
    double durationSec{};
    size_t eventCount{};
    size_t tempoChanges{};
    std::vector<MidiNote> notes;
};

// Parser SMF puro: todos os chunks MTrk (quirk do corpus: header diz
// 18, há 19), mapa de tempo global (meta 0x51), notas pareadas.
// nullopt + erro tipado em entrada truncada/corrompida.
std::optional<MidiSong> parseMidiSong(const std::string& name,
                                      const std::vector<uint8_t>& bytes,
                                      std::string& error);

struct WavPcm {
    std::string name;
    int sampleRate{};
    int channels{};
    int bitsPerSample{};
    std::vector<int16_t> mono; // mixdown mono na taxa nativa
    double durationSec() const {
        return sampleRate ? double(mono.size()) / sampleRate : 0;
    }
};

// Parser RIFF/PCM puro (8/16-bit, mono/estéreo -> mono).
std::optional<WavPcm> parseWavPcm(const std::string& name,
                                  const std::vector<uint8_t>& bytes,
                                  std::string& error);

// Render offline determinístico de um trecho da música (modelo de
// timbre; ver cabeçalho). volume em escala 0..1000 (0x60 usa 500).
// Com cancel != nullptr e *cancel ligado, devolve vazio assim que o
// bloco corrente termina (checks por nota/bloco de frames); sem
// cancelamento o resultado é exatamente o de antes.
std::vector<int16_t> renderMidiPcm(
    const MidiSong& song, double startSec, double seconds, int volume,
    const std::atomic<bool>* cancel = nullptr,
    MidiTimbre timbre = MidiTimbre::Modelo);

uint64_t pcmHash(const std::vector<int16_t>& pcm);
// WAV mono 16-bit em kAudioRate (prova offline; sem dispositivo).
bool writePcmWav(const std::string& path,
                 const std::vector<int16_t>& pcm);

// Soundfont GM do sistema (§29): caminhos padrão conhecidos
// (Arch/CachyOS/Fedora /usr/share/soundfonts, Debian/Ubuntu
// /usr/share/sounds/sf2, alternativas default-GM e pasta do
// usuário). Devolve o primeiro arquivo existente, ou nullopt.
// A soundfont nunca acompanha o pacote: é dependência opcional do
// sistema (Arch: pacman -S soundfont-fluid; Debian/Ubuntu:
// apt install fluid-soundfont-gm).
std::optional<std::string> detectSoundfontPath();
bool fluidsynthCompiledIn();

class AudioService {
public:
    struct Stats {
        size_t requests{}, midiLoads{}, midiPlays{}, midiStops{},
               wavLoads{}, wavPlays{}, seSetups{}, seStarts{},
               failures{}, gatedOff{}, musicLoops{}, effectEnds{};
    };
    explicit AudioService(std::shared_ptr<ResourceService> resources);
    ~AudioService();
    AudioService(const AudioService&) = delete;
    AudioService& operator=(const AudioService&) = delete;

    // Escolha explícita de soundfont (--soundfont): caminho de um
    // .sf2, ou "none" para desligar e forçar o modelo. Sem chamada,
    // vale TRUELOVE_SOUNDFONT e, na ausência dele, a detecção
    // automática. Caminho inexistente/inválido cai para o modelo
    // (nunca é erro fatal). Chamar antes do primeiro uso.
    void setSoundfontOverride(const std::string& path);
    // --timbre auto|soundfont|modelo|fm-opl. fm-opl/modelo forçam
    // o render por notas (sem soundfont); soundfont/auto mantêm a
    // detecção com fallback para o modelo. Devolve false em nome
    // desconhecido (sem mudar o estado).
    bool setTimbre(const std::string& name);
    MidiTimbre timbre() const { return timbre_; }
    // "soundfont" quando a GM está carregada e renderizando;
    // "modelo" caso contrário. Força a tentativa de carga (uma vez).
    std::string backendName() const;
    // Estado determinístico para log de arranque, ex.:
    // soundfont=/usr/share/soundfonts/FluidR3_GM.sf2,
    // modelo=desabilitada, modelo=sem-soundfont,
    // modelo=arquivo-ausente:/inexistente,
    // modelo=sem-libfluidsynth, modelo=falha-ao-carregar:<path>.
    std::string soundfontStatus() const;

    // Consome um passo da VM; devolve linhas AUDIO ... (vazio se o
    // passo não é de áudio). Nunca bloqueia nem toca dispositivo.
    std::vector<std::string> observeStep(const VmStep& step);

    // Relógio virtual: avança música/efeitos, gera loop de música
    // (modelo: BGM repete, como MCI com repeat — FUN_00406fc0 sem
    // pseudo) e fim de efeito, com log determinístico.
    std::vector<std::string> advance(double seconds);

    bool musicPlaying() const { return musicPlaying_; }
    const std::string& musicName() const { return musicName_; }
    int volume() const { return volume_; }
    bool pcmBusy() const { return !activeEffects_.empty(); }
    const Stats& stats() const { return stats_; }
    double nowSec() const { return nowSec_; }

    // Mix offline determinístico a partir do estado atual: música
    // (se tocando, na posição virtual) + efeitos ativos.
    std::vector<int16_t> renderMix(double seconds) const;
    bool writeMixWav(const std::string& path, double seconds) const;

    // Fase J: áudio contínuo no app. Duração da faixa atual (0 sem
    // faixa) e PCM da faixa inteira desde o início, para o backend
    // tocar em loop sem o limite de 15 s de mix por pedido da Fase I.
    double musicDurationSec() const {
        return song_ ? song_->durationSec : 0.0;
    }
    std::vector<int16_t> renderMusicLoopPcm() const;
    // BGM assíncrono (§30), para o host interativo: inicia o render
    // do loop da faixa atual em thread de fundo e devolve já (sem
    // faixa, não faz nada). Um render anterior em curso é cancelado
    // e aguardado só até o próximo check de chunk (ms). O host faz
    // poll por frame com takeMusicLoopPcmIfReady: nullopt enquanto
    // renderiza (ou se o resultado ficou obsoleto — troca de faixa,
    // stop ou cancelamento — e foi descartado); PCM pronto, idêntico
    // ao síncrono, quando termina. musicLoopRenderPending distingue
    // "ainda renderizando" de "descartado/sem pedido".
    // cancelMusicLoopRender é chamado também por MidiLoad/MidiStop
    // em observeStep e pelo destrutor (quit durante o render não
    // trava nem deixa thread tocando estado destruído).
    void startMusicLoopRenderAsync();
    bool musicLoopRenderPending() const;
    std::optional<std::vector<int16_t>> takeMusicLoopPcmIfReady();
    void cancelMusicLoopRender();
    // BGM em streaming (§62), caminho do host interativo: inicia o
    // render em pedaços da faixa atual em thread de fundo e devolve
    // já; o primeiro pedaço fica disponível em ms (meta <300 ms,
    // medido em tools/test_bgm_stream.py). Cache de sessão (soundfont
    // ou modelo no mesmo volume) publica o primeiro pedaço sem
    // re-renderizar. Um stream/render anterior é cancelado antes.
    void startMusicStream();
    void cancelMusicStream();
    bool musicStreamActive() const;
    size_t musicStreamAvailableFrames() const;
    size_t musicStreamTotalFrames() const;
    bool musicStreamComplete() const;
    uint64_t musicStreamUnderrunFrames() const;
    uint64_t musicStreamLoops() const;
    // Consome até `frames` amostras do stream para dst (callback de
    // áudio do host; também a prova headless do inspetor). Aplica
    // `gain` por amostra (ganho dinâmico equivalente ao volume do
    // canal antigo: volume/1000 * volume do usuário; gain==1 copia
    // o PCM exato). Loop: ao completar a faixa, volta ao início no
    // mesmo dst. Underrun/stop/sem stream preenche o resto com
    // silêncio sem avançar a posição. Devolve amostras de música
    // escritas. Sem alocação; o estado é mantido vivo por
    // shared_ptr atômico durante a leitura, então troca/stop
    // concorrentes não invalidam o buffer.
    size_t readMusicStream(int16_t* dst, size_t frames, double gain);
    // Trecho [0, seconds) de uma faixa pelo nome (prova offline do
    // inspetor --midi-render), no backend vigente e volume atual.
    // nullopt + erro tipado se a faixa não resolver.
    std::optional<std::vector<int16_t>> renderTrackPcm(
        const std::string& name, double seconds, std::string& error);
    // PCM do efeito ativo (reamostrado para kAudioRate) e seu loop;
    // vazio sem efeito. O backend toca no canal de efeitos, sobre a
    // música, sem bloquear a VM.
    std::vector<int16_t> activeEffectPcm(bool& loop) const;

private:
    struct SoundfontState; // synth/settings do FluidSynth (opaco)
    bool ensureSoundfont() const; // tenta carregar uma vez (sfMutex_)
    // Música em [startSec, startSec+seconds) com loop, backend
    // vigente, volume atual. Base de renderMix/renderMusicLoopPcm.
    std::vector<int16_t> renderMusicRange(double startSec,
                                          double seconds) const;
    // Idem para uma faixa/volume explícitos (snapshot do worker
    // assíncrono: song_/volume_ podem mudar durante o render).
    // Vazio se cancelado no meio.
    std::vector<int16_t> renderMusicRangeFor(
        const std::shared_ptr<const MidiSong>& song, int volume,
        double startSec, double seconds,
        const std::atomic<bool>* cancel) const;
    // Faixa inteira via soundfont no volume de referência (500),
    // cópia do cache de até 4 faixas; nullopt se o backend não é
    // soundfont, se o render falhou (cai para o modelo) ou se foi
    // cancelado (cancelled=true; parcial nunca entra no cache).
    // Serializa no synth com sfRenderMutex_: um render FluidSynth
    // de cada vez, síncrono ou assíncrono.
    std::optional<std::vector<int16_t>> soundfontLoopPcmFor(
        const std::shared_ptr<const MidiSong>& song,
        const std::atomic<bool>* cancel, bool& cancelled) const;
    struct MusicStreamState {
        uint64_t generation{};
        std::string name;
        int volume{500};
        size_t totalFrames{};
        // Buffer crescente: alocado inteiro (sem zero-init) antes do
        // worker; só amostras < available foram escritas e podem
        // ser lidas (available publicado com release pelo worker).
        std::unique_ptr<int16_t[]> pcm;
        std::atomic<size_t> available{0};
        std::atomic<size_t> pos{0}; // só o consumidor avança
        std::atomic<bool> complete{false};
        std::atomic<bool> cancelled{false};
        std::atomic<bool> cancel{false}; // pedido ao worker
        std::atomic<uint64_t> underrunFrames{0};
        std::atomic<uint64_t> loops{0};
    };
    void musicStreamWorker(std::shared_ptr<MusicStreamState> state,
                           std::shared_ptr<const MidiSong> song);
    struct AsyncRender {
        uint64_t generation{};
        std::string name;
        std::atomic<bool> cancel{false};
        std::atomic<bool> done{false};
        std::vector<int16_t> pcm; // válido quando done && !cancel
    };
    struct ActiveEffect {
        std::string name;
        std::shared_ptr<const WavPcm> pcm;
        double startSec{};   // no relógio virtual
        int loopByte{};
    };
    std::shared_ptr<const MidiSong> loadSong(const std::string& name,
                                             std::string& error);
    std::shared_ptr<const WavPcm> loadPcm(const std::string& name,
                                          std::string& error);
    void startEffect(const std::string& name,
                     std::shared_ptr<const WavPcm> pcm, int loopByte);

    std::shared_ptr<ResourceService> resources_;
    MidiTimbre timbre_{MidiTimbre::Auto};
    Stats stats_{};
    double nowSec_{};
    int volume_{500};
    std::string musicName_;
    std::shared_ptr<const MidiSong> song_;
    bool musicPlaying_{false};
    double musicStartSec_{}; // relógio virtual no play
    std::map<int, std::shared_ptr<const WavPcm>> wavSlots_;
    std::map<int, std::string> wavSlotNames_;
    std::string pendingSe_;
    std::shared_ptr<const WavPcm> pendingSePcm_;
    std::vector<ActiveEffect> activeEffects_;
    std::map<std::string, std::shared_ptr<const MidiSong>> songCache_;
    std::map<std::string, std::shared_ptr<const WavPcm>> pcmCache_;
    // Soundfont: candidato resolvido no arranque (override > env >
    // detecção), carga preguiçosa na primeira música/render.
    std::string soundfontPath_;      // vazio = nenhum candidato
    bool soundfontDisabled_{false};  // "none" explícito
    mutable bool soundfontTried_{false};
    mutable bool soundfontOk_{false};
    mutable std::string soundfontFail_; // motivo do fallback
    mutable std::unique_ptr<SoundfontState> soundfont_;
    // Cache de faixas renderizadas via soundfont (máx. 4, ~18 MB
    // por faixa de 7 min): replay/troca de volta não re-renderiza.
    mutable std::map<std::string, std::vector<int16_t>> sfCache_;
    mutable std::vector<std::string> sfCacheOrder_;
    // Concorrência (§30): sfMutex_ protege candidato/flags/synth/
    // cache (locks curtos, exceto a carga única da .sf2);
    // sfRenderMutex_ serializa renders FluidSynth inteiros sem
    // bloquear backendName/status nem o modelo. O worker assíncrono
    // só toca snapshot (song/volume), estes mutexes e o AsyncRender
    // compartilhado; o destrutor cancela e faz join antes de
    // qualquer membro morrer.
    mutable tl::mutex sfMutex_;
    mutable tl::mutex sfRenderMutex_;
    std::shared_ptr<AsyncRender> async_;
    tl::thread asyncThread_;
    uint64_t asyncGeneration_{};
    // Streaming (§62): stream_ é lido pelo callback de áudio via
    // atomic_load (shared_ptr atômico C++17) e trocado pelo host;
    // streamThread_ é o worker produtor. Cache do modelo por
    // (faixa, volume): o PCM do modelo já nasce no volume do
    // pedido, então replay no mesmo volume é imediato sem mudar
    // um byte; volume diferente re-renderiza em streaming.
    std::shared_ptr<MusicStreamState> stream_;
    tl::thread streamThread_;
    uint64_t streamGeneration_{};
    mutable tl::mutex modelCacheMutex_;
    mutable std::map<std::string, std::vector<int16_t>> modelCache_;
    mutable std::vector<std::string> modelCacheOrder_;
};

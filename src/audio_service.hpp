// Decoupled audio (Phase I).
//
// The VM emits AudioRequest per sound opcode (0x60-0x67, pseudos
// 0x40c810..0x40cdf0); this service resolves MIDI/WAV via
// ResourceService, keeps the state (current track, playing/stopped,
// volume, WAV slots, pending SE, active effects) and produces a
// deterministic AUDIO ... log with no wall clock: time is a
// virtual clock advanced explicitly by the host (advance()).
//
// Backend: the service is device-independent. The silent/offline
// backend schedules and renders deterministic PCM for
// proof (hash/WAV); the SDL adapters present the same PCM via
// SDL2_mixer when available. MIDI timbre (§29): with libfluidsynth
// in the build and a system GM soundfont detected (FluidR3_GM.sf2
// in the standard paths, --soundfont or TRUELOVE_SOUNDFONT), the music
// is rendered by the soundfont (original SMF via fluid_player, no
// audio device); without soundfont/lib, it falls back to the documented
// model synth (sine+harmonic, envelope), which remains
// the exact fallback. The original played through the 1995 Windows
// MCI synth: GM approximates the timbre, it does not reproduce it bit for bit.
// Event/time/loop semantics are the same across backends; the
// AUDIO log shows backend=soundfont|modelo|fm-opl on each midi_play.
// fm-opl timbre (timbre front): the original opened the
// MCI sequencer (MCI_DEVTYPE_SEQUENCER) on a temporary .MID
// and what sounded was the player's Windows mapper/driver — in
// 1995, typically the card's FM OPL2/OPL3 or wavetable/MPU-401.
// There is no single timbre to reproduce; fm-opl is a class
// approximation (2-operator FM OPL3-style, own parameters,
// no third-party bank), not the exact sound of any driver.
//
// BGM without freezing (§30): the interactive host no longer calls the
// synchronous render of the whole track on track change. startMusicLoopRenderAsync
// renders the loop on a background thread (both backends), the host
// keeps drawing/responding and presenting effects, and collects the
// ready PCM with takeMusicLoopPcmIfReady in a per-frame poll. Fast
// switch/stop/quit cancel by generation (checks per chunk in
// FluidSynth and per block in the model); a stale result is discarded,
// never presented. The final PCM is byte-identical to the
// synchronous renderMusicLoopPcm (same render code), which keeps
// existing as deterministic offline proof (inspector/tests) and
// may wait for an in-flight async render to serialize on the synth.
//
// Streaming BGM (§62): the first sound no longer waits for the whole
// track. startMusicStream renders in chunks (both backends)
// into a growing buffer; the host's audio callback
// (Mix_HookMusic, see music_player.hpp) consumes with
// readMusicStream as soon as the first chunk exists. There are no
// queued chunks in SDL2_mixer: a single callback copies
// contiguous samples from the buffer, including across the loop wrap
// (end of track -> start in the same output buffer), so there is no
// chunk seam to click/stutter. The stream's concatenated PCM
// is byte-identical to the full render (renderMusicLoopPcm):
// soundfont publishes the same 1024 chunks from fluid_player with the
// same volume scale; the model uses incremental per-block
// render with per-note phase/envelope/LCG identical to the full render
// (never renderMidiPcm per stretch, which would restart phase/envelope).
// Underrun (late producer) emits silence without advancing the
// position: no sample is skipped or repeated, and the underrun
// counter is exposed for proof. Fast switch/stop/quit
// cancel by generation as in §30; a partial never enters the cache.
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

inline constexpr int kAudioRate = 22050; // rate of the corpus WAVs

struct MidiNote {
    double startSec{};
    double durSec{};
    int channel{};
    int note{};
    int velocity{};
    int program{};
    // Channel state at note-on (timbre front): the old model
    // ignores these fields (hash unchanged); fm-opl uses the captured
    // volume/expression/modulation/bend. CC automation during
    // the note is not captured (documented prototype limit).
    int channelVolume{100}; // CC7
    int expression{127};    // CC11
    int pan{64};            // CC10 (mono pipeline: only slight gain)
    int modulation{0};      // CC1
    double bendSemitones{0.0};
};

// MIDI timbre choice. Auto = historical behavior
// (system soundfont if any, otherwise model).
enum class MidiTimbre { Auto, Soundfont, Modelo, FmOpl };

struct MidiSong {
    std::string name;
    std::vector<uint8_t> bytes; // original SMF (render via soundfont)
    int format{};
    int division{};
    int tracks{};
    double durationSec{};
    size_t eventCount{};
    size_t tempoChanges{};
    std::vector<MidiNote> notes;
};

// Pure SMF parser: all MTrk chunks (corpus quirk: header says
// 18, there are 19), global tempo map (meta 0x51), paired notes.
// nullopt + typed error on truncated/corrupt input.
std::optional<MidiSong> parseMidiSong(const std::string& name,
                                      const std::vector<uint8_t>& bytes,
                                      std::string& error);

struct WavPcm {
    std::string name;
    int sampleRate{};
    int channels{};
    int bitsPerSample{};
    std::vector<int16_t> mono; // mono mixdown at the native rate
    double durationSec() const {
        return sampleRate ? double(mono.size()) / sampleRate : 0;
    }
};

// Pure RIFF/PCM parser (8/16-bit, mono/stereo -> mono).
std::optional<WavPcm> parseWavPcm(const std::string& name,
                                  const std::vector<uint8_t>& bytes,
                                  std::string& error);

// Deterministic offline render of a stretch of the music (timbre
// model; see header). volume on a 0..1000 scale (0x60 uses 500).
// With cancel != nullptr and *cancel set, returns empty as soon as the
// current block ends (checks per note/frame block); without
// cancellation the result is exactly as before.
std::vector<int16_t> renderMidiPcm(
    const MidiSong& song, double startSec, double seconds, int volume,
    const std::atomic<bool>* cancel = nullptr,
    MidiTimbre timbre = MidiTimbre::Modelo);

uint64_t pcmHash(const std::vector<int16_t>& pcm);
// Mono 16-bit WAV at kAudioRate (offline proof; no device).
bool writePcmWav(const std::string& path,
                 const std::vector<int16_t>& pcm);

// System GM soundfont (§29): known standard paths
// (Arch/CachyOS/Fedora /usr/share/soundfonts, Debian/Ubuntu
///usr/share/sounds/sf2, default-GM alternatives and the user's
// folder). Returns the first existing file, or nullopt.
// The soundfont never ships with the package: it is an optional system
// dependency (Arch: pacman -S soundfont-fluid; Debian/Ubuntu:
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

    // Explicit soundfont choice (--soundfont): path to an
    // .sf2, or "none" to disable and force the model. Without a call,
    // TRUELOVE_SOUNDFONT applies and, in its absence, automatic
    // detection. A nonexistent/invalid path falls back to the model
    // (never a fatal error). Call before first use.
    void setSoundfontOverride(const std::string& path);
    //--timbre auto|soundfont|modelo|fm-opl. fm-opl/modelo force
    // the per-note render (no soundfont); soundfont/auto keep
    // detection with fallback to the model. Returns false on an unknown
    // name (without changing state).
    bool setTimbre(const std::string& name);
    MidiTimbre timbre() const { return timbre_; }
    // "soundfont" when GM is loaded and rendering;
    // "modelo" otherwise. Forces the load attempt (once).
    std::string backendName() const;
    // Deterministic state for the startup log, e.g.:
    // soundfont=/usr/share/soundfonts/FluidR3_GM.sf2,
    // modelo=disabled, modelo=no-soundfont,
    // modelo=file-missing:/nonexistent,
    // modelo=no-libfluidsynth, modelo=failed-to-load:<path>.
    std::string soundfontStatus() const;

    // Consumes one VM step; returns AUDIO ... lines (empty if the
    // step is not audio). Never blocks nor touches a device.
    std::vector<std::string> observeStep(const VmStep& step);

    // Virtual clock: advances music/effects, generates music loop
    // (model: BGM repeats, like MCI with repeat — FUN_00406fc0 with no
    // pseudo) and effect end, with a deterministic log.
    std::vector<std::string> advance(double seconds);

    bool musicPlaying() const { return musicPlaying_; }
    const std::string& musicName() const { return musicName_; }
    int volume() const { return volume_; }
    bool pcmBusy() const { return !activeEffects_.empty(); }
    const Stats& stats() const { return stats_; }
    double nowSec() const { return nowSec_; }

    // Deterministic offline mix from the current state: music
    // (if playing, at the virtual position) + active effects.
    std::vector<int16_t> renderMix(double seconds) const;
    bool writeMixWav(const std::string& path, double seconds) const;

    // Phase J: continuous audio in the app. Current track duration (0 with no
    // track) and PCM of the whole track from the start, for the backend
    // to loop without Phase I's 15 s per-request mix limit.
    double musicDurationSec() const {
        return song_ ? song_->durationSec : 0.0;
    }
    std::vector<int16_t> renderMusicLoopPcm() const;
    // Async BGM (§30), for the interactive host: starts rendering
    // the current track's loop on a background thread and returns at once (with no
    // track, does nothing). A previous in-flight render is cancelled
    // and awaited only until the next chunk check (ms). The host
    // polls per frame with takeMusicLoopPcmIfReady: nullopt while
    // rendering (or if the result went stale — track switch,
    // stop or cancellation — and was discarded); ready PCM, identical
    // to the synchronous one, when it finishes. musicLoopRenderPending distinguishes
    // "still rendering" from "discarded/no request".
    // cancelMusicLoopRender is also called by MidiLoad/MidiStop
    // in observeStep and by the destructor (quit during the render does not
    // lock up nor leave a thread touching destroyed state).
    void startMusicLoopRenderAsync();
    bool musicLoopRenderPending() const;
    std::optional<std::vector<int16_t>> takeMusicLoopPcmIfReady();
    void cancelMusicLoopRender();
    // Streaming BGM (§62), interactive host path: starts the
    // chunked render of the current track on a background thread and returns
    // at once; the first chunk is available in ms (<300 ms target,
    // measured in tools/test_bgm_stream.py). Session cache (soundfont
    // or model at the same volume) publishes the first chunk without
    // re-rendering. A previous stream/render is cancelled first.
    void startMusicStream();
    void cancelMusicStream();
    bool musicStreamActive() const;
    size_t musicStreamAvailableFrames() const;
    size_t musicStreamTotalFrames() const;
    bool musicStreamComplete() const;
    uint64_t musicStreamUnderrunFrames() const;
    uint64_t musicStreamLoops() const;
    // Consumes up to `frames` samples from the stream into dst (host
    // audio callback; also the inspector's headless proof). Applies
    // `gain` per sample (dynamic gain equivalent to the old channel
    // volume: volume/1000 * user volume; gain==1 copies
    // the exact PCM). Loop: on completing the track, returns to the start in the
    // same dst. Underrun/stop/no stream fills the rest with
    // silence without advancing the position. Returns music samples
    // written. No allocation; the state is kept alive by an
    // atomic shared_ptr during the read, so concurrent switch/stop
    // do not invalidate the buffer.
    size_t readMusicStream(int16_t* dst, size_t frames, double gain);
    // Stretch [0, seconds) of a track by name (inspector offline proof
    //--midi-render), on the current backend and volume.
    // nullopt + typed error if the track does not resolve.
    std::optional<std::vector<int16_t>> renderTrackPcm(
        const std::string& name, double seconds, std::string& error);
    // Active effect PCM (resampled to kAudioRate) and its loop;
    // empty with no effect. The backend plays it on the effects channel, over the
    // music, without blocking the VM.
    std::vector<int16_t> activeEffectPcm(bool& loop) const;

private:
    struct SoundfontState; // FluidSynth synth/settings (opaque)
    bool ensureSoundfont() const; // tries to load once (sfMutex_)
    // Music in [startSec, startSec+seconds) with loop, current
    // backend, current volume. Basis of renderMix/renderMusicLoopPcm.
    std::vector<int16_t> renderMusicRange(double startSec,
                                          double seconds) const;
    // Same for an explicit track/volume (async worker snapshot:
    // song_/volume_ may change during the render).
    // Empty if cancelled midway.
    std::vector<int16_t> renderMusicRangeFor(
        const std::shared_ptr<const MidiSong>& song, int volume,
        double startSec, double seconds,
        const std::atomic<bool>* cancel) const;
    // Whole track via soundfont at the reference volume (500),
    // copy from the cache of up to 4 tracks; nullopt if the backend is not
    // soundfont, if the render failed (falls back to the model) or if it was
    // cancelled (cancelled=true; a partial never enters the cache).
    // Serializes on the synth with sfRenderMutex_: one FluidSynth
    // render at a time, synchronous or async.
    std::optional<std::vector<int16_t>> soundfontLoopPcmFor(
        const std::shared_ptr<const MidiSong>& song,
        const std::atomic<bool>* cancel, bool& cancelled) const;
    struct MusicStreamState {
        uint64_t generation{};
        std::string name;
        int volume{500};
        size_t totalFrames{};
        // Growing buffer: allocated whole (no zero-init) before the
        // worker; only samples < available were written and may
        // be read (available published with release by the worker).
        std::unique_ptr<int16_t[]> pcm;
        std::atomic<size_t> available{0};
        std::atomic<size_t> pos{0}; // only the consumer advances
        std::atomic<bool> complete{false};
        std::atomic<bool> cancelled{false};
        std::atomic<bool> cancel{false}; // request to the worker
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
        std::vector<int16_t> pcm; // valid when done && !cancel
    };
    struct ActiveEffect {
        std::string name;
        std::shared_ptr<const WavPcm> pcm;
        double startSec{};   // on the virtual clock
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
    double musicStartSec_{}; // virtual clock at play
    std::map<int, std::shared_ptr<const WavPcm>> wavSlots_;
    std::map<int, std::string> wavSlotNames_;
    std::string pendingSe_;
    std::shared_ptr<const WavPcm> pendingSePcm_;
    std::vector<ActiveEffect> activeEffects_;
    std::map<std::string, std::shared_ptr<const MidiSong>> songCache_;
    std::map<std::string, std::shared_ptr<const WavPcm>> pcmCache_;
    // Soundfont: candidate resolved at startup (override > env >
    // detection), lazy load on first music/render.
    std::string soundfontPath_;      // empty = no candidate
    bool soundfontDisabled_{false};  // explicit "none"
    mutable bool soundfontTried_{false};
    mutable bool soundfontOk_{false};
    mutable std::string soundfontFail_; // fallback reason
    mutable std::unique_ptr<SoundfontState> soundfont_;
    // Cache of tracks rendered via soundfont (max 4, ~18 MB
    // per 7 min track): replay/switching back does not re-render.
    mutable std::map<std::string, std::vector<int16_t>> sfCache_;
    mutable std::vector<std::string> sfCacheOrder_;
    // Concurrency (§30): sfMutex_ protects candidate/flags/synth/
    // cache (short locks, except the one-time .sf2 load);
    // sfRenderMutex_ serializes whole FluidSynth renders without
    // blocking backendName/status or the model. The async worker
    // only touches a snapshot (song/volume), these mutexes and the shared
    // AsyncRender; the destructor cancels and joins before
    // any member dies.
    mutable tl::mutex sfMutex_;
    mutable tl::mutex sfRenderMutex_;
    std::shared_ptr<AsyncRender> async_;
    tl::thread asyncThread_;
    uint64_t asyncGeneration_{};
    // Streaming (§62): stream_ is read by the audio callback via
    // atomic_load (C++17 atomic shared_ptr) and swapped by the host;
    // streamThread_ is the producer worker. Model cache by
    // (track, volume): the model's PCM is born at the requested
    // volume, so replay at the same volume is immediate without changing
    // a byte; a different volume re-renders in streaming.
    std::shared_ptr<MusicStreamState> stream_;
    tl::thread streamThread_;
    uint64_t streamGeneration_{};
    mutable tl::mutex modelCacheMutex_;
    mutable std::map<std::string, std::vector<int16_t>> modelCache_;
    mutable std::vector<std::string> modelCacheOrder_;
};

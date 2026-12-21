// Streaming BGM playback (§62) via Mix_HookMusic.
//
// Before (§30) the whole track was rendered in the background and played
// as a looping Mix_Chunk on channel 0: the first sound waited
// ~5 s on a long track. Queueing chunks on the channel was ruled out
// in §30 due to the seam risk (click/gap between chunks). SDL2_mixer's
// music hook eliminates the seam by construction: a single
// audio callback copies contiguous samples from the AudioService's
// growing buffer (readMusicStream), including across the loop
// wrap, and effects keep being mixed by SDL2_mixer on the
// channels on top, as before. The dynamic gain (music volume
// x user volume x mute) is applied in the callback, equivalent
// to the old channel's Mix_Volume; the stream PCM itself is
// byte-identical to the full render (proof in test_bgm_stream.py).
#pragma once
#ifdef HAVE_SDL_MIXER
#include "audio_service.hpp"
#include <SDL.h>
#include <SDL_mixer.h>
#include <atomic>
#include <cstdint>
#include <cstring>

class MusicPlayer {
public:
    // Installs the hook once, right after Mix_OpenAudio.
    void attach(AudioService* audio, double userGain, bool muted) {
        audio_ = audio;
        userGain_ = userGain;
        muted_.store(muted);
        recomputeGain();
        Mix_HookMusic(&MusicPlayer::hook, this);
    }
    // Removes the hook before Mix_CloseAudio/destroying the AudioService.
    void detach() {
        SDL_LockAudio();
        playing_.store(false);
        Mix_HookMusic(nullptr, nullptr);
        SDL_UnlockAudio();
        audio_ = nullptr;
    }
    void play(double volumeGain) {
        volumeGain_ = volumeGain;
        recomputeGain();
        SDL_LockAudio();
        playing_.store(true);
        SDL_UnlockAudio();
    }
    void stop() {
        SDL_LockAudio();
        playing_.store(false);
        SDL_UnlockAudio();
    }
    void setVolumeGain(double volumeGain) {
        volumeGain_ = volumeGain;
        recomputeGain();
    }
    void setMuted(bool muted) {
        muted_.store(muted);
        recomputeGain();
    }
    bool playing() const { return playing_.load(); }

private:
    void recomputeGain() {
        gain_.store(muted_.load() ? 0.0 : volumeGain_ * userGain_);
    }
    static void hook(void* arg, Uint8* stream, int len) {
        auto* self = static_cast<MusicPlayer*>(arg);
        // Buffer starts silent; with no music, it stays silent.
        if (!self->playing_.load() || !self->audio_) {
            std::memset(stream, 0, size_t(len));
            return;
        }
        self->audio_->readMusicStream(
            reinterpret_cast<int16_t*>(stream),
            size_t(len) / sizeof(int16_t), self->gain_.load());
    }
    AudioService* audio_{nullptr};
    std::atomic<bool> playing_{false};
    std::atomic<bool> muted_{false};
    std::atomic<double> gain_{0.0};
    double volumeGain_{0.5}; // music volume / 1000
    double userGain_{1.0};   //--volume / 100
};
#endif // HAVE_SDL_MIXER

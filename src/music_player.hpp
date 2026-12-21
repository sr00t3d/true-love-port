// Apresentação do BGM em streaming (§62) via Mix_HookMusic.
//
// Antes (§30) a faixa inteira era renderizada em fundo e tocada
// como um Mix_Chunk em loop no canal 0: o primeiro som esperava
// ~5 s numa faixa longa. Enfileirar chunks no canal foi excluído
// no §30 pelo risco de emenda (clique/gap entre chunks). O hook de
// música do SDL2_mixer elimina a emenda por construção: um único
// callback de áudio copia amostras contíguas do buffer crescente
// do AudioService (readMusicStream), inclusive através do wrap do
// loop, e os efeitos continuam sendo mixados pelo SDL2_mixer nos
// canais por cima, como antes. O ganho dinâmico (volume da música
// x volume do usuário x mudo) é aplicado no callback, equivalente
// ao Mix_Volume do canal antigo; o PCM do stream em si é
// byte-idêntico ao render inteiro (prova em test_bgm_stream.py).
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
    // Instala o hook uma vez, logo após Mix_OpenAudio.
    void attach(AudioService* audio, double userGain, bool muted) {
        audio_ = audio;
        userGain_ = userGain;
        muted_.store(muted);
        recomputeGain();
        Mix_HookMusic(&MusicPlayer::hook, this);
    }
    // Remove o hook antes de Mix_CloseAudio/destruir o AudioService.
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
        // Buffer entra em silêncio; sem música, continua silêncio.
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
    double volumeGain_{0.5}; // volume da música / 1000
    double userGain_{1.0};   // --volume / 100
};
#endif // HAVE_SDL_MIXER

#include "audio_service.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <utility>
#ifdef HAVE_FLUIDSYNTH
#include <fluidsynth.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

uint16_t be16(const std::vector<uint8_t>& b, size_t p) {
    return uint16_t((uint16_t(b[p]) << 8) | b[p + 1]);
}
uint32_t be32(const std::vector<uint8_t>& b, size_t p) {
    return (uint32_t(b[p]) << 24) | (uint32_t(b[p + 1]) << 16) |
           (uint32_t(b[p + 2]) << 8) | b[p + 3];
}
uint16_t le16(const std::vector<uint8_t>& b, size_t p) {
    return uint16_t(b[p] | (uint16_t(b[p + 1]) << 8));
}
uint32_t le32(const std::vector<uint8_t>& b, size_t p) {
    return uint32_t(b[p]) | (uint32_t(b[p + 1]) << 8) |
           (uint32_t(b[p + 2]) << 16) | (uint32_t(b[p + 3]) << 24);
}
bool tagEq(const std::vector<uint8_t>& b, size_t p, const char* tag) {
    return p + 4 <= b.size() && std::memcmp(b.data() + p, tag, 4) == 0;
}
std::string ms(double sec) {
    return std::to_string(int64_t(std::llround(sec * 1000.0)));
}

struct RawNote {
    uint32_t startTick{}, endTick{};
    int channel{}, note{}, velocity{}, program{};
    int channelVolume{100}, expression{127}, pan{64}, modulation{0};
    double bendSemitones{0.0};
};

} // namespace

std::optional<MidiSong> parseMidiSong(const std::string& name,
                                      const std::vector<uint8_t>& b,
                                      std::string& error) {
    if (b.size() < 14 || !tagEq(b, 0, "MThd")) {
        error = name + ": no MThd header";
        return std::nullopt;
    }
    const uint32_t headerLen = be32(b, 4);
    if (headerLen < 6 || 8 + headerLen > b.size()) {
        error = name + ": truncated MThd header";
        return std::nullopt;
    }
    MidiSong song;
    song.name = name;
    song.bytes = b; // original SMF for soundfont render (§29)
    song.format = be16(b, 8);
    song.division = be16(b, 12);
    if (song.division == 0 || (song.division & 0x8000)) {
        error = name + ": SMPTE/zero division not supported";
        return std::nullopt;
    }
    std::vector<std::pair<uint32_t, uint32_t>> tempos; // tick, us/quarter
    std::vector<RawNote> raw;
    uint32_t maxTick = 0;
    size_t pos = 8 + headerLen;
    int tracks = 0;
    while (pos + 8 <= b.size()) {
        const uint32_t len = be32(b, pos + 4);
        const size_t chunk = pos + 8;
        if (chunk + len > b.size()) {
            error = name + ": truncated chunk";
            return std::nullopt;
        }
        if (!tagEq(b, pos, "MTrk")) { pos = chunk + len; continue; }
        ++tracks;
        size_t p = chunk;
        const size_t end = chunk + len;
        uint32_t tick = 0;
        uint8_t running = 0;
        int program[16] = {};
        // Channel state for capture at note-on (fm-opl).
        int ccVolume[16], ccExpr[16], ccPan[16], ccMod[16];
        int rpnMsb[16], rpnLsb[16];
        double bendRange[16], bendSemi[16];
        for (int i = 0; i < 16; ++i) {
            ccVolume[i] = 100; ccExpr[i] = 127; ccPan[i] = 64;
            ccMod[i] = 0; rpnMsb[i] = rpnLsb[i] = 127;
            bendRange[i] = 2.0; bendSemi[i] = 0.0;
        }
        // Open notes by (channel,note): stack of starts.
        std::map<std::pair<int, int>, std::vector<RawNote>> open;
        auto vlq = [&]() -> std::optional<uint32_t> {
            uint32_t v = 0;
            for (int i = 0; i < 5; ++i) {
                if (p >= end) return std::nullopt;
                const uint8_t c = b[p++];
                v = (v << 7) | (c & 0x7f);
                if (!(c & 0x80)) return v;
            }
            return std::nullopt;
        };
        bool bad = false;
        while (p < end && !bad) {
            auto delta = vlq();
            if (!delta) { bad = true; break; }
            tick += *delta;
            if (p >= end) { bad = true; break; }
            uint8_t status = b[p];
            if (status & 0x80) { ++p; running = status; }
            else status = running;
            if (status == 0xff) { // meta
                if (p >= end) { bad = true; break; }
                const uint8_t type = b[p++];
                auto mlen = vlq();
                if (!mlen || p + *mlen > end) { bad = true; break; }
                if (type == 0x51 && *mlen == 3) {
                    const uint32_t us = (uint32_t(b[p]) << 16) |
                                        (uint32_t(b[p + 1]) << 8) | b[p + 2];
                    if (us) tempos.push_back({tick, us});
                }
                p += *mlen;
                running = 0;
            } else if (status == 0xf0 || status == 0xf7) { // sysex
                auto slen = vlq();
                if (!slen || p + *slen > end) { bad = true; break; }
                p += *slen;
                running = 0;
            } else {
                const int kind = status & 0xf0;
                const int ch = status & 0x0f;
                const int need = (kind == 0xc0 || kind == 0xd0) ? 1 : 2;
                if (p + need > end) { bad = true; break; }
                const int d1 = b[p], d2 = need == 2 ? b[p + 1] : 0;
                p += need;
                ++song.eventCount;
                if (kind == 0xc0) program[ch] = d1;
                if (kind == 0xb0) {
                    switch (d1) {
                    case 1: ccMod[ch] = d2; break;
                    case 6: // data entry: RPN 0 = bend range (corpus: 12)
                        if (rpnMsb[ch] == 0 && rpnLsb[ch] == 0)
                            bendRange[ch] = d2;
                        break;
                    case 7: ccVolume[ch] = d2; break;
                    case 10: ccPan[ch] = d2; break;
                    case 11: ccExpr[ch] = d2; break;
                    case 100: rpnLsb[ch] = d2; break;
                    case 101: rpnMsb[ch] = d2; break;
                    case 121: // reset all controllers
                        ccMod[ch] = 0; ccExpr[ch] = 127;
                        ccPan[ch] = 64; bendSemi[ch] = 0.0;
                        break;
                    default: break;
                    }
                }
                if (kind == 0xe0)
                    bendSemi[ch] =
                        ((int(d2) << 7 | d1) - 8192) / 8192.0 *
                        bendRange[ch];
                if (kind == 0x90 && d2 > 0) {
                    RawNote n; n.startTick = tick; n.channel = ch;
                    n.note = d1; n.velocity = d2; n.program = program[ch];
                    n.channelVolume = ccVolume[ch];
                    n.expression = ccExpr[ch]; n.pan = ccPan[ch];
                    n.modulation = ccMod[ch];
                    n.bendSemitones = bendSemi[ch];
                    open[{ch, d1}].push_back(n);
                } else if (kind == 0x80 || (kind == 0x90 && d2 == 0)) {
                    auto& stack = open[{ch, d1}];
                    if (!stack.empty()) {
                        RawNote n = stack.front();
                        stack.erase(stack.begin());
                        n.endTick = tick;
                        raw.push_back(n);
                    }
                }
            }
        }
        if (bad) {
            error = name + ": truncated MIDI event in track " +
                    std::to_string(tracks);
            return std::nullopt;
        }
        for (auto& kv : open)
            for (auto& n : kv.second) { n.endTick = tick; raw.push_back(n); }
        maxTick = std::max(maxTick, tick);
        pos = chunk + len;
    }
    song.tracks = tracks;
    if (tracks == 0) {
        error = name + ": no MTrk chunk";
        return std::nullopt;
    }
    std::stable_sort(tempos.begin(), tempos.end(),
                     [](const auto& a, const auto& b) {
                         return a.first < b.first;
                     });
    song.tempoChanges = tempos.size();
    // tick -> seconds via the tempo map (default 500000 us/quarter).
    auto tickToSec = [&](uint32_t tick) {
        double sec = 0;
        uint32_t prev = 0, us = 500000;
        for (auto& t : tempos) {
            if (t.first >= tick) break;
            sec += double(t.first - prev) * us / 1e6 / song.division;
            prev = t.first; us = t.second;
        }
        sec += double(tick - prev) * us / 1e6 / song.division;
        return sec;
    };
    song.durationSec = tickToSec(maxTick);
    song.notes.reserve(raw.size());
    for (auto& n : raw) {
        MidiNote note;
        note.startSec = tickToSec(n.startTick);
        note.durSec = std::max(0.01, tickToSec(n.endTick) - note.startSec);
        note.channel = n.channel; note.note = n.note;
        note.velocity = n.velocity; note.program = n.program;
        note.channelVolume = n.channelVolume;
        note.expression = n.expression; note.pan = n.pan;
        note.modulation = n.modulation;
        note.bendSemitones = n.bendSemitones;
        song.notes.push_back(note);
    }
    std::sort(song.notes.begin(), song.notes.end(),
              [](const MidiNote& a, const MidiNote& c) {
                  if (a.startSec != c.startSec) return a.startSec < c.startSec;
                  if (a.channel != c.channel) return a.channel < c.channel;
                  return a.note < c.note;
              });
    return song;
}

std::optional<WavPcm> parseWavPcm(const std::string& name,
                                  const std::vector<uint8_t>& b,
                                  std::string& error) {
    if (b.size() < 44 || !tagEq(b, 0, "RIFF") || !tagEq(b, 8, "WAVE")) {
        error = name + ": no RIFF/WAVE header";
        return std::nullopt;
    }
    WavPcm wav;
    wav.name = name;
    int format = 0;
    size_t pos = 12;
    std::optional<std::pair<size_t, size_t>> data;
    while (pos + 8 <= b.size()) {
        const uint32_t len = le32(b, pos + 4);
        const size_t chunk = pos + 8;
        if (chunk + len > b.size()) {
            error = name + ": truncated RIFF chunk";
            return std::nullopt;
        }
        if (tagEq(b, pos, "fmt ") && len >= 16) {
            format = le16(b, chunk);
            wav.channels = le16(b, chunk + 2);
            wav.sampleRate = int(le32(b, chunk + 4));
            wav.bitsPerSample = le16(b, chunk + 14);
        } else if (tagEq(b, pos, "data")) {
            data = std::make_pair(chunk, size_t(len));
        }
        pos = chunk + len + (len & 1);
    }
    if (format != 1 || !data || wav.channels < 1 || wav.sampleRate <= 0 ||
        (wav.bitsPerSample != 8 && wav.bitsPerSample != 16)) {
        error = name + ": unsupported PCM (fmt=" + std::to_string(format) +
                " ch=" + std::to_string(wav.channels) +
                " bits=" + std::to_string(wav.bitsPerSample) + ")";
        return std::nullopt;
    }
    const int bytesPerSample = wav.bitsPerSample / 8;
    const size_t frames = data->second / (bytesPerSample * wav.channels);
    wav.mono.reserve(frames);
    for (size_t i = 0; i < frames; ++i) {
        int sum = 0;
        for (int ch = 0; ch < wav.channels; ++ch) {
            const size_t p = data->first +
                (i * wav.channels + ch) * bytesPerSample;
            sum += wav.bitsPerSample == 16
                       ? int(int16_t(le16(b, p)))
                       : (int(b[p]) - 128) * 256;
        }
        wav.mono.push_back(int16_t(sum / wav.channels));
    }
    return wav;
}

//---- fm-opl timbre: 2-operator FM OPL3-style (Win95 class) ----
// Own parameters, designed per GM family (plus tweaks on the
// programs the corpus uses); no third-party bank, no
// sample. It is not YMF262 register emulation nor the bank
// of the Windows 95 FM driver (msopl.drv and the like, not public):
// it is the same synthesis class a 1995 player with an OPL2/OPL3
// card would hear through the mapper, with a different patch recipe.
// Limits: no reverb/chorus (corpus CC91/93 ignored, as
// in the current soundfont render, which turns effects off), CC automation
// during the note not captured, polyphony with no voice
// ceiling (the corpus has at most 18 simultaneous melodic notes,
// the OPL3 2-op ceiling, so the ceiling would not bite).
namespace {

struct FmPatch {
    double ratio;      // modulator freq. / note freq.
    double index;      // modulation depth (radians)
    double feedback;   // modulator feedback (0..~0.9)
    double attack;     // seconds to peak
    double decayRate;  // exp(-rate*t) toward sustain
    double sustain;    // level after decay (0..1)
    double addLevel;   // audible additive operator (organ/strings)
    double addRatio;   // additive operator ratio
    double detuneCents;// second detuned carrier (ensemble)
    int wave;          // 0 sine, 1 half-sine, 2 absolute sine
    // Fine tuning measured against the Linux GM soundfont
    // (per-program probes + M011/M001/M013 30 s):
    double gain{1.0};      // program gain (measured level)
    double add2Level{0.0}; // 2nd additive (sub/harmonic/formant)
    double add2Ratio{3.0};
    double noise{0.0};     // attack/breath noise (measured:
                           // reference has 1-4% at 4-8 kHz)
    double tail{0.12};     // tail after note-off (release that     // tail after the note-off (release that
                           // rings, like a sample; long percussive)
    // Round focused on the worst (2nd): organ/low
    // strings/synth bass + piano/celesta decay. Neutral by default:
    double add3Level{0.0}; // 3rd/4th additives (drawbars/bow harmonics
    double add3Ratio{3.0}; // that 2 operators cannot do)
    double add4Level{0.0};
    double add4Ratio{4.0};
    double noiseSustain{0.0}; // fraction of the noise that persists
                              // (bow/blow), in the mid band
    double decay2Rate{0.0};   // 2nd decay stage (sample:
    double decay2Mix{0.0};    // fast drop + long tail)
    double decayPitch{0.0};   // faster decay on high notes
                              // (real piano/celesta)
    double hpHz{0.0};         // 1-pole high-pass (measured
                              // sub-bass excess)
};

// Per GM family (program/8): piano, chromatic, organ, guitar,
// bass, strings, ensemble, brass, reed, flute, lead, pad,
// FX, ethnic, percussive, effects.
const FmPatch kFmFamily[16] = {
    {1.0, 2.6, 0.35, 0.003, 2.2, 0.18, 0.25, 2.0, 0.0, 0},  // piano
    {3.01, 3.2, 0.10, 0.002, 3.5, 0.05, 0.15, 4.0, 0.0, 0}, // chromatic
    {1.0, 0.7, 0.05, 0.008, 0.4, 0.92, 0.55, 2.0, 0.0, 0},  // organ
    {1.0, 2.2, 0.30, 0.003, 2.8, 0.22, 0.20, 2.0, 0.0, 0},  // guitar
    {1.0, 1.8, 0.45, 0.004, 1.6, 0.45, 0.30, 1.0, 0.0, 0},  // bass
    {1.0, 1.1, 0.08, 0.030, 0.7, 0.80, 0.35, 2.0, 5.0, 0},  // solo strings
    {1.0, 1.0, 0.05, 0.045, 0.5, 0.85, 0.40, 2.0, 7.0, 0},  // ensemble
    {1.0, 2.4, 0.25, 0.020, 1.0, 0.75, 0.20, 2.0, 0.0, 1},  // brass
    {1.0, 1.6, 0.20, 0.025, 0.8, 0.82, 0.15, 3.0, 0.0, 1},  // reed
    {1.0, 0.8, 0.05, 0.030, 0.6, 0.85, 0.10, 2.0, 0.0, 0},  // flute
    {1.0, 2.8, 0.55, 0.006, 1.2, 0.70, 0.15, 2.0, 0.0, 2},  // lead synth
    {1.0, 1.3, 0.10, 0.080, 0.4, 0.88, 0.45, 2.0, 9.0, 0},  // pad
    {2.99, 3.6, 0.40, 0.010, 1.8, 0.40, 0.20, 3.01, 6.0, 0},// FX
    {1.0, 2.0, 0.25, 0.004, 3.0, 0.25, 0.20, 2.0, 0.0, 0},  // ethnic
    {3.5, 3.0, 0.30, 0.002, 4.5, 0.04, 0.10, 5.0, 0.0, 0},  // percussive
    {1.0, 3.4, 0.60, 0.003, 3.2, 0.15, 0.10, 2.0, 0.0, 2},  // effects
};

FmPatch fmPatchFor(int program) {
    FmPatch p = kFmFamily[std::clamp(program, 0, 127) / 8];
    // Tweaks on the corpus's 33 programs, measured against the
    // Linux GM soundfont (per-program probes):
    // gain matches RMS, index/add match the centroid, tail matches the
    // release that rings after note-off.
    switch (program) {
    case 0: p.gain = 1.38; p.index = 2.6; p.noise = 0.12; p.noiseSustain = 0.40;      // acoustic piano
            p.addLevel = 0.34; p.addRatio = 0.5;
            p.add2Level = 0.12; p.add2Ratio = 2.0;
            p.decayRate = 4.2; p.sustain = 0.02; p.tail = 0.35;
            p.decay2Rate = 1.6; p.decay2Mix = 0.25;
            p.decayPitch = 0.6; break;
    case 1: p.gain = 1.32; p.index = 2.8;      // bright piano
            p.addLevel = 0.32; p.addRatio = 0.5; p.noise = 0.12; p.noiseSustain = 0.40;
            p.add2Level = 0.14; p.add2Ratio = 2.0;
            p.decayRate = 4.2; p.sustain = 0.02; p.tail = 0.35;
            p.decay2Rate = 1.6; p.decay2Mix = 0.25;
            p.decayPitch = 0.6; break;
    case 3: p.gain = 1.19; p.index = 2.1;      // honky-tonk
            p.addLevel = 0.30; p.addRatio = 0.5; p.noise = 0.05;
            p.add2Level = 0.10; p.add2Ratio = 2.0;
            p.decayRate = 4.4; p.sustain = 0.04; p.tail = 0.45;
            p.decay2Rate = 1.8; p.decay2Mix = 0.25;
            p.decayPitch = 0.5;
            p.detuneCents = 4.0; break;
    case 5: p.gain = 1.15; p.ratio = 1.0; p.index = 1.4; // EP
            p.addLevel = 0.25; p.addRatio = 3.01;
            p.decayRate = 2.2; p.sustain = 0.22; p.tail = 0.8; break;
    case 8: p.gain = 1.68; p.ratio = 2.01; p.index = 0.50; // celesta
            p.addLevel = 0.08; p.addRatio = 2.0; p.noise = 0.14;
            p.decayRate = 3.0; p.sustain = 0.01; p.tail = 0.35;
            p.decay2Rate = 1.2; p.decay2Mix = 0.30;
            p.decayPitch = 0.4; break;
    case 10: p.gain = 1.83; p.ratio = 3.01; p.index = 0.9; // music box
             p.addLevel = 0.05; p.addRatio = 2.0; p.noise = 0.05;
             p.decayRate = 4.0; p.sustain = 0.0; p.tail = 0.30;
             p.decay2Rate = 1.4; p.decay2Mix = 0.25;
             p.decayPitch = 0.5; break;
    case 11: p.gain = 0.53; p.ratio = 3.01; p.index = 0.35; // vibraphone
             p.addLevel = 0.04; p.addRatio = 4.0;
             p.decayRate = 2.0; p.sustain = 0.12; p.tail = 0.7; break;
    case 16: p.gain = 0.86; p.index = 0.15;    // drawbar organ
             p.addLevel = 4.50; p.addRatio = 0.5;
             p.add2Level = 0.50; p.add2Ratio = 1.5;
             p.add3Level = 0.25; p.add3Ratio = 2.0;
             p.add4Level = 0.18; p.add4Ratio = 4.0;
             p.noise = 0.10; p.noiseSustain = 0.60;
             p.tail = 0.08; break;
    case 19: p.gain = 1.38; p.index = 2.6; p.noise = 0.14; p.feedback = 0.20;     // church organ
             p.attack = 0.06; p.noiseSustain = 0.60;
             p.addLevel = 0.10; p.addRatio = 0.5;
             p.add2Level = 0.35; p.add2Ratio = 2.0;
             p.add3Level = 0.22; p.add3Ratio = 3.0;
             p.add4Level = 0.30; p.add4Ratio = 6.0;
             p.tail = 0.35; break;
    case 22: p.gain = 0.82; p.index = 3.8; p.noise = 0.07; p.feedback = 0.35; // harmonica
             p.addLevel = 0.25; p.addRatio = 3.0;
             p.add2Level = 0.15; p.add2Ratio = 5.0;
             p.decayRate = 1.0; p.sustain = 0.75; break;
    case 25: p.gain = 1.78; p.index = 4.2; p.noise = 0.22;     // nylon guitar
             p.feedback = 0.55;
             p.addLevel = 0.32; p.addRatio = 0.5;
             p.add2Level = 0.15; p.add2Ratio = 4.0;
             p.decayRate = 4.8; p.sustain = 0.16; p.tail = 0.7; break;
    case 33: p.gain = 1.60; p.noise = 0.02; p.index = 2.0;     // finger bass
             p.addLevel = 0.35; p.addRatio = 2.0;
             p.add2Level = 0.12; p.add2Ratio = 3.0;
             p.decayRate = 1.4; p.sustain = 0.50; p.tail = 0.25; break;
    case 35: p.gain = 1.30; p.index = 2.4; p.noise = 0.02;                    // pick bass
             p.addLevel = 0.30; p.addRatio = 2.0;
             p.add2Level = 0.15; p.add2Ratio = 3.0;
             p.sustain = 0.45; p.tail = 0.25; break;
    case 36: p.gain = 1.45; p.index = 2.6;     // fretless bass
             p.addLevel = 0.35; p.addRatio = 2.0;
             p.add2Level = 0.15; p.add2Ratio = 6.0; p.noise = 0.08;
             p.decayRate = 1.8; p.sustain = 0.40; p.tail = 0.30; break;
    case 38: p.gain = 1.90; p.index = 1.9;     // synth bass
             p.feedback = 0.60; p.sustain = 0.04; p.noise = 0.06;
             p.addLevel = 0.15; p.addRatio = 2.0;
             p.add2Level = 0.08; p.add2Ratio = 3.0;
             p.add3Level = 0.03; p.add3Ratio = 4.0;
             p.decayRate = 2.6; p.decay2Rate = 1.2;
             p.decay2Mix = 0.35; p.tail = 0.20; break;
    case 40: p.gain = 1.28; p.index = 2.4; p.noise = 0.04;     // violin
             p.attack = 0.05;
             p.addLevel = 0.35; p.addRatio = 2.0;
             p.add2Level = 0.30; p.add2Ratio = 3.0;
             p.sustain = 0.82; break;
    case 42: p.gain = 2.12; p.index = 2.2; p.noise = 0.20;     // cello
             p.attack = 0.10; p.noiseSustain = 0.85; p.hpHz = 55.0;
             p.addLevel = 0.55; p.addRatio = 2.0;
             p.add2Level = 0.25; p.add2Ratio = 4.0;
             p.add3Level = 0.40; p.add3Ratio = 3.0;
             p.add4Level = 0.20; p.add4Ratio = 5.0;
             p.decayRate = 0.9; p.sustain = 0.78; break;
    case 43: p.gain = 2.43; p.index = 1.8; p.noise = 0.16;     // contrabass
             p.attack = 0.07; p.noiseSustain = 0.80;
             p.addLevel = 0.18; p.addRatio = 2.0;
             p.add2Level = 0.12; p.add2Ratio = 3.0;
             p.add3Level = 0.35; p.add3Ratio = 0.5;
             p.add4Level = 0.10; p.add4Ratio = 6.0;
             p.decayRate = 0.9; p.sustain = 0.72; break;
    case 46: p.gain = 1.93; p.ratio = 2.0; p.index = 0.55; p.noise = 0.04; // harp
             p.addLevel = 0.10; p.addRatio = 2.0;
             p.decayRate = 3.4; p.sustain = 0.12; p.tail = 0.85; break;
    case 47: p.gain = 1.12; p.ratio = 1.0; p.index = 5.4; p.noise = 0.08; // timpani
             p.feedback = 0.40; p.attack = 0.003;
             p.addLevel = 0.40; p.addRatio = 2.0;
             p.add2Level = 0.25; p.add2Ratio = 3.0;
             p.decayRate = 3.6; p.sustain = 0.05; p.tail = 1.0; break;
    case 48: p.gain = 0.90; p.attack = 0.035; p.index = 2.0; p.noise = 0.04;     // ensemble strings
             p.addLevel = 0.40; p.addRatio = 2.0;
             p.add2Level = 0.30; p.add2Ratio = 3.0; break;
    case 50: p.gain = 1.08; p.index = 1.1; p.noise = 0.03;     // synth strings
             p.add2Level = 0.06; p.add2Ratio = 3.0; break;
    case 52: p.gain = 1.15; p.attack = 0.06; p.decayRate = 0.8; p.sustain = 0.80; p.index = 1.9; p.noise = 0.05;   // choir aahs
             p.detuneCents = 8.0;
             p.addLevel = 0.40; p.addRatio = 2.0;
             p.add2Level = 0.40; p.add2Ratio = 3.0; break;
    case 53: p.gain = 0.90; p.attack = 0.10; p.decayRate = 0.8; p.sustain = 0.70;   // voice oohs
             p.index = 0.7; p.detuneCents = 8.0;
             p.addLevel = 0.25; p.addRatio = 2.0;
             p.add2Level = 0.05; p.add2Ratio = 3.0; break;
    case 54: p.gain = 0.95; p.noise = 0.04; p.addLevel = 0.20; p.attack = 0.08;   // synth voice
             p.index = 1.7; p.detuneCents = 8.0;
             p.add2Level = 0.35; p.add2Ratio = 3.0; break;
    case 56: p.gain = 1.38; p.index = 6.0; p.noise = 0.04;     // trumpet
             p.feedback = 0.60; p.attack = 0.010;
             p.addLevel = 0.40; p.addRatio = 3.0;
             p.add2Level = 0.30; p.add2Ratio = 4.0; p.noise = 0.04;
             p.decayRate = 0.8; p.sustain = 0.82; p.tail = 0.15; break;
    case 57: p.gain = 2.90; p.index = 3.4; p.noise = 0.04;     // trombone
             p.attack = 0.030;
             p.addLevel = 0.25; p.addRatio = 2.0;
             p.add2Level = 0.15; p.add2Ratio = 3.0;
             p.decayRate = 0.5; p.sustain = 0.88; p.tail = 0.15; break;
    case 61: p.gain = 2.00; p.index = 4.8; p.noise = 0.04;     // ensemble brass
             p.detuneCents = 6.0; p.attack = 0.020;
             p.addLevel = 0.25; p.addRatio = 2.0;
             p.add2Level = 0.20; p.add2Ratio = 3.0;
             p.decayRate = 0.8; p.sustain = 0.82; p.tail = 0.15; break;
    case 62: p.gain = 1.60; p.index = 2.0;     // synth brass
             p.detuneCents = 5.0;
             p.add2Level = 0.12; p.add2Ratio = 3.0;
             p.decayRate = 0.7; p.sustain = 0.85; p.tail = 0.15; break;
    case 65: p.gain = 2.15; p.index = 2.5; p.noise = 0.03;     // soprano sax
             p.feedback = 0.30; p.attack = 0.030;
             p.addLevel = 0.20; p.addRatio = 3.0;
             p.add2Level = 0.15; p.add2Ratio = 2.0;
             p.decayRate = 0.7; p.sustain = 0.85; p.tail = 0.15; break;
    case 80: p.gain = 1.55; p.index = 1.4; p.wave = 0; // lead square
             p.feedback = 0.60;
             p.addLevel = 0.18; p.addRatio = 3.0;
             p.add2Level = 0.08; p.add2Ratio = 5.0; break;
    case 81: p.gain = 1.35; p.index = 3.4; p.wave = 0; // lead saw
             p.feedback = 0.80; p.sustain = 0.75;
             p.addLevel = 0.50; p.addRatio = 2.0;
             p.add2Level = 0.33; p.add2Ratio = 3.0; break;
    case 119: p.gain = 0.42; p.attack = 0.40;  // seashore (noise)
              p.addLevel = 0.0; p.detuneCents = 0.0;
              p.decayRate = 0.5; p.sustain = 0.55; p.tail = 0.6; break;
    default: break;
    }
    return p;
}

double fmWave(int wave, double ph) {
    const double s = std::sin(ph);
    // Centered half-sine and absolute sine (zero mean): without
    // subtracting the mean (1/pi and 2/pi) the wave carried a huge DC
    // that does not exist in the reference sound and ate the
    // low spectrum of brass/leads (measured).
    if (wave == 1) return ((s > 0.0 ? s : 0.0) - 0.31831) * 1.35;
    if (wave == 2) return (std::fabs(s) - 0.63662) * 1.70;
    return s;
}

struct FmVoiceState {
    double feedback{0.0};
    uint32_t lcg{0};
    double prevNoise{0.0};
    double lpNoise{0.0}; // low-pass noise (percussion body)
    double lp2Noise{0.0}; // 2nd pole: mid band = lp - lp2
    FmPatch patch{};     // per-voice cache (do not recompute per sample)
    bool patchReady{false};
    double decayEnv{1.0}, decayStep{1.0}; // incremental exp(-decayRate*t)
    double decay2Env{1.0}, decay2Step{1.0};
    double hpState{0.0}, hpCoef{0.0}, hpPrev{0.0};
    double noiseEnv{1.0}, tailEnv{1.0}, tailStep{1.0};
};

// Render tail after note-off: the release rings like a sample
// (long percussive, short sustained). Percussion: 0.9 s for the
// own envelopes to finish (cymbals/open hi-hat).
double fmTailSec(const MidiNote& n) {
    return n.channel == 9 ? 0.9 : fmPatchFor(n.program).tail;
}

// FM melodic sample (pre-amp). t since note-on, dur the note
// duration; a short release at the end avoids clicks (OPL has its own
// release; here it is just anti-click, 25 ms).
double fmMelodicSample(const MidiNote& n, double freq, double t,
                       FmVoiceState& st) {
    if (!st.patchReady) {
        st.patch = fmPatchFor(n.program);
        st.patchReady = true;
        double rateScale = 1.0;
        if (st.patch.decayPitch > 0.0 && freq > 0.0)
            rateScale = std::clamp(
                std::pow(freq / 261.63, st.patch.decayPitch),
                0.45, 2.6);
        st.decayStep = std::exp(-st.patch.decayRate * rateScale /
                                kAudioRate);
        st.decay2Step = std::exp(-st.patch.decay2Rate * rateScale /
                                 kAudioRate);
        if (st.patch.hpHz > 0.0)
            st.hpCoef = std::exp(-2.0 * M_PI * st.patch.hpHz /
                                 kAudioRate);
        st.tailStep = std::exp(-4.6 / (std::max(st.patch.tail, 0.01) *
                                       kAudioRate));
    }
    const FmPatch& p = st.patch;
    const double vel = n.velocity / 127.0;
    const double attack = std::min(1.0, t / std::max(p.attack, 1e-4));
    const double decayMix = p.decay2Mix > 0.0
        ? (1.0 - p.decay2Mix) * st.decayEnv +
              p.decay2Mix * st.decay2Env
        : st.decayEnv;
    const double decay = p.sustain +
        (1.0 - p.sustain) * decayMix;
    st.decayEnv *= st.decayStep;
    st.decay2Env *= st.decay2Step;
    double release = 1.0;
    const double total = n.durSec + p.tail;
    const double remain = total - t;
    if (remain < 0.025) release = std::max(0.0, remain / 0.025);
    if (t > n.durSec) { // tail: falls to ~-40 dB at the end of the tail
        release *= st.tailEnv;
        st.tailEnv *= st.tailStep;
    }
    // Vibrato: captured CC1 + light base on strings/voice/flute.
    const double fam = n.program / 8;
    const double vibCents = (n.modulation / 127.0) * 45.0 +
        ((fam == 5 || fam == 6 || fam == 9) ? 6.0 : 0.0);
    const double vib = vibCents > 0.5
        ? (vibCents / 1200.0) * std::log(2.0) *
              std::sin(2.0 * M_PI * 5.2 * t) *
              std::min(1.0, t / 0.25)
        : 0.0;
    const double ph = 2.0 * M_PI * freq * t + vib * freq * 0.02;
    // Index falls with the envelope (brightness that fades, typical FM) and
    // grows with velocity.
    const double index = p.index * (0.35 + 0.65 * vel) *
                         (0.30 + 0.70 * decay);
    const double mod = fmWave(p.wave, ph * p.ratio +
                              p.feedback * st.feedback);
    st.feedback = mod;
    double v = fmWave(p.wave, ph + index * mod);
    if (n.program == 119) { // seashore: filtered noise, not tone
        st.lcg = st.lcg * 1664525u + 1013904223u;
        const double white = double(int32_t(st.lcg)) / 2147483648.0;
        st.lpNoise += 0.28 * (white - st.lpNoise);
        st.lp2Noise += 0.04 * (white - st.lp2Noise);
        v = (st.lpNoise - st.lp2Noise) * 2.4 + white * 0.35 +
            std::sin(2.0 * M_PI * 0.13 * t) * 0.10 * white;
    }
    if (p.addLevel > 0.0)
        v += p.addLevel * std::sin(ph * p.addRatio) * decay;
    if (p.add2Level > 0.0)
        v += p.add2Level * std::sin(ph * p.add2Ratio) * decay;
    if (p.add3Level > 0.0)
        v += p.add3Level * std::sin(ph * p.add3Ratio) * decay;
    if (p.add4Level > 0.0)
        v += p.add4Level * std::sin(ph * p.add4Ratio) * decay;
    if (p.noise > 0.0 && n.program != 119) {
        st.lcg = st.lcg * 1664525u + 1013904223u;
        const double white = double(int32_t(st.lcg)) / 2147483648.0;
        const double hpN = white - st.prevNoise;
        st.prevNoise = white;
        double nz = hpN * 0.7 * st.noiseEnv + white * 0.18;
        if (p.noiseSustain > 0.0) { // bow/blow: mid band
            st.lpNoise += 0.28 * (white - st.lpNoise);
            st.lp2Noise += 0.04 * (white - st.lp2Noise);
            nz += p.noiseSustain * (st.lpNoise - st.lp2Noise) *
                  3.0 * decay;
        }
        v += p.noise * nz;
        st.noiseEnv *= 0.999365; // exp(-14/22050)
    }
    if (p.detuneCents > 0.0) {
        const double det = std::pow(2.0, p.detuneCents / 1200.0);
        v = 0.65 * v + 0.45 * fmWave(p.wave, ph * det +
                                     index * mod);
    }
    double out = v * attack * decay * release * p.gain /
           (1.0 + (p.addLevel + p.add2Level + p.add3Level +
                   p.add4Level) * 0.7);
    if (p.hpHz > 0.0) { // 1 pole: removes the excess sub-bass
        st.hpState = st.hpCoef * (st.hpState + out - st.hpPrev);
        st.hpPrev = out;
        out = st.hpState;
    }
    return out;
}

// FM/noise percussion per GM key (channel 10). Own recipes:
// kick = sine with pitch drop, snare = noise with body
// (low-pass + high-pass) + tone, cymbals/hi-hat = dosed
// differentiated noise (high-pass alone measured too shrill against
// the reference), toms = low FM.
double fmDrumSample(const MidiNote& n, double t, FmVoiceState& st) {
    st.lcg = st.lcg * 1664525u + 1013904223u;
    const double noise = double(int32_t(st.lcg)) / 2147483648.0;
    const double hp = noise - st.prevNoise; // differentiation ~ high-pass
    st.prevNoise = noise;
    st.lpNoise += 0.26 * (noise - st.lpNoise); // low body of the noise
    st.lp2Noise += 0.03 * (noise - st.lp2Noise);
    const double lp = st.lp2Noise * 3.5;       // low
    const double bp = (st.lpNoise - st.lp2Noise) * 3.0; // mid band
    const int k = n.note;
    auto env = [&](double rate) { return std::exp(-t * rate); };
    double v;
    if (k == 35 || k == 36) { // kick
        const double f = 48.0 + 110.0 * std::exp(-t * 55.0);
        v = std::sin(2.0 * M_PI * f * t +
                     2.2 * std::exp(-t * 60.0) *
                         std::sin(2.0 * M_PI * f * 2.0 * t)) *
            env(20.0) * 1.45;
    } else if (k == 37) { // side stick
        v = std::sin(2.0 * M_PI * 1700.0 * t) * env(90.0) +
            hp * env(120.0) * 0.3 + lp * env(90.0) * 0.3;
    } else if (k == 38 || k == 39 || k == 40) { // snare/claps
        v = bp * env(36.0) * 0.85 + hp * env(36.0) * 0.08 + lp * env(28.0) * 0.65 +
            std::sin(2.0 * M_PI * 190.0 * t) * env(40.0) * 0.70;
    } else if (k == 42 || k == 44) { // closed hi-hat
        v = bp * env(70.0) * 0.50 + hp * env(70.0) * 0.05;
    } else if (k == 46) { // open hi-hat
        v = bp * env(16.0) * 0.55 + hp * env(16.0) * 0.06;
    } else if (k >= 41 && k <= 50) { // toms (41..50 even)
        const double f = 70.0 + (k - 41) * 13.0;
        v = std::sin(2.0 * M_PI * f * t +
                     1.6 * std::exp(-t * 30.0) *
                         std::sin(2.0 * M_PI * f * 1.5 * t)) *
            env(16.0) * 1.20;
    } else if (k == 49 || k == 51 || k == 52 || k == 53 || k == 55 ||
               k == 57 || k == 59) { // cymbals/ride/bell
        const double rate = (k == 51 || k == 53) ? 20.0 : 10.0;
        v = bp * env(rate) * 0.60 + hp * env(rate) * 0.06 +
            std::sin(2.0 * M_PI * 5200.0 * t) * env(20.0) * 0.08;
    } else if (k == 54 || k == 69 || k == 70 || k == 82) {
        v = bp * env(50.0) * 0.55 + hp * env(50.0) * 0.10; // tambourine
    } else if (k == 56) { // cowbell: two metallic FMs
        v = (std::sin(2.0 * M_PI * 587.0 * t) +
             std::sin(2.0 * M_PI * 845.0 * t)) * env(14.0) * 0.45;
    } else if (k == 60 || k == 61 || k == 67 || k == 68) { // bongo/agogo
        v = std::sin(2.0 * M_PI * (k < 62 ? 320.0 : 880.0) * t +
                     1.8 * std::exp(-t * 40.0) *
                         std::sin(2.0 * M_PI * 640.0 * t)) *
            env(16.0) * 0.90;
    } else if (k == 73 || k == 74 || k == 75 || k == 76 || k == 77 ||
               k == 80 || k == 81 || k == 83) { // claves/triangle
        v = std::sin(2.0 * M_PI * (k >= 80 ? 6200.0 : 2400.0) * t) *
            env(k == 81 || k == 83 ? 9.0 : 55.0) * 0.50;
    } else {
        v = bp * env(28.0) * 0.60 + lp * env(28.0) * 0.40;
    }
    return v * 1.36; // overall percussion level (measured)
}

// fm-opl channel gain: quadratic CC7/CC11 normalized to the
// GM default (100/127 = 1), pan only attenuates slightly in mono.
double fmChannelGain(const MidiNote& n) {
    const double v = n.channelVolume / 127.0;
    const double e = n.expression / 127.0;
    const double norm = (100.0 / 127.0) * (100.0 / 127.0);
    const double panAtt = 1.0 - 0.18 * std::fabs(n.pan - 64) / 64.0;
    return v * v * e * e / norm * panAtt;
}

} // namespace

std::vector<int16_t> renderMidiPcm(const MidiSong& song, double startSec,
                                   double seconds, int volume,
                                   const std::atomic<bool>* cancel,
                                   MidiTimbre timbre) {
    const size_t frames = size_t(std::max(0.0, seconds) * kAudioRate);
    std::vector<double> mix(frames, 0.0);
    const double gain = std::clamp(volume, 0, 1000) / 1000.0;
    for (const auto& n : song.notes) {
        if (cancel && cancel->load()) return {};
        const double end = n.startSec + n.durSec +
            (timbre == MidiTimbre::FmOpl ? fmTailSec(n) : 0.0);
        if (end <= startSec || n.startSec >= startSec + seconds) continue;
        const bool fm = timbre == MidiTimbre::FmOpl;
        const double freq = 440.0 * std::pow(
            2.0, (n.note - 69 + (fm ? n.bendSemitones : 0.0)) / 12.0);
        const double amp = fm ? gain * (n.velocity / 127.0) * 0.27 *
                                    fmChannelGain(n)
                              : gain * (n.velocity / 127.0) * 0.18;
        const size_t from = size_t(std::max(0.0, n.startSec - startSec) *
                                   kAudioRate);
        const size_t to = std::min(frames, size_t(std::max(
            0.0, end - startSec) * kAudioRate));
        // Deterministic noise for percussion (channel 9).
        uint32_t lcg = 0x9e3779b9u ^ uint32_t(n.note * 2654435761u) ^
                       uint32_t(n.startSec * 1000);
        FmVoiceState fmState; fmState.lcg = lcg;
        for (size_t i = from; i < to; ++i) {
            // Per-block check: a long note does not delay cancellation
            // of the async BGM (§30); without cancelling, identical output.
            if (cancel && (i & 0xfff) == 0 && cancel->load())
                return {};
            const double t = double(i - from) / kAudioRate;
            const double attack = std::min(1.0, t / 0.005);
            const double decay = std::exp(-t * (n.channel == 9 ? 18.0 : 1.2));
            double v;
            if (fm) {
                v = n.channel == 9 ? fmDrumSample(n, t, fmState)
                                   : fmMelodicSample(n, freq, t, fmState);
            } else if (n.channel == 9) {
                lcg = lcg * 1664525u + 1013904223u;
                v = (double(int32_t(lcg)) / 2147483648.0) * decay;
            } else {
                const double ph = 2.0 * M_PI * freq * t;
                v = (std::sin(ph) + 0.35 * std::sin(2 * ph) +
                     0.12 * std::sin(3 * ph)) * attack *
                    (0.35 + 0.65 * decay);
            }
            mix[i] += amp * v;
        }
    }
    std::vector<int16_t> out(frames);
    for (size_t i = 0; i < frames; ++i) {
        const double v = std::clamp(mix[i], -1.0, 1.0);
        out[i] = int16_t(std::lround(v * 32767.0));
    }
    return out;
}


// Incremental model render for streaming (§62): blocks of
// kStreamBlockFrames published in `available` as soon as ready.
// Byte-identical to renderMidiPcm(song, 0, seconds, volume): same
// from/to/phase/envelope formulas, notes summed in the same order
// (the song.notes order is already monotonic in `from`, so the active
// list preserves the full render's per-sample summation order)
// and percussion LCG advanced sample by sample from the
// start of each note. Rendering stretches with renderMidiPcm
// would restart phase/envelope/LCG at each stretch and click at the
// joins — that is why per-note state lives across blocks.
// Returns false if cancelled (published partial never becomes cache;
// the consumer stops because the state is marked cancelled).
inline constexpr size_t kStreamBlockFrames = 2048;
static bool renderModelStream(const MidiSong& song, double seconds,
                              int volume, size_t totalFrames,
                              const std::atomic<bool>& cancel,
                              int16_t* out,
                              std::atomic<size_t>& available,
                              MidiTimbre timbre = MidiTimbre::Modelo) {
    struct Active {
        const MidiNote* note;
        size_t from, to;
        double freq, amp;
        uint32_t lcg;
        FmVoiceState fmState;
    };
    const bool fm = timbre == MidiTimbre::FmOpl;
    const double gain = std::clamp(volume, 0, 1000) / 1000.0;
    std::vector<Active> pending;
    pending.reserve(song.notes.size());
    for (const auto& n : song.notes) {
        const double end = n.startSec + n.durSec +
            (fm ? fmTailSec(n) : 0.0);
        if (end <= 0 || n.startSec >= seconds) continue;
        Active a;
        a.note = &n;
        a.from = size_t(std::max(0.0, n.startSec) * kAudioRate);
        a.to = std::min(totalFrames,
                        size_t(std::max(0.0, end) * kAudioRate));
        if (a.to <= a.from) continue;
        a.freq = 440.0 * std::pow(
            2.0, (n.note - 69 + (fm ? n.bendSemitones : 0.0)) / 12.0);
        a.amp = fm ? gain * (n.velocity / 127.0) * 0.27 *
                         fmChannelGain(n)
                   : gain * (n.velocity / 127.0) * 0.18;
        a.lcg = 0x9e3779b9u ^ uint32_t(n.note * 2654435761u) ^
                uint32_t(n.startSec * 1000);
        a.fmState.lcg = a.lcg;
        pending.push_back(a);
    }
    std::vector<Active> active;
    size_t next = 0;
    std::vector<double> mix(kStreamBlockFrames);
    for (size_t base = 0; base < totalFrames;
         base += kStreamBlockFrames) {
        if (cancel.load()) return false;
        const size_t blockEnd =
            std::min(totalFrames, base + kStreamBlockFrames);
        while (next < pending.size() && pending[next].from < blockEnd)
            active.push_back(pending[next++]);
        std::fill(mix.begin(), mix.end(), 0.0);
        size_t keep = 0;
        for (size_t ai = 0; ai < active.size(); ++ai) {
            Active& a = active[ai];
            if (a.to <= base) continue; // finished: leaves the list
            const MidiNote& n = *a.note;
            const size_t segFrom = std::max(a.from, base);
            const size_t segTo = std::min(a.to, blockEnd);
            for (size_t i = segFrom; i < segTo; ++i) {
                const double t = double(i - a.from) / kAudioRate;
                const double attack = std::min(1.0, t / 0.005);
                const double decay =
                    std::exp(-t * (n.channel == 9 ? 18.0 : 1.2));
                double v;
                if (fm) {
                    v = n.channel == 9
                            ? fmDrumSample(n, t, a.fmState)
                            : fmMelodicSample(n, a.freq, t, a.fmState);
                } else if (n.channel == 9) {
                    a.lcg = a.lcg * 1664525u + 1013904223u;
                    v = (double(int32_t(a.lcg)) / 2147483648.0) *
                        decay;
                } else {
                    const double ph = 2.0 * M_PI * a.freq * t;
                    v = (std::sin(ph) + 0.35 * std::sin(2 * ph) +
                         0.12 * std::sin(3 * ph)) * attack *
                        (0.35 + 0.65 * decay);
                }
                mix[i - base] += a.amp * v;
            }
            active[keep++] = a;
        }
        active.resize(keep);
        for (size_t i = base; i < blockEnd; ++i) {
            const double v = std::clamp(mix[i - base], -1.0, 1.0);
            out[i] = int16_t(std::lround(v * 32767.0));
        }
        available.store(blockEnd, std::memory_order_release);
    }
    return !cancel.load();
}

uint64_t pcmHash(const std::vector<int16_t>& pcm) {
    uint64_t h = 1469598103934665603ull;
    for (int16_t s : pcm) {
        h ^= uint16_t(s);
        h *= 1099511628211ull;
    }
    return h;
}

bool fluidsynthCompiledIn() {
#ifdef HAVE_FLUIDSYNTH
    return true;
#else
    return false;
#endif
}

std::optional<std::string> detectSoundfontPath() {
    // Standard FluidR3 GM paths per distribution (§29). The
    // soundfont is an optional system dependency, never part of the package:
    // Arch/CachyOS pacman -S soundfont-fluid, Debian/Ubuntu
    // apt install fluid-soundfont-gm.
    std::vector<std::string> candidates = {
        "/usr/share/soundfonts/FluidR3_GM.sf2",   // Arch/Fedora
        "/usr/share/sounds/sf2/FluidR3_GM.sf2",   // Debian/Ubuntu
        "/usr/share/soundfonts/FluidR3_GM/FluidR3_GM.sf2",
        "/usr/share/sounds/sf2/default-GM.sf2",   // alternatives
        "/usr/share/soundfonts/default-GM.sf2",
    };
    if (const char* home = std::getenv("HOME"); home && *home) {
        candidates.push_back(std::string(home) +
                             "/.local/share/soundfonts/FluidR3_GM.sf2");
        candidates.push_back(std::string(home) +
                             "/.soundfonts/FluidR3_GM.sf2");
    }
    std::error_code ec;
    for (const auto& c : candidates)
        if (std::filesystem::is_regular_file(c, ec)) return c;
    return std::nullopt;
}

struct AudioService::SoundfontState {
#ifdef HAVE_FLUIDSYNTH
    fluid_settings_t* settings{};
    fluid_synth_t* synth{};
    ~SoundfontState() {
        if (synth) delete_fluid_synth(synth);
        if (settings) delete_fluid_settings(settings);
    }
#endif
};

AudioService::AudioService(std::shared_ptr<ResourceService> resources)
    : resources_(std::move(resources)) {
    // Precedence: --soundfont (setSoundfontOverride) >
    // TRUELOVE_SOUNDFONT > auto-detection. Loading itself is
    // lazy (first music/render); here it only resolves the
    // candidate, without touching a device or reading the .sf2.
    if (const char* env = std::getenv("TRUELOVE_TIMBRE");
        env && *env)
        setTimbre(env); // invalid name: keeps Auto
    if (const char* env = std::getenv("TRUELOVE_SOUNDFONT");
        env && *env)
        setSoundfontOverride(env);
    else if (auto detected = detectSoundfontPath())
        soundfontPath_ = *detected;
}

AudioService::~AudioService() {
    // Quit during render (§30/§62): cancels and joins — bounded
    // by the chunk/block checks, with no thread touching state
    // destroyed.
    cancelMusicStream();
    cancelMusicLoopRender();
}

void AudioService::setSoundfontOverride(const std::string& path) {
    cancelMusicStream();     // worker may be using the synth
    cancelMusicLoopRender(); // same (§30)
    tl::lock_guard<tl::mutex> lock(sfMutex_);
    soundfontDisabled_ = (path == "none");
    soundfontPath_ = soundfontDisabled_ ? std::string() : path;
    soundfontTried_ = false;
    soundfontOk_ = false;
    soundfontFail_.clear();
    soundfont_.reset();
    sfCache_.clear();
    sfCacheOrder_.clear();
}

#ifdef HAVE_FLUIDSYNTH
namespace {
// No FluidSynth log on stderr: the port's AUDIO log is the
// deterministic source; lib warnings (missing preset etc.) do not enter.
void quietFluidLog(int, const char*, void*) {}
// Silences the synth before rendering a track (§62): voices in
// release from a cancelled render leaked into the start of the next
// track (all_sounds_off/system_reset are not enough — measured:
// first sample 13517 instead of 0). Renders throwaway until
// exact silence for 2 chunks (10 s of audio ceiling); on a clean
// synth it is just 2 chunks of silence and the hash does not change.
void flushFluidSynth(fluid_synth_t* synth) {
    fluid_synth_all_sounds_off(synth, -1);
    std::vector<float> left(1024), right(1024);
    int silent = 0;
    for (int i = 0; i < 220 && silent < 2; ++i) {
        fluid_synth_write_float(synth, 1024, left.data(), 0, 1,
                                right.data(), 0, 1);
        float peak = 0;
        for (int j = 0; j < 1024; ++j)
            peak = std::max({peak, std::fabs(left[j]),
                             std::fabs(right[j])});
        silent = peak == 0.0f ? silent + 1 : 0;
    }
    fluid_synth_all_sounds_off(synth, -1);
    fluid_synth_system_reset(synth);
}
} // namespace
#endif

bool AudioService::ensureSoundfont() const {
    // sfMutex_ during the one-time load: a concurrent caller (host
    // or worker) waits for the load, never sees half state. On the
    // hosts the load happens at startup (soundfontStatus), not on
    // track change.
    tl::lock_guard<tl::mutex> lock(sfMutex_);
    if (soundfontTried_) return soundfontOk_;
    soundfontTried_ = true;
    if (soundfontDisabled_) {
        soundfontFail_ = "disabled";
        return false;
    }
    if (soundfontPath_.empty()) {
        soundfontFail_ = "no-soundfont";
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(soundfontPath_, ec)) {
        soundfontFail_ = "file-missing:" + soundfontPath_;
        return false;
    }
#ifndef HAVE_FLUIDSYNTH
    soundfontFail_ = "no-libfluidsynth";
    return false;
#else
    // FluidSynth's driver registry probes ALSA/JACK and spews
    // warnings on stderr even without opening a device; silence only
    // during creation/load (the state goes to soundfontStatus).
    const int savedStderr = dup(STDERR_FILENO);
    const int devNull = open("/dev/null", O_WRONLY);
    if (savedStderr >= 0 && devNull >= 0)
        dup2(devNull, STDERR_FILENO);
    auto restoreStderr = [&]() {
        if (savedStderr >= 0) {
            dup2(savedStderr, STDERR_FILENO);
            close(savedStderr);
        }
        if (devNull >= 0) close(devNull);
    };
    fluid_set_log_function(FLUID_WARN, quietFluidLog, nullptr);
    fluid_set_log_function(FLUID_INFO, quietFluidLog, nullptr);
    fluid_set_log_function(FLUID_DBG, quietFluidLog, nullptr);
    auto state = std::make_unique<SoundfontState>();
    state->settings = new_fluid_settings();
    // Deterministic offline render: same rate as the mono pipeline,
    // fixed 4 cores (not nproc: the hash does not depend on the machine;
    // 1 core took ~12 s on the 411 s track), no reverb/chorus
    // (does not leak into the loop; dry GM timbre), fixed gain. No
    // audio driver is opened: only fluid_synth_write_float.
    fluid_settings_setnum(state->settings, "synth.sample-rate",
                          kAudioRate);
    fluid_settings_setnum(state->settings, "synth.gain", 1.6);
    fluid_settings_setint(state->settings, "synth.polyphony", 256);
    fluid_settings_setint(state->settings, "synth.midi-channels", 16);
    fluid_settings_setint(state->settings, "synth.cpu-cores", 4);
    fluid_settings_setint(state->settings, "synth.reverb.active", 0);
    fluid_settings_setint(state->settings, "synth.chorus.active", 0);
    fluid_settings_setint(state->settings,
                          "synth.dynamic-sample-loading", 0);
    fluid_settings_setstr(state->settings, "player.timing-source",
                          "sample");
    // No device driver: "file" is never opened (we only
    // render with write_float) and avoids the ALSA/JACK probing
    // FluidSynth does when registering drivers.
    fluid_settings_setstr(state->settings, "audio.driver", "file");
    state->synth = new_fluid_synth(state->settings);
    if (!state->synth ||
        fluid_synth_sfload(state->synth, soundfontPath_.c_str(), 1) ==
            FLUID_FAILED) {
        soundfontFail_ = "failed-to-load:" + soundfontPath_;
        restoreStderr();
        return false;
    }
    restoreStderr();
    // Linear interpolation: at 22050 Hz the cost of 4th-order
    // dominated the whole-track render (~12 s on M011) with no audible
    // gain in the mono pipeline; linear keeps the hash deterministic.
    fluid_synth_set_interp_method(state->synth, -1,
                                  FLUID_INTERP_LINEAR);
    soundfont_ = std::move(state);
    soundfontOk_ = true;
    return true;
#endif
}

bool AudioService::setTimbre(const std::string& name) {
    MidiTimbre t;
    if (name == "auto") t = MidiTimbre::Auto;
    else if (name == "soundfont") t = MidiTimbre::Soundfont;
    else if (name == "modelo") t = MidiTimbre::Modelo;
    else if (name == "fm-opl") t = MidiTimbre::FmOpl;
    else return false;
    cancelMusicStream();
    cancelMusicLoopRender();
    timbre_ = t;
    tl::lock_guard<tl::mutex> lock(modelCacheMutex_);
    modelCache_.clear();
    modelCacheOrder_.clear();
    return true;
}

std::string AudioService::backendName() const {
    if (timbre_ == MidiTimbre::FmOpl) return "fm-opl";
    if (timbre_ == MidiTimbre::Modelo) return "modelo";
    return ensureSoundfont() ? "soundfont" : "modelo";
}

std::string AudioService::soundfontStatus() const {
    if (timbre_ == MidiTimbre::FmOpl)
        return "fm-opl=opl3-2op-class-approximation";
    if (timbre_ == MidiTimbre::Modelo) return "modelo=explicit";
    if (ensureSoundfont()) {
        tl::lock_guard<tl::mutex> lock(sfMutex_);
        return "soundfont=" + soundfontPath_;
    }
    tl::lock_guard<tl::mutex> lock(sfMutex_);
    return "modelo=" + soundfontFail_;
}

std::shared_ptr<const MidiSong> AudioService::loadSong(
        const std::string& name, std::string& error) {
    auto it = songCache_.find(name);
    if (it != songCache_.end()) return it->second;
    auto res = resources_->loadMidi(name);
    if (!res.ok()) { error = res.error->message; return nullptr; }
    auto song = parseMidiSong((*res.value)->name, (*res.value)->bytes, error);
    if (!song) return nullptr;
    auto shared = std::make_shared<const MidiSong>(std::move(*song));
    songCache_[name] = shared;
    return shared;
}

std::shared_ptr<const WavPcm> AudioService::loadPcm(
        const std::string& name, std::string& error) {
    auto it = pcmCache_.find(name);
    if (it != pcmCache_.end()) return it->second;
    auto res = resources_->loadWav(name);
    if (!res.ok()) { error = res.error->message; return nullptr; }
    auto wav = parseWavPcm((*res.value)->name, (*res.value)->bytes, error);
    if (!wav) return nullptr;
    auto shared = std::make_shared<const WavPcm>(std::move(*wav));
    pcmCache_[name] = shared;
    return shared;
}

void AudioService::startEffect(const std::string& name,
                               std::shared_ptr<const WavPcm> pcm,
                               int loopByte) {
    // Single waveOut in the original: a new effect replaces the previous one
    // on the same device (0x66 waits for the busy one; 0x64 stops first).
    activeEffects_.clear();
    activeEffects_.push_back({name, std::move(pcm), nowSec_, loopByte});
}

std::vector<std::string> AudioService::observeStep(const VmStep& step) {
    if (!step.audio) return {};
    const AudioRequest& req = *step.audio;
    ++stats_.requests;
    std::vector<std::string> log;
    auto line = [&](const std::string& s) { log.push_back("AUDIO " + s); };
    if (!req.enabled) {
        ++stats_.gatedOff;
        line("kind=gated_off opcode=0x" +
             std::string(step.opcode == 0x61 ? "61" :
                         step.opcode == 0x62 ? "62" :
                         step.opcode == 0x64 ? "64" :
                         step.opcode == 0x65 ? "65" :
                         step.opcode == 0x66 ? "66" : "67") +
             (req.name.empty() ? "" : " name=" + req.name));
        return log;
    }
    switch (req.kind) {
    case AudioKind::MidiSetVolume:
        volume_ = req.volume;
        line("kind=midi_volume volume=" + std::to_string(volume_));
        break;
    case AudioKind::MidiLoad: {
        std::string error;
        auto song = loadSong(req.name, error);
        if (!song) {
            ++stats_.failures;
            line("kind=midi_load_failed name=" + req.name +
                 " error=" + error);
            break;
        }
        ++stats_.midiLoads;
        cancelMusicStream();     // previous stream is stale (§62)
        cancelMusicLoopRender(); // previous render is stale (§30)
        song_ = song;
        musicName_ = song->name;
        musicPlaying_ = false;
        line("kind=midi_load name=" + song->name +
             " play=" + (req.playNow ? "1" : "0") +
             " tracks=" + std::to_string(song->tracks) +
             " notes=" + std::to_string(song->notes.size()) +
             " duration_ms=" + ms(song->durationSec));
        if (req.playNow) {
            musicPlaying_ = true;
            musicStartSec_ = nowSec_;
            ++stats_.midiPlays;
            line("kind=midi_play name=" + musicName_ +
                 " volume=" + std::to_string(volume_) +
                 " loop=modelo backend=" + backendName());
        }
        break;
    }
    case AudioKind::MidiPlay:
        if (!song_) {
            ++stats_.failures;
            line("kind=midi_play_failed error=no music loaded");
            break;
        }
        musicPlaying_ = true;
        musicStartSec_ = nowSec_;
        ++stats_.midiPlays;
        line("kind=midi_play name=" + musicName_ +
             " volume=" + std::to_string(volume_) +
             " loop=modelo backend=" + backendName());
        break;
    case AudioKind::MidiStop:
        ++stats_.midiStops;
        line("kind=midi_stop name=" +
             (musicName_.empty() ? std::string("-") : musicName_) +
             " was_playing=" + (musicPlaying_ ? "1" : "0"));
        musicPlaying_ = false;
        cancelMusicStream();
        cancelMusicLoopRender();
        break;
    case AudioKind::WavLoad: {
        std::string error;
        auto pcm = loadPcm(req.name, error);
        if (!pcm) {
            ++stats_.failures;
            line("kind=wav_load_failed name=" + req.name +
                 " slot=" + std::to_string(req.slot) + " error=" + error);
            break;
        }
        ++stats_.wavLoads;
        wavSlots_[req.slot] = pcm;
        wavSlotNames_[req.slot] = pcm->name;
        line("kind=wav_load name=" + pcm->name +
             " slot=" + std::to_string(req.slot) +
             " play=" + (req.playNow ? "1" : "0") +
             " loop=" + std::to_string(req.loopByte) +
             " rate=" + std::to_string(pcm->sampleRate) +
             " duration_ms=" + ms(pcm->durationSec()));
        if (req.playNow) {
            startEffect(pcm->name, pcm, req.loopByte);
            ++stats_.wavPlays;
            line("kind=wav_play name=" + pcm->name +
                 " slot=" + std::to_string(req.slot) +
                 " loop=" + std::to_string(req.loopByte));
        }
        break;
    }
    case AudioKind::WavPlay: {
        auto it = wavSlots_.find(req.slot);
        if (it == wavSlots_.end()) {
            ++stats_.failures;
            line("kind=wav_play_failed slot=" + std::to_string(req.slot) +
                 " error=empty slot");
            break;
        }
        startEffect(wavSlotNames_[req.slot], it->second, req.loopByte);
        ++stats_.wavPlays;
        line("kind=wav_play name=" + wavSlotNames_[req.slot] +
             " slot=" + std::to_string(req.slot) +
             " loop=" + std::to_string(req.loopByte));
        break;
    }
    case AudioKind::SeSetup: {
        std::string error;
        auto pcm = loadPcm(req.name, error);
        if (!pcm) {
            ++stats_.failures;
            pendingSe_.clear(); pendingSePcm_.reset();
            line("kind=se_setup_failed name=" + req.name +
                 " error=" + error);
            break;
        }
        ++stats_.seSetups;
        pendingSe_ = pcm->name;
        pendingSePcm_ = pcm;
        line("kind=se_setup name=" + pcm->name +
             " rate=" + std::to_string(pcm->sampleRate) +
             " duration_ms=" + ms(pcm->durationSec()));
        break;
    }
    case AudioKind::SeStart:
        if (!pendingSePcm_) {
            ++stats_.failures;
            line("kind=se_start_failed error=no pending SE");
            break;
        }
        startEffect(pendingSe_, pendingSePcm_, req.loopByte);
        ++stats_.seStarts;
        line("kind=se_start name=" + pendingSe_ +
             " loop=" + std::to_string(req.loopByte));
        break;
    }
    return log;
}

std::vector<std::string> AudioService::advance(double seconds) {
    std::vector<std::string> log;
    if (seconds <= 0) return log;
    nowSec_ += seconds;
    if (musicPlaying_ && song_ && song_->durationSec > 0) {
        while (nowSec_ - musicStartSec_ >= song_->durationSec) {
            musicStartSec_ += song_->durationSec;
            ++stats_.musicLoops;
            log.push_back("AUDIO kind=music_loop name=" + musicName_ +
                          " loops=" + std::to_string(stats_.musicLoops));
        }
    }
    std::vector<ActiveEffect> keep;
    for (auto& fx : activeEffects_) {
        const double dur = fx.pcm->durationSec();
        if (fx.loopByte != 0 && dur > 0) {
            // DAT+0xc8 model: repeats until replaced/stopped.
            while (nowSec_ - fx.startSec >= dur) fx.startSec += dur;
            keep.push_back(fx);
        } else if (nowSec_ - fx.startSec >= dur) {
            ++stats_.effectEnds;
            log.push_back("AUDIO kind=effect_end name=" + fx.name);
        } else keep.push_back(fx);
    }
    activeEffects_ = std::move(keep);
    return log;
}

std::optional<std::vector<int16_t>> AudioService::soundfontLoopPcmFor(
        const std::shared_ptr<const MidiSong>& song,
        const std::atomic<bool>* cancel, bool& cancelled) const {
    cancelled = false;
    if (!song || song->durationSec <= 0 || !ensureSoundfont())
        return std::nullopt;
    // One FluidSynth render at a time on the shared synth; the
    // lock is only this render's — backendName/status and the model
    // backend do not wait for it.
    tl::lock_guard<tl::mutex> renderLock(sfRenderMutex_);
    {
        tl::lock_guard<tl::mutex> lock(sfMutex_);
        if (auto it = sfCache_.find(song->name);
            it != sfCache_.end() && !it->second.empty())
            return it->second; // copy: cache may evict later
    }
    // Whole track at once (cache of up to 4): the original SMF
    // goes into fluid_player, which applies tempo/programs/controllers
    // as written; the stereo output becomes mono like the rest of the
    // pipeline. Reference volume 500 = half the synth output
    // (gain 1.6, measured on M011: RMS/peaks comparable to the
    // model without clipping); renderMusicRangeFor scales by volume/500,
    // volume 1000 presents the whole output, with clamp.
    const double seconds = std::min(song->durationSec, 900.0);
    const size_t frames = size_t(seconds * kAudioRate);
    std::vector<int16_t> out(frames, 0);
#ifdef HAVE_FLUIDSYNTH
    fluid_synth_t* synth = nullptr;
    std::string sfPath;
    {
        tl::lock_guard<tl::mutex> lock(sfMutex_);
        synth = soundfont_ ? soundfont_->synth : nullptr;
        sfPath = soundfontPath_;
    }
    if (!synth) return std::nullopt;
    flushFluidSynth(synth); // no leak from the previous track (§62)
    fluid_player_t* player = new_fluid_player(synth);
    const bool ok = player &&
        fluid_player_add_mem(player, song->bytes.data(),
                             song->bytes.size()) != FLUID_FAILED &&
        fluid_player_play(player) != FLUID_FAILED;
    if (!ok) {
        if (player) delete_fluid_player(player);
        tl::lock_guard<tl::mutex> lock(sfMutex_);
        soundfontOk_ = false;
        soundfontFail_ = "failed-to-render:" + sfPath;
        return std::nullopt; // renderMusicRangeFor falls back to the model
    }
    std::vector<float> left(1024), right(1024);
    size_t done = 0;
    while (done < frames) {
        if (cancel && cancel->load()) { cancelled = true; break; }
        const int chunk = int(std::min<size_t>(1024, frames - done));
        fluid_synth_write_float(synth, chunk, left.data(), 0, 1,
                                right.data(), 0, 1);
        for (int i = 0; i < chunk; ++i) {
            const double v = (double(left[i]) + right[i]) * 0.25;
            out[done + i] = int16_t(std::lround(
                std::clamp(v, -1.0, 1.0) * 32767.0));
        }
        done += size_t(chunk);
    }
    fluid_player_stop(player);
    delete_fluid_player(player);
    fluid_synth_all_sounds_off(synth, -1);
    fluid_synth_system_reset(synth);
    if (cancelled) return std::nullopt; // partial never enters the cache
#endif
    {
        tl::lock_guard<tl::mutex> lock(sfMutex_);
        sfCacheOrder_.push_back(song->name);
        if (sfCacheOrder_.size() > 4) {
            sfCache_.erase(sfCacheOrder_.front());
            sfCacheOrder_.erase(sfCacheOrder_.begin());
        }
        sfCache_.emplace(song->name, out);
    }
    return out;
}

std::vector<int16_t> AudioService::renderMusicRangeFor(
        const std::shared_ptr<const MidiSong>& song, int volume,
        double startSec, double seconds,
        const std::atomic<bool>* cancel) const {
    const size_t frames = size_t(std::max(0.0, seconds) * kAudioRate);
    std::vector<int16_t> out(frames, 0);
    if (!song || song->durationSec <= 0 || frames == 0) return out;
    const double dur = song->durationSec;
    double pos = std::fmod(std::max(0.0, startSec), dur);
    const bool noteRender = timbre_ == MidiTimbre::FmOpl ||
                            timbre_ == MidiTimbre::Modelo;
    if (!noteRender && ensureSoundfont()) {
        bool cancelled = false;
        const auto loop = soundfontLoopPcmFor(song, cancel, cancelled);
        if (cancelled) return {};
        if (loop && !loop->empty()) {
            const double scale =
                std::clamp(volume, 0, 1000) / 500.0;
            const size_t start =
                size_t(pos * kAudioRate) % loop->size();
            for (size_t i = 0; i < frames; ++i) {
                const double v = (*loop)[(start + i) % loop->size()] *
                                 scale / 32767.0;
                out[i] = int16_t(std::lround(
                    std::clamp(v, -1.0, 1.0) * 32767.0));
            }
            return out;
        }
    }
    // Exact model fallback: same render as before §29, in
    // stretches with music loop.
    std::vector<double> mix(frames, 0.0);
    double done = 0;
    while (done < seconds) {
        const double chunk = std::min(seconds - done, dur - pos);
        auto pcm = renderMidiPcm(*song, pos, chunk, volume, cancel,
                                 timbre_ == MidiTimbre::FmOpl
                                     ? MidiTimbre::FmOpl
                                     : MidiTimbre::Modelo);
        if (pcm.empty() && cancel && cancel->load()) return {};
        const size_t off = size_t(done * kAudioRate);
        for (size_t i = 0; i < pcm.size() && off + i < frames; ++i)
            mix[off + i] += pcm[i] / 32767.0;
        done += chunk;
        pos = 0;
        if (chunk <= 0) break;
    }
    for (size_t i = 0; i < frames; ++i)
        out[i] = int16_t(std::lround(
            std::clamp(mix[i], -1.0, 1.0) * 32767.0));
    return out;
}

std::vector<int16_t> AudioService::renderMusicRange(
        double startSec, double seconds) const {
    return renderMusicRangeFor(song_, volume_, startSec, seconds,
                               nullptr);
}

void AudioService::startMusicLoopRenderAsync() {
    cancelMusicStream();     // one BGM path at a time (§62)
    cancelMusicLoopRender(); // fast switch: previous is stale
    if (!song_ || song_->durationSec <= 0) return;
    auto job = std::make_shared<AsyncRender>();
    job->generation = ++asyncGeneration_;
    job->name = song_->name;
    async_ = job;
    // Snapshot: song/volume of this request; the worker does not read song_/
    // volume_/musicName_ (the host may switch tracks midway).
    const auto song = song_;
    const int volume = volume_;
    asyncThread_ = tl::thread([this, job, song, volume]() {
        const double seconds = std::min(song->durationSec, 900.0);
        auto pcm = renderMusicRangeFor(song, volume, 0.0, seconds,
                                       &job->cancel);
        if (!job->cancel.load()) job->pcm = std::move(pcm);
        job->done.store(true);
    });
}

bool AudioService::musicLoopRenderPending() const {
    return async_ && !async_->done.load();
}

std::optional<std::vector<int16_t>>
AudioService::takeMusicLoopPcmIfReady() {
    if (!async_ || !async_->done.load()) return std::nullopt;
    if (asyncThread_.joinable()) asyncThread_.join();
    auto job = std::move(async_);
    async_.reset();
    // Stale (switch/stop/cancellation) is never presented.
    if (job->generation != asyncGeneration_ || job->cancel.load() ||
        !musicPlaying_ || job->name != musicName_ || job->pcm.empty())
        return std::nullopt;
    return std::move(job->pcm);
}

void AudioService::cancelMusicLoopRender() {
    ++asyncGeneration_; // invalidates any in-flight result
    if (async_) async_->cancel.store(true);
    if (asyncThread_.joinable()) asyncThread_.join();
    async_.reset();
}


//---- Streaming BGM (§62) ----

void AudioService::startMusicStream() {
    cancelMusicLoopRender(); // one BGM path at a time
    cancelMusicStream();     // fast switch: previous is stale
    if (!song_ || song_->durationSec <= 0) return;
    auto state = std::make_shared<MusicStreamState>();
    state->generation = ++streamGeneration_;
    state->name = song_->name;
    state->volume = volume_;
    const double seconds = std::min(song_->durationSec, 900.0);
    state->totalFrames = size_t(seconds * kAudioRate);
    // No zero-init: the consumer only reads samples < available, which the
    // worker publishes after writing each chunk.
    state->pcm.reset(new int16_t[std::max<size_t>(state->totalFrames, 1)]);
    std::atomic_store(&stream_, state);
    const auto song = song_; // snapshot: host may switch tracks
    streamThread_ = tl::thread(
        [this, state, song]() { musicStreamWorker(state, song); });
}

void AudioService::cancelMusicStream() {
    ++streamGeneration_; // invalidates any in-flight result
    auto state = std::atomic_load(&stream_);
    if (state) state->cancel.store(true);
    if (streamThread_.joinable()) streamThread_.join();
    if (state) state->cancelled.store(true);
    std::atomic_store(&stream_,
                      std::shared_ptr<MusicStreamState>());
}

bool AudioService::musicStreamActive() const {
    auto state = std::atomic_load(&stream_);
    return state && !state->cancelled.load();
}
size_t AudioService::musicStreamAvailableFrames() const {
    auto state = std::atomic_load(&stream_);
    return state ? state->available.load(std::memory_order_acquire) : 0;
}
size_t AudioService::musicStreamTotalFrames() const {
    auto state = std::atomic_load(&stream_);
    return state ? state->totalFrames : 0;
}
bool AudioService::musicStreamComplete() const {
    auto state = std::atomic_load(&stream_);
    return state && state->complete.load();
}
uint64_t AudioService::musicStreamUnderrunFrames() const {
    auto state = std::atomic_load(&stream_);
    return state ? state->underrunFrames.load() : 0;
}
uint64_t AudioService::musicStreamLoops() const {
    auto state = std::atomic_load(&stream_);
    return state ? state->loops.load() : 0;
}

size_t AudioService::readMusicStream(int16_t* dst, size_t frames,
                                     double gain) {
    auto state = std::atomic_load(&stream_);
    if (!state || state->cancelled.load() || state->totalFrames == 0) {
        std::fill(dst, dst + frames, int16_t(0));
        return 0;
    }
    size_t written = 0;
    size_t pos = state->pos.load(std::memory_order_relaxed);
    while (written < frames) {
        if (pos >= state->totalFrames) {
            if (!state->complete.load(std::memory_order_acquire))
                break; // producer has not closed the track yet
            pos = 0;   // loop wrap in the same output buffer:
            state->loops.fetch_add(1); // no chunk, no seam
        }
        const size_t avail =
            state->available.load(std::memory_order_acquire);
        if (pos >= avail) break; // underrun: silence, pos stopped
        const size_t n = std::min({frames - written, avail - pos,
                                   state->totalFrames - pos});
        const int16_t* src = state->pcm.get() + pos;
        if (gain == 1.0) {
            std::memcpy(dst + written, src, n * sizeof(int16_t));
        } else {
            for (size_t i = 0; i < n; ++i)
                dst[written + i] = int16_t(std::lround(
                    std::clamp(src[i] * gain, -32767.0, 32767.0)));
        }
        pos += n;
        written += n;
    }
    if (written < frames) {
        std::fill(dst + written, dst + frames, int16_t(0));
        if (!state->complete.load())
            state->underrunFrames.fetch_add(frames - written);
    }
    state->pos.store(pos, std::memory_order_relaxed);
    return written;
}

void AudioService::musicStreamWorker(
        std::shared_ptr<MusicStreamState> state,
        std::shared_ptr<const MidiSong> song) {
    const size_t total = state->totalFrames;
    const double seconds = std::min(song->durationSec, 900.0);
    auto publishCached = [&](const std::vector<int16_t>& cached,
                             double scale) {
        // Session cache: publishes in chunks (the first already releases
        // the sound) with the same scale as the full render.
        const size_t n = std::min(total, cached.size());
        for (size_t base = 0; base < n; base += kStreamBlockFrames) {
            if (state->cancel.load()) return false;
            const size_t end = std::min(n, base + kStreamBlockFrames);
            for (size_t i = base; i < end; ++i) {
                if (scale == 1.0) {
                    state->pcm[i] = cached[i];
                } else {
                    const double v = cached[i] * scale / 32767.0;
                    state->pcm[i] = int16_t(std::lround(
                        std::clamp(v, -1.0, 1.0) * 32767.0));
                }
            }
            state->available.store(end, std::memory_order_release);
        }
        return !state->cancel.load();
    };
    bool done = false; // stream closed (complete or cancelled)
    const bool noteRender = timbre_ == MidiTimbre::FmOpl ||
                            timbre_ == MidiTimbre::Modelo;
    if (!noteRender && ensureSoundfont()) {
        // Serializes on the synth like the full render (§30); a fast
        // switch cancels and joins the previous worker before
        // creating this one, so there is no wait for another stream here.
        tl::lock_guard<tl::mutex> renderLock(sfRenderMutex_);
        std::optional<std::vector<int16_t>> cached;
        {
            tl::lock_guard<tl::mutex> lock(sfMutex_);
            if (auto it = sfCache_.find(song->name);
                it != sfCache_.end() && !it->second.empty())
                cached = it->second;
        }
        const double scale =
            std::clamp(state->volume, 0, 1000) / 500.0;
        if (cached) {
            done = publishCached(*cached, scale) ||
                   state->cancel.load();
            if (done && !state->cancel.load())
                state->complete.store(true,
                                      std::memory_order_release);
        }
#ifdef HAVE_FLUIDSYNTH
        if (!done) {
            fluid_synth_t* synth = nullptr;
            std::string sfPath;
            {
                tl::lock_guard<tl::mutex> lock(sfMutex_);
                synth = soundfont_ ? soundfont_->synth : nullptr;
                sfPath = soundfontPath_;
            }
            if (synth) flushFluidSynth(synth);
            fluid_player_t* player =
                synth ? new_fluid_player(synth) : nullptr;
            const bool ok = synth && player &&
                fluid_player_add_mem(player, song->bytes.data(),
                                     song->bytes.size()) !=
                    FLUID_FAILED &&
                fluid_player_play(player) != FLUID_FAILED;
            if (!ok) {
                // Failure before the first sample: falls back to the
                // streaming model, like the full render.
                if (player) delete_fluid_player(player);
                if (synth) {
                fluid_synth_all_sounds_off(synth, -1);
                fluid_synth_system_reset(synth);
            }
                tl::lock_guard<tl::mutex> lock(sfMutex_);
                soundfontOk_ = false;
                soundfontFail_ = "failed-to-render:" + sfPath;
            } else {
                // Reference (volume 500) accumulated for the cache,
                // identical to soundfontLoopPcmFor's; the stream
                // gets the same renderMusicRangeFor scale.
                std::unique_ptr<int16_t[]> ref(
                    new int16_t[std::max<size_t>(total, 1)]);
                std::vector<float> left(1024), right(1024);
                size_t rendered = 0;
                while (rendered < total) {
                    if (state->cancel.load()) break;
                    const int chunk = int(
                        std::min<size_t>(1024, total - rendered));
                    fluid_synth_write_float(synth, chunk, left.data(),
                                            0, 1, right.data(), 0, 1);
                    for (int i = 0; i < chunk; ++i) {
                        const double v =
                            (double(left[i]) + right[i]) * 0.25;
                        const int16_t sample = int16_t(std::lround(
                            std::clamp(v, -1.0, 1.0) * 32767.0));
                        ref[rendered + i] = sample;
                        const double scaled =
                            sample * scale / 32767.0;
                        state->pcm[rendered + i] =
                            int16_t(std::lround(
                                std::clamp(scaled, -1.0, 1.0) *
                                32767.0));
                    }
                    rendered += size_t(chunk);
                    // Publishes each 1024 chunk (46 ms of audio):
                    // the first sound comes out after ~1 rendered chunk.
                    state->available.store(
                        rendered, std::memory_order_release);
                }
                fluid_player_stop(player);
                delete_fluid_player(player);
                fluid_synth_all_sounds_off(synth, -1);
                fluid_synth_system_reset(synth);
                done = true;
                if (!state->cancel.load() && rendered == total) {
                    state->complete.store(
                        true, std::memory_order_release);
                    tl::lock_guard<tl::mutex> lock(sfMutex_);
                    if (!sfCache_.count(song->name)) {
                        sfCacheOrder_.push_back(song->name);
                        if (sfCacheOrder_.size() > 4) {
                            sfCache_.erase(sfCacheOrder_.front());
                            sfCacheOrder_.erase(
                                sfCacheOrder_.begin());
                        }
                        sfCache_.emplace(
                            song->name,
                            std::vector<int16_t>(ref.get(),
                                                 ref.get() + total));
                    }
                }
            }
        }
#endif
    }
    if (!done && !state->cancel.load()) {
        // Model backend (or fallback): cache by (track, volume) and
        // incremental per-block render, byte-identical to the full one.
        const std::string key = song->name + "@" +
                                std::to_string(state->volume) + "@" +
                                backendName();
        std::optional<std::vector<int16_t>> cached;
        {
            tl::lock_guard<tl::mutex> lock(modelCacheMutex_);
            if (auto it = modelCache_.find(key);
                it != modelCache_.end() && !it->second.empty())
                cached = it->second;
        }
        bool ok;
        if (cached) {
            ok = publishCached(*cached, 1.0);
        } else {
            ok = renderModelStream(*song, seconds, state->volume,
                                   total, state->cancel,
                                   state->pcm.get(),
                                   state->available,
                                   timbre_ == MidiTimbre::FmOpl
                                       ? MidiTimbre::FmOpl
                                       : MidiTimbre::Modelo);
        }
        if (ok && !state->cancel.load()) {
            state->complete.store(true, std::memory_order_release);
            if (!cached) {
                tl::lock_guard<tl::mutex> lock(modelCacheMutex_);
                if (!modelCache_.count(key)) {
                    modelCacheOrder_.push_back(key);
                    if (modelCacheOrder_.size() > 4) {
                        modelCache_.erase(modelCacheOrder_.front());
                        modelCacheOrder_.erase(
                            modelCacheOrder_.begin());
                    }
                    modelCache_.emplace(
                        key, std::vector<int16_t>(
                                 state->pcm.get(),
                                 state->pcm.get() + total));
                }
            }
        }
    }
    if (state->cancel.load())
        state->cancelled.store(true, std::memory_order_release);
}

std::vector<int16_t> AudioService::renderMix(double seconds) const {
    const size_t frames = size_t(std::max(0.0, seconds) * kAudioRate);
    std::vector<double> mix(frames, 0.0);
    if (musicPlaying_ && song_) {
        double pos = nowSec_ - musicStartSec_;
        if (song_->durationSec > 0)
            pos = std::fmod(pos, song_->durationSec);
        // Music on the current backend (soundfont or model), with loop;
        // WAV effects come in on top, as before.
        const auto pcm = renderMusicRange(pos, seconds);
        for (size_t i = 0; i < pcm.size() && i < frames; ++i)
            mix[i] += pcm[i] / 32767.0;
    }
    for (const auto& fx : activeEffects_) {
        const auto& src = fx.pcm->mono;
        if (src.empty() || fx.pcm->sampleRate <= 0) continue;
        const double ratio = double(fx.pcm->sampleRate) / kAudioRate;
        const double elapsed = nowSec_ - fx.startSec;
        for (size_t i = 0; i < frames; ++i) {
            double t = elapsed + double(i) / kAudioRate;
            if (fx.loopByte != 0 && fx.pcm->durationSec() > 0)
                t = std::fmod(t, fx.pcm->durationSec());
            const size_t idx = size_t(t * fx.pcm->sampleRate);
            if (idx >= src.size()) {
                if (fx.loopByte == 0) break;
                continue;
            }
            (void)ratio;
            mix[i] += src[idx] / 32767.0 * 0.9;
        }
    }
    std::vector<int16_t> out(frames);
    for (size_t i = 0; i < frames; ++i)
        out[i] = int16_t(std::lround(
            std::clamp(mix[i], -1.0, 1.0) * 32767.0));
    return out;
}

bool writePcmWav(const std::string& path,
                 const std::vector<int16_t>& pcm) {
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    const uint32_t dataBytes = uint32_t(pcm.size() * 2);
    auto put32 = [&](uint32_t v) {
        const char b[4] = {char(v), char(v >> 8), char(v >> 16),
                           char(v >> 24)};
        f.write(b, 4);
    };
    auto put16 = [&](uint16_t v) {
        const char b[2] = {char(v), char(v >> 8)};
        f.write(b, 2);
    };
    f.write("RIFF", 4); put32(36 + dataBytes); f.write("WAVEfmt ", 8);
    put32(16); put16(1); put16(1); put32(kAudioRate);
    put32(kAudioRate * 2); put16(2); put16(16);
    f.write("data", 4); put32(dataBytes);
    f.write(reinterpret_cast<const char*>(pcm.data()), dataBytes);
    return bool(f);
}

bool AudioService::writeMixWav(const std::string& path,
                               double seconds) const {
    return writePcmWav(path, renderMix(seconds));
}

std::vector<int16_t> AudioService::renderMusicLoopPcm() const {
    if (!song_ || song_->durationSec <= 0) return {};
    // Safety ceiling: corpus tracks are 5-7 min. The backend
    // (soundfont/model) is the current one; the loop is the caller's (SDL2_mixer
    // channel 0 with -1, as before).
    const double seconds = std::min(song_->durationSec, 900.0);
    return renderMusicRange(0.0, seconds);
}

std::optional<std::vector<int16_t>> AudioService::renderTrackPcm(
        const std::string& name, double seconds, std::string& error) {
    auto song = loadSong(name, error);
    if (!song) return std::nullopt;
    cancelMusicStream();
    cancelMusicLoopRender();
    song_ = song;
    musicName_ = song->name;
    musicPlaying_ = true;
    musicStartSec_ = nowSec_;
    return renderMusicRange(0.0, seconds);
}

std::vector<int16_t> AudioService::activeEffectPcm(bool& loop) const {
    loop = false;
    if (activeEffects_.empty()) return {};
    const auto& fx = activeEffects_.back();
    loop = fx.loopByte != 0;
    const auto& src = fx.pcm->mono;
    if (src.empty() || fx.pcm->sampleRate <= 0) return {};
    const size_t frames = size_t(fx.pcm->durationSec() * kAudioRate);
    std::vector<int16_t> out(frames);
    const double ratio = double(fx.pcm->sampleRate) / kAudioRate;
    for (size_t i = 0; i < frames; ++i) {
        const size_t idx = std::min(src.size() - 1, size_t(i * ratio));
        out[i] = src[idx];
    }
    return out;
}

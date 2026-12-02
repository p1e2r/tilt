// Tilt — tiny procedural synth: generative ambient soundtrack + SFX, all synthesized at runtime.
// MIT License.
#pragma once
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <vector>

namespace tilt {

constexpr double kPi = 3.14159265358979323846;

enum class Sfx { Step, Shift, Flip, Land, Gem, Pad, Crack, Die, Win, Bonk, UiMove, UiOk, Undo };

class Synth {
public:
    static constexpr int RATE = 48000;

    bool open() {
        SDL_AudioSpec spec{SDL_AUDIO_F32, 2, RATE};
        stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &Synth::callback, this);
        if (!stream_) return false;
        delayL_.assign(RATE * 2, 0.f);
        delayR_.assign(RATE * 2, 0.f);
        SDL_ResumeAudioStreamDevice(stream_);
        return true;
    }
    void close() { if (stream_) SDL_DestroyAudioStream(stream_); stream_ = nullptr; }

    void play(Sfx s, float pitch = 1.f, float pan = 0.f) {
        std::lock_guard<std::mutex> lk(m_);
        auto add = [&](int type, double dur, double f0, double f1, double amp, double delay = 0) {
            Voice v; v.type = type; v.dur = dur; v.f0 = f0 * pitch; v.f1 = f1 * pitch; v.amp = amp; v.pan = pan; v.t = -delay; v.seed = rng_ += 0x9E3779B9u;
            voices_.push_back(v);
        };
        switch (s) {
            case Sfx::Step:  add(0, 0.045, 2400, 900, 0.10); add(1, 0.06, 180, 120, 0.10); break;
            case Sfx::Shift: add(2, 0.32, 300, 2600, 0.20); add(1, 0.25, 110, 70, 0.14); break;
            case Sfx::Flip:  add(2, 0.40, 2600, 250, 0.22); add(1, 0.30, 90, 55, 0.16); break;
            case Sfx::Land:  add(1, 0.22, 150, 42, 0.42); add(0, 0.05, 1800, 500, 0.12); break;
            case Sfx::Gem:   add(3, 0.9, 1318.5, 1318.5, 0.16); add(3, 0.9, 1975.5, 1975.5, 0.10, 0.07); add(3, 1.0, 2637, 2637, 0.07, 0.14); break;
            case Sfx::Pad:   add(4, 0.30, 220, 880, 0.14); add(3, 0.4, 880, 880, 0.06); break;
            case Sfx::Crack: add(0, 0.18, 900, 200, 0.30); add(1, 0.15, 90, 50, 0.25); break;
            case Sfx::Die:   add(4, 0.55, 440, 55, 0.20); add(0, 0.35, 3000, 300, 0.25); add(1, 0.4, 80, 30, 0.35); break;
            case Sfx::Win: {
                const double n[] = {523.25, 659.25, 783.99, 1046.5, 1318.5};
                for (int i = 0; i < 5; i++) add(3, 1.3, n[i], n[i], 0.13, i * 0.085);
                add(2, 0.8, 200, 4000, 0.08);
                break;
            }
            case Sfx::Bonk:   add(1, 0.08, 220, 160, 0.16); break;
            case Sfx::UiMove: add(3, 0.12, 1760, 1760, 0.06); break;
            case Sfx::UiOk:   add(3, 0.5, 880, 880, 0.10); add(3, 0.5, 1318.5, 1318.5, 0.08, 0.06); break;
            case Sfx::Undo:   add(4, 0.16, 660, 330, 0.08); break;
        }
    }
    void setMusic(float v) { std::lock_guard<std::mutex> lk(m_); musicTarget_ = v; }
    void setMuted(bool m) { muted_ = m; }
    bool muted() const { return muted_; }
    void setIntensity(float i) { std::lock_guard<std::mutex> lk(m_); intensityTarget_ = i; }

private:
    struct Voice {
        int type = 0;
        double t = 0, dur = 0, f0 = 0, f1 = 0, amp = 0, pan = 0, phase = 0, phase2 = 0;
        double lp = 0, bp = 0;
        uint32_t seed = 1;
    };
    SDL_AudioStream* stream_ = nullptr;
    std::mutex m_;
    std::vector<Voice> voices_;
    uint32_t rng_ = 12345;
    bool muted_ = false;
    float music_ = 0.f, musicTarget_ = 1.f, intensity_ = 0.f, intensityTarget_ = 0.f;
    double songT_ = 0;
    double padPh_[12] = {0};
    double bassPh_ = 0, arpPh_ = 0, arpEnv_ = 0, arpFreq_ = 440;
    int lastArpStep_ = -1;
    uint32_t arpSeed_ = 777;
    std::vector<float> delayL_, delayR_;
    size_t dpos_ = 0;
    double padLp_[2] = {0, 0};

    static float noise(uint32_t& s) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (s / 4294967295.f) * 2.f - 1.f; }
    static double mtof(double m) { return 440.0 * std::pow(2.0, (m - 69) / 12.0); }

    double voiceSample(Voice& v) {
        const double dt = 1.0 / RATE;
        double u = v.t / v.dur;
        double f = v.f0 * std::pow(v.f1 / v.f0, u);
        double out = 0;
        switch (v.type) {
            case 0: {  // filtered noise tick
                float n = noise(v.seed);
                double c = std::min(0.99, 2 * kPi * f / RATE);
                v.lp += c * (n - v.lp);
                out = (n - v.lp) * std::exp(-u * 5);
                break;
            }
            case 1: {  // pitched thump
                v.phase += 2 * kPi * f * dt;
                out = std::sin(v.phase) * std::exp(-u * 4.5);
                break;
            }
            case 2: {  // whoosh: noise through swept state-variable bandpass
                float n = noise(v.seed);
                double fc = 2 * std::sin(kPi * std::min(f, 9000.0) / RATE);
                double hp = n - v.lp - 0.6 * v.bp;
                v.bp += fc * hp;
                v.lp += fc * v.bp;
                out = v.bp * std::sin(kPi * u) * 1.6;
                break;
            }
            case 3: {  // bell
                v.phase += 2 * kPi * f * dt;
                v.phase2 += 2 * kPi * f * 2.756 * dt;
                double env = std::exp(-u * 6) * std::min(1.0, v.t * 400);
                out = (std::sin(v.phase) + 0.3 * std::sin(v.phase2) * std::exp(-u * 10)) * env;
                break;
            }
            case 4: {  // soft square sweep
                v.phase += 2 * kPi * f * dt;
                double sq = std::tanh(std::sin(v.phase) * 3);
                out = sq * std::exp(-u * 3) * std::min(1.0, v.t * 200);
                break;
            }
        }
        return out * v.amp;
    }

    // Generative soundtrack: slow minor-key pad, sub bass, bell arpeggio through a ping-pong delay.
    void musicSample(float& L, float& R) {
        const double dt = 1.0 / RATE;
        songT_ += dt;
        const double bar = 3.0;  // seconds per chord
        static const int chords[4][4] = {{57, 60, 64, 67}, {53, 57, 60, 64}, {48, 55, 60, 64}, {55, 59, 62, 67}};  // Am7 Fmaj7 C(add9-ish) G
        int ci = (int)(songT_ / bar) % 4;
        int cn = (ci + 1) % 4;
        double within = std::fmod(songT_, bar) / bar;
        double xf = within > 0.85 ? (within - 0.85) / 0.15 : 0.0;  // crossfade into the next chord
        double pad = 0;
        for (int k = 0; k < 4; k++) {
            for (int which = 0; which < 2; which++) {
                int idx = k * 2 + which;
                double fr = mtof(which == 0 ? chords[ci][k] : chords[cn][k]) * (1.0 + 0.0025 * (k - 1.5));
                double w = which == 0 ? (1 - xf) : xf;
                if (w <= 0) continue;
                padPh_[idx] += 2 * kPi * fr * dt;
                double p = padPh_[idx];
                pad += w * (std::sin(p) + 0.35 * std::sin(2 * p + 0.3) + 0.12 * std::sin(3 * p));
            }
        }
        double swell = 0.75 + 0.25 * std::sin(songT_ * 0.7);
        pad *= 0.035 * swell;
        padLp_[0] += 0.08 * (pad - padLp_[0]);
        // Sub bass on chord root
        double bf = mtof(chords[ci][0] - 24);
        bassPh_ += 2 * kPi * bf * dt;
        double beat = std::fmod(songT_, bar / 4) / (bar / 4);
        double bass = std::sin(bassPh_) * (0.5 + 0.5 * std::exp(-beat * 3)) * 0.07;
        // Bell arpeggio, eighth notes, density rises with intensity
        double eighth = bar / 8;
        int step = (int)(songT_ / eighth);
        if (step != lastArpStep_) {
            lastArpStep_ = step;
            float r = (noise(arpSeed_) + 1) * 0.5f;
            if (r < 0.45 + 0.4 * intensity_) {
                int tone = chords[ci][(int)((noise(arpSeed_) + 1) * 2) % 4];
                int oct = (noise(arpSeed_) > 0.2f) ? 12 : 24;
                arpFreq_ = mtof(tone + oct);
                arpEnv_ = 1.0;
            }
        }
        arpPh_ += 2 * kPi * arpFreq_ * dt;
        arpEnv_ *= 0.99985;
        double arp = (std::sin(arpPh_) + 0.25 * std::sin(arpPh_ * 3.01)) * arpEnv_ * arpEnv_ * 0.045;

        L += (float)(padLp_[0] + bass + arp * 0.8);
        R += (float)(padLp_[0] + bass + arp * 0.6);
    }

    void render(float* out, int frames) {
        std::lock_guard<std::mutex> lk(m_);
        const size_t dlen = delayL_.size();
        const size_t dtime = (size_t)(RATE * 0.375);
        for (int i = 0; i < frames; i++) {
            music_ += (musicTarget_ - music_) * 0.00005f;
            intensity_ += (intensityTarget_ - intensity_) * 0.00002f;
            float L = 0, R = 0;
            float mL = 0, mR = 0;
            musicSample(mL, mR);
            L += mL * music_;
            R += mR * music_;
            float sfxSend = 0;
            for (auto& v : voices_) {
                if (v.t < 0) { v.t += 1.0 / RATE; continue; }
                double s = voiceSample(v);
                L += (float)(s * (1 - v.pan) * 0.5 * 1.4);
                R += (float)(s * (1 + v.pan) * 0.5 * 1.4);
                if (v.type == 3) sfxSend += (float)s;
                v.t += 1.0 / RATE;
            }
            // Ping-pong delay (feeds bells + music arpeggio for space)
            size_t rp = (dpos_ + dlen - dtime) % dlen;
            float dl = delayL_[rp], dr = delayR_[rp];
            delayL_[dpos_] = (mL * 0.5f * music_ + sfxSend * 0.6f) + dr * 0.45f;
            delayR_[dpos_] = dl * 0.45f;
            dpos_ = (dpos_ + 1) % dlen;
            L += dl * 0.5f;
            R += dr * 0.5f;
            if (muted_) { L = R = 0; }
            out[i * 2] = std::tanh(L);
            out[i * 2 + 1] = std::tanh(R);
        }
        voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [](const Voice& v) { return v.t >= v.dur; }), voices_.end());
    }

    static void SDLCALL callback(void* user, SDL_AudioStream* stream, int additional, int) {
        Synth* self = (Synth*)user;
        int frames = additional / (int)(sizeof(float) * 2);
        if (frames <= 0) return;
        std::vector<float> buf((size_t)frames * 2);
        self->render(buf.data(), frames);
        SDL_PutAudioStreamData(stream, buf.data(), (int)(buf.size() * sizeof(float)));
    }
};

}  // namespace tilt

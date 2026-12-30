// What the game's sound makes, written into the ring the console's voices play from (wiiu_audio.cpp): resampled to the voices' own pace, joined
// without a cut when some of it is left out or was not there in time. No system call in it: a test can run it against voices of its own.
//
// The voices do not always play 800 samples a game frame. AX (the console's mixer) makes a frame of 3 ms at a time from an interrupt, and one
// that is held off for longer than that is lost: measured on the console (2026-12-29, Kerwan), 332.4 of them a second and not 333.3, 0.27 %
// (the free memory was counted every other second with the interrupts off: wiiu_heap.cpp; none is lost since). What the game made meanwhile, a
// frame every 6 s, used to queue up and then be dropped with a hard cut: a click in whatever was playing. Here every sample made is played:
// kPace samples made for one played, a little more or less of them (kMaxSkew, 9 cents at most) to keep the writer `target` samples ahead of
// the voices, as the PC's output does (src/host/audio_out.cpp).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>

namespace wiiu_audio {
constexpr int kRing = 24000;      // each channel's ring: 0.5 s
constexpr int kFrame = 800;       // a game frame's samples as made (1/60 s at 48 kHz)
constexpr int kTaps = 16;         // the resampling filter: a windowed sinc, flat to 18 kHz, its images 80 dB down
constexpr int kPhases = 1024;     // its places between two samples
constexpr int kRamp = 120;        // 2.5 ms: the newest samples lie in the ring faded out, as written they go back with the next ones; the fade in after a gap
constexpr int kCross = 240;       // 5 ms: what is left out joined
constexpr int kTail = 2 * kFrame; // the silence written after them (voices that run past the writer play it)
constexpr double kPace = 1.0, kMaxSkew = 0.005;

class Writer {
public:
    // the filter's table; `left` and `right`: the ring's two channels
    void begin(int16_t* left, int16_t* right) {
        ring_[0] = left;
        ring_[1] = right;
        const auto bessel = [](double x) {
            double s = 1.0, t = 1.0;
            for (int k = 1; k < 24; ++k) {
                t *= (x / (2.0 * k)) * (x / (2.0 * k));
                s += t;
            }
            return s;
        };
        constexpr double kBeta = 6.5, kPi = 3.14159265358979323846;
        const double b0 = bessel(kBeta);
        for (int p = 0; p <= kPhases; ++p) {
            double c[kTaps], sum = 0.0;
            for (int k = 0; k < kTaps; ++k) {
                const double x = k - (kTaps / 2 - 1) - static_cast<double>(p) / kPhases, u = x / (kTaps / 2);
                const double w = std::fabs(u) < 1.0 ? bessel(kBeta * std::sqrt(1.0 - u * u)) / b0 : 0.0;
                c[k] = (std::fabs(x) < 1e-9 ? 1.0 : std::sin(kPi * x) / (kPi * x)) * w;
                sum += c[k];
            }
            for (int k = 0; k < kTaps; ++k) fir_[p][k] = static_cast<float>(c[k] / sum);
        }
    }
    // the samples between the voices, at `pos` in the ring now, and the writer; below 0: they ran past it. (To be asked at least twice a ring,
    // every 250 ms: the voices' turns of it are counted here)
    int ahead(uint32_t pos) {
        played_ += (pos + static_cast<uint32_t>(kRing) - pos_) % static_cast<uint32_t>(kRing);
        pos_ = pos;
        return static_cast<int>(std::clamp<int64_t>(written_ - played_, -1000000, kRing));
    }
    double average() const { return avg_; }
    double step() const { return step_; }
    // the voices ran past the writer: all that lies in the ring is old, and they would play it again past the silence written after the newest
    // samples. Silence in all of it, once a gap
    template <class Changed>
    void quiet(Changed&& changed) {
        if (quiet_) return;
        quiet_ = true;
        silence(0u, kRing, changed);
    }
    // a game frame made and left out: the next one written is joined over the last one's end
    void skip(const int16_t* pcm) {
        take(pcm);
        keep();
        cross_ = !fade_in_;
    }
    // a game frame's samples (interleaved) written; `pos`: where the voices are, `target`: how far ahead of them the writer is to be before a
    // write. True: the voices had run past the writer (a gap was heard), it starts again `target` ahead of them. `changed(channel, from, n)`:
    // a stretch of the ring written, never past its end
    template <class Changed>
    bool put(const int16_t* pcm, uint32_t pos, int target, Changed&& changed) {
        const int a = ahead(pos);
        const bool dry = !started_ || a < kLate;
        if (dry) {
            if (started_ && !quiet_) {  // (between what is still to be played and the new samples: old ones, past the silence)
                const int still = std::max(a, 0);
                silence((pos + static_cast<uint32_t>(still)) % static_cast<uint32_t>(kRing), target - still, changed);
            }
            w_ = (pos + static_cast<uint32_t>(target)) % static_cast<uint32_t>(kRing);
            written_ = played_ + target;
            avg_ = target;
            fade_in_ = true;
            cross_ = false;
            started_ = true;
        } else {
            avg_ += (a - avg_) * 0.05;
        }
        step_ = kPace + std::clamp((avg_ - target) * (kMaxSkew / kFrame), -kMaxSkew, kMaxSkew);
        take(pcm);
        const uint64_t step = static_cast<uint64_t>(step_ * 4294967296.0);
        const int join = cross_ ? kCross : 0, back = dry ? 0 : std::max(join, kRamp);
        const uint32_t from = (w_ + static_cast<uint32_t>(kRing - back)) % static_cast<uint32_t>(kRing);
        if (!dry) swap_end(w_);  // (the last ones as they were made)
        uint32_t w = (w_ + static_cast<uint32_t>(kRing - join)) % static_cast<uint32_t>(kRing);
        int n = 0;
        for (; static_cast<int>(at_ >> 32) + kTaps <= kTaps - 1 + kFrame; at_ += step, ++n) {
            const int i = static_cast<int>(at_ >> 32);
            const float* const c = fir_[((static_cast<uint32_t>(at_) >> 21) + 1) >> 1];
            const float *l = in_[0] + i, *r = in_[1] + i;
            float x = c[0] * l[0], y = c[0] * r[0];
            for (int k = 1; k < kTaps; k += 3) {
                x += c[k] * l[k];
                y += c[k] * r[k];
                x += c[k + 1] * l[k + 1];
                y += c[k + 1] * r[k + 1];
                x += c[k + 2] * l[k + 2];
                y += c[k + 2] * r[k + 2];
            }
            if (fade_in_ && n < kRamp) {
                const float g = static_cast<float>(n) * (1.0f / kRamp);
                x *= g;
                y *= g;
            }
            if (n < join) {
                const float g = static_cast<float>(n + 1) * (1.0f / (kCross + 1));
                x = static_cast<float>(ring_[0][w]) * (1.0f - g) + x * g;
                y = static_cast<float>(ring_[1][w]) * (1.0f - g) + y * g;
            }
            ring_[0][w] = whole(x);
            ring_[1][w] = whole(y);
            if (++w == static_cast<uint32_t>(kRing)) w = 0;
        }
        fade_in_ = cross_ = quiet_ = false;
        w_ = w;
        written_ += n - join;
        keep();
        // their end faded out until the next write, and silence after it
        w = (w_ + static_cast<uint32_t>(kRing - kRamp)) % static_cast<uint32_t>(kRing);
        for (int i = 0; i < kRamp; ++i) {
            const float g = 1.0f - static_cast<float>(i + 1) * (1.0f / kRamp);
            for (int ch = 0; ch < 2; ++ch) end_[ch][i] = whole(static_cast<float>(ring_[ch][w]) * g);
            if (++w == static_cast<uint32_t>(kRing)) w = 0;
        }
        swap_end(w_);
        say(from, static_cast<uint32_t>(back - join + n), changed);
        silence(w_, kTail, changed);
        return dry;
    }

private:
    static constexpr int kLate = 192 + kRamp;  // (nearer than this the voices may be reading the samples to write: AX takes 3 ms, 144 of them, at a time)
    static int16_t whole(float v) { return static_cast<int16_t>(static_cast<int>(std::clamp(v, -32768.0f, 32767.0f) + 32768.5f) - 32768); }
    void take(const int16_t* pcm) {
        for (int i = 0; i < kFrame; ++i) {
            in_[0][kTaps - 1 + i] = pcm[2 * i];
            in_[1][kTaps - 1 + i] = pcm[2 * i + 1];
        }
    }
    // a stretch of the ring told to `changed`, in one piece or two
    template <class Changed>
    static void say(uint32_t from, uint32_t n, Changed&& changed) {
        const uint32_t first = std::min(n, static_cast<uint32_t>(kRing) - from);
        for (int ch = 0; ch < 2; ++ch) {
            changed(ch, from, first);
            if (first < n) changed(ch, 0u, n - first);
        }
    }
    template <class Changed>
    void silence(uint32_t from, int n, Changed&& changed) {
        if (n <= 0) return;
        const size_t first = std::min(static_cast<size_t>(n), static_cast<size_t>(kRing) - from);
        for (int16_t* r : ring_) {
            std::memset(r + from, 0, first * sizeof(int16_t));
            std::memset(r, 0, (static_cast<size_t>(n) - first) * sizeof(int16_t));
        }
        say(from, static_cast<uint32_t>(n), changed);
    }
    // the kRamp samples before `w` in the ring, and the same ones in end_: the one place's for the other's
    void swap_end(uint32_t w) {
        w = (w + static_cast<uint32_t>(kRing - kRamp)) % static_cast<uint32_t>(kRing);
        for (int i = 0; i < kRamp; ++i) {
            std::swap(ring_[0][w], end_[0][i]);
            std::swap(ring_[1][w], end_[1][i]);
            if (++w == static_cast<uint32_t>(kRing)) w = 0;
        }
    }
    // the last samples made kept for the next frame's filter, the place in it (0 .. 1.x) with them
    void keep() {
        if (at_ >= static_cast<uint64_t>(kFrame) << 32) at_ -= static_cast<uint64_t>(kFrame) << 32;
        for (auto& c : in_) std::memmove(c, c + kFrame, (kTaps - 1) * sizeof(float));
    }
    int16_t* ring_[2] = {};
    float in_[2][kTaps - 1 + kFrame] = {};
    float fir_[kPhases + 1][kTaps] = {};
    int16_t end_[2][kRamp] = {};  // (the newest samples as made, while the ring has them faded out)
    uint64_t at_ = 0;  // (32.32)
    uint32_t w_ = 0, pos_ = 0;              // (in the ring: the writer, the voices as last seen)
    int64_t written_ = 0, played_ = 0;      // (counted on, not wrapped)
    double avg_ = 0.0, step_ = kPace;
    bool started_ = false, fade_in_ = false, cross_ = false, quiet_ = false;
};
}  // namespace wiiu_audio

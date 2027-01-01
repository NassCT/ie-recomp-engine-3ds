// More sound out of the sound there is, at the same pitch, for a machine too slow for the game (audio_pacer.h says when).
//
//   - push(): a frame of sound made longer by going back once, or more, by a few periods: the place to go back to is the one
//     where the wave looks most like here, and the two are blended over 4 ms. At 50 frames a second a town's music lasts a
//     fifth longer, in time with the picture, instead of stopping 50 times a second.
//   - conceal(): the device has nothing left to play (a frame far too late): the last moments go on, in step with themselves,
//     and fade out in a fifth of a second. The next frame is blended into them.
//   - Nothing asked: the sound goes through untouched, to the bit, and no later.
// Pure logic, without SDL. Called under the stream's lock. 32 kHz stereo.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sound_stretch {

constexpr int kBlend = 128;     // 4 ms
constexpr int kShortest = 100; // the least to go back: 3 ms
constexpr int kLongest = 655;   // the most: 20 ms
constexpr int kLoop = 1966;     // conceal(): the most, 60 ms, for what repeats not to buzz
constexpr int kHold = 1300;     // conceal(): as loud as it was for 40 ms,
constexpr int kFade = 5200;     // then out in 160 ms

class Stretch {
public:
    Stretch() {
        z_.reserve(16384);
        out_.reserve(16384);
    }

    // `in`: `count` stereo samples. What to queue instead: them, or up to `extra` samples more; `made`: how many.
    const int16_t *push(const int16_t *in, int count, int extra, int& made) {
        made = count;
        if (!in || count <= 0) return in;
        const bool join = concealing_ && count >= kBlend;
        concealing_ = false;
        if (join && step_ > kHold * 2) filled_ = 0; // too faint to go back to
        if (!join && (extra < kShortest || count < kBlend || filled_ < kShortest)) {
            keep(in, count);
            return in;
        }
        // z: what was played, then what comes
        z_.assign(past_.begin(), past_.end());
        z_.insert(z_.end(), in, in + size_t(count) * 2);
        out_.clear();
        if (join) {
            int16_t go_on[kBlend * 2];
            loop(go_on, kBlend);
            for (int i = 0; i < kBlend; i++) blend(kKeep + i, go_on + i * 2, i);
            for (int i = 0; i < kBlend * 2; i++) z_[size_t(kKeep) * 2 + size_t(i)] = out_[size_t(i)];
            out_.clear();
        }
        int at = kKeep; // in z_, the next one to play
        const int end = kKeep + count;
        int times = std::clamp((extra + kLongest - 1) / kLongest, 0, count / kBlend);
        for (; times > 0 && extra >= kShortest; times--) {
            const int back = alike(at, kBlend, kShortest, std::min({extra, kLongest, filled_ + at - kKeep}));
            if (back <= 0) break;
            const int upto = at + (end - at) / times; // this one's share of the frame
            for (int i = 0; i < kBlend; i++) blend(at + i, &z_[size_t(at - back + i) * 2], kBlend - 1 - i);
            for (int i = at - back + kBlend; i < upto; i++) out_.insert(out_.end(), {z_[size_t(i) * 2], z_[size_t(i) * 2 + 1]});
            extra -= back;
            at = upto;
        }
        out_.insert(out_.end(), z_.begin() + at * 2, z_.begin() + end * 2);
        keep(z_.data() + kKeep * 2, count);
        made = int(out_.size() / 2);
        return out_.data();
    }

    // `count` samples to play while the game makes none; `made`: 0 once it has faded out.
    const int16_t *conceal(int count, int& made) {
        if (!concealing_) {
            z_.assign(past_.begin(), past_.end());
            back_ = filled_ >= kShortest + kBlend ? alike(kKeep - kBlend, kBlend, kLongest, std::min(kLoop, filled_ - kBlend)) : 0;
            turn_ = past_;
            concealing_ = true;
            step_ = 0;
        }
        made = std::clamp(count, 0, (back_ > 0 ? kHold + kFade : kBlend) - step_);
        out_.resize(size_t(made) * 2);
        loop(out_.data(), made);
        keep(out_.data(), made);
        return out_.data();
    }

    // The sound was cut on purpose: nothing to go on from.
    void reset() {
        std::fill(past_.begin(), past_.end(), int16_t(0));
        filled_ = 0;
        concealing_ = false;
    }

private:
    static constexpr int kKeep = 2400; // 73 ms: kLoop and a blend

    void keep(const int16_t *in, int count) {
        const int n = std::min(count, kKeep);
        std::move(past_.begin() + n * 2, past_.end(), past_.begin());
        std::copy(in + (count - n) * 2, in + count * 2, past_.end() - n * 2);
        filled_ = std::min(kKeep, filled_ + n);
    }

    // z_[at] and `other`, step `i` of a blend from `other` to z_.
    void blend(int at, const int16_t *other, int i) {
        for (int side = 0; side < 2; side++)
            out_.push_back(int16_t((z_[size_t(at) * 2 + size_t(side)] * (i + 1) + other[side] * (kBlend - i)) / (kBlend + 1)));
    }

    // How far back, from `least` to `most`, the `length` samples look most like those at z_[at] (0: nowhere to go).
    int alike(int at, int length, int least, int most) const {
        if (most < least) return 0;
        const auto mono = [&](int i) { return float(z_[size_t(i) * 2] + z_[size_t(i) * 2 + 1]); };
        const auto like = [&](int back, int step) {
            float both = 0, own = 1;
            for (int i = 0; i < length; i += step) {
                const float a = mono(at + i), b = mono(at - back + i);
                both += a * b;
                own += b * b;
            }
            return both / std::sqrt(own);
        };
        int best = most;
        float most_like = like(most, 2);
        for (int back = least; back < most; back += 3)
            if (const float l = like(back, 2); l > most_like) most_like = l, best = back;
        const int around = best;
        most_like = like(best, 1);
        for (int back = std::max(least, around - 2); back <= std::min(most, around + 2); back++)
            if (const float l = like(back, 1); l > most_like) most_like = l, best = back;
        return best;
    }

    // The last `back_` samples of turn_ again and again, each turn blended into the next, fading out.
    void loop(int16_t *to, int count) {
        for (int n = 0; n < count; n++, step_++) {
            if (back_ <= 0) { // too little to go on from: it turns back and fades out
                for (int side = 0; side < 2; side++)
                    to[n * 2 + side] = int16_t(turn_[size_t(std::max(0, kKeep - 1 - step_)) * 2 + size_t(side)] * std::max(0, kBlend - 1 - step_) / kBlend);
                continue;
            }
            const int i = step_ % back_;
            const float gain = step_ < kHold ? 1.f : std::max(0.f, 1.f - float(step_ - kHold) / kFade);
            for (int side = 0; side < 2; side++) {
                float s = turn_[size_t(kKeep - back_ + i) * 2 + size_t(side)];
                // the end of a turn goes over to what came before its start, which is what the next one goes on from
                if (const int left = back_ - i; left <= kBlend) {
                    const float before = turn_[size_t(kKeep - back_ - left) * 2 + size_t(side)];
                    s += (before - s) * float(kBlend + 1 - left) / (kBlend + 1);
                }
                // the first turn starts from the very last sample played
                if (step_ < kBlend) {
                    const float off = float(turn_[size_t(kKeep - 1) * 2 + size_t(side)] - turn_[size_t(kKeep - back_ - 1) * 2 + size_t(side)]);
                    s += off * float(kBlend - step_) / (kBlend + 1);
                }
                to[n * 2 + side] = int16_t(std::clamp(s, -32768.f, 32767.f) * gain);
            }
        }
    }

    std::vector<int16_t> past_ = std::vector<int16_t>(size_t(kKeep) * 2); // the last of the sound that was queued
    std::vector<int16_t> turn_ = past_;                                    // as past_ was when the device ran out
    std::vector<int16_t> z_, out_;
    int filled_ = 0;
    bool concealing_ = false;
    int back_ = 0, step_ = 0;
};

} // namespace sound_stretch

// Copyright: 2021 - 2024, Ziemas
// SPDX-License-Identifier: ISC
#include "voice.h"

#include <array>

namespace snd {
#include "interp_table.inc"

// Integer math version of ps-adpcm coefs
static constexpr std::array<std::array<s16, 2>, 5> adpcm_coefs = {{
    {0, 0},
    {60, 0},
    {115, -52},
    {98, -55},
    {122, -60},
}};

void Voice::DecodeSamples(bool silent) {
  if (mSample == nullptr) {
    while (mDecodeBuf.Size() < 16) {
      for (int i = 0; i < 4; i++)
        mDecodeBuf.Push(0);
    }
    return;
  }

  while (mDecodeBuf.Size() < 16) {
    // Skip decoding for stopped voices.
    if (silent || mADSR.GetPhase() == ADSR::Phase::Stopped) {
      for (int i = 0; i < 4; i++)
        mDecodeBuf.Push(0);
    } else {
      u32 data = mSample[mNAX];
      u8 shift = mCurHeader.Shift.get();
      if (shift > 12)
        shift = 9;
      u8 filter = std::min<u8>(mCurHeader.Filter.get(), 4);

      for (int i = 0; i < 4; i++) {
        s32 sample = (s16)((data & 0xF) << 12);
        sample >>= shift;

        sample += (adpcm_coefs[filter][0] * mDecodeHist1) >> 6;
        sample += (adpcm_coefs[filter][1] * mDecodeHist2) >> 6;

        sample = std::clamp<s32>(sample, INT16_MIN, INT16_MAX);

        mDecodeHist2 = mDecodeHist1;
        mDecodeHist1 = static_cast<s16>(sample);

        mDecodeBuf.Push(static_cast<s16>(sample));
        data >>= 4;
      }
    }

    mNAX++;

    if ((mNAX & 0x7) == 0) {
      if (mCurHeader.LoopEnd.get()) {
        mNAX = mLSA;
        mENDX = true;

        if (!mCurHeader.LoopRepeat.get()) {
          if (!mNoise)
            mADSR.Stop();
        }
      }

      UpdateBlockHeader();

      mNAX++;
    }
  }
}

void Voice::UpdateBlockHeader() {
  if (mSample == nullptr)
    return;
  mCurHeader.bits = mSample[mNAX & ~0x7];
  if (mCurHeader.LoopStart.get() && !mCustomLoop)
    mLSA = mNAX & ~0x7;
}

s16 Voice::StepNoise() {
  static constexpr std::array<u8, 64> noise_add = {
      1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0,
      1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0,
      0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1,
      0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1,
  };
  static constexpr std::array<u8, 5> noise_freq_add = {0, 84, 140, 180, 210};

  u32 step = std::min<u32>(mNoiseClock >> 2, 15);
  u32 shift = mNoiseClock & 3;
  u32 level = std::max<u32>(0x8000u >> step, 1u);

  mNoiseCount += 0x10000;
  mNoiseCount += noise_freq_add[shift];
  if ((mNoiseCount & 0xFFFF) >= noise_freq_add[4]) {
    mNoiseCount += 0x10000;
    mNoiseCount -= noise_freq_add[shift];
  }
  if ((static_cast<u32>(mNoiseCount) >> 16) >= level) {
    mNoiseCount &= 0xFFFF;
    u32 bit = (mNoiseLevel & 1) ^ noise_add[(mNoiseLevel >> 10) & 0x3F];
    mNoiseLevel = static_cast<u16>((mNoiseLevel << 1) | bit);
  }
  return static_cast<s16>(mNoiseLevel);
}

static s16 ApplyVolume(s16 sample, s32 volume) {
  return (sample * volume) >> 15;
}

void Voice::KeyOn() {
  if (!mCustomLoop) {
    mLSA = mSSA;
  }
  mNAX = mSSA;
  mNAX++;

  UpdateBlockHeader();

  mENDX = false;
  mADSR.Attack();
  mVolume.Snap();
  mCounter = 0;
  mDecodeHist1 = 0;
  mDecodeHist2 = 0;
  mDecodeBuf.Reset();
  mCustomLoop = false;
  // Console.WriteLn("SPU[%d]:VOICE[%d] Key On, SSA %08x", m_SPU.m_Id, m_Id, m_SSA);
}

void Voice::KeyOff() {
  mADSR.Release();
  // fmt::print("Key Off\n");
}

#if !defined(__WIIU__)  // (the console's own below: the same state, a run of samples at a time)
// Only the mirror needs decoded PCM, interpolation, volume ramps and reverb.
// The game's copy still follows every block header, loop, pitch and envelope.
bool Voice::RunState(int samples) {
  const u32 step = std::min<u32>(mPitch, 0x3fff);
  for (int i = 0; i < samples; ++i) {
    if (Dead()) return false;
    if (mNoise) {
      StepNoise();
    } else {
      DecodeSamples(true);
      mCounter += step;
      for (u32 j = mCounter >> 12; j; --j) mDecodeBuf.Pop();
      mCounter &= 0xfff;
    }
    mADSR.Run();
  }
  return true;
}
#endif

s16Output Voice::Run(float* hp) {
  s16 sample = 0;
  float fsample = 0.0f;  // rac1 (host): the high-precision mix's sample (hp)
  if (mNoise) {
    sample = StepNoise();
    fsample = sample;
  } else {
    DecodeSamples();

    u32 index = (mCounter & 0x0FF0) >> 4;

    s32 acc = 0;
    acc += (mDecodeBuf.Peek(0) * interp_table[index][0]) >> 15;
    acc += (mDecodeBuf.Peek(1) * interp_table[index][1]) >> 15;
    acc += (mDecodeBuf.Peek(2) * interp_table[index][2]) >> 15;
    acc += (mDecodeBuf.Peek(3) * interp_table[index][3]) >> 15;
    sample = static_cast<s16>(std::clamp<s32>(acc, INT16_MIN, INT16_MAX));
    if (hp != nullptr) {  // (the four taps exactly, no clamp: the interpolation may overshoot full scale a little)
      fsample = (static_cast<float>(mDecodeBuf.Peek(0)) * interp_table[index][0] +
                 static_cast<float>(mDecodeBuf.Peek(1)) * interp_table[index][1] +
                 static_cast<float>(mDecodeBuf.Peek(2)) * interp_table[index][2] +
                 static_cast<float>(mDecodeBuf.Peek(3)) * interp_table[index][3]) *
                (1.0f / 32768.0f);
    }

    s32 step = mPitch;
    step = std::min(step, 0x3FFF);
    mCounter += step;

    auto steps = mCounter >> 12;
    mCounter &= 0xFFF;

    while (steps > 0) {
      steps--;
      mDecodeBuf.Pop();
    }
  }

  sample = ApplyVolume(sample, mADSR.Level());
  mLastSample = sample;
  s16 left = ApplyVolume(sample, mVolume.left.GetCurrent());
  s16 right = ApplyVolume(sample, mVolume.right.GetCurrent());
  if (hp != nullptr) {
    const float f = fsample * static_cast<float>(mADSR.Level()) * (1.0f / 32768.0f);
    hp[0] = f * static_cast<float>(mVolume.left.GetCurrent()) * (1.0f / 32768.0f);
    hp[1] = f * static_cast<float>(mVolume.right.GetCurrent()) * (1.0f / 32768.0f);
  }

  mADSR.Run();
  mVolume.Run();

  return s16Output{left, right};
}
#if defined(__WIIU__)
// ---- rac1: a voice's samples in runs (Synth::TickBlock, TickState): what Run does a sample at a time, a step of the work at a time.
// The envelope first (its levels do not depend on the samples), then the samples it needs decoded in a line, then the stretches of
// one level interpolated and summed. The end of a sample is heard when its last group is decoded, before it is reached: DecodeRun
// finds at which sample Run would have decoded it.

// `words` words of a block, four samples each
s16* Voice::DecodeWords(s16* o, int words) {
  u8 shift = mCurHeader.Shift.get();
  if (shift > 12)
    shift = 9;
  const std::array<s16, 2>& coef = adpcm_coefs[std::min<u8>(mCurHeader.Filter.get(), 4)];
  const s32 c1 = coef[0], c2 = coef[1];
  const int down = 16 + shift;
  s32 h1 = mDecodeHist1, h2 = mDecodeHist2;
  const u16* in = mSample + mNAX;
  for (; words > 0; words--) {
    u32 data = *in++;
    for (int i = 0; i < 4; i++) {
      s32 s = (static_cast<s32>(data << 28) >> down) + ((c1 * h1) >> 6) + ((c2 * h2) >> 6);
      if (s != static_cast<s16>(s))
        s = s < 0 ? INT16_MIN : INT16_MAX;
      h2 = h1;
      h1 = s;
      *o++ = static_cast<s16>(s);
      data >>= 4;
    }
  }
  mDecodeHist1 = static_cast<s16>(h1);
  mDecodeHist2 = static_cast<s16>(h2);
  return o;
}

int Voice::DecodeRun(int n, bool quiet, int& held, s16* o, int& heard) {
  const u32 step = std::min<u32>(mPitch, 0x3FFF);
  const int had = held;
  // the groups that keep 16 samples ahead at each of `m` samples (Run decodes before it reads)
  auto groups = [&](int m) {
    const int ahead = had - static_cast<int>((mCounter + static_cast<u32>(m - 1) * step) >> 12);
    return ahead >= 16 ? 0 : (16 - ahead + 3) >> 2;
  };
  int want = groups(n), g = 0;
  heard = n;
  if (mSample == nullptr) {
    if (o != nullptr)
      std::fill_n(o, want * 4, s16{0});
    g = want;
  }
  while (g < want) {
    const int words = std::min<int>(8 - (mNAX & 7), want - g);
    if (o != nullptr) {
      if (quiet)
        o = std::fill_n(o, words * 4, s16{0});
      else
        o = DecodeWords(o, words);
    }
    mNAX += words;
    g += words;
    if ((mNAX & 0x7) == 0) {
      if (mCurHeader.LoopEnd.get()) {
        mNAX = mLSA;
        mENDX = true;

        if (!mCurHeader.LoopRepeat.get() && !quiet) {
          // the voice's end, at the first sample that found fewer than 16 ahead without this group: silent from it on
          const u32 at = static_cast<u32>(std::max(had + 4 * g - 19, 0)) << 12;
          heard = at <= mCounter ? 0 : static_cast<int>((at - mCounter + step - 1) / step);
          quiet = true;
          if (mAlloc != AllocationType::Permanent) {  // (gone after it)
            n = heard + 1;
            want = std::max(groups(n), g);
          }
        }
      }

      UpdateBlockHeader();

      mNAX++;
    }
  }
  held = had + 4 * want;
  return n;
}

bool Voice::RunState(int n) {
  if (Dead())
    return false;
  const bool quiet = mADSR.GetPhase() == ADSR::Phase::Stopped;
  int m = mADSR.RunBlock(n, mAlloc != AllocationType::Permanent, nullptr, nullptr);
  if (!mNoise) {
    int held = static_cast<int>(mDecodeBuf.Size()), heard;
    const int run = m;
    m = DecodeRun(run, quiet, held, nullptr, heard);
    if (heard < run)
      mADSR.Stop();
    mCounter += static_cast<u32>(m) * std::min<u32>(mPitch, 0x3FFF);
    mDecodeBuf.Hold(nullptr, static_cast<size_t>(held) - (mCounter >> 12));
    mCounter &= 0xFFF;
  }
  return m == n || !Dead();
}

namespace {
// `k` samples at one level: `line` the samples decoded, `c` where in them (12 bits of fraction), `v` the two volumes (kRamp: a pair
// a sample), added to `a` (kTwo: and to `b`)
template <bool kRamp, bool kTwo>
void MixStretch(const s16* line, u32 c, u32 step, s32 level, int k, const s32* v, s32* __restrict a, s32* __restrict b) {
  s32 vl = v[0], vr = v[1];
  for (; k > 0; k--) {
    const s16* p = line + (c >> 12);
    const s16* t = interp_table[(c >> 4) & 0xFF].data();
    c += step;
    // (no clamp: the table's rows add to at most 32643 in size, so the sum stays inside 16 bits)
    s32 s = ((p[0] * t[0]) >> 15) + ((p[1] * t[1]) >> 15) + ((p[2] * t[2]) >> 15) + ((p[3] * t[3]) >> 15);
    s = (s * level) >> 15;
    if constexpr (kRamp) {
      vl = v[0];
      vr = v[1];
      v += 2;
    }
    const s32 l = (s * vl) >> 15, r = (s * vr) >> 15;
    a[0] += l;
    a[1] += r;
    a += 2;
    if constexpr (kTwo) {
      b[0] += l;
      b[1] += r;
      b += 2;
    }
  }
}
}  // namespace

bool Voice::RunBlock(int n, s32* a, s32* b) {
  if (Dead())
    return false;
  if (mNoise) {
    for (int i = 0; i < n; i++) {
      if (Dead())
        return false;
      const s16Output o = Run();
      a[2 * i] += o.left;
      a[2 * i + 1] += o.right;
      if (b != nullptr) {
        b[2 * i] += o.left;
        b[2 * i + 1] += o.right;
      }
    }
    return true;
  }
  const bool quiet = mADSR.GetPhase() == ADSR::Phase::Stopped;
  ADSR::Stretch run[kRunMax];
  int runs;
  const int lived = mADSR.RunBlock(n, mAlloc != AllocationType::Permanent, run, &runs);

  s16 line[32 + 4 * kRunMax];  // (at most 4 consumed a sample)
  int held = static_cast<int>(mDecodeBuf.Size()), heard;
  for (int i = 0; i < held; i++)
    line[i] = mDecodeBuf.Peek(i);
  const int m = DecodeRun(lived, quiet, held, line + held, heard);
  if (heard < lived)
    mADSR.Stop();

  s32 vol[2 * kRunMax];
  const bool still = mVolume.left.Still() && mVolume.right.Still();
  if (still) {
    vol[0] = mVolume.left.GetCurrent();
    vol[1] = mVolume.right.GetCurrent();
  } else {
    mVolume.left.RunBlock(m, vol);
    mVolume.right.RunBlock(m, vol + 1);
  }

  const u32 step = std::min<u32>(mPitch, 0x3FFF);
  if (!still || (vol[0] | vol[1]) != 0) {
    for (int r = 0, i = 0; r < runs && i < heard; r++) {
      const int k = std::min(run[r].n, heard - i);
      if (run[r].level != 0) {
        const u32 c = mCounter + static_cast<u32>(i) * step;
        s32 *to = a + 2 * i, *too = b + 2 * i;
        if (still)
          b != nullptr ? MixStretch<false, true>(line, c, step, run[r].level, k, vol, to, too)
                       : MixStretch<false, false>(line, c, step, run[r].level, k, vol, to, nullptr);
        else
          b != nullptr ? MixStretch<true, true>(line, c, step, run[r].level, k, vol + 2 * i, to, too)
                       : MixStretch<true, false>(line, c, step, run[r].level, k, vol + 2 * i, to, nullptr);
      }
      i += k;
    }
  }
  mCounter += static_cast<u32>(m) * step;
  mDecodeBuf.Hold(line + (mCounter >> 12), static_cast<size_t>(held) - (mCounter >> 12));
  mCounter &= 0xFFF;
  return m == n || !Dead();
}
#endif
}  // namespace snd

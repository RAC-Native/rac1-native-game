// Copyright: 2021 - 2024, Ziemas
// SPDX-License-Identifier: ISC

#include "envelope.h"

#include <algorithm>
#include <array>

namespace snd {
#if defined(__WIIU__)
#else
void Envelope::Step() {
  // arbitrary number of bits, this is probably incorrect for the
  // "reserved" and infinite duration values
  // test hw or copy mednafen instead?
  u32 cStep = 0x800000;

  s32 shift = m_Shift - 11;
  if (shift > 0)
    cStep >>= shift;

  s16 step = static_cast<s16>(m_Step << std::max(0, 11 - m_Shift));

  if (m_Exp) {
    if (!m_Decrease && m_Level > 0x6000)
      cStep >>= 2;

    if (m_Decrease)
      step = static_cast<s16>((step * m_Level) >> 15);
  }

  m_Counter += cStep;

  if (m_Counter >= 0x800000) {
    m_Counter = 0;
    m_Level = std::clamp<s32>(m_Level + step, 0, INT16_MAX);
  }
}

void ADSR::Run() {
  // Let's not waste time calculating silent voices
  if (m_Phase == Phase::Stopped)
    return;

  Step();

  if (m_Phase == Phase::Sustain)
    return;

  if ((!m_Decrease && m_Level >= m_Target) || (m_Decrease && m_Level <= m_Target)) {
    switch (m_Phase) {
      case Phase::Attack:
        m_Phase = Phase::Decay;
        break;
      case Phase::Decay:
        m_Phase = Phase::Sustain;
        break;
      case Phase::Release:
        m_Phase = Phase::Stopped;
        break;
      default:
        break;
    }

    UpdateSettings();
  }
}

#endif
void ADSR::UpdateSettings() {
  switch (m_Phase) {
    case Phase::Attack:
      m_Exp = m_Reg.AttackExp.get();
      m_Decrease = false;
      m_Shift = m_Reg.AttackShift.get();
      m_Step = static_cast<s8>(7 - m_Reg.AttackStep.get());
      m_Target = 0x7FFF;
      break;
    case Phase::Decay:
      m_Exp = true;
      m_Decrease = true;
      m_Shift = m_Reg.DecayShift.get();
      m_Step = -8;
      m_Target = (m_Reg.SustainLevel.get() + 1) << 11;
      break;
    case Phase::Sustain:
      m_Exp = m_Reg.SustainExp.get();
      m_Decrease = m_Reg.SustainDecr.get();
      m_Shift = m_Reg.SustainShift.get();
      m_Step = m_Decrease ? static_cast<s8>(-8 + m_Reg.SustainStep.get())
                          : static_cast<s8>(7 - m_Reg.SustainStep.get());
      m_Target = 0;  // unused for sustain
      break;
    case Phase::Release:
      m_Exp = m_Reg.ReleaseExp.get();
      m_Decrease = true;
      m_Shift = m_Reg.ReleaseShift.get();
      m_Step = -8;
      m_Target = 0;
      break;
    default:
      break;
  }
}

void ADSR::Attack() {
  m_Phase = Phase::Attack;
  m_Level = 0;
  m_Counter = 0;
  UpdateSettings();
}

void ADSR::Release() {
  m_Phase = Phase::Release;
  m_Counter = 0;
  UpdateSettings();
}

void ADSR::Stop() {
  m_Phase = Phase::Stopped;
  m_Level = 0;
}

s16 ADSR::Level() const {
  return static_cast<u16>(m_Level);
}

void Volume::Run() {
  if (!m_Sweep.EnableSweep.get()) {
    if (m_SmoothLeft > 0) {
      m_SmoothFixed += m_SmoothStep;
      if (--m_SmoothLeft <= 0) {
        m_Level = m_TargetLevel;
        m_SmoothFixed = m_TargetLevel << 10;
      } else {
        m_Level = std::clamp<s32>(m_SmoothFixed >> 10, INT16_MIN, INT16_MAX);
      }
    }
    return;
  }

  Step();
}

void Volume::Snap() {
  if (!m_Sweep.EnableSweep.get()) {
    m_Level = m_TargetLevel;
    m_SmoothFixed = m_TargetLevel << 10;
    m_SmoothStep = 0;
    m_SmoothLeft = 0;
  }
}

void Volume::Set(u16 volume) {
  m_Sweep.bits = volume;

  if (!m_Sweep.EnableSweep.get()) {
    const s32 target = static_cast<s16>(m_Sweep.bits << 1);
    if (!m_Primed) {
      m_Primed = true;
      m_TargetLevel = target;
      m_Level = target;
      m_SmoothFixed = target << 10;
      m_SmoothStep = 0;
      m_SmoothLeft = 0;
    } else if (target == m_TargetLevel) {
      return;
    } else if (target == m_Level) {
      m_TargetLevel = target;
      m_SmoothFixed = target << 10;
      m_SmoothStep = 0;
      m_SmoothLeft = 0;
    } else {
      m_TargetLevel = target;
      constexpr s32 kSmoothSamples = 400;  // 1/120 s (~8.3 ms) at 48 kHz
      m_SmoothFixed = m_Level << 10;
      m_SmoothLeft = kSmoothSamples;
      m_SmoothStep = ((target << 10) - m_SmoothFixed) / kSmoothSamples;
    }
    return;
  }

  m_SmoothLeft = 0;
  m_Exp = m_Sweep.SweepExp.get();
  m_Decrease = m_Sweep.SweepDecrease.get();
  m_Shift = m_Sweep.SweepShift.get();
  m_Step = m_Decrease ? static_cast<s8>(-8 + m_Sweep.SweepStep.get())
                      : static_cast<s8>(7 - m_Sweep.SweepStep.get());

  if (m_Exp && m_Decrease) {
    // if (m_Sweep.NegativePhase)
    //	Console.WriteLn("Disqualified from inv");
    m_Inv = false;
  } else {
    m_Inv = m_Sweep.NegativePhase.get();
  }

  // Console.WriteLn(Color_Red, "start sweep, e:%d d:%d sh:%d st:%d inv:%d", m_Exp, m_Decrease,
  // m_Shift, m_Step, m_Inv); Console.WriteLn(Color_Red, "Current level %08x", m_Level);
}

u16 Volume::Get() const {
  return m_Sweep.bits;
}

s16 Volume::GetCurrent() const {
  return static_cast<s16>(m_Level);
}
#if defined(__WIIU__)

int ADSR::RunBlock(int n, bool last, Stretch* run, int* runs) {
  int i = 0, k = 0;
  while (i < n) {
    const s32 level = m_Level;
    int q = n - i;  // the samples at this level
    const bool stopped = m_Phase == Phase::Stopped;
    if (!stopped) {
      // Step's, for the level as it is: the counter's step, and so the Runs that leave the level alone
      const s32 shift = m_Shift - 11;
      u32 step = shift > 0 ? 0x800000u >> shift : 0x800000u;
      if (m_Exp && !m_Decrease && level > 0x6000)
        step >>= 2;
      const bool sustain = m_Phase == Phase::Sustain;
      // (an end of its phase already there: seen by the next Run whatever the counter does)
      const bool end = !sustain && (m_Decrease ? level <= m_Target : level >= m_Target);
      const u32 still = end ? 0 : step == 0 ? 0x7fffffffu : (0x7fffffu - m_Counter) / step;
      if (still >= static_cast<u32>(q)) {
        m_Counter += static_cast<u32>(q) * step;
      } else if (sustain && !m_Decrease && level == INT16_MAX) {  // (it can only stay: the counter alone goes round)
        const u32 round = (0x800000u + step - 1) / step;
        m_Counter = (static_cast<u32>(q) - still - 1) % round * step;
      } else {
        m_Counter += still * step;
        Run();
        q = static_cast<int>(still) + 1;
      }
    }
    if (run != nullptr) {
      if (k > 0 && run[k - 1].level == level)
        run[k - 1].n += q;
      else
        run[k++] = {level, q};
    }
    i += q;
    if (last && !stopped && m_Phase == Phase::Stopped)
      break;
  }
  if (runs != nullptr)
    *runs = k;
  return i;
}

void Volume::RunBlock(int n, s32* v) {
  for (int i = 0; i < n; i++) {
    v[2 * i] = static_cast<s16>(m_Level);
    Run();
  }
}
#endif
}  // namespace snd

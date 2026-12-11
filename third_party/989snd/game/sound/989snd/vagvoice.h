// Copyright: 2021 - 2024, Ziemas
// SPDX-License-Identifier: ISC
#pragma once
#include <list>
#include <memory>

#include "common/common_types.h"

#include "game/sound/common/synth.h"
#include "game/sound/common/voice.h"

namespace snd {

enum class toneflag : u16 {
  out_reverb = 1,
  out_dry = 0x10,
};

struct Tone {
  s8 Priority;
  s8 Vol;
  s8 CenterNote;
  s8 CenterFine;
  s16 Pan;
  s8 MapLow;
  s8 MapHigh;
  s8 PBLow;
  s8 PBHigh;
  u16 ADSR1;
  u16 ADSR2;
  u16 Flags;
  u8* Sample;
};

class VagVoice : public Voice {
 public:
  VagVoice(Tone& t) : tone(t) {}
  Tone& tone;
  u8 group{0};
  VolPair basevol{};
  s32 current_pm{0};
  s32 current_pb{0};
  s32 start_note{0};
  s32 start_fine{0};
  bool paused{false};
};

class VoiceManager {
 public:
  VoiceManager(Synth& synth);
  void StartTone(std::shared_ptr<VagVoice> voice);
  void Pause(std::shared_ptr<VagVoice> voice);
  void Unpause(std::shared_ptr<VagVoice> voice);
  void SetPanTable(VolPair* table) { mPanTable = table; };

  VolPair MakeVolume(int vol1, int pan1, int vol2, int pan2, int vol3, int pan3);

  // This is super silly, but it's what 989snd does
  VolPair MakeVolumeB(int sound_vol,
                      int velocity_volume,
                      int pan,
                      int prog_vol,
                      int prog_pan,
                      int tone_vol,
                      int tone_pan);

  void SetMasterVol(u8 group, s32 volume);
  void SetPlaybackMode(s32 mode) {
    mStereoOrMono = mode;
    mSynth.SetMono(mode == 1);  // rac1: (host) the 5.1 / 7.1 placement off in mono
  }
  s16 AdjustVolToGroup(s16 involume, int group);

  // rac1: the block registers (the grains' negative registers), this player's own: they were one global shared by the
  // game's 989snd and the host's mirror on the audio thread, each writing the other's (docs/decisions.md 13); cleared by
  // Player::NetReset (rac1 docs/multi-hero-n.md 14.25)
  std::array<s8, 32> mBlockReg{};

 private:
  Synth& mSynth;

  std::list<std::weak_ptr<VagVoice>> mVoices;
  void CleanVoices() {
    mVoices.remove_if([](auto& v) { return v.expired(); });
  }

  s32 mStereoOrMono{0};

  std::array<s32, 32> mMasterVol;
  std::array<s32, 32> mGroupDuck;

  const VolPair* mPanTable{nullptr};
};

}  // namespace snd

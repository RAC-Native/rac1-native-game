// The IOP side of 989snd, on the host: the command server (0x123456) and the bank loader
// (0x123457) the EE library (src/game/lib/snd989) calls by SIF RPC, run on OpenGOAL's 989snd
// reimplementation (third_party/989snd).
//
// Two copies of it run (ADR 0013):
// - the game's IOP: the one the EE talks to. Its replies and its state (a sound still playing, a stream's time left)
// are what the game reads; it advances 1/60 s at each of the game's vsyncs, on the game's thread.
// - the host's mirror: a second 989snd fed with the same commands and bank loads, in the same order, at the same
//   vsyncs, on the host's audio thread. Its output is what is heard. When the game's thread stalls (a load), the mirror
//   goes on alone, as the PS2's IOP, a processor of its own, played the music and the sounds already started while the
//   EE was busy: the game's IOP, and what the game reads, stays on the game's vsyncs. The mirror writes nothing the game
//   reads.
#ifndef RAC1_RUNTIME_IOP_SND989_IOP_H
#define RAC1_RUNTIME_IOP_SND989_IOP_H

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace rac1 {

void snd989_iop_start();  // the servers registered with the SIF RPC layer
// The calling thread runs the game's IOP (the main thread; the game thread, runtime/ee/game_thread.h): its sound's random
// numbers are the game's one sequence, whatever thread runs a game frame (the mirror's thread keeps its own).
void snd989_rand_use_game();
void snd989_iop_stop();   // every sound stopped and bank unloaded
// The game's IOP's output (stereo, 48 kHz, 16 bit), `frames` frames; silence before the start. `multi` (host): also the
// output on 5.1 / 7.1 speakers (`channels` 6 / 8 per frame, the WAVE order FL FR FC LFE, then SL SR / BL BR SL SR; the
// voices placed by Synth::Tick), else nullptr.
void snd989_iop_render(int16_t* out, int frames, int16_t* multi = nullptr, int channels = 2, float* hp = nullptr, float* hp_multi = nullptr);
// The high-precision mix (Options > Sound's Mix, a host setting): `hp` / `hp_multi` given to the renders above and below
// get the same output in float on the s16 scale (stereo / `channels` per frame), the voices, volumes, reverb and master
// volume summed without the SPU2's 16-bit clamps (Synth::Tick); nothing the game reads changes (only those outputs).
// The host's setting, read by the audio thread and the game's thread (audio_out.cpp, orig_main.cpp).
extern std::atomic<bool> g_snd989_hp;
// The movie's samples (as movie_hw_audio_add) added to a 5.1 / 7.1 output's front left / right.
void snd989_movie_add_multi(int16_t* multi, int channels, const int16_t* movie, int movie_frames, float gl, float gr);

// Host knobs (debug menu): the output's gain (0 mutes), the command trace (RAC1_SND_TRACE),
// and the voices playing.
extern float g_snd989_gain;
extern bool g_snd989_trace;
// Host: a bank the EE hands the loader (its bytes, as the IOP read them from EE memory) may be replaced before both
// copies load it (src/game/enhance/voice_language.h: a level's bank of the Japanese disc for the Japanese voices); null:
// none. The EE's memory is not touched.
extern void (*g_snd989_bank_filter)(std::vector<uint8_t>& bank);
int snd989_iop_active_sounds();
// orig: (host) testing, net play: the game's IOP as text (its 989snd's clock, handlers, voices; multi-hero-n.md 14.20)
std::string snd989_iop_describe();
// orig: (host) testing, net play: the game's IOP traced (each command with its 6 words and reply " c<id>(..)=<r>", each
// vsync " v", each handler that ended in it " d<handle>"), and the text so far taken (multi-hero-n.md 14.23)
void snd989_iop_net_trace(bool on);
std::string snd989_iop_net_trace_take();

// Host, network play (src/_devtools/dev_net_play.cpp): what the game reads from its IOP (a play's handle, a sound still
// playing, a stream's status) depends on the IOP's whole history, which the state transfer does not carry; two machines
// that came to the same EE memory by different paths (a guest that loaded its own save) then read different answers.
// - snd989_iop_net_table: the game's IOP's banks (handle, its bytes' hash) and its next bank handle, from the host.
// - snd989_iop_net_reset: on every machine at the same frame (the host after the transfer, the guest after applying it):
//   the banks of the table taken under its handles (found by their bytes; the others unloaded), every sound and voice
//   stopped, the streams (the music) going on from where the host's are, the handles and the clocks from their start, the
//   driver's random numbers from srand(1); the mirror
//   the same by its record. Empty when done, else why not (a bank of the host's not loaded here).
std::vector<uint8_t> snd989_iop_net_table();
std::string snd989_iop_net_reset(const std::vector<uint8_t>& table);

// Host: a place in 5.1 / 7.1 that the game's pan does not give (src/game/ovl/sound.cpp's sound_frame): 1 positional at
// `pan` degrees (a world sound the game plays with pan 0: the stereo mix keeps pan 0), 2 diffuse (an ambience bed at the
// listener), 0 none. Given to both copies (the game's IOP, the RAC1_AUDIO_DUMP's, directly; the mirror by its record);
// only the speakers' output reads it (Synth::Tick's `multi`), never the stereo mix nor anything the game reads.
// - snd989_host_place: a sound playing (the game's handle).
// - snd989_host_place_next: the place of the next play command (0x11) the EE sends. The EE's snd_play_sound calls
//   snd989_host_play_sent for each one, in order; the game's IOP gives the place to the sound that command starts
//   (checked by its bank and sound).
void snd989_host_place(uint32_t handle, int mode, int pan);
// Host: the commands of a room's own pause menu (src/game/net/room_menu.h), while `on`: the world goes on on every machine and
// the game's IOP is part of it, so they leave it as it is. A sound is played by the mirror alone (heard here, its handle one
// of the menu's), a disc read is done, what would pause, stop or change the world's sounds is dropped.
void snd989_menu_commands(bool on);
// Host: this machine's own volume of a group of sounds, as a part of the session's (1: the same): the mirror's only
void snd989_own_volume(uint32_t group, float part);
// Host: a sound bank of the host's own (a 989snd file, as the game's: a level mod's sounds.bnk, src/game/enhance/mod_code.cpp)
// handed to the game's IOP (and the mirror, by its record): its handle (as the game's banks', for the play command's sound
// definitions), 0 when it is not a bank; and unloaded (its sounds stopped)
uint32_t snd989_host_bank_load(const std::vector<uint8_t>& bank);
void snd989_host_bank_unload(uint32_t handle);
void snd989_host_place_next(int mode, int pan);
void snd989_host_play_sent(uint32_t bank, uint32_t sound);

// The host's mirror (see above). Enabled before the first command (snd989_iop_start), when an audio device plays it.
void snd989_mirror_enable();
void snd989_mirror_disable();  // (no device after all: nothing recorded any more, the queue dropped)
bool snd989_mirror_enabled();
// The game's thread, at each vsync after the game's IOP rendered its 800 frames: the commands recorded since the last
// vsync closed by this one. `movie`: the movie's raw samples of these frames (`movie_frames` stereo frames, or none), with
// the gains the game's mix used (movie_hw_audio_add); `game_pcm`: the game's IOP's mix (800 frames), kept only for
// RAC1_IOP_VERIFY.
void snd989_mirror_vsync(const int16_t* movie, int movie_frames, float movie_gl, float movie_gr, const int16_t* game_pcm);
// The audio thread: the vsyncs queued.
int snd989_mirror_queued();
// The audio thread: wait (at most `ms`) for a vsync to be queued; true when one is.
bool snd989_mirror_wait(double ms);
// The audio thread: the commands up to the next queued vsync applied and its 800 frames rendered into `out`; false
// (nothing done) when no vsync is queued.
// `multi`: also the 5.1 / 7.1 output (snd989_iop_render), else nullptr.
bool snd989_mirror_next(int16_t* out, int16_t* multi = nullptr, int channels = 2, float* hp = nullptr, float* hp_multi = nullptr);
// The audio thread: the game's thread is stalled. The commands it already sent applied, then 800 frames rendered by the
// mirror alone, its streams' reader run after them (the IRX's reader reads on whatever the EE does).
void snd989_mirror_alone(int16_t* out, int16_t* multi = nullptr, int channels = 2, float* hp = nullptr, float* hp_multi = nullptr);
// The mirror's counters, printed at exit: vsyncs rendered, frames rendered alone, (RAC1_IOP_VERIFY) vsyncs equal / not
// equal to the game's mix before the first frame alone.
void snd989_mirror_report();
// (testing) the game's IOP's live streams, or the mirror's, as text (snd989_stream_describe)
std::string snd989_streams_describe(bool of_mirror);

}  // namespace rac1

#endif

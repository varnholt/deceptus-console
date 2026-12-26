#ifndef DOS_MIXER_H
#define DOS_MIXER_H
#include "deceptus/song.h"
#include "deceptus/soundcue.h"

/* the DOS port's software mixer: the song's channels and the sound cues as voices, mixed in blocks of
 * MIXER_BLOCK_SAMPLES. it knows no hardware: the Sound Blaster driver (soundblaster.c) asks it for a
 * block whenever the card has played one, so the song keeps time from the card's clock. */

/* the Sound Blaster's 8-bit rate is 1,000,000 / (256 - time constant) Hz; the SB16 is given the same
 * rate, so every card plays the cues and the song at one rate. 16,129 Hz keeps the mixing at a few
 * percent of a 486DX/33 and leaves the cues' and samples' highs mostly intact. */
#define MIXER_TIME_CONSTANT 194
#define MIXER_RATE 16129
/* one block is about 15.9 ms: the card interrupts 63 times a second, and a cue starts at most two
 * blocks after the game asks for it. */
#define MIXER_BLOCK_SAMPLES 256
/* the cues play on voices after the song's; a new cue takes the one started longest ago. */
#define MIXER_EFFECT_VOICES 2

/* the song plays from its start; a null song is silence. */
void mixerStart(const Song* song);
/* switches to another song from its start; the cues play on. */
void mixerPlaySong(const Song* song);
/* starts a cue's samples, made at MIXER_RATE, on an effect voice. */
void mixerPlayEffect(const SoundEffect* effect);
/* advances the song by one block and mixes it: 8-bit unsigned samples (8-bit cards) or 16-bit signed
 * ones (SB16). both are equally loud. */
void mixerBlock8(DeceptusU8* output);
void mixerBlock16(DeceptusI16* output);

#endif

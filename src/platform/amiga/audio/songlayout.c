/* the song player's structures as the 68000 player (song.S) addresses them. tools/build_amiga_opening.py
 * compiles this file to assembler text and keeps its "#define" lines as songlayout.h, so the offsets
 * always come from include/deceptus/song.h as the compiler lays it out. */
#include <stddef.h>
#include "deceptus/song.h"

#define LAYOUT(name, value) __asm__ volatile("\n#define " #name " %c0" : : "n"(value))

/* song.S copies a pattern cell's five fields into the channel in one run. */
typedef char CellFieldsAdjacent[((offsetof(SongChannel, cell_instrument) == offsetof(SongChannel, cell_note) + 1) &&
                                 (offsetof(SongChannel, cell_volume) == offsetof(SongChannel, cell_note) + 2) &&
                                 (offsetof(SongChannel, effect) == offsetof(SongChannel, cell_note) + 3) &&
                                 (offsetof(SongChannel, parameter) == offsetof(SongChannel, cell_note) + 4))
                                   ? 1
                                   : -1];

void songLayout(void)
{
   LAYOUT(SONG_CHANNELS_MAX, SONG_CHANNELS_MAX);
   LAYOUT(SONG_KEYS, SONG_KEYS);
   LAYOUT(SONG_NOTE_OFF, SONG_NOTE_OFF);
   LAYOUT(SONG_VOLUME_MAX, SONG_VOLUME_MAX);
   LAYOUT(SONG_ENVELOPE_SUSTAIN, SONG_ENVELOPE_SUSTAIN);
   LAYOUT(SONG_ENVELOPE_LOOP, SONG_ENVELOPE_LOOP);
   LAYOUT(SONG_FRAME_RATE_SCALE, SONG_FRAME_RATE_SCALE);

   LAYOUT(SAMPLE_SIZE, sizeof(SongSample));
   LAYOUT(SAMPLE_LENGTH, offsetof(SongSample, length));
   LAYOUT(SAMPLE_VOLUME, offsetof(SongSample, volume));
   LAYOUT(SAMPLE_RELATIVE_NOTE, offsetof(SongSample, relative_note));
   LAYOUT(SAMPLE_FINETUNE, offsetof(SongSample, finetune));

   LAYOUT(INSTRUMENT_SIZE, sizeof(SongInstrument));
   LAYOUT(INSTRUMENT_KEYS, offsetof(SongInstrument, keys));
   LAYOUT(INSTRUMENT_FADEOUT, offsetof(SongInstrument, fadeout));
   LAYOUT(ENVELOPE_TICKS, offsetof(SongInstrument, volume.ticks));
   LAYOUT(ENVELOPE_CURVE, offsetof(SongInstrument, volume.curve));
   LAYOUT(ENVELOPE_COUNT, offsetof(SongInstrument, volume.count));
   LAYOUT(ENVELOPE_SUSTAIN, offsetof(SongInstrument, volume.sustain));
   LAYOUT(ENVELOPE_LOOP_START, offsetof(SongInstrument, volume.loop_start));
   LAYOUT(ENVELOPE_LOOP_END, offsetof(SongInstrument, volume.loop_end));
   LAYOUT(ENVELOPE_FLAGS, offsetof(SongInstrument, volume.flags));

   LAYOUT(SONG_ORDERS, offsetof(Song, orders));
   LAYOUT(SONG_PATTERNS, offsetof(Song, patterns));
   LAYOUT(SONG_PATTERN_ROWS, offsetof(Song, pattern_rows));
   LAYOUT(SONG_INSTRUMENTS, offsetof(Song, instruments));
   LAYOUT(SONG_SAMPLES, offsetof(Song, samples));
   LAYOUT(SONG_CHANNEL_COUNT, offsetof(Song, channels));
   LAYOUT(SONG_ORDER_COUNT, offsetof(Song, order_count));
   LAYOUT(SONG_RESTART, offsetof(Song, restart));
   LAYOUT(SONG_SPEED, offsetof(Song, speed));
   LAYOUT(SONG_BPM, offsetof(Song, bpm));
   LAYOUT(SONG_INSTRUMENT_COUNT, offsetof(Song, instrument_count));

   LAYOUT(OUTPUT_SIZE, sizeof(SongOutput));
   LAYOUT(OUTPUT_SAMPLE, offsetof(SongOutput, sample));
   LAYOUT(OUTPUT_OFFSET, offsetof(SongOutput, offset));
   LAYOUT(OUTPUT_FREQUENCY, offsetof(SongOutput, frequency));
   LAYOUT(OUTPUT_VOLUME, offsetof(SongOutput, volume));
   LAYOUT(OUTPUT_STARTED, offsetof(SongOutput, started));

   LAYOUT(CHANNEL_SIZE, sizeof(SongChannel));
   LAYOUT(CHANNEL_INSTRUMENT, offsetof(SongChannel, instrument));
   LAYOUT(CHANNEL_SAMPLE, offsetof(SongChannel, sample));
   LAYOUT(CHANNEL_NOTE, offsetof(SongChannel, note));
   LAYOUT(CHANNEL_CELL_NOTE, offsetof(SongChannel, cell_note));
   LAYOUT(CHANNEL_CELL_INSTRUMENT, offsetof(SongChannel, cell_instrument));
   LAYOUT(CHANNEL_CELL_VOLUME, offsetof(SongChannel, cell_volume));
   LAYOUT(CHANNEL_EFFECT, offsetof(SongChannel, effect));
   LAYOUT(CHANNEL_PARAMETER, offsetof(SongChannel, parameter));
   LAYOUT(CHANNEL_PERIOD, offsetof(SongChannel, period));
   LAYOUT(CHANNEL_TARGET_PERIOD, offsetof(SongChannel, target_period));
   LAYOUT(CHANNEL_VIBRATO_OFFSET, offsetof(SongChannel, vibrato_offset));
   LAYOUT(CHANNEL_OUTPUT_PERIOD, offsetof(SongChannel, output_period));
   LAYOUT(CHANNEL_VOLUME, offsetof(SongChannel, volume));
   LAYOUT(CHANNEL_KEY_ON, offsetof(SongChannel, key_on));
   LAYOUT(CHANNEL_TREMOLO_VOLUME, offsetof(SongChannel, tremolo_volume));
   LAYOUT(CHANNEL_ENVELOPE_TICK, offsetof(SongChannel, envelope_tick));
   LAYOUT(CHANNEL_FADEOUT, offsetof(SongChannel, fadeout));
   LAYOUT(CHANNEL_ENVELOPE_POINT, offsetof(SongChannel, envelope_point));
   LAYOUT(CHANNEL_PORTA_UP, offsetof(SongChannel, porta_up));
   LAYOUT(CHANNEL_PORTA_DOWN, offsetof(SongChannel, porta_down));
   LAYOUT(CHANNEL_PORTA_SPEED, offsetof(SongChannel, porta_speed));
   LAYOUT(CHANNEL_VOLUME_SLIDE, offsetof(SongChannel, volume_slide));
   LAYOUT(CHANNEL_FINE_PORTA_UP, offsetof(SongChannel, fine_porta_up));
   LAYOUT(CHANNEL_FINE_PORTA_DOWN, offsetof(SongChannel, fine_porta_down));
   LAYOUT(CHANNEL_EXTRA_FINE_UP, offsetof(SongChannel, extra_fine_up));
   LAYOUT(CHANNEL_EXTRA_FINE_DOWN, offsetof(SongChannel, extra_fine_down));
   LAYOUT(CHANNEL_FINE_VOLUME_UP, offsetof(SongChannel, fine_volume_up));
   LAYOUT(CHANNEL_FINE_VOLUME_DOWN, offsetof(SongChannel, fine_volume_down));
   LAYOUT(CHANNEL_SAMPLE_OFFSET, offsetof(SongChannel, sample_offset));
   LAYOUT(CHANNEL_RETRIGGER, offsetof(SongChannel, retrigger));
   LAYOUT(CHANNEL_GLOBAL_SLIDE, offsetof(SongChannel, global_slide));
   LAYOUT(CHANNEL_VIBRATO_SPEED, offsetof(SongChannel, vibrato_speed));
   LAYOUT(CHANNEL_VIBRATO_DEPTH, offsetof(SongChannel, vibrato_depth));
   LAYOUT(CHANNEL_VIBRATO_POSITION, offsetof(SongChannel, vibrato_position));
   LAYOUT(CHANNEL_TREMOLO_SPEED, offsetof(SongChannel, tremolo_speed));
   LAYOUT(CHANNEL_TREMOLO_DEPTH, offsetof(SongChannel, tremolo_depth));
   LAYOUT(CHANNEL_TREMOLO_POSITION, offsetof(SongChannel, tremolo_position));
   LAYOUT(CHANNEL_RETRIGGER_TICKS, offsetof(SongChannel, retrigger_ticks));
   LAYOUT(CHANNEL_ARPEGGIO, offsetof(SongChannel, arpeggio));

   LAYOUT(PLAYER_SONG, offsetof(SongPlayer, song));
   LAYOUT(PLAYER_CURSOR, offsetof(SongPlayer, cursor));
   LAYOUT(PLAYER_CHANNELS, offsetof(SongPlayer, channels));
   LAYOUT(PLAYER_OUTPUTS, offsetof(SongPlayer, outputs));
   LAYOUT(PLAYER_TICK_DUE, offsetof(SongPlayer, tick_due));
   LAYOUT(PLAYER_ROW, offsetof(SongPlayer, row));
   LAYOUT(PLAYER_ORDER, offsetof(SongPlayer, order));
   LAYOUT(PLAYER_TICK, offsetof(SongPlayer, tick));
   LAYOUT(PLAYER_SPEED, offsetof(SongPlayer, speed));
   LAYOUT(PLAYER_BPM, offsetof(SongPlayer, bpm));
   LAYOUT(PLAYER_GLOBAL_VOLUME, offsetof(SongPlayer, global_volume));
   LAYOUT(PLAYER_PATTERN_DELAY, offsetof(SongPlayer, pattern_delay));
   LAYOUT(PLAYER_JUMP_ORDER, offsetof(SongPlayer, jump_order));
   LAYOUT(PLAYER_BREAK_ROW, offsetof(SongPlayer, break_row));
   LAYOUT(PLAYER_JUMP, offsetof(SongPlayer, jump));
}

"""Each song of the generated songs.c as the outputs its player leaves after every tick, for the
Mega Drive, whose song interrupt then only reads the changes instead of running the player.

The shared player (src/audio/song.c) runs on the build machine (tools/song_trace.c, built with
clang) until its whole state repeats; the ticks up to there become a stream that loops back to
where the repeat starts, so the cartridge's outputs are the player's, tick for tick, forever.

Songs mostly repeat after their first pass with a few outputs different (a channel's memory from the
pass before); the first pass plays the ticks it shares with the loop from there (TICK_RUN).

Per tick one byte: bits 0-3 the channels that change, bit 4 a new bpm. Then the bpm, then per
changed channel a byte of CHANGE_ flags and the new values in that order, big endian: the sample's
index (NO_SAMPLE for none) when it starts, its four-byte offset when not 0, the frequency's
two-byte index in the song's table, the volume.
"""
import ctypes
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
CHANNELS = 4
CHANGE_START = 1
CHANGE_OFFSET = 2
CHANGE_FREQUENCY = 4
CHANGE_VOLUME = 8
TICK_BPM = 16
# a tick byte with this bit set plays, in place of ticks of its own, a run of the loop's ticks: a
# two-byte tick count and the three-byte offset of the run's first tick from the loop's follow.
TICK_RUN = 128
# the shortest run worth its six bytes.
RUN_MIN = 4
NO_SAMPLE = 255
# songs repeat within a few passes; a song whose state never repeats in this many ticks is an error.
TICK_LIMIT = 60000


class StreamError(RuntimeError):
    pass


def trace_library(generated, folder, clang='clang'):
    compiler = shutil.which(clang)
    if not compiler:
        raise StreamError(f'{clang} not found: the Mega Drive songs are traced on the build machine')
    folder.mkdir(parents=True, exist_ok=True)
    library = folder / ('song_trace' + ('.dll' if sys.platform == 'win32' else '.so'))
    flags = ['-shared', '-O1', '-std=c90', '-w']
    if sys.platform != 'win32':
        flags.append('-fPIC')
    subprocess.run([compiler, *flags, '-I' + str(ROOT / 'include'), '-I' + str(generated),
                    str(ROOT / 'tools/song_trace.c'), str(ROOT / 'src/audio/song.c'), str(generated / 'songs.c'),
                    '-o', str(library)], check=True, stdout=subprocess.DEVNULL)
    return library


def trace(library, track):
    """per tick (channels, bpm): per channel (sample, offset, frequency, volume, started); and the
    first tick of the repeat, which follows the last tick as it followed the tick before it."""
    record_bytes = library.songTraceRecordBytes()
    state_bytes = library.songTraceStateBytes()
    records = ctypes.create_string_buffer(record_bytes * TICK_LIMIT)
    states = ctypes.create_string_buffer(state_bytes * TICK_LIMIT)
    if not library.songTrace(track, TICK_LIMIT, records, states):
        raise StreamError(f'track {track}: no song, or more than {CHANNELS} channels')
    raw_records = records.raw
    raw_states = states.raw
    seen = {}
    ticks = []
    for tick in range(TICK_LIMIT):
        record = raw_records[tick * record_bytes:(tick + 1) * record_bytes]
        channels = []
        for index in range(CHANNELS):
            part = record[index * 12:(index + 1) * 12]
            sample = int.from_bytes(part[0:2], 'little')
            channels.append((None if sample == 65535 else sample, int.from_bytes(part[2:6], 'little'),
                             int.from_bytes(part[6:10], 'little'), part[10], part[11]))
        ticks.append((channels, record[CHANNELS * 12]))
        state = raw_states[tick * state_bytes:(tick + 1) * state_bytes]
        if state in seen:
            # the state after this tick is the one after tick seen[state]: this tick is the repeat's
            # last, and the tick after seen[state] its first.
            return ticks, seen[state] + 1
        seen[state] = tick
    raise StreamError(f'track {track}: the player state does not repeat within {TICK_LIMIT} ticks')


START = ([(None, 0, 0, 0)] * CHANNELS, None)


def after(tick):
    """what a tick leaves for the next one's changes: per channel (sample, offset, frequency,
    volume), and the bpm."""
    channels, bpm = tick
    return [channel[:4] for channel in channels], bpm


def encode(ticks, before, frequencies):
    """the ticks' bytes, and each tick's offset in them; a tick's changes are from the tick before,
    the first's from before, as after() gives it. a frequency is its index in frequencies."""
    previous, bpm = list(before[0]), before[1]
    index_of = {frequency: index for index, frequency in enumerate(frequencies)}
    data = bytearray()
    offsets = []
    for channels, tick_bpm in ticks:
        offsets.append(len(data))
        mask = 0
        body = bytearray()
        if tick_bpm != bpm:
            mask |= TICK_BPM
            body.append(tick_bpm)
            bpm = tick_bpm
        for index, (sample, offset, frequency, volume, started) in enumerate(channels):
            flags = 0
            values = bytearray()
            last = previous[index]
            if started:
                flags |= CHANGE_START
                values.append(NO_SAMPLE if sample is None else sample)
                if offset:
                    flags |= CHANGE_OFFSET
                    values += offset.to_bytes(4, 'big')
            elif (sample, offset) != last[:2]:
                raise StreamError('an output changed its sample without starting it')
            if frequency != last[2]:
                flags |= CHANGE_FREQUENCY
                values += index_of[frequency].to_bytes(2, 'big')
            if volume != last[3]:
                flags |= CHANGE_VOLUME
                values.append(volume)
            if flags:
                mask |= 1 << index
                body.append(flags)
                body += values
            previous[index] = (sample, offset, frequency, volume)
        data.append(mask)
        data += body
    return data, offsets


def encode_song(ticks, loop, bpm, frequencies):
    """the first pass, then the loop: the stream bytes, and the offset of the loop's first tick.
    the loop's first tick follows the last tick as it follows the tick before it (trace), so its
    changes read the same either way. a run of first-pass ticks that match the loop's ticks at the
    same place in the song, with the ticks before them, plays those (TICK_RUN)."""
    start = (START[0], bpm)
    repeat, repeat_offsets = encode(ticks[loop:], after(ticks[loop - 1]) if loop else start, frequencies)
    length = len(ticks) - loop
    same = [(tick >= 1) and (tick + length >= loop) and (ticks[tick] == ticks[tick + length]) and
            (ticks[tick - 1] == ticks[tick - 1 + length]) for tick in range(loop)]
    intro = bytearray()
    tick = 0
    while tick < loop:
        run = 0
        while (tick + run < loop) and same[tick + run] and (run < 65535):
            run += 1
        if run >= RUN_MIN:
            intro.append(TICK_RUN)
            intro += run.to_bytes(2, 'big') + repeat_offsets[tick + length - loop].to_bytes(3, 'big')
            tick += run
            continue
        end = tick + max(run, 1)
        intro += encode(ticks[tick:end], after(ticks[tick - 1]) if tick else start, frequencies)[0]
        tick = end
    return intro + repeat, len(intro)


def check(data, loop_offset, bpm, frequencies, ticks, loop):
    """plays the stream as the cartridge does, twice round the loop, against the traced ticks."""
    outputs = [[None, 0, 0, 0, 0] for _ in range(CHANNELS)]
    cursor = 0
    back = None
    left = 0
    for tick in range(len(ticks) + 2 * (len(ticks) - loop)):
        expected = ticks[tick if tick < len(ticks) else loop + (tick - len(ticks)) % (len(ticks) - loop)]
        if cursor == len(data):
            cursor = loop_offset
        if data[cursor] & TICK_RUN:
            left = int.from_bytes(data[cursor + 1:cursor + 3], 'big')
            back = cursor + 6
            cursor = loop_offset + int.from_bytes(data[cursor + 3:cursor + 6], 'big')
        for output in outputs:
            output[4] = 0
        mask = data[cursor]
        cursor += 1
        if mask & TICK_BPM:
            bpm = data[cursor]
            cursor += 1
        for index in range(CHANNELS):
            if not mask & (1 << index):
                continue
            flags = data[cursor]
            cursor += 1
            output = outputs[index]
            if flags & CHANGE_START:
                output[0] = None if data[cursor] == NO_SAMPLE else data[cursor]
                output[1] = 0
                output[4] = 1
                cursor += 1
                if flags & CHANGE_OFFSET:
                    output[1] = int.from_bytes(data[cursor:cursor + 4], 'big')
                    cursor += 4
            if flags & CHANGE_FREQUENCY:
                output[2] = frequencies[int.from_bytes(data[cursor:cursor + 2], 'big')]
                cursor += 2
            if flags & CHANGE_VOLUME:
                output[3] = data[cursor]
                cursor += 1
        if left:
            left -= 1
            if not left:
                cursor = back
        if [tuple(output) for output in outputs] != list(expected[0]) or bpm != expected[1]:
            raise StreamError(f'the stream differs from the player at tick {tick}')


def c_rows(values, per_row, suffix=''):
    return ['   ' + ', '.join(str(value) + suffix for value in values[start:start + per_row]) + ','
            for start in range(0, len(values), per_row)]


def compile_streams(generated, folder, clang='clang'):
    """writes smd_song_streams.c and smd_song_streams.h into generated; returns the C source's path."""
    library = ctypes.CDLL(str(trace_library(generated, folder, clang)))
    # the tracks' songs, as songs.c lists them in music_songs: 0 or &name.
    listed = re.search(r'music_songs\[MUSIC_TRACK_COUNT\] = \{(.*?)\};', (generated / 'songs.c').read_text(), re.S).group(1)
    songs = [entry.strip().lstrip('&') for entry in listed.split(',') if entry.strip()]
    if len(songs) != library.songTraceTracks():
        raise StreamError('music_songs in songs.c does not list every track')
    source = ['/* generated by tools/song_streams.py; do not edit. */', '#include "smd_song_streams.h"']
    entries = []
    for track, song in enumerate(songs):
        if song == '0' or any(entry.startswith(f'   {{&{song},') for entry in entries):
            continue
        ticks, loop = trace(library, track)
        bpm = library.songTraceBpm(track)
        frequencies = sorted(set(channel[2] for channels, _ in ticks for channel in channels))
        if len(frequencies) > 65536:
            raise StreamError(f'track {track}: more frequencies than two bytes count')
        data, loop_offset = encode_song(ticks, loop, bpm, frequencies)
        check(data, loop_offset, bpm, frequencies, ticks, loop)
        name = f'stream{len(entries)}'
        source += [f'static const DeceptusU8 {name}[{len(data)}] = {{'] + c_rows(list(data), 24) + ['};']
        source += [f'static const DeceptusU32 {name}_frequencies[{len(frequencies)}] = {{'] + c_rows(frequencies, 8, 'UL') + ['};']
        entries.append(f'   {{&{song}, {name}, {name} + {loop_offset}, {name} + {len(data)}, {name}_frequencies, {bpm}}},')
    if not entries:
        entries.append('   {0, 0, 0, 0, 0, 0},')
    source += ['const SmdSongStream smd_song_streams[SMD_SONG_STREAMS] = {'] + entries + ['};']
    header = ['/* generated by tools/song_streams.py; do not edit. */', '#ifndef SMD_SONG_STREAMS_H', '#define SMD_SONG_STREAMS_H',
              '#include "songs.h"', f'#define SMD_SONG_STREAMS {len(entries)}',
              f'#define SMD_SONG_CHANGE_START {CHANGE_START}', f'#define SMD_SONG_CHANGE_OFFSET {CHANGE_OFFSET}',
              f'#define SMD_SONG_CHANGE_FREQUENCY {CHANGE_FREQUENCY}', f'#define SMD_SONG_CHANGE_VOLUME {CHANGE_VOLUME}',
              f'#define SMD_SONG_TICK_BPM {TICK_BPM}', f'#define SMD_SONG_TICK_RUN {TICK_RUN}', f'#define SMD_SONG_NO_SAMPLE {NO_SAMPLE}',
              '/* a song as its outputs per tick (tools/song_streams.py): the stream from data to end, which then',
              '   goes on from loop. its changes give frequencies by their index in frequencies; bpm is the',
              "   song's before its first tick. */",
              'typedef struct SmdSongStream', '{', '   const Song* song;', '   const DeceptusU8 *data, *loop, *end;',
              '   const DeceptusU32* frequencies;', '   DeceptusU8 bpm;', '} SmdSongStream;',
              'extern const SmdSongStream smd_song_streams[SMD_SONG_STREAMS];', '#endif']
    newline = chr(10)
    (generated / 'smd_song_streams.h').write_text(newline.join(header) + newline)
    (generated / 'smd_song_streams.c').write_text(newline.join(source) + newline)
    return generated / 'smd_song_streams.c'

"""Turn content rates stated in real time into per-tick values for a platform's tick rate.

The imports keep durations in seconds or milliseconds, speeds in sub-pixels per second and
accelerations in sub-pixels per second squared; the platform encoders convert them here, like
include/deceptus/tickrate.h does for the C side. Every conversion is written so that at 60 Hz it
gives exactly the per-tick value the simulation was tuned with.
"""
import math

DEFAULT_TICK_HZ = 60
# the tick rates platforms build for: content is checked against each one when it is imported.
SUPPORTED_TICK_RATES = (60, 50, 25)


def acceleration(per_second_squared, tick_hz):
    """Sub-pixels per tick, per tick, for an acceleration in sub-pixels per second squared."""
    return round(per_second_squared / (tick_hz * tick_hz))


def frame_durations(durations_ms, tick_hz):
    """Ticks per frame for frames lasting durations_ms: each frame ends at the first tick at or after its
    end in real time, so rounding never accumulates."""
    result, elapsed, previous = [], 0, 0
    for duration in durations_ms:
        elapsed += duration
        end = -(-elapsed * tick_hz // 1000) if isinstance(elapsed, int) else math.ceil(elapsed * tick_hz / 1000)
        result.append(end - previous)
        previous = end
    return result


def clip_timing(clip, tick_hz):
    """A background clip's (frame_ticks, frame durations) at tick_hz. Clip timing is stated in 1/60 s,
    the source's frame clock: a clip either changes frame every frame_ticks or has a duration per frame.
    Each frame ends at the first tick at or after its end in real time and lasts at least one tick."""
    frame_ticks, durations = clip['frame_ticks'], clip.get('frame_durations', [])
    if not durations and frame_ticks * tick_hz % 60 == 0:
        return frame_ticks * tick_hz // 60, []
    result, end, previous = [], 0, 0
    for duration in durations or [frame_ticks] * clip['frame_count']:
        end += duration
        ticks_end = -(-end * tick_hz // 60)
        result.append(max(1, ticks_end - previous))
        previous = ticks_end
    return frame_ticks, result


def resample_steps(steps, tick_hz):
    """Route input steps recorded as (ticks at 60 Hz, buttons) for tick_hz: each step ends at the tick
    nearest its end in real time, and a step that had ticks keeps at least one, so no press is lost."""
    result, end, previous = [], 0, 0
    for ticks, buttons in steps:
        end += ticks
        length = round(end * tick_hz / 60) - previous
        length = max(1, length) if ticks else 0
        result.append([length, buttons])
        previous += length
    return result

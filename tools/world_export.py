"""Export shared collision and mechanism definitions from the lossless import."""

import json
from pathlib import Path

from PIL import Image

from content import mechanism_timing
from enemies import tick_values
from tick_rate import DEFAULT_TICK_HZ, acceleration, frame_durations
from tiled import collision_grid


def collision_data(source, recipe):
    """Return the lossless simulation grid before any target graphics conversion."""
    source = Path(source)
    solid_image = Image.open(source / "collision.png")
    solid = collision_grid(solid_image, recipe["collision_cell"], recipe["coverage_threshold"])
    one_way = collision_grid(Image.open(source / "one_way.png"), recipe["collision_cell"], threshold=0.125)
    collision = [1 if first else 2 if second else 0 for first, second in zip(solid, one_way)]
    if (source/'water.png').exists():
        water=collision_grid(Image.open(source/'water.png'),recipe['collision_cell'],threshold=0.5)
        collision=[value|(8 if wet else 0) for value,wet in zip(collision,water)]
    columns, rows = solid_image.width // recipe["collision_cell"], solid_image.height // recipe["collision_cell"]
    return bytes(collision), columns, rows


def recipe_tick_hz(recipe):
    """The platform's simulation rate: amiga_recipes and the other platforms' recipes set it."""
    return recipe.get('tick_hz', DEFAULT_TICK_HZ)


def room_tick_values(recipe):
    """The room's player fields (max health, skills, gravity and its fraction, run speed, falling
    gravity and its fraction) and water fields at the recipe's tick rate; no water without rates."""
    rates, tick_hz = recipe.get('player_rates'), recipe_tick_hz(recipe)
    if not rates:
        return [recipe.get('max_health', 0), recipe.get('skills', 0), 0, 0, 0, 0, 0], None
    gravity = acceleration(rates['gravity_256_per_s2'], tick_hz)
    fall_gravity = acceleration(rates['fall_gravity_256_per_s2'], tick_hz)
    player = [recipe.get('max_health', 0), recipe.get('skills', 0), gravity >> 8, gravity & 255,
              round(rates['speed_px_per_second'] / tick_hz * 16), fall_gravity >> 8, fall_gravity & 255]
    water = [round(rates['water_speed_px_per_second'] / tick_hz * 16),
             round(rates['water_rise_px_per_second'] / tick_hz * 16),
             round(rates['water_sink_px_per_second'] / tick_hz * 16),
             round(rates['water_stroke_delay_ms'] * tick_hz / 1000),
             acceleration(rates['water_gravity_per_s2'], tick_hz),
             acceleration(rates['water_stroke_force_per_s2'], tick_hz)]
    splash = frame_durations(rates['splash_durations_ms'], tick_hz)
    if any(not 0 <= value <= 255 for value in player + water + splash):
        raise ValueError(f'player or water rate exceeds its byte at {tick_hz} Hz')
    return player, water + splash


def capped_rope(mechanism, recipe):
    """Bounds and value of a mechanism after the platform's rope node cap, if any.

    A platform may cap grab rope nodes, since the physics cost grows with them. Node k of n rests
    at k / n of the rope height, so fewer nodes would lift the lowest one; the height is stretched
    to keep that node, and the reach of the rope, where the source chain ends."""
    bounds, value = list(mechanism['bounds']), mechanism['value']
    if mechanism['kind'] not in ('DECEPTUS_MECH_GRAB_ROPE', 13) or 'rope_segments_max' not in recipe:
        return bounds, value
    capped = max(2, min(value, recipe['rope_segments_max']))
    if capped < value:
        bounds[3] = round(bounds[3] * (value - 1) * capped / (value * (capped - 1)))
    return bounds, capped


def signed_byte(value):
    return value - 256 if value > 127 else value


def wind_force(mechanism, value, tick_hz):
    """A wind's force at tick_hz. The import states it per 60 Hz tick, added to the velocity every tick: an
    acceleration, so a lower tick rate adds more per tick to push as hard in real time."""
    if mechanism['kind'] not in ('DECEPTUS_MECH_WIND', 9):
        return value
    force_x, force_y = (acceleration(signed_byte(part) * DEFAULT_TICK_HZ * DEFAULT_TICK_HZ, tick_hz)
                        for part in (value & 255, value >> 8))
    if not (-127 <= force_x <= 127 and -127 <= force_y <= 127):
        raise ValueError(f'wind {mechanism["source_id"]}: force exceeds its byte at {tick_hz} Hz')
    return (force_x & 255) | ((force_y & 255) << 8)


def platform_mechanism(mechanism, recipe):
    """A mechanism's bounds and value for the recipe's platform: grab ropes capped, wind at its tick rate."""
    bounds, value = capped_rope(mechanism, recipe)
    return bounds, wind_force(mechanism, value, recipe_tick_hz(recipe))


def export_world(source, output, recipe):
    source, output = Path(source), Path(output)
    output.mkdir(parents=True, exist_ok=True)
    collision, columns, rows = collision_data(source, recipe)
    (output / "collision.bin").write_bytes(bytes(collision))
    lines = ['#include "deceptus/engine.h"', '#include "deceptus/enemies.h"', '', 'static const DeceptusU8 room_collision[] = {']
    lines += ['    ' + ','.join(map(str, collision[offset:offset + columns])) + ','
              for offset in range(0, len(collision), columns)]
    lines += ['};', '']
    mechanisms = json.loads((source / "mechanisms.json").read_text())
    definitions, targets = mechanisms["definitions"], mechanisms["targets"]
    if definitions:
        lines += ['static const DeceptusMechanismDef room_mechanisms[] = {']
        for definition in definitions:
            bounds, value = platform_mechanism(definition, recipe)
            bounds = ', '.join(map(str, bounds))
            lines.append(f"    {{{definition['source_id']}, {{{bounds}}}, {definition['target_first']}, "
                         f"{definition['target_count']}, {value}, {definition['kind']}, "
                         f"{definition['enabled']}, {definition['flags']}}},")
        lines += ['};', '']
    if definitions:
        lines += ['static const DeceptusMechanismTiming room_timings[] = {']
        lines += ['    {' + ', '.join(map(str, mechanism_timing(definition, recipe_tick_hz(recipe)))) + '},' for definition in definitions]
        lines += ['};', '']
    if targets:
        lines += ['static const DeceptusU16 room_targets[] = {' + ', '.join(map(str, targets)) + '};', '']
    enemies = json.loads((source / 'enemies.json').read_text()) if (source / 'enemies.json').exists() else dict(definitions=[], paths=[])
    if enemies['definitions']:
        lines += ['static const DeceptusEnemyDef room_enemies[] = {']
        for enemy in enemies['definitions']:
            enemy = dict(enemy, **tick_values(enemy, recipe_tick_hz(recipe)))
            values = [enemy[key] for key in ('source_id', 'x', 'y', 'path_first', 'path_count', 'time_offset', 'speed', 'acceleration', 'damage', 'period')]
            lines += ['    {' + ', '.join(map(str, values)) + ', {' + ', '.join(map(str, enemy['delays'])) + '}, ' + enemy['kind'] + ', ' + str(enemy['alignment']) + ', {' + ', '.join(map(str, enemy['cycles'])) + '}, ' + str(enemy['animation_fps']) + ', ' + str(enemy['idle_ticks']) + '},']
        lines += ['};', '']
    if enemies['paths']:
        lines += ['static const DeceptusPathPoint room_paths[] = {' + ', '.join('{' + ','.join(map(str, point)) + '}' for point in enemies['paths']) + '};', '']
    player, water = room_tick_values(recipe)
    if water:
        lines += ['static const DeceptusWaterConfiguration room_water = {'+', '.join(map(str,water[:6]))+', {'+','.join(map(str,water[6:]))+'}};']
    coordinates = recipe["spawn"] + recipe["patrol"] + recipe["door"]
    lines += ['const DeceptusRoom deceptus_scene = {', f'    room_collision, {columns}, {rows}, ' + ', '.join(map(str, coordinates)) + ',',
              f"    {'room_mechanisms' if definitions else '0'}, {len(definitions)}, {'room_targets' if targets else '0'}, {len(targets)}, {'room_timings' if definitions else '0'},",
              f"    {'room_enemies' if enemies['definitions'] else '0'}, {len(enemies['definitions'])}, {'room_paths' if enemies['paths'] else '0'}, {len(enemies['paths'])}, {', '.join(map(str, player))}, {'&room_water' if water else '0'}",
              '};', '']
    (output / "room.c").write_text('\n'.join(lines))
    return len(collision)

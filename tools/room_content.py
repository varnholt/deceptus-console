"""Encode portable streamed rooms from the validated lossless content imports."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import struct

from assets import ROOT
from content import mechanism_timing
from enemies import tick_values
from world_export import collision_data, platform_mechanism, room_tick_values, recipe_tick_hz


# one mechanism record: '>H4h3H3B' and its timing (ROOM_MECHANISM_BYTES in roomcontent.c).
TIMING_FORMAT = '>5HBH'
MECHANISM_BYTES = struct.calcsize('>H4h3H3B') + struct.calcsize(TIMING_FORMAT)


def _constants():
    result = {}
    for filename in ('mechanisms.h', 'enemies.h', 'floorspikes.h'):
        source = (ROOT / 'include/deceptus' / filename).read_text()
        for name, value in re.findall(r'^#define ([A-Z][A-Z0-9_]*) (\d+)$', source, re.M):
            result[name] = int(value)
    return result


def scenery_spikes(definitions, targets):
    """The indices of the floor spikes that never change their picture and are drawn in front of the
    player: toggle spikes (neither interval nor trap) that start enabled at their fully extended frame
    and that no mechanism switches. spike tiles carry no properties, so nothing else refers to them."""
    constants = _constants()
    moving = constants['FLOOR_SPIKES_INTERVAL'] | constants['FLOOR_SPIKES_TRAP']
    switched = set(targets)
    return [index for index, mechanism in enumerate(definitions)
            if mechanism['kind'] == 'MECHANISM_FLOOR_SPIKES' and mechanism['enabled']
            and not mechanism['flags'] & moving and mechanism['flags'] & constants['MECHANISM_IN_FRONT']
            and mechanism['value'] % (2 * constants['FLOOR_SPIKES_FRAMES']) == constants['FLOOR_SPIKES_EXTENDED']
            and mechanism['source_id'] not in switched]


def scenery_flags(flags, constants):
    """scenery spikes leave the list of sprites drawn in front of the player: they show none."""
    return (flags & ~constants['MECHANISM_IN_FRONT']) | constants['MECHANISM_IN_SCENERY']


def encode_room(source, recipe):
    """DRM2 has big-endian scalars and no pointers, padding or compiler ABI."""
    source = Path(source)
    constants = _constants()
    collision, columns, rows = collision_data(source, recipe)
    mechanisms = json.loads((source / 'mechanisms.json').read_text())
    enemies_path = source / 'enemies.json'
    enemies = (json.loads(enemies_path.read_text()) if enemies_path.exists()
               else dict(definitions=[], paths=[]))
    definitions, targets = mechanisms['definitions'], mechanisms['targets']
    actors, paths = enemies['definitions'], enemies['paths']
    if not (0 < columns <= 255 and 0 < rows <= 255):
        raise ValueError(f'room exceeds fixed-point coordinates: {columns}x{rows}')
    player, water = room_tick_values(recipe)
    payload = bytearray(struct.pack(
        '>4sHH6h4H8B', b'DRM2', columns, rows,
        *(recipe['spawn'] + recipe['patrol'] + recipe['door']),
        len(definitions), len(targets), len(actors), len(paths),
        *player, bool(water)))
    payload.extend(collision)
    # a port that draws these spikes into its scenery asks for the flag (recipe scenery_spikes).
    scenery = set(scenery_spikes(definitions, targets)) if recipe.get('scenery_spikes') else set()
    for index, mechanism in enumerate(definitions):
        kind = mechanism['kind']
        values = [mechanism[name] for name in ('target_first', 'target_count', 'value')]
        bounds, values[2] = platform_mechanism(mechanism, recipe)
        flags = scenery_flags(mechanism['flags'], constants) if index in scenery else mechanism['flags']
        payload.extend(struct.pack(
            '>H4h3H3B', mechanism['source_id'], *bounds, *values,
            constants[kind] if isinstance(kind, str) else kind, mechanism['enabled'], flags))
        payload.extend(struct.pack(TIMING_FORMAT, *mechanism_timing(mechanism, recipe_tick_hz(recipe))))
    payload.extend(struct.pack(f'>{len(targets)}H', *targets))
    for actor in actors:
        actor = dict(actor, **tick_values(actor, recipe_tick_hz(recipe)))
        payload.extend(struct.pack(
            '>H2h3H2h5H9B',
            *(actor[name] for name in ('source_id', 'x', 'y', 'path_first',
                                      'path_count', 'time_offset', 'speed',
                                      'acceleration', 'damage', 'period')),
            *actor['delays'], constants[actor['kind']], actor['alignment'],
            *actor['cycles'], actor['animation_fps'], actor['idle_ticks']))
    for point in paths:
        payload.extend(struct.pack('>2h', *point))
    if water:
        payload.extend(struct.pack('>26B', *water))
    expected = (36 + len(collision) + len(definitions) * MECHANISM_BYTES + len(targets) * 2
                + len(actors) * 35 + len(paths) * 4 + (26 if water else 0))
    if len(payload) != expected:
        raise ValueError('room encoder layout mismatch')
    return bytes(payload), dict(collision_bytes=len(collision),
                                mechanisms=len(definitions), targets=len(targets),
                                enemies=len(actors), paths=len(paths))


def compile_rooms(recipes, output):
    output = Path(output)
    output.mkdir(parents=True, exist_ok=True)
    rooms = []
    for index, (recipe, source) in enumerate(recipes):
        payload, counts = encode_room(source, recipe)
        filename = f'room{index:02d}.drm'
        (output / filename).write_bytes(payload)
        rooms.append(dict(room=index, file=filename, title=recipe['title'],
                          bytes=len(payload), sha256=hashlib.sha256(payload).hexdigest(),
                          **counts))
    report = dict(format='DRM2', byte_order='big-endian', rooms=rooms,
                  capacities={name: max(room[name] for room in rooms)
                              for name in ('bytes', 'mechanisms', 'targets',
                                           'enemies', 'paths')})
    (output / 'rooms.json').write_text(json.dumps(report, indent=2) + '\n')
    return report


def main():
    from snes_tutorial_assets import ensure_original_imports

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--data', type=Path, default=ROOT / 'assets/game/data')
    parser.add_argument('--output-dir', type=Path,
                        default=ROOT / 'build/amiga-opening/rooms')
    args = parser.parse_args()
    recipes, _ = ensure_original_imports(args.data)
    report = compile_rooms(recipes, args.output_dir)
    print(json.dumps(report['capacities'], indent=2))


if __name__ == '__main__':
    main()

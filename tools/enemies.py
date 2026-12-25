"""Import the native enemy subset from original placements and Lua constants."""
import hashlib
import math
from pathlib import Path
from lua_source import ast, nodes, literal, name_of
from content import map_objects
from content_error import ContentError
from tick_rate import SUPPORTED_TICK_RATES


def source_number(node, values):
    if isinstance(node, nodes.Number):
        return node.n
    if isinstance(node, nodes.Name) and isinstance(values.get(node.id), (int, float)):
        return values[node.id]
    operations = {'MultOp': lambda a, b: a*b, 'AddOp': lambda a, b: a+b,
                  'SubOp': lambda a, b: a-b, 'FloatDivOp': lambda a, b: a/b}
    if type(node).__name__ in operations:
        return operations[type(node).__name__](source_number(node.left, values), source_number(node.right, values))
    if type(node).__name__ == 'UMinusOp':
        return -source_number(node.operand, values)
    raise ValueError('enemy setting is not constant arithmetic')


def source_value(node, values):
    try:
        return literal(node)
    except ValueError:
        if isinstance(node, nodes.Name) and node.id in values:
            return values[node.id]
        return source_number(node, values)


def constants(path):
    tree = ast.parse(Path(path).read_text(encoding='utf-8-sig'))
    result = {}
    for statement in tree.body.body:
        if isinstance(statement, nodes.Assign):
            for target, value in zip(statement.targets, statement.values):
                if isinstance(target, nodes.Name):
                    if isinstance(value, nodes.Table) and target.id in ('properties', 'mConfig'):
                        result[target.id] = {name_of(field.key): source_value(field.value, result) for field in value.fields}
                    else:
                        try:
                            result[target.id] = literal(value)
                        except ValueError:
                            try:
                                result[target.id] = source_number(value, result)
                            except ValueError:
                                pass
        if isinstance(statement, nodes.Function) and name_of(statement.name) == 'initialize':
            for child in statement.body.body:
                if isinstance(child, nodes.Assign):
                    for target, value in zip(child.targets, child.values):
                        if isinstance(target, nodes.Name) and target.id == '_fire_delays':
                            result[target.id] = literal(value)
                if isinstance(child, nodes.Call) and name_of(child.func) == 'addWeapon' and len(child.args) == 5:
                    result['_weapon'] = [name_of(child.args[0])] + [source_number(value, result) for value in child.args[1:]]
    return result


def tick_values(definition, tick_hz):
    """An enemy's per-tick fields at tick_hz: time_offset, speed, acceleration, period, delays and
    idle_ticks. The imports keep them in real time; at 60 Hz these are the values the port was tuned with."""
    rates, kind = definition['rates'], definition['kind']
    if kind == 'DECEPTUS_ORB':
        exact_speed = rates['speed_px_per_second'] / tick_hz * 16
        speed = math.floor(exact_speed)
        fraction = round((exact_speed-speed) * 256)
        if fraction == 256:
            speed += 1
            fraction = 0
        values = dict(time_offset=0, speed=speed, acceleration=fraction, period=0, delays=[0, 0, 0], idle_ticks=0)
    elif kind == 'DECEPTUS_FROG_BLUE':
        speed = rates['speed_px_per_second'] / tick_hz
        phase = speed * 0.05 * rates['wave_speed']
        period = round(rates['period_s'] * tick_hz)
        lifetime = round(rates['lifetime_ms'] * tick_hz / 1000)
        if (not 0 < speed < 8 or not 0 < period < 65000 or not 0 < lifetime <= 1000 or not 0 <= phase < math.pi or
                (rates['sine'] and 2 * rates['wave_strength_px'] * math.sin(phase/2) >= 8)):
            raise ValueError(f'frog {definition["source_id"]}: projectile speed, interval, lifetime or wave step '
                             f'exceeds the fixed-step contract at {tick_hz} Hz')
        values = dict(time_offset=0, speed=round(speed*16), acceleration=0, period=period,
                      delays=[lifetime, round(phase/(2*math.pi)*65536) if rates['sine'] else 0,
                              round(rates['wave_strength_px']*16)], idle_ticks=0)
    else:
        values = dict(time_offset=round(rates['time_offset_s'] * tick_hz),
                      speed=round(rates['speed_px_per_second'] / tick_hz * 16),
                      acceleration=round(rates['acceleration_px_per_second'] * (60 / tick_hz) / tick_hz * 16),
                      period=round(rates['period_s'] * tick_hz),
                      delays=[round(value * tick_hz) for value in rates['delays_s']],
                      idle_ticks=round(rates['idle_s'] * tick_hz))
        if kind == 'DECEPTUS_CANNON_2' and not 0 < values['period'] <= 15 * tick_hz:
            raise ValueError('cannon fire interval exceeds the bounded 15-second animation counter')
    # walkers move in pieces of less than a cell and shots sweep their path in eight steps
    # (src/engine/world.c, src/game/enemies.c), so a step may reach two cells.
    if not 0 < values['speed'] < 256:
        raise ValueError(f'enemy {definition["source_id"]}: speed exceeds the fixed-step contract at {tick_hz} Hz')
    if any(not 0 <= values[key] <= 65534 for key in ('time_offset', 'period')):
        raise ValueError('enemy timer exceeds the 16-bit runtime budget')
    if kind == 'DECEPTUS_RAT' and (not values['acceleration'] or not 0 <= values['idle_ticks'] <= 255):
        raise ValueError('unsupported rat movement or idle timing')
    if any(not 0 <= delay <= 65520 for delay in values['delays']):
        raise ValueError('trap delay exceeds runtime budget')
    return values


# the insect's placement properties (data/templates/enemy_insect.tx); its area is the rectangle.
INSECT_PROPERTIES = ('script', 'sprite', 'damage', 'speed', 'walk_duration_min_ms', 'walk_duration_max_ms',
                     'rest_duration_min_ms', 'rest_duration_max_ms', 'z')
# the colour options: sprite sheets with the layout of insect.png.
INSECT_SHEETS = {'data/sprites/insect.png': 'insect', 'data/sprites/insect-blue.png': 'insect-blue'}
# include/deceptus/insect.h: times in 1/16 tick, speeds in 1/256 sub-pixel per tick.
INSECT_TIME_ONE = 16
INSECT_SPEED_ONE = 16 * 256


def insect_settings(data, recipe, obj, tick_hz):
    """The InsectSettings of include/deceptus/insect.h for one placement at tick_hz, with its sprite sheet.
    The original ignores invalid numbers; the port refuses them."""
    left, top = recipe['crop_pixels'][:2]
    settings = obj['properties']
    unknown = sorted(set(settings) - set(INSECT_PROPERTIES))
    if unknown:
        raise ContentError.at(f'insect: unknown properties {", ".join(unknown)}', recipe, obj,
                              fix='remove them; the insect reads only ' + ', '.join(INSECT_PROPERTIES))
    if obj['rotation'] or obj['shape'] != 'rectangle' or obj['width'] <= 0 or obj['height'] <= 0:
        raise ContentError.at('insect: needs an unrotated rectangle for its area', recipe, obj,
                              fix='draw the area the insect roams as a rectangle')
    values = constants(Path(data) / 'scripts/enemies/insect.lua')
    config = values['mConfig']
    sprite = settings.get('sprite', values['properties']['sprite'])
    if sprite not in INSECT_SHEETS or not (Path(data).parent / sprite).exists():
        raise ContentError.at(f'insect: unknown sprite sheet {sprite}', recipe, obj,
                              fix='use one of ' + ', '.join(INSECT_SHEETS))
    if settings.get('damage', values['properties']['damage']) != 0:
        raise ContentError.at('insect: contact damage is not ported', recipe, obj, fix='set damage to 0')
    numbers = {key: settings.get(key, config[key]) for key in config if key.endswith('_ms') or key == 'speed'}
    for key, number in numbers.items():
        if isinstance(number, bool) or not isinstance(number, (int, float)) or not 0 < number < math.inf:
            raise ContentError.at(f'insect: {key} must be a positive number', recipe, obj, fix=f'set {key} above 0')

    def duration_range(name):
        minimum, maximum = sorted((numbers[f'{name}_duration_min_ms'], numbers[f'{name}_duration_max_ms']))
        times = [max(1, round(value * tick_hz * INSECT_TIME_ONE / 1000)) for value in (minimum, maximum)]
        if times[1] > 0xFFFE:
            raise ContentError.at(f'insect: {name} durations exceed the 16-bit time budget at {tick_hz} Hz', recipe, obj,
                                  fix=f'keep {name}_duration_max_ms below {0xFFFE * 1000 // (tick_hz * INSECT_TIME_ONE)}')
        return times

    axis_speed = round(numbers['speed'] * INSECT_SPEED_ONE / tick_hz)
    diagonal_speed = round(numbers['speed'] * INSECT_SPEED_ONE / tick_hz / math.sqrt(2))
    if not 0 < diagonal_speed <= axis_speed <= 0xFFFF:
        raise ContentError.at(f'insect: speed exceeds the fixed-step range at {tick_hz} Hz', recipe, obj,
                              fix=f'keep speed below {0xFFFF * tick_hz // INSECT_SPEED_ONE} pixels per second')
    # inset by half a frame so the whole sprite stays inside the rectangle, as the source does.
    padding_x, padding_y = (min(12, size / 2) for size in (obj['width'], obj['height']))
    bounds = [round((obj['x'] - left + padding_x) * 16), round((obj['y'] - top + padding_y) * 16),
              round((obj['x'] - left + obj['width'] - padding_x) * 16),
              round((obj['y'] - top + obj['height'] - padding_y) * 16)]
    walk, rest = duration_range('walk'), duration_range('rest')
    return dict(left=bounds[0], top=bounds[1], right=bounds[2], bottom=bounds[3], axis_speed=axis_speed,
                diagonal_speed=diagonal_speed, walk_minimum=walk[0], walk_maximum=walk[1], rest_minimum=rest[0],
                rest_maximum=rest[1], sheet=INSECT_SHEETS[sprite])


# the anglerfish's placement properties (angler.lua): its rectangle's top edge is the water surface.
ANGLER_PROPERTIES = ('script', 'pools', 'drop')
# include/deceptus/angler.h
ANGLER_POOL_LIMIT = 8
# without pools the rectangle is one pool at least this wide, as the source does.
ANGLER_MINIMUM_POOL_WIDTH_PX = 48


def angler_pools(recipe, obj):
    """The pools in level pixels, sorted: the property "x0-x1,x0-x1,...". The original skips what it
    cannot read; the port refuses it."""
    text = obj['properties'].get('pools')
    if text is None:
        return [(obj['x'], obj['x'] + max(obj['width'], ANGLER_MINIMUM_POOL_WIDTH_PX))]
    pools = []
    for entry in str(text).split(','):
        bounds = [part.strip() for part in entry.split('-')]
        if len(bounds) != 2 or not all(part.isdigit() for part in bounds) or int(bounds[0]) >= int(bounds[1]):
            raise ContentError.at(f'angler: cannot read pool "{entry.strip()}"', recipe, obj,
                                  fix='write pools as left-right level pixel ranges, e.g. "9264-9336,9432-9504"')
        pools.append((int(bounds[0]), int(bounds[1])))
    pools.sort()
    if len(pools) > ANGLER_POOL_LIMIT:
        raise ContentError.at(f'angler: {len(pools)} pools; the port holds {ANGLER_POOL_LIMIT}', recipe, obj,
                              fix=f'use at most {ANGLER_POOL_LIMIT} pools')
    if any(right > next_left for (_, right), (next_left, _) in zip(pools, pools[1:])):
        raise ContentError.at('angler: pools overlap', recipe, obj, fix='keep stone between the pools')
    return pools


def angler_settings(recipe, obj, extras):
    """The AnglerSettings of include/deceptus/angler.h for one placement, in room sub-pixels, with
    the extra it drops. extras: the map's extras by name."""
    left, top = recipe['crop_pixels'][:2]
    unknown = sorted(set(obj['properties']) - set(ANGLER_PROPERTIES))
    if unknown:
        raise ContentError.at(f'angler: unknown properties {", ".join(unknown)}', recipe, obj,
                              fix='remove them; the anglerfish reads only ' + ', '.join(ANGLER_PROPERTIES))
    if obj['rotation'] or obj['shape'] != 'rectangle' or obj['width'] <= 0 or obj['height'] <= 0:
        raise ContentError.at('angler: needs an unrotated rectangle whose top edge lies on the water', recipe, obj,
                              fix='draw the fish\'s area as a rectangle over the pools')
    drop = obj['properties'].get('drop')
    if drop is not None and not (drop in extras and extras[drop]['properties'].get('spawn_required') is True):
        raise ContentError.at(f'angler: drop {drop} is no extra that waits to be spawned', recipe, obj,
                              fix='name an extra with spawn_required set, or remove drop')
    pools = [[round((pool_left - left) * 16), round((pool_right - left) * 16)] for pool_left, pool_right in angler_pools(recipe, obj)]
    return dict(left=round((obj['x'] - left) * 16), surface_y=round((obj['y'] - top) * 16), pools=pools, drop=drop)


def crop_enemies(data, recipe):
    left, top, width, height = recipe['crop_pixels']
    _, objects = map_objects(Path(data) / recipe['map'])
    definitions, unsupported, paths, hashes = [], [], [], {}
    for obj in objects:
        if obj['group'] != 'enemies' or not (left <= obj['x'] < left + width and top <= obj['y'] < top + height):
            continue
        script = obj['properties'].get('script')
        if script == 'insect.lua':
            width, height = recipe['crop_pixels'][2:]
            area = [insect_settings(data, recipe, obj, tick_hz) for tick_hz in SUPPORTED_TICK_RATES][0]
            inside = 0 <= area['left'] and 0 <= area['top'] and area['right'] <= width * 16 and area['bottom'] <= height * 16
            unsupported.append(dict(id=obj['id'], script=script, reason=(
                'insect: shared behaviour only (src/game/enemies/insect.c); console sprites and room wiring are not added'
                if inside else 'insect area leaves loaded room')))
            continue
        if script == 'angler.lua':
            extras = {item['name']: item for item in objects if item['group'] == 'extras'}
            settings = angler_settings(recipe, obj, extras)
            room_width, room_height = (size * 16 for size in recipe['crop_pixels'][2:])
            inside = (0 <= settings['surface_y'] < room_height and
                      all(0 <= pool_left and pool_right <= room_width for pool_left, pool_right in settings['pools']))
            unsupported.append(dict(id=obj['id'], script=script, reason=(
                'angler: shared fight only (src/game/enemies/angler.c); console sprites, orbs, fight music and room wiring '
                'are not added' if inside else 'angler pools leave loaded room')))
            continue
        if script not in ('rat.lua', 'arrowtrap_2.lua', 'blob_2.lua', 'cannon_2.lua', 'orb.lua', 'frog_blue.lua') or obj['rotation']:
            unsupported.append(dict(id=obj['id'], script=script, reason='enemy behavior not ported'))
            continue
        if script=='blob_2.lua' and any(key in obj['properties'] for key in ('gravity_scale','jump_height_px','jump_interval_ms')):
            unsupported.append(dict(id=obj['id'],script=script,reason='blob jump/drop variant not ported'));continue
        path = Path(data) / 'scripts/enemies' / script
        values = constants(path)
        hashes[script] = hashlib.sha256(path.read_bytes()).hexdigest()
        props = values['properties']
        first = len(paths)
        if script == 'orb.lua':
            if not obj['properties'].get('generate_path'):
                unsupported.append(dict(id=obj['id'], script=script, reason='orb requires original generated collision contour'))
                continue
            from enemy_paths import generated_orb_path
            try:
                generated, contour_hashes = generated_orb_path(data, recipe['map'], obj)
            except ValueError as error:
                unsupported.append(dict(id=obj['id'], script=script, reason=str(error)))
                continue
            points = [[x-left, y-top] for x, y in generated]
            if len(points) > 8 or any(not (0 <= x < width and 0 <= y < height) for x, y in points):
                unsupported.append(dict(id=obj['id'], script=script, reason='generated orb contour exceeds room/path bounds'))
                continue
            paths.extend(points)
            hashes.update(contour_hashes)
            definitions.append(dict(source_id=obj['id'], kind='DECEPTUS_ORB', x=int(obj['x'])-left,
                y=int(obj['y'])-top, path_first=first, path_count=len(points), alignment=0,
                damage=int(props['damage']), cycles=[0]*5,
                animation_fps=int(obj['properties'].get('animation_speed', values['mAnimSpeed'])),
                rates=dict(speed_px_per_second=192 * 0.2 * float(obj['properties'].get('speed', 1.0)))))
            continue
        if script == 'frog_blue.lua':
            settings = obj['properties']
            alignment = {'left': 0, 'right': 1}.get(settings.get('alignment', 'left'))
            orb_path = settings.get('orb_path', values['DEFAULT_ORB_PATH'])
            wave_strength = float(settings.get('wave_strength', values['DEFAULT_WAVE_STRENGTH_PX']))
            collision = int(settings.get('orb_collision_size', values['DEFAULT_ORB_COLLISION_SIZE_PX']))
            if (alignment is None or orb_path not in ('straight', 'sine') or not 1 <= collision <= 64 or
                    not 0 <= wave_strength <= 64):
                raise ContentError.at('unsupported frog projectile settings', recipe, obj,
                                      fix='use orb_path straight or sine with the source collision and wave ranges')
            definitions.append(dict(source_id=obj['id'], kind='DECEPTUS_FROG_BLUE', x=int(obj['x'])-left,
                y=int(obj['y'])-top, path_first=first, path_count=0, alignment=alignment,
                damage=int(props['damage']), cycles=[collision, int(orb_path == 'sine'), 0, 0, 0],
                animation_fps=int(settings.get('idle_anim_speed', values['_idle_anim_speed'])),
                rates=dict(speed_px_per_second=float(settings.get('orb_speed', values['DEFAULT_FIREBALL_SPEED'])),
                           wave_speed=float(settings.get('wave_speed', values['DEFAULT_WAVE_SPEED'])),
                           wave_strength_px=wave_strength, sine=orb_path == 'sine',
                           period_s=float(settings.get('attack_interval', values['DEFAULT_ATTACK_INTERVAL'])),
                           lifetime_ms=float(settings.get('orb_lifetime', values['DEFAULT_ORB_LIFETIME'])))))
            continue
        raw_path = [int(field.strip()) * 24 for field in obj['properties'].get('path', '').split(',') if field.strip()]
        if len(raw_path) % 2:
            raise ValueError(f'enemy {obj["id"]}: patrol path needs x/y pairs')
        if len(raw_path) == 2:
            raw_path = [int(obj['x']), int(obj['y'])] + raw_path
        if script in ('rat.lua','blob_2.lua') and not raw_path:
            raise ValueError(f'rat {obj["id"]}: no authored patrol path')
        points = [[x-left, y-top] for x, y in zip(raw_path[::2], raw_path[1::2])]
        if any(not (0 <= x < width and 0 <= y < height) for x, y in points):
            unsupported.append(dict(id=obj['id'], script=script, reason='patrol path leaves loaded room'))
            continue
        paths.extend(points)
        if len(paths) - first > 8:
            raise ValueError('enemy patrol exceeds eight points')
        cannon = script == 'cannon_2.lua'
        alignment = {'left': 0, 'right': 1, 'down': 2, 'up': 3}.get(obj['properties'].get('alignment', 'left' if cannon else 'right'))
        if alignment is None:
            raise ContentError.at('invalid enemy alignment', recipe, obj, fix='set alignment to left, right, down or up')
        rat = script == 'rat.lua'
        blob = script == 'blob_2.lua'
        patrol = rat or blob
        if cannon:
            weapon = values.get('_weapon')
            if not weapon or weapon[0] != 'WeaponType.Gun' or weapon[1:] != [1000, 60, 0.0, 0.2] or alignment > 1:
                raise ContentError.at('cannon: unsupported gun parameters or alignment', recipe, obj,
                                      fix='use alignment left or right with the source cannon_2.lua gun')
        # source gun applies an impulse to a density-1 circle of radius 0.2m; the port reads a patrol's
        # acceleration_ground as a speed change per 1/60 s.
        definitions.append(dict(source_id=obj['id'], kind='DECEPTUS_RAT' if rat else 'DECEPTUS_BLOB_2' if blob else 'DECEPTUS_CANNON_2' if cannon else 'DECEPTUS_ARROW_TRAP',
            x=int(obj['x'])-left, y=int(obj['y'])-top, path_first=first, path_count=len(paths)-first,
            alignment=alignment, damage=int(props['damage'] if patrol else weapon[2] if cannon else 60),
            cycles=([values[k] for k in ('SPRITE_COUNT_IDLE','SPRITE_COUNT_LEFT','SPRITE_COUNT_RIGHT','SPRITE_COUNT_DEATH','IDLE_CYCLE_COUNT')] if blob else values.get('CYCLE_LENGTHS', [0]*5)),
            animation_fps=16 if cannon else int(values.get('ANIMATION_SPEED', 20)),
            rates=dict(time_offset_s=float(obj['properties'].get('time_offset_s', 0)),
                       speed_px_per_second=(values['mSpeed'] / (math.pi * weapon[4] ** 2) * 48 if cannon else
                                            (props['velocity_walk_max'] if patrol else values['_speed'] * 5) * 48),
                       acceleration_px_per_second=props.get('acceleration_ground', 0) * 48,
                       period_s=(float(obj['properties'].get('fire_interval_s', values['mFireInterval'])) if cannon else
                                 0 if patrol else values['_fire_interval']),
                       delays_s=[0, 0, 0] if patrol or cannon else values['_fire_delays'],
                       idle_s=values.get('DELAY_BETWEEN_IDLE_FRAMES', 0))))
    for definition in definitions:
        variable_fps = definition['kind'] in ('DECEPTUS_ORB', 'DECEPTUS_FROG_BLUE')
        if ((variable_fps and not 1 <= definition['animation_fps'] <= 60) or
                (not variable_fps and definition['animation_fps'] != (16 if definition['kind'] == 'DECEPTUS_CANNON_2' else 20))):
            raise ValueError('enemy animation exceeds the supported fixed-step contract')
        if any(not 0 <= definition[key] <= 65534 for key in ('source_id', 'damage')):
            raise ValueError('enemy property exceeds the 16-bit runtime budget')
        for tick_hz in SUPPORTED_TICK_RATES:
            tick_values(definition, tick_hz)
    if len(definitions) > 8 or len(paths) > 64:
        raise ContentError.at(f'room has {len(definitions)} enemies and {len(paths)} path points; the budget is 8 and 64', recipe,
                              fix='remove enemies or path points from this room')
    ignored = [dict(id=obj['id'], script=obj['properties']['script'],
                    reason='Room::deserialize does not execute room script properties; only enemy-group objects spawn Lua nodes')
               for obj in objects if obj['group'] == 'rooms' and obj['properties'].get('script') and
               obj['x'] < left + width and obj['x'] + obj['width'] > left and
               obj['y'] < top + height and obj['y'] + obj['height'] > top]
    return dict(definitions=definitions, paths=paths, unsupported=unsupported, source_hashes=hashes,
                ignored_room_scripts=ignored)

"""Build the prison tutorial from source rooms, dialogue, items and native bindings."""
import argparse
import json
from pathlib import Path
import re
import textwrap

from assets import ROOT
from content import map_objects
from campaign_assets import compile_campaign
from tutorial_ui import TutorialUI
from menu_assets import compile_menu
from tutorial_progression import extend_rooms, extend_actions, extra_portals, room_bindings, validate_source


def room_has_thunderstorm(objects, crop):
    """whether the source weather object 'thunderstorm' (thunderstormoverlay.cpp) covers part of the room."""
    left, top, width, height = crop
    return any(item['group'] == 'weather' and item['name'] == 'thunderstorm' and
               item['x'] < left + width and item['x'] + item['width'] > left and
               item['y'] < top + height and item['y'] + item['height'] > top for item in objects)


# the original's footstep surfaces (data/config/footsteps.json), as soundcue.h numbers them.
FOOTSTEP_SURFACES = {'stone': 0, 'grass': 1}


def room_music(data, room_maps):
    """The tracks the rooms' levels play (tools/level_music.py), numbered as music_assets numbers them:
    dict(menu, levels=[(default track, zone or None)], room_levels=[level index per room])."""
    from level_music import MENU_TRACK, level_music
    from music_assets import track_number
    levels, keys, room_levels = [], [], []
    for room_map in room_maps:
        key = Path(room_map).parent.name
        if key not in keys:
            configuration = level_music(Path(data) / key, Path(data) / room_map)
            zones = configuration['zones'] if configuration else []
            if len(zones) > 1:
                raise ValueError(f'{key}: the consoles follow one music zone per level, not {len(zones)}')
            zone = dict(zones[0], track=track_number(zones[0]['track'])) if zones else None
            keys.append(key)
            levels.append((track_number(configuration['default_track']) if configuration else 0, zone))
        room_levels.append(keys.index(key))
    return dict(menu=track_number(MENU_TRACK), levels=levels, room_levels=room_levels)


def room_music_fields(music, room):
    level = music['room_levels'][room]
    track, zone = music['levels'][level]
    return f'{track}, ' + (f'&tutorial_music_zone_{level}' if zone else '0')


def footstep_surface(data, map_path):
    """The surface a level's footsteps sound on: its level.json's, else the configured default."""
    level = Path(data) / Path(map_path).parent / 'level.json'
    surface = json.loads(level.read_text()).get('footstep_surface') if level.exists() else None
    surface = surface or json.loads((Path(data) / 'config/footsteps.json').read_text())['default_surface']
    return FOOTSTEP_SURFACES[surface]


def compile_tutorial(data, reuse_assets=False):
    validate_source(data)
    _, objects = map_objects(data / 'level-catacombs/catacombs.tmx')
    by_id = {item['id']: item for item in objects}
    base = json.loads((ROOT / 'assets/rooms/gba-cell.json').read_text())
    physics = json.loads((data / 'config/physics.json').read_text())['PhysicsConfiguration']
    # rates in real time; world_export.room_tick_values converts them for the platform's tick rate.
    # native fixed-step tuning: approximately 78px held jump, with a shorter tap jump (gravity in
    # 1/256 sub-pixel per second squared: 3 and 4 sub-pixels per tick and tick at 60 Hz).
    base['import_water'] = True
    splash=json.loads((data/'sprites/animations.json').read_text())['player_water_splash']
    if splash['sprite_count']!=20:raise ValueError('water splash frame budget changed')
    base['player_rates'] = dict(
        gravity_256_per_s2=3*256*3600, fall_gravity_256_per_s2=4*256*3600,
        speed_px_per_second=physics['player_speed_max_run']*48,
        water_speed_px_per_second=physics['player_speed_max_water']*48,
        water_rise_px_per_second=-physics['player_in_water_linear_velocity_y_clamp_min']*48,
        water_sink_px_per_second=physics['player_in_water_linear_velocity_y_clamp_max']*48,
        water_stroke_delay_ms=physics['player_in_water_time_to_allow_jump_button_ms'],
        # sub-pixels per tick and tick at 60 Hz, in sub-pixels per second squared.
        water_gravity_per_s2=2*3600, water_stroke_force_per_s2=4*3600,
        splash_durations_ms=splash['frame_durations'])
    ids = [311,105,312,582,514,324,9,3,4,18,6,7,11]
    names = ['THE CELL','LOWER CELLS','CROSSROADS','UPPER CELLS','THE CELLAR',"GUARDS' OFFICE",'MAIN HALL','ALTAR OF THE BLIND OWL','CLOCKWORK ANTECHAMBER','THE LOOP','THE SEWERS',"FOOL'S LEDGE",'MINES ANTECHAMBER']
    spawns = [[370,312],[100,336],[100,576],[720,288],[680,288],[100,288],[408,32],[128,408],[69,384],[46,264],[47,624],[46,360],[620,312]]
    room_maps = ['level-catacombs/catacombs.tmx'] * len(ids)
    extend_rooms(ids, names, spawns, room_maps)
    object_sets = {}
    for map_name in set(room_maps):
        object_sets[map_name] = map_objects(data / map_name)[1]
    stages = []
    for index, source_id in enumerate(ids):
        room_objects = object_sets[room_maps[index]]
        room = next(item for item in room_objects if item['id'] == source_id)
        recipe = dict(base)
        recipe['map'] = room_maps[index]
        recipe.update(crop_pixels=[int(room[key]) for key in ('x','y','width','height')], spawn=spawns[index],
                      title=names[index],skills=1)
        if index == 1:
            recipe['scenery_variants'] = [dict(name='monk',actors=[573],forbidden_flags=16)]
        if index == 2:
            recipe['native_links'] = {'lever_spike_01': ';'.join(f'ct-crossroads-block{i}' for i in (9,10,11,12,13,14,1,2,3,4))}
        if index == 4:
            recipe['scenery_variants'] = [dict(name='locker_key',extras=['locker_key'],forbidden_flags=2)]
        if index == 5:
            recipe['scenery_variants'] = [dict(name='open_locker_with_handle',image_layers=['locker_open'],extras=['handle'],required_flags=1,forbidden_flags=4),
                                          dict(name='open_locker_empty',image_layers=['locker_open'],required_flags=5)]
        if index in (6,10):
            water_recipe = json.loads((ROOT / 'assets/rooms/gba-water.json').read_text())
            recipe['visual_layers'] = water_recipe['visual_layers']
            recipe['bake_water'] = True
        # these source layers carry the full artwork below the one-way floor lip.
        for name in ('level_solid_onesided','level_soild_onesided_dec','decoration-f2'):
            if name not in recipe['visual_layers']:
                recipe['visual_layers'] = list(recipe['visual_layers']) + [name]
        # source foam tiles are entry splashes, never an ambient looping layer.
        recipe['visual_layers']=[name for name in recipe['visual_layers'] if name!='water-foam']
        from tutorial_progression import configure_room
        configure_room(index, recipe, data)
        if index == 7:
            recipe['tile_animations']=[dict(name='shrine_column',layers=['bg4'],source_bounds=[3000,2952,24,96])]
        if index == 8:
            recipe['skills'] = 1
        import xml.etree.ElementTree as ET
        layers = ET.parse(data / recipe['map']).getroot().iter('layer')
        recipe['foreground_layers'] = [layer.get('name') for layer in layers if layer.get('name') in recipe['visual_layers']
            and layer.get('name') not in ('water-base-1',)
            and any(field.get('name')=='z' and int(field.get('value'))>20 for field in layer.findall('properties/property'))]
        stages.append(dict(room_recipe=recipe,title=names[index],instruction='',hint1='',hint2='',goal=[0,0,1,1]))
    compile_campaign(data,dict(stages=stages),scene='tutorial',reuse_assets=reuse_assets)
    output = ROOT / 'assets/generated/gba'
    header = (output/'gba_assets.h').read_text().replace('#endif', '#include "deceptus/adventure.h"\nextern const DeceptusAdventureDef gba_tutorial_definition;\n#endif')
    (output/'gba_assets.h').write_text(header)
    lines = ['#include "gba_assets.h"']
    ui=TutorialUI(data)
    # data bindings reference source identities; no artwork or dialogue is maintained here.
    interactions = [
        [dict(id=645)],
        [dict(id=574, bounds_id=573, set_flags=16, forbidden_flags=16,automatic=1),
         dict(id=877,bounds_id=581,cost_item=2,set_flags=8,forbidden_flags=8,effect=1,mechanism_id=581, text=['The lever handle is fitted.']),
         dict(id=877,bounds_id=581,forbidden_flags=8),dict(id=581,required_flags=8)],
        [dict(id=909)],
        [dict(id=644),dict(id=643)],
        [dict(id=1719,bounds_id=1385,grant_item=1,set_flags=2,forbidden_flags=2),dict(id=885),dict(id=813,automatic=1,set_flags=32,forbidden_flags=32)],
        [dict(id=18258,bounds_id=580,grant_item=2,set_flags=4,required_flags=1,forbidden_flags=4),
         dict(id=1433,bounds_id=1432,cost_item=1,set_flags=1,forbidden_flags=1),
         dict(id=1357,bounds_id=1432,forbidden_flags=1),dict(id=1433,bounds_id=1432,required_flags=1)],
        [dict(id=1569,bounds_id=945,automatic=60,effect=128,set_flags=64,forbidden_flags=64)],[],[],[dict(id=113)],[],[],[]
    ]
    extend_actions(interactions)
    report = []
    for room_index, actions in enumerate(interactions):
        objects = object_sets[room_maps[room_index]]
        by_id = {item['id']: item for item in objects}
        serialized = []
        origin = stages[room_index]['room_recipe']['crop_pixels'][:2]
        for index, action in enumerate(actions):
            obj = by_id[action['id']]
            bounds_obj = by_id[action.get('bounds_id',action['id'])]
            if 'spawned_by' in action:
                # a chest's spawned extra lies at the chest's spawn offset (treasurechest.cpp).
                chest = by_id[action['spawned_by']]['properties']
                bounds_obj = dict(bounds_obj, x=bounds_obj['x']+float(chest.get('spawn_offset_x',0)),
                                  y=bounds_obj['y']+float(chest.get('spawn_offset_y',0)))
            if 'bounds' in action:
                bounds_obj = dict(bounds_obj, **dict(zip(('x','y','width','height'),action['bounds'])))
            texts = action.get('text') or [value for key,value in sorted(obj['properties'].items()) if re.fullmatch(r'\d\d',key)]
            pages = []
            for text in texts:
                text = re.sub(r'\[/?color[^\]]*\]', '', text).replace('<br>', ' ').replace('[br]', ' ').replace('<player>','prisoner')
                pages += ui.wrap_pages(' '.join(text.split()))
            label = f'tutorial_pages_{room_index}_{index}'
            first_page=len(ui.resources)
            for page_index,page in enumerate(pages):
                ui.bubble(page,obj['properties'].get('01_background_color','#ff101ad4'),page_index+1<len(pages))
            if pages:
                lines.append('static const char *const ' + label + '[] = {' + ','.join(json.dumps(text,ensure_ascii=True) for text in pages) + '};')
            else: label='0'
            nearby=[item for item in objects if item['group']=='interaction_help' and
                    item['x'] < bounds_obj['x']+max(1,bounds_obj['width']) and item['x']+max(1,item['width'])>bounds_obj['x'] and
                    item['y'] < bounds_obj['y']+max(1,bounds_obj['height']) and item['y']+max(1,item['height'])>bounds_obj['y']]
            help_obj=nearby[0] if nearby else None
            help_props=help_obj['properties'] if help_obj else {}
            cue_label=action['cue'] if 'cue' in action else 'Take' if action.get('grant_item') else 'Use' if action.get('cost_item') else 'Operate' if obj['group']=='levers' else help_props.get('text_0',help_props.get('text','Talk' if obj['id'] in (643,644) else 'Examine'))
            cue_animation='use' if action.get('cost_item') or obj['group']=='levers' else help_props.get('animation','examine')
            cue=ui.cue(cue_label,cue_animation)
            anchor=[round(help_obj['x']+help_props.get('offset_x_px',0)-origin[0]),round(help_obj['y']+help_props.get('offset_y_px',0)-origin[1])] if help_obj else [round(bounds_obj['x']+bounds_obj['width']/2-origin[0]),round(bounds_obj['y']-16-origin[1])]
            ui.presentation(f'tutorial_actions_{room_index}[{index}]',first_page,cue,anchor)
            bounds = [round(bounds_obj['x']-origin[0]),round(bounds_obj['y']-origin[1]),round(bounds_obj['width']),round(bounds_obj['height'])]
            # generous interaction reach around the authored object, without changing artwork.
            bounds[0] -= 12; bounds[1] -= 8; bounds[2] += 24; bounds[3] += 16
            serialized.append('    {'+str(obj['id'])+', {'+','.join(map(str,bounds))+'}, '+label+', '+','.join(str(action.get(key,0)) for key in ('required_flags','forbidden_flags','set_flags','mechanism_id'))+', '+str(len(pages))+', '+','.join(str(action.get(key,0)) for key in ('cost_item','grant_item','effect','automatic','locks_controls'))+'},')
            report.append(dict(room=room_index,source_map=room_maps[room_index],source_id=obj['id'],bounds_source=bounds_obj['id'],pages=len(pages),
                               **{key: action[key] for key in ('required_flags','forbidden_flags','set_flags','mechanism_id','cost_item','grant_item','effect','automatic') if key in action}))
        if serialized:
            lines += [f'static const DeceptusInteraction tutorial_actions_{room_index}[] = {{',*serialized,'};']
    # portals are automatic at the real shared room edges. intervals are world coordinates.
    links = [(0,1,2,2592,2688),(1,0,1,2592,2688),(1,2,2,2496,2616),(2,1,1,2496,2616),
             (2,3,1,2136,2256),(3,2,2,2136,2256),(3,4,1,2136,2256),(4,3,2,2136,2256),
             (2,5,2,2064,2256),(5,2,1,2064,2256),(1,6,3,2016,2088),
             (6,7,2,3048,3168),(7,6,1,3048,3168),(7,8,2,3048,3168),(8,7,1,3048,3168),
             (8,9,2,2880,3000),(9,8,1,2880,3000),(9,10,2,2880,3000),(10,9,1,2880,3000),(2,11,2,2496,2616),(11,2,1,2496,2616),(6,12,1,3048,3168),(12,6,2,3048,3168)]
    arrival_ids = [528,527,521,522,515,516,588,587,517,518,None,525,526,531,532,533,534,535,536,520,519,1677,1678]
    by_id = {item['id']: item for item in object_sets['level-catacombs/catacombs.tmx']}
    counts = []
    for index, source_id in enumerate(ids):
        origin = stages[index]['room_recipe']['crop_pixels']
        portals = []
        for link_index,(source,destination,direction,minimum,maximum) in enumerate(links):
            if source != index: continue
            target = stages[destination]['room_recipe']['crop_pixels']
            if direction == 3:
                bounds = [minimum-origin[0],origin[3]-8,maximum-minimum,24]
            else:
                reverse_index = next(i for i, link in enumerate(links) if link[0] == destination and link[1] == source)
                entry = by_id[arrival_ids[reverse_index]]
                bounds = [round(entry['x']-origin[0]),minimum-origin[1],round(entry['width']),maximum-minimum]
            arrival = by_id[arrival_ids[link_index]]['properties'] if arrival_ids[link_index] else None
            spawn = [int(arrival['start_position_x_px'])-target[0], (int(arrival['start_position_y_px'])+9)//8*8-target[1],1] if arrival else [0,0,0]
            portals.append('    {{'+','.join(map(str,bounds))+'}, '+','.join(map(str,[origin[0]-target[0],origin[1]-target[1],destination,direction]+spawn))+'},')
        portals += extra_portals(index, stages, object_sets)
        if portals:
            lines += [f'static const DeceptusPortal tutorial_portals_{index}[] = {{',*portals,'};']
        counts.append(len(portals))
    bindings = room_bindings()
    for room_index, values in bindings.items():
        lines += [f'static const DeceptusAdventureBinding tutorial_bindings_{room_index}[] = {{',
                  *['    {'+','.join(map(str,value))+'},' for value in values], '};']
    from tutorial_progression import STORM_FLAGS
    music = room_music(data, room_maps)
    for level, (_, zone) in enumerate(music['levels']):
        if zone:
            lines += [f'static const DeceptusU16 tutorial_music_checkpoints_{level}[] = {{' + ','.join(map(str, zone['checkpoints'])) + '};',
                      f'static const DeceptusMusicZone tutorial_music_zone_{level} = {{tutorial_music_checkpoints_{level}, '
                      f'{zone["sensor_id"]}, {len(zone["checkpoints"])}, {zone["track"]}}};']
    lines += ['static const DeceptusAdventureRoom tutorial_rooms[] = {']
    for index,actions in enumerate(interactions):
        storm = STORM_FLAGS if room_has_thunderstorm(object_sets[room_maps[index]], stages[index]['room_recipe']['crop_pixels']) else 0
        footsteps = footstep_surface(data, room_maps[index])
        lines.append('    {'+(f'tutorial_portals_{index}' if counts[index] else '0')+', '+(f'tutorial_actions_{index}' if actions else '0')+f', {counts[index]}, {len(actions)}, '+(f'tutorial_bindings_{index}' if index in bindings else '0')+f', {len(bindings.get(index, []))}, {storm}, {footsteps}, '+room_music_fields(music, index)+'},')
    source_items=json.loads((data/'sprites/inventory_items.json').read_text())
    item_names=['']+[source_items[key]['title'] for key in ('locker_key','handle','gems','solar_seal','headtorch','sword')]+['Red Key']
    lines += ['};','static const char *const tutorial_items[] = {'+','.join(json.dumps(name) for name in item_names)+'};',
              'const DeceptusAdventureDef gba_tutorial_definition = {&gba_campaign_definition,tutorial_rooms,tutorial_items,7,'
              f'{music["menu"]}}};']
    with (output/'room.c').open('a') as handle:
        handle.write('\n'.join(lines)+'\n'+ui.finish(output))
    compile_menu(data,output)
    (output/'tutorial.json').write_text(json.dumps(dict(source_rooms=ids,source_maps=room_maps,interactions=report,portals=links,
        extra_portals={index:extra_portals(index,stages,object_sets) for index in range(len(stages))},
        unsupported_objects={index:json.loads((ROOT/'assets/source/campaign'/f'area{index}'/'gba/mechanisms.json').read_text())['unsupported_objects'] for index in range(len(stages))},
        limitations=['crossroads and cannon levers toggle source groups immediately; camera cutscenes not ported',
                     'monk uses the source idle pose; appear/kneel cutscene not ported',
                     'complete water/progression fidelity, unported enemy variants and later scripts remain unsupported',
                     'headtorch switches on when acquired; inventory equipment toggling not ported',
                     'graveyard image backgrounds are baked at an authored static phase; parallax and sound remain unsupported',
                     'sinkhole collision, the controls lock while it trembles and the return shaft are ported; camera shake, debris and hard landing cutscene remain unsupported',
                     'ruby pickup dialogue appears immediately; original thunder/message presentation delay not ported']),indent=2)+'\n')


if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--data',type=Path,default=ROOT / 'assets/game/data')
    parser.add_argument('--reuse-room-assets',action='store_true',help='reuse only rooms with matching source, converter and recipe digests')
    args=parser.parse_args()
    compile_tutorial(args.data,reuse_assets=args.reuse_room_assets)

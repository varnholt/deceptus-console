from pathlib import Path
import json
import sys
import unittest
from unittest.mock import patch
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from enemies import angler_settings, constants, crop_enemies, insect_settings, tick_values
from content_error import ContentError
ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / 'assets/game/data'

class EnemyImportTests(unittest.TestCase):
    def test_rat_settings_are_read_from_the_original_lua(self):
        if not DATA.exists(): self.skipTest('original checkout is required')
        values = constants(DATA / 'scripts/enemies/rat.lua')
        self.assertEqual(values['properties']['damage'], 0)
        self.assertEqual(values['properties']['sprite'], 'data/sprites/rat.png')
        self.assertEqual(values['CYCLE_LENGTHS'], [7, 7, 5, 7, 3])
        result = crop_enemies(DATA, json.loads((ROOT / 'assets/rooms/gba-cell.json').read_text()))
        definition = result['definitions'][0]
        self.assertEqual((definition['source_id'], definition['kind']), (111, 'DECEPTUS_RAT'))
        ticks = tick_values(definition, 60)
        self.assertEqual((ticks['speed'], ticks['acceleration']), (10, 1))
        self.assertEqual(result['paths'], [[374, 302], [504, 288]])

    def test_arrow_timing_comes_from_source_initialization(self):
        if not DATA.exists(): self.skipTest('original checkout is required')
        result = crop_enemies(DATA, json.loads((ROOT / 'assets/rooms/gba-preview.json').read_text()))
        definition = next(item for item in result['definitions'] if item['source_id']==1059)
        self.assertEqual(definition['source_id'], 1059)
        ticks = tick_values(definition, 60)
        self.assertEqual(ticks['delays'], [60, 75, 90])
        self.assertEqual((ticks['period'], ticks['speed'], definition['damage']), (180, 96, 60))
        self.assertTrue(any(item['id'] == 1049 and 'leaves loaded room' in item['reason'] for item in result['unsupported']))
        self.assertTrue(any(item['kind'] == 'DECEPTUS_BLOB_2' for item in result['definitions']))

    def test_unsupported_enemies_are_reported(self):
        obj = dict(id=20, group='enemies', x=10, y=10, rotation=0, properties={'script': 'unported.lua'})
        with patch('enemies.map_objects', return_value=(None, [obj])):
            result = crop_enemies(DATA, dict(map='unused', crop_pixels=[0,0,256,224]))
        self.assertFalse(result['definitions'])
        self.assertEqual(result['unsupported'][0]['script'], 'unported.lua')

    def test_cannon_gun_and_timing_are_read_from_source(self):
        if not DATA.exists(): self.skipTest('original checkout is required')
        settings = constants(DATA / 'scripts/enemies/cannon_2.lua')
        self.assertEqual(settings['_weapon'], ['WeaponType.Gun', 1000, 60, 0.0, 0.2])
        self.assertEqual((settings['SPRITE_WIDTH_PX'], settings['SPRITE_HEIGHT_PX']), (144, 72))
        obj = dict(id=493, group='enemies', x=100, y=80, rotation=0,
                   properties={'script': 'cannon_2.lua', 'alignment': 'right',
                               'time_offset_s': 0.5, 'fire_interval_s': 4})
        with patch('enemies.map_objects', return_value=(None, [obj])):
            result = crop_enemies(DATA, dict(map='unused', crop_pixels=[0,0,256,224]))
        self.assertFalse(result['unsupported'])
        cannon = result['definitions'][0]
        ticks = tick_values(cannon, 60)
        self.assertEqual((cannon['kind'], ticks['speed'], cannon['damage']), ('DECEPTUS_CANNON_2', 102, 60))
        self.assertEqual((cannon['alignment'], ticks['period'], ticks['time_offset'], cannon['animation_fps']),
                         (1, 240, 30, 16))
        obj['properties']['alignment'] = 'down'
        with patch('enemies.map_objects', return_value=(None, [obj])):
            with self.assertRaisesRegex(ValueError, 'unsupported gun parameters or alignment'):
                crop_enemies(DATA, dict(map='unused', crop_pixels=[0,0,256,224]))

    def test_sealed_cells_use_real_contour_and_blue_frog_settings(self):
        if not DATA.exists(): self.skipTest('original checkout is required')
        result = crop_enemies(DATA, dict(map='level-catacombs/catacombs.tmx', crop_pixels=[96,1536,648,816]))
        self.assertEqual([(enemy['source_id'], enemy['kind']) for enemy in result['definitions']],
                         [(1396, 'DECEPTUS_ORB'), (1721, 'DECEPTUS_FROG_BLUE')])
        self.assertEqual(result['paths'], [[372,516], [372,420], [228,420], [228,516]])
        orb, frog = result['definitions']
        orb_ticks, frog_ticks = tick_values(orb, 60), tick_values(frog, 60)
        self.assertEqual((orb_ticks['speed'], orb_ticks['acceleration'], orb['animation_fps']), (20,123,20))
        self.assertEqual((frog_ticks['period'], frog_ticks['speed'], frog_ticks['delays'], frog['cycles'][:2]),
                         (300,48,[240,1252,320],[10,1]))
        self.assertEqual([enemy['id'] for enemy in result['unsupported']], [1397,1638,1639])
        self.assertTrue(all('no original physics contour' in enemy['reason'] for enemy in result['unsupported']))
        self.assertEqual(result['ignored_room_scripts'][0]['script'], 'bat_guard.lua')
        self.assertIn('layer_level_solid.obj', result['source_hashes'])

    def insect(self, **properties):
        return dict(id=30, group='enemies', name='', x=40, y=24, width=96, height=72, rotation=0, shape='rectangle',
                    properties=dict(script='insect.lua', **properties))

    def test_insect_settings_follow_the_source_defaults(self):
        recipe = dict(map='unused', crop_pixels=[16, 8, 256, 224])
        settings = insect_settings(DATA, recipe, self.insect(), 60)
        self.assertEqual((settings['left'], settings['top'], settings['right'], settings['bottom']),
                         (36*16, 28*16, 108*16, 76*16))
        self.assertEqual((settings['axis_speed'], settings['diagonal_speed']), (819, 579))
        self.assertEqual((settings['walk_minimum'], settings['walk_maximum'], settings['rest_minimum'], settings['rest_maximum']),
                         (960, 1920, 2880, 3840))
        self.assertEqual(settings['sheet'], 'insect')
        blue = insect_settings(DATA, recipe, self.insect(sprite='data/sprites/insect-blue.png', speed=8,
                                                         walk_duration_min_ms=1000, walk_duration_max_ms=500), 50)
        self.assertEqual((blue['sheet'], blue['axis_speed'], blue['walk_minimum'], blue['walk_maximum']),
                         ('insect-blue', 655, 400, 800))

    def test_insect_is_reported_until_consoles_draw_it(self):
        with patch('enemies.map_objects', return_value=(None, [self.insect()])):
            result = crop_enemies(DATA, dict(map='unused', crop_pixels=[0, 0, 256, 224]))
        self.assertFalse(result['definitions'])
        self.assertIn('console sprites and room wiring are not added', result['unsupported'][0]['reason'])
        with patch('enemies.map_objects', return_value=(None, [self.insect()])):
            result = crop_enemies(DATA, dict(map='unused', crop_pixels=[0, 0, 120, 224]))
        self.assertEqual(result['unsupported'][0]['reason'], 'insect area leaves loaded room')

    def test_insect_refuses_what_the_port_cannot_show(self):
        recipe = dict(map='unused', crop_pixels=[0, 0, 256, 224])
        for properties, message in ((dict(region_width_px=48), 'unknown properties region_width_px'),
                                    (dict(sprite='data/sprites/insect-red.png'), 'unknown sprite sheet'),
                                    (dict(damage=1), 'contact damage is not ported'),
                                    (dict(speed=0), 'speed must be a positive number'),
                                    (dict(rest_duration_max_ms=-1), 'rest_duration_max_ms must be a positive number'),
                                    (dict(speed=2000), 'speed exceeds the fixed-step range')):
            with self.subTest(properties=properties), self.assertRaisesRegex(ContentError, message):
                insect_settings(DATA, recipe, self.insect(**properties), 60)

    def angler(self, **properties):
        return dict(id=40, group='enemies', name='angler', x=1000, y=300, width=576, height=96, rotation=0, shape='rectangle',
                    properties=dict(script='angler.lua', **properties))

    def wetsuit(self, spawn_required=True):
        return dict(id=41, group='extras', name='wetsuit', x=1200, y=310, width=39, height=31, rotation=0, shape='rectangle',
                    properties=dict(spawn_required=spawn_required))

    def test_angler_settings_follow_the_placement(self):
        recipe = dict(map='unused', crop_pixels=[900, 100, 800, 400])
        settings = angler_settings(recipe, self.angler(pools='1336-1408, 1000-1072', drop='wetsuit'),
                                   dict(wetsuit=self.wetsuit()))
        self.assertEqual((settings['left'], settings['surface_y']), (100*16, 200*16))
        self.assertEqual(settings['pools'], [[100*16, 172*16], [436*16, 508*16]])
        self.assertEqual(settings['drop'], 'wetsuit')
        self.assertEqual(angler_settings(recipe, self.angler(), {})['pools'], [[100*16, 676*16]])

    def test_angler_is_reported_until_consoles_draw_it(self):
        angler = self.angler(pools='1000-1072,1168-1240', drop='wetsuit')
        with patch('enemies.map_objects', return_value=(None, [angler, self.wetsuit()])):
            result = crop_enemies(DATA, dict(map='unused', crop_pixels=[900, 100, 800, 400]))
        self.assertFalse(result['definitions'])
        self.assertIn('orbs, fight music and room wiring are not added', result['unsupported'][0]['reason'])
        with patch('enemies.map_objects', return_value=(None, [angler, self.wetsuit()])):
            result = crop_enemies(DATA, dict(map='unused', crop_pixels=[900, 100, 300, 400]))
        self.assertEqual(result['unsupported'][0]['reason'], 'angler pools leave loaded room')

    def test_angler_refuses_what_the_port_cannot_read(self):
        recipe = dict(map='unused', crop_pixels=[900, 100, 800, 400])
        extras = dict(wetsuit=self.wetsuit(), lamp=self.wetsuit(spawn_required=False))
        for properties, message in ((dict(wake='true'), 'unknown properties wake'),
                                    (dict(pools='1000-1072,abc'), 'cannot read pool "abc"'),
                                    (dict(pools='1072-1000'), 'cannot read pool'),
                                    (dict(pools='1000-1100,1090-1200'), 'pools overlap'),
                                    (dict(pools=','.join(f'{1000 + 20*i}-{1010 + 20*i}' for i in range(9))), '9 pools'),
                                    (dict(drop='lamp'), 'drop lamp is no extra'),
                                    (dict(drop='key'), 'drop key is no extra')):
            with self.subTest(properties=properties), self.assertRaisesRegex(ContentError, message):
                angler_settings(recipe, self.angler(**properties), extras)
        with self.assertRaisesRegex(ContentError, 'unrotated rectangle'):
            angler_settings(recipe, dict(self.angler(), rotation=90), extras)

if __name__ == '__main__': unittest.main()

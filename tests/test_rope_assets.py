"""Native-pixel rope strand and original hanging-pose resource checks."""
from pathlib import Path
import json
import sys
import unittest
from PIL import Image
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from rope_assets import compile_rope
from headtorch_assets import compile_headtorch

ROOT=Path(__file__).resolve().parents[1]
DATA=ROOT / 'assets/game/data'


@unittest.skipUnless((DATA/'sprites/ropes.png').exists(),'original rope artwork required')
class SourceRopeAssetsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder=ROOT/'build/tests/rope-artwork'
        cls.report=compile_rope(DATA,cls.folder)
        cls.headtorch=compile_headtorch(DATA,cls.folder)

    def test_slices_copy_original_pixels_with_only_transparent_rotation_padding(self):
        atlas=Image.open(self.folder/'rope-segments.png').convert('RGBA')
        original=Image.open(DATA/'sprites/ropes.png').convert('RGBA')
        self.assertEqual(atlas.size,(144,16))
        for index,spec in enumerate(self.report['slices']):
            x,y,w,h=spec['source_rect'];px,py=spec['placement']
            frame=atlas.crop((index*16,0,index*16+16,16))
            self.assertEqual(frame.crop((px,py,px+w,py+h)).tobytes(),original.crop((x,y,x+w,y+h)).tobytes())
            for row in range(16):
                for column in range(16):
                    if not(px<=column<px+w and py<=row<py+h):
                        self.assertEqual(frame.getpixel((column,row))[3],0)
        self.assertFalse(self.report['resampling'])
        self.assertFalse(self.report['dithering'])

    def test_native_width_single_knot_and_tail_heights_cover_original_rope(self):
        slices=self.report['slices']
        self.assertEqual(slices[0]['source_rect'],[0,0,7,16])
        self.assertEqual([piece['height'] for piece in slices],[16,1,2,3,4,5,6,7,8])
        self.assertTrue(all(piece['source_rect'][1]==16 for piece in slices[1:]))
        # the authored234px rope is covered by one knot,27full native strips and2tail pixels.
        self.assertEqual(slices[0]['height']+27*slices[8]['height']+slices[2]['height'],234)
        self.assertLessEqual(1+27+1,32)

    def test_climb_frames_are_body_and_over_rope_layer_moved_onto_the_rope(self):
        frames=self.report['player_frames']
        self.assertEqual(len(frames),32)
        animations=json.loads((DATA/'sprites/animations.json').read_text())
        player=Image.open(DATA/'sprites/player.png').convert('RGBA')
        sheet=Image.open(self.folder/'player-rope.png').convert('RGBA')
        names=['player_rope_hang_r','player_rope_hang_l','player_rope_hang_sword_r','player_rope_hang_sword_l']
        for index,frame in enumerate(frames):
            name=names[index//8]
            self.assertEqual(frame['animation'],name)
            self.assertEqual(frame['source_frame'],index%8)
            self.assertEqual(frame['origin'],[36,48])
            # the glove (the frame's hand anchor) lands on the rope column, 36.
            hand_x=animations[name]['anchors']['hand'][0][0]
            self.assertLessEqual(abs(hand_x+frame['shift']-36),0.5)
            expected=Image.new('RGBA',(72,48))
            hands=name.replace('_sword','').replace('player_rope_hang','player_rope_hang_hands')
            for layer in (name,hands):
                x,y=animations[layer]['frame_offset']
                expected.alpha_composite(player.crop((x+frame['source_frame']*72,y,x+frame['source_frame']*72+72,y+48)))
            moved=Image.new('RGBA',(72,48));moved.paste(expected,(frame['shift'],0))
            x,y,w,h=frame['source_rect']
            self.assertEqual(sheet.crop((x,y,x+w,y+h)).tobytes(),moved.tobytes())

    def test_headtorch_has_no_helmet_on_the_rope_like_the_original(self):
        poses=self.headtorch['rope']
        self.assertEqual(len(poses),32)
        self.assertTrue(all(pose[3]==0 for pose in poses))
        self.assertIn('gba_headtorch_rope[32]',(self.folder/'gba_headtorch_resources.h').read_text())


if __name__=='__main__':unittest.main()

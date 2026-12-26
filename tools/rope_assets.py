"""Convert original rope strand slices and the source rope climb animation."""
import hashlib
import json
from pathlib import Path
import re
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
LINKS_SHEET = 'rope-links.png'


def header_define(name):
    header = (ROOT / 'include/deceptus/ropelink.h').read_text()
    return int(re.search(rf'^#define {name} (\d+)$', header, re.M).group(1))


LINK_ANGLES = header_define('ROPE_LINK_ANGLES')
LINK_CELL = header_define('ROPE_LINK_CELL')
LINK_LENGTH = header_define('ROPE_LINK_LENGTH')
KNOT_LENGTH = header_define('ROPE_KNOT_LENGTH')
KNOT_PIN = header_define('ROPE_KNOT_PIN')
LINK_IMAGES = LINK_ANGLES + 1
# rope.cpp's strand: the knot in its first 16 rows, then the plain strand; the 2px strand runs down
# columns 2 and 3 of the 7px texture.
STRAND_CENTRE_X = 3


def compile_rope_links(texture, output, link_length=LINK_LENGTH):
    """One row of LINK_CELL cells: a plain link turned from pointing left through hanging down to
    pointing right, then the knot hanging straight with its pinned row at the cell's centre, where
    the anchor is (ropelink.h). Links are a pixel longer than the rope between their points, so
    neighbouring pieces meet. A build drawing longer links passes their length (its ROPE_LINK_LENGTH)."""
    if link_length > LINK_CELL - 4:
        raise ValueError(f'a {link_length}px rope link does not fit its {LINK_CELL}px cell')
    centre = LINK_CELL // 2
    if not 0 <= KNOT_PIN <= centre or KNOT_LENGTH - KNOT_PIN > centre:
        raise ValueError(f'a knot pinned at row {KNOT_PIN} does not fit its {LINK_CELL}px cell')
    link = texture.crop((0, KNOT_LENGTH, 7, KNOT_LENGTH + link_length + 2))
    sheet = Image.new('RGBA', (LINK_CELL * LINK_IMAGES, LINK_CELL))
    cell = Image.new('RGBA', (LINK_CELL, LINK_CELL))
    cell.alpha_composite(link, (centre - STRAND_CENTRE_X, centre - link.height // 2))
    step = 180 / (LINK_ANGLES - 1)
    for index in range(LINK_ANGLES):
        turned = cell.rotate(-90 + index * step, resample=Image.Resampling.NEAREST, center=(centre, centre))
        sheet.alpha_composite(turned, (index * LINK_CELL, 0))
    knot = texture.crop((0, 0, 7, KNOT_LENGTH))
    sheet.alpha_composite(knot, (LINK_ANGLES * LINK_CELL + centre - STRAND_CENTRE_X, centre - KNOT_PIN))
    sheet.save(Path(output) / LINKS_SHEET)


# rope climb frames (animations.json player_rope_hang_*): four rows of eight frames on PLAYER_SHEET, the
# normal climb facing right and left, then the climb with the sword on his back facing right and left.
PLAYER_SHEET = 'player-rope.png'
PLAYER_FRAME_SIZE = (72, 48)
PLAYER_CLIMB_FRAMES = 8
PLAYER_ROPE_CYCLES = (('player_rope_hang_r', 'player_rope_hang_hands_r'),
                      ('player_rope_hang_l', 'player_rope_hang_hands_l'),
                      ('player_rope_hang_sword_r', 'player_rope_hang_hands_r'),
                      ('player_rope_hang_sword_l', 'player_rope_hang_hands_l'))
# the consoles hang the rope at the middle of the frame (the frame's origin column, 36); the original
# hangs it from the frame's hand anchor. each frame moves sideways so the glove sits on the rope.
PLAYER_ROPE_COLUMN = 36


def player_rope_frames(data, output=None):
    """The climb frames: body with the layer drawn over the rope (both arms, the near leg) on top,
    moved so the hand anchor is on the rope column. Writes PLAYER_SHEET to `output` when given."""
    data=Path(data)
    animations=json.loads((data/'sprites/animations.json').read_text())
    player=Image.open(data/'sprites/player.png').convert('RGBA')
    width,height=PLAYER_FRAME_SIZE
    sheet=Image.new('RGBA',(width*PLAYER_CLIMB_FRAMES,height*len(PLAYER_ROPE_CYCLES)))
    frames=[]
    for row,(body_name,hands_name) in enumerate(PLAYER_ROPE_CYCLES):
        body,hands=animations[body_name],animations[hands_name]
        for animation in (body,hands):
            if (animation['frame_size']!=[width,height] or animation['origin']!=[36,48] or
                    animation['sprite_count']!=PLAYER_CLIMB_FRAMES):
                raise ValueError('source rope climb cycle changed; review the native climb frames')
        hand_x=body['anchors']['hand'][0][0]
        shift=int(PLAYER_ROPE_COLUMN-hand_x+0.5)
        for index in range(PLAYER_CLIMB_FRAMES):
            frame=Image.new('RGBA',(width,height))
            for animation in (body,hands):
                x,y=animation['frame_offset']
                frame.alpha_composite(player.crop((x+index*width,y,x+(index+1)*width,y+height)))
            moved=Image.new('RGBA',(width,height))
            moved.paste(frame,(shift,0))
            if frame.getchannel('A').getbbox()[0] + shift < 0 or frame.getchannel('A').getbbox()[2] + shift > width:
                raise ValueError('rope climb frame moved out of its cell')
            sheet.paste(moved,(index*width,row*height))
            frames.append(dict(animation=body_name,source_frame=index,shift=shift,
                               source_rect=[index*width,row*height,width,height],origin=[36,48]))
    if output is not None:
        sheet.save(Path(output)/PLAYER_SHEET)
    return frames


def compile_rope(data, output, link_length=LINK_LENGTH):
    data,output=Path(data),Path(output)
    output.mkdir(parents=True,exist_ok=True)
    source_cpp=data.parent/'src/game/mechanisms/rope.cpp'
    compact=re.sub(r'\s+','',source_cpp.read_text())
    if 'sf::IntRect{{0,0},{7,141}}' not in compact:
        raise ValueError('source rope strand atlas changed; review the native slices')
    player_cpp=data.parent/'src/game/player/playeranimation.cpp'
    if 'returndata._points_right?_rope_hang_r:_rope_hang_l;' not in re.sub(r'\s+','',player_cpp.read_text()):
        raise ValueError('source hanging animation changed; review the native pose mapping')
    source=data/'sprites/ropes.png'
    texture=Image.open(source).convert('RGBA')
    # retain the authored knot once, then repeat the untouched native plain strand.
    slices=[dict(source_rect=[0,0,7,16],placement=[4,0],height=16)]
    slices += [dict(source_rect=[0,16,7,height],placement=[4,4],height=height) for height in range(1,9)]
    atlas=Image.new('RGBA',(16*len(slices),16))
    for index,spec in enumerate(slices):
        x,y,width,height=spec['source_rect']
        atlas.paste(texture.crop((x,y,x+width,y+height)),(index*16+spec['placement'][0],spec['placement'][1]))
    atlas.save(output/'rope-segments.png')
    compile_rope_links(texture, output, link_length)
    player=player_rope_frames(data,output)
    lines=['/* original native-width rope slices; padding is for rotation, never scaled artwork. */',
           '#ifndef GBA_ROPE_RESOURCES_H','#define GBA_ROPE_RESOURCES_H',
           '#define GBA_ROPE_NATIVE_WIDTH 7',
           'static const DeceptusU8 gba_rope_slice_heights[9] = {16,1,2,3,4,5,6,7,8};',
           'static const DeceptusU8 gba_rope_slice_tops[9] = {0,4,4,4,4,4,4,4,4};',
           '#endif']
    (output/'gba_rope_resources.h').write_text('\n'.join(lines)+'\n')
    paths=[source,data/'sprites/player.png',data/'sprites/animations.json',source_cpp,
           data.parent/'src/game/mechanisms/rope.h',data.parent/'src/game/mechanisms/grabrope.cpp',
           data.parent/'src/game/mechanisms/grabrope.h',player_cpp]
    report=dict(native_width=7,atlas_size=list(atlas.size),slices=slices,player_frames=player,
                source_hashes={path.relative_to(data.parent).as_posix():hashlib.sha256(path.read_bytes()).hexdigest() for path in paths},
                resampling=False,dithering=False,
                limitations=['native plain strand is tiled rather than stretching the original 141px texture over arbitrary rope lengths',
                             'pieces are pre-turned in 11.25 degree steps (rope-links.png); not a full GPU triangle-strip rope renderer',
                             f'the knot hangs straight over the anchor, also its {KNOT_LENGTH - KNOT_PIN} rows below the pinned row, which the original turns with the rope'])
    (output/'rope.json').write_text(json.dumps(report,indent=2)+'\n')
    return report

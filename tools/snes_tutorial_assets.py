"""Build native-size SNES opening assets from validated lossless source imports.

The shared simulation tables may be reused; target-reduced GBA pixels are never read.
"""
import argparse
import functools
from concurrent.futures import ProcessPoolExecutor
import hashlib
import json
import math
from pathlib import Path
import re
import struct

import numpy as np
from PIL import Image
from assets import ROOT, planar4
from campaign_assets import asset_identity, validate_room_assets
from palettes import banked_background, palette_rgb555
import storm_sky
from pixel_font import NativePixelFont
from snes_tile_slots import fix_room
from source_sprites import ACTOR_FRAMES, shared_sprite_count, sprite_families, sprite_resource_count
from world_export import export_world

CHUNK_BYTES=32768


def planar2(tile):
    values=np.asarray(tile,dtype=np.uint8)
    result=bytearray()
    for row in values:
        for plane in range(2):
            result.append(sum(((int(value)>>plane)&1)<<(7-index) for index,value in enumerate(row)))
    return bytes(result)


class BinaryWriter:
    def __init__(self,output):
        self.output=Path(output)
        self.sections=['.include "hdr.asm"']
        self.externs=[]
        self.tables=[]
        self.total=0

    def binary(self,label,payload):
        path=self.output/(label+'.bin');path.write_bytes(payload)
        self.sections += [f'.section "{label}_section" superfree',label+':',f'.incbin "{path.as_posix()}"','.ends']
        self.externs.append('extern const DeceptusU8 '+label+'[];')
        self.total+=len(payload)
        return label

    def blob(self,label,payload):
        labels=[]
        for index,start in enumerate(range(0,len(payload),CHUNK_BYTES)):
            labels.append(self.binary(label+'_'+str(index),payload[start:start+CHUNK_BYTES]))
        if not labels:
            labels.append(self.binary(label+'_0',bytes(4)))
        name=label+'_chunks'
        self.tables.append('static const DeceptusU8 *const '+name+'[] = {'+','.join(labels)+'};')
        return '{'+name+','+str(len(payload))+'}'

    def finish(self):
        (self.output/'data.asm').write_text('\n'.join(self.sections)+'\n')


SNES_ROOM_COLOUR_FIRST=16


def compile_background(image,foreground,clips,output,storm_mask=None):
    output=Path(output);output.mkdir(parents=True,exist_ok=True)
    height=image.height*2+sum(clip['bounds'][3]*clip['frame_count'] for clip in clips)
    atlas=Image.new('RGB',(image.width,height))
    atlas.paste(image,(0,0));atlas.paste(foreground.convert('RGB'),(0,image.height))
    cursor=image.height*2
    for clip in clips:
        clip['atlas_y']=cursor
        for frame in clip['frames']:
            atlas.paste(frame,(0,cursor));cursor+=frame.height
    converted,banks,metrics=banked_background(atlas,bank_count=7)
    # CGRAM keeps the UI bank first, so the room's colour n sits at entry n + 16.
    storm_entries=[entry+SNES_ROOM_COLOUR_FIRST for entry in storm_sky.banked_entries(converted,storm_mask)] if storm_mask is not None else []
    pixels=np.asarray(converted).copy()
    foreground_mask=np.asarray(foreground)[:,:,3]>=128
    pixels[image.height:image.height*2][~foreground_mask]=0
    for clip in clips:
        if clip.get('plane',0):
            for index,frame in enumerate(clip['frames']):
                top=clip['atlas_y']+index*frame.height
                mask=np.asarray(frame.convert('RGBA'))[:,:,3]>=128
                pixels[top:top+frame.height,:frame.width][~mask]=0
    palette=converted.getpalette()
    indexed=Image.fromarray(pixels);indexed.putpalette(palette)
    indexed.crop((0,0,image.width,image.height)).save(output/'background-preview.png')
    patterns=[bytes(32)];lookup={patterns[0]:0}
    def region(top,width,height,plane):
        entries=[]
        for y in range(0,height,8):
            for x in range(0,width,8):
                tile=indexed.crop((x,top+y,x+8,top+y+8))
                packed=planar4(tile)
                if packed not in lookup:
                    number=len(patterns);patterns.append(packed);lookup[packed]=number
                    for transform,flag in ((Image.Transpose.FLIP_LEFT_RIGHT,0x4000),(Image.Transpose.FLIP_TOP_BOTTOM,0x8000),(Image.Transpose.ROTATE_180,0xc000)):
                        lookup.setdefault(planar4(tile.transpose(transform)),number|flag)
                value=lookup[packed]
                bank=banks[((top+y)//8)*(image.width//8)+x//8]+1
                entries += [value&0x3fff,(value&0xc000)|(bank<<10)|(0x2000 if plane else 0)]
        return struct.pack('<'+str(len(entries))+'H',*entries)
    background=region(0,image.width,image.height,0)
    front=region(image.height,image.width,image.height,1)
    animated=[]
    for clip in clips:
        animated.append(region(clip['atlas_y'],clip['bounds'][2],clip['bounds'][3]*clip['frame_count'],clip.get('plane',0)))
    if len(patterns)>16384:
        raise ValueError('SNES room exceeds the 14-bit logical pattern identity budget')
    palette_image=Image.new('P',(8,8));palette_image.putpalette(palette)
    palette_bytes=bytes(SNES_ROOM_COLOUR_FIRST*2)+palette_rgb555(palette_image,7)
    return dict(patterns=b''.join(patterns),background=background,foreground=front,animations=animated,
                palette=palette_bytes,pattern_count=len(patterns),metrics=metrics,storm_entries=storm_entries)


# the interface's 2bpp font starts at VRAM 1400 (tile 128 of character base 1000); the foreground's
# overflow patterns begin at 1880, so the font may take 0x480 words.
FONT_TILE_BASE=128
FONT_VRAM_BYTES=(0x1880-0x1400)*2


def compile_font(data,output,writer):
    font=NativePixelFont(Path(data)/'fonts')
    graphics=bytearray(bytes(16)+bytes([0,255]*8))
    tiles={bytes(graphics[:16]):FONT_TILE_BASE,bytes(graphics[16:]):FONT_TILE_BASE+1}
    glyphs=[];layout=[]
    for code in range(32,127):
        source=font.glyph(chr(code));bounds=source.getbbox()
        width=(bounds[2]-bounds[0]) if bounds else 1
        columns=max(1,(width+7)//8)
        image=Image.new('L',(columns*8,24),2)
        if bounds:
            alpha=source.getchannel('A').crop((bounds[0],0,bounds[2],18))
            image.paste(1,(0,0,width,18),alpha)
        glyphs.append((len(layout),columns))
        for row in range(3):
            for column in range(columns):
                packed=bytes(planar2(image.crop((column*8,row*8,column*8+8,row*8+8))))
                if packed not in tiles:
                    tiles[packed]=FONT_TILE_BASE+len(graphics)//16
                    graphics.extend(packed)
                layout.append(tiles[packed])
    # identical glyph pieces share one tile; the space below VRAM 1880 is all the font may take.
    if len(graphics)>FONT_VRAM_BYTES:
        raise ValueError(f'native SNES font needs {len(graphics)} bytes, more than its {FONT_VRAM_BYTES}-byte VRAM budget')
    writer.binary('snes_font',graphics)
    lines=['const SnesFontGlyph snes_font_glyphs[95] = {']
    lines+=['    {'+str(first)+','+str(columns)+'},' for first,columns in glyphs]
    lines+=['};','const DeceptusU16 snes_font_layout['+str(len(layout))+'] = {'+','.join(map(str,layout))+'};']
    lines+=['const DeceptusU16 snes_ui_palette[16] = {0,32767,4226,1599,0,0,0,0,0,0,0,0,0,0,0,0};']
    return lines,len(graphics)


def source_clips(data,recipe,image):
    result=[]
    if recipe.get('bake_water'):
        from water import bake_room
        result+=bake_room(data,recipe,image)
    if recipe.get('scenery_variants'):
        from scenery import variants
        result+=variants(data,recipe,image)
    if recipe.get('tile_animations'):
        from tileanimation import bake_tile_animations
        result+=bake_tile_animations(data,recipe)
    if recipe.get('ring_shaders'):
        from ringshader import bake_ring_shaders
        result+=bake_ring_shaders(data,recipe)
    return result


def original_imports(data):
    identity=asset_identity(data)
    cache=ROOT/'assets/generated/gba'
    recipes=[]
    for index in range(26):
        folder=cache/f'area{index}'
        recipe=json.loads((folder/'recipe.json').read_text())
        validate_room_assets(folder,dict(identity,recipe=recipe))
        source=ROOT/'assets/source/campaign'/f'area{index}'/'gba'
        for name in ('import.json','catacombs.png','foreground.png',storm_sky.MASK,'collision.png','one_way.png','water.png','mechanisms.json','enemies.json'):
            if not (source/name).is_file():
                raise ValueError(f'missing lossless original import: {source/name}')
        recipes.append((recipe,source))
    for name in ('room.c','gba_assets.h'):
        if not (cache/name).is_file():
            raise ValueError(f'missing portable opening metadata: {cache/name}')
    return recipes,identity


def ensure_original_imports(data,refresh_metadata=False):
    """Bootstrap actual source imports before either target starts reading them."""
    data=Path(data).resolve()
    try:
        result=original_imports(data)
    except (OSError,ValueError,KeyError) as error:
        print(f'opening imports need conversion: {error}',flush=True)
    else:
        if not refresh_metadata:
            return result
        from tutorial_assets import compile_tutorial as compile_original_opening
        compile_original_opening(data,reuse_assets=True)
        return original_imports(data)
    # this existing packer also emits the lossless imports and source frame metadata.
    # no GBA reduced image is used by the SNES converter, and no ROM is built here.
    from tutorial_assets import compile_tutorial as compile_original_opening
    compile_original_opening(data,reuse_assets=False)
    return original_imports(data)


# grab rope physics runs every tick per node; the 65816 spent over twenty display frames per tick
# on the original 22-node Mausoleum rope, so the SNES rope uses fewer, longer links.
SNES_ROPE_SEGMENTS=3


def export_opening_worlds(recipes,output,work,platform,rope_segments_max=None):
    """opening_areaN.c simulation declarations per room, named for the platform; work holds the
    per-room export folders. a rope cap is the platform's own and must not reach other targets."""
    files=[]
    for index,(recipe,source) in enumerate(recipes):
        if rope_segments_max is not None:
            recipe=dict(recipe,rope_segments_max=rope_segments_max)
        folder=work/f'area{index}';folder.mkdir(parents=True,exist_ok=True)
        export_world(source,folder,recipe)
        text=(folder/'room.c').read_text().replace('deceptus_scene',f'deceptus_{platform}_area{index}')
        filename=f'opening_area{index}.c';(output/filename).write_text(text);files.append(filename)
    return files


def compile_worlds(recipes,output):
    files=export_opening_worlds(recipes,output,output,'snes',SNES_ROPE_SEGMENTS)
    # only portable simulation declarations are reused from the validated opening binding output.
    source=(ROOT/'assets/generated/gba/room.c').read_text()
    campaign=source[source.index('static const DeceptusRoom *const campaign_rooms'):source.index('#include "gba_assets.h"',source.index('const DeceptusCampaignDef gba_campaign_definition'))]
    start=source.index('static const char *const tutorial_pages_0_0')
    end=source.index('const GbaUiResource gba_ui_resources',start)
    adventure=source[start:end]
    text='#include "snes_assets.h"\n'
    text+='\n'.join(f'extern const DeceptusRoom deceptus_snes_area{index};' for index in range(26))+'\n'
    text+=campaign+adventure
    text=re.sub(r'\bdeceptus_area(\d+)\b',r'deceptus_snes_area\1',text)
    text=text.replace('gba_campaign_definition','snes_campaign_definition').replace('gba_tutorial_definition','snes_tutorial_definition')
    if 'gba_' in text:
        raise ValueError('target graphics leaked into portable SNES simulation bindings')
    (output/'opening_adventure.c').write_text(text);files.append('opening_adventure.c')
    return files


@functools.lru_cache(maxsize=1)
def shared_family_starts():
    """First shared frame of every family after the actor's, then the shared frame count."""
    return [family['first']-ACTOR_FRAMES for family in sprite_families(sprite_resource_count())[1:]]+[shared_sprite_count()]


def resource_family(index):
    boundaries=shared_family_starts()
    return next(position for position in range(len(boundaries)-1) if boundaries[position]<=index<boundaries[position+1])


def fit_sprite_palette(images):
    samples=[np.asarray(image)[:,:,:3][np.asarray(image)[:,:,3]>=128] for image in images]
    samples=[sample for sample in samples if len(sample)]
    if not samples:
        return np.zeros((15,3),dtype=np.int16)
    pixels=np.concatenate(samples)
    colors=np.unique(pixels>>3,axis=0)
    if len(colors)>15:
        sample=Image.fromarray(pixels.reshape(1,-1,3))
        reduced=sample.quantize(colors=15,method=Image.Quantize.MEDIANCUT,dither=Image.Dither.NONE).convert('RGB')
        colors=np.unique(np.asarray(reduced).reshape(-1,3)>>3,axis=0)
    colors=colors.tolist()
    return np.asarray(colors+[colors[-1]]*(15-len(colors)),dtype=np.int16)


def sprite_planar(image,palette):
    padded=Image.new('RGBA',(((image.width+15)//16)*16,((image.height+15)//16)*16))
    padded.paste(image,(0,0))
    pixels=np.asarray(padded);opaque=pixels[:,:,3]>=128
    indices=np.zeros(opaque.shape,dtype=np.uint8)
    values=(pixels[opaque,:3]>>3).astype(np.int16)
    if len(values):
        indices[opaque]=1+((values[:,None,:]-palette[None,:,:])**2).sum(axis=2).argmin(axis=1)
    indexed=Image.fromarray(indices)
    packed=bytearray()
    for y in range(0,padded.height,16):
        for x in range(0,padded.width,16):
            for dy in (0,8):
                for dx in (0,8):
                    packed.extend(planar4(indexed.crop((x+dx,y+dy,x+dx+8,y+dy+8))))
    return bytes(packed),padded.width//16,padded.height//16


def sprite_opaque_mask(packed):
    if len(packed)%128 or len(packed)>64*128:
        raise ValueError('SNES sprite occupancy requires at most64 complete16x16 pieces')
    mask=bytearray(8)
    for piece,start in enumerate(range(0,len(packed),128)):
        if any(packed[start:start+128]):
            mask[piece//8]|=1<<(piece%8)
    return bytes(mask)


def sprite_quads(packed):
    if len(packed)%128 or len(packed)>64*128:
        raise ValueError('SNES sprite quadrants require at most64 complete16x16 pieces')
    return bytes(sum((1<<quadrant) for quadrant in range(4)
                     if any(packed[start+quadrant*32:start+(quadrant+1)*32]))
                 for start in range(0,len(packed),128))


def compile_sprites(data,output,writer):
    from headtorch_assets import compile_headtorch
    from rope_assets import compile_rope
    from spike_ball_assets import compile_spike_ball
    from item_icon_assets import compile_item_icons
    compile_headtorch(data,output);compile_rope(data,output);compile_spike_ball(data,output);compile_item_icons(data,output)
    records=json.loads((ROOT/'assets/generated/gba/area0/mechanisms-frames.json').read_text())
    from source_sprites import record_image
    cache={}
    images=[record_image(record,data,output,cache) for record in records]
    groups={}
    for index,image in enumerate(images):
        groups.setdefault(resource_family(index),[]).append(image)
    palette_names={};palettes={}
    lines=[]
    for family,family_images in groups.items():
        palette=fit_sprite_palette(family_images);palettes[family]=palette
        name=f'snes_sprite_palette{family}';palette_names[family]=name
        values=[0]+[int(r)|(int(g)<<5)|(int(b)<<10) for r,g,b in palette]
        lines.append('static const DeceptusU16 '+name+'[16] = {'+','.join(map(str,values))+'};')
    payloads={};resources=[];shared_masks=[];shared_quads=[]
    for index,(image,record) in enumerate(zip(images,records)):
        family=resource_family(index)
        packed,columns,rows=sprite_planar(image,palettes[family])
        shared_masks.append(sprite_opaque_mask(packed))
        shared_quads.append(sprite_quads(packed))
        digest=hashlib.sha256(packed).hexdigest()
        if digest not in payloads:
            payloads[digest]=writer.binary('snes_sprite_gfx'+str(len(payloads)),packed)
        trim=record.get('trim_offset',[0,0])
        resources.append('{'+','.join(map(str,[payloads[digest],palette_names[family],len(packed),columns,rows,*trim]))+'}')
    shared_resources=resources
    # normal player frames use their original authored source rectangles, not the prototype portal art.
    animations=json.loads((data/'sprites/animations.json').read_text());player=Image.open(data/'sprites/player.png').convert('RGBA')
    selection=[('player_idle_r',i) for i in range(8)]+[('player_run_r',i) for i in range(8)]+[('player_jump_up_r',0),('player_jump_down_r',0),(None,0)]+[('player_bend_down_r',i) for i in range(7)]
    normal=[]
    for name,index in selection:
        if name is None:
            normal.append(Image.new('RGBA',(32,48)));continue
        animation=animations[name];x,y=animation['frame_offset'];width,height=animation['frame_size'];ox,oy=animation['origin']
        left=round(x+index*width+ox-16);top=round(y+oy-48)
        normal.append(player.crop((left,top,left+32,top+48)))
    palette=fit_sprite_palette(normal);values=[0]+[int(r)|(int(g)<<5)|(int(b)<<10) for r,g,b in palette]
    lines+=['static const DeceptusU16 snes_actor_palette[16] = {'+','.join(map(str,values))+'};']
    actor_resources=[];actor_masks=[];actor_quads=[]
    for index,image in enumerate(normal):
        packed,columns,rows=sprite_planar(image,palette)
        actor_masks.append(sprite_opaque_mask(packed))
        actor_quads.append(sprite_quads(packed))
        name=writer.binary('snes_actor_gfx'+str(index),packed)
        actor_resources.append('{'+name+',snes_actor_palette,'+','.join(map(str,[len(packed),columns,rows,0,0]))+'}')
    count=len(actor_resources+shared_resources)
    lines+=[f'const SnesSpriteResource snes_sprite_resources[{count}] = {{',*['    '+value+',' for value in actor_resources+shared_resources],'};']
    lines+=[f'const DeceptusU8 snes_sprite_opaque[{count}][8] = {{',
            *['    {'+','.join(map(str,mask))+'},' for mask in actor_masks+shared_masks],'};']
    offsets=[];quads=bytearray()
    for resource in actor_quads+shared_quads:
        offsets.append(len(quads));quads.extend(resource)
    if len(quads)>65535:
        raise ValueError('SNES sprite quadrant offsets exceed the16-bit ROM table budget')
    lines+=[f'const DeceptusU16 snes_sprite_quad_offsets[{count}] = {{'+','.join(map(str,offsets))+'};',
            'const DeceptusU8 snes_sprite_quads['+str(len(quads))+'] = {'+','.join(map(str,quads))+'};']
    return lines,dict(logical_resources=len(records),unique_graphics=len(payloads),normal_actor_frames=26,
                      source='original source atlases and lossless generated light/rope effects',dithering=False,resampling=False,
                      limitation='unused prototype portal actor frame18 is transparent; original opening does not use it')


def shared_pattern_bits(fixed,clips,pattern_count):
    """One bit per pattern, set when cells of both planes show it: only those can share a slot
    between the planes, so the cache looks for the other plane's copy of no other pattern."""
    planes=[set(),set()]
    for plane,cells in ((0,fixed['background']),(1,fixed['foreground'])):
        planes[plane].update(int(word)&0x3FFF for word in np.frombuffer(cells,dtype='<u2')[0::2])
    for clip,cells in zip(clips,fixed['clips']):
        planes[clip.get('plane',0)].update(int(word)&0x3FFF for word in np.frombuffer(cells,dtype='<u2')[0::2])
    bits=bytearray((pattern_count+7)//8 or 1)
    for pattern in planes[0]&planes[1]:
        if pattern<pattern_count:
            bits[pattern>>3]|=1<<(pattern&7)
    return bits


def compile_tutorial(data,output,rooms=26,sprites=True):
    data,output=Path(data).resolve(),Path(output).resolve();output.mkdir(parents=True,exist_ok=True)
    recipes,identity=ensure_original_imports(data)
    writer=BinaryWriter(output)
    worlds=compile_worlds(recipes,output)
    stage_lines=[];animation_lines=[];reports=[]
    rooms_converted=[]
    for index,(recipe,source) in enumerate(recipes[:rooms]):
        image=Image.open(source/'catacombs.png').convert('RGB')
        foreground=Image.open(source/'foreground.png').convert('RGBA') if (source/'foreground.png').exists() else Image.new('RGBA',image.size)
        clips=source_clips(data,recipe,image)
        storm_mask=Image.open(source/storm_sky.MASK)
        rooms_converted.append((recipe,image,clips,compile_background(image,foreground,clips,output/f'area{index}',storm_mask)))
    # fixed tile slots take seconds per room; plan the rooms side by side and keep the plans.
    with ProcessPoolExecutor() as pool:
        jobs=[pool.submit(fix_room,converted['background'],converted['foreground'],
                          [dict(left=clip['bounds'][0]//8,top=clip['bounds'][1]//8,columns=clip['bounds'][2]//8,rows=clip['bounds'][3]//8,
                                frames=clip['frame_count'],plane=clip.get('plane',0),cells=cells)
                           for clip,cells in zip(clips,converted['animations'])],
                          image.width//8,image.height//8,output/'slot_plans')
              for recipe,image,clips,converted in rooms_converted]
        fixed_rooms=[job.result() for job in jobs]
    for index,((recipe,image,clips,converted),fixed) in enumerate(zip(rooms_converted,fixed_rooms)):
        prefix=f'snes_area{index}'
        patterns=writer.blob(prefix+'_patterns',converted['patterns'])
        background=writer.blob(prefix+'_background',fixed['background'])
        front=writer.blob(prefix+'_foreground',fixed['foreground'])
        palette=writer.binary(prefix+'_palette',converted['palette'])
        animations=[]
        for clip_index,(clip,cells) in enumerate(zip(clips,fixed['clips'])):
            name=prefix+'_animation'+str(clip_index)
            blob=writer.blob(name+'_cells',cells)
            durations=clip.get('frame_durations',[])
            duration_name='0'
            if durations:
                duration_name=name+'_durations'
                animation_lines.append('static const DeceptusU16 '+duration_name+'[] = {'+','.join(map(str,durations))+'};')
            x,y,width,height=clip['bounds']
            animations.append('{'+','.join(map(str,[x//8,y//8,width//8,height//8,clip['frame_count'],clip['frame_ticks'],clip.get('required_flags',0),clip.get('forbidden_flags',0)]))+','+duration_name+','+blob+','+str(clip.get('plane',0))+'}')
        pointer='0'
        if animations:
            pointer=prefix+'_animations'
            animation_lines+=['static const SnesBackgroundAnimation '+pointer+'[] = {',*['    '+value+',' for value in animations],'};']
        storm_pointer='0'
        if converted['storm_entries']:
            storm_pointer=prefix+'_storm_entries'
            animation_lines.append('static const DeceptusU8 '+storm_pointer+'[] = {'+','.join(map(str,converted['storm_entries']))+'};')
        shared_pointer=prefix+'_shared_patterns'
        animation_lines.append('static const DeceptusU8 '+shared_pointer+'[] = {'+','.join(map(str,shared_pattern_bits(fixed,clips,converted['pattern_count'])))+'};')
        stage_lines.append('    {'+','.join([patterns,background,front,palette,str(image.width//8),str(image.height//8),str(converted['pattern_count']),pointer,str(len(animations)),json.dumps(recipe['title']),str(fixed['pool_first']),str(fixed['pool_end']),storm_pointer,str(len(converted['storm_entries'])),shared_pointer])+'},')
        reports.append(dict(room=index,patterns=converted['pattern_count'],animations=len(clips),world_palette_banks=7,color_fidelity=converted['metrics'],
                            cache_pool=[fixed['pool_first'],fixed['pool_end']]))
        print(f'converted SNES room{index}: {converted["pattern_count"]}patterns, cache pool {fixed["pool_first"]}-{fixed["pool_end"]-1}',flush=True)
    font_lines,font_bytes=compile_font(data,output,writer)
    sprite_lines,sprite_report=compile_sprites(data,output,writer) if sprites else ([],dict(logical_resources=0))
    for stem in ('sword','headtorch','rope'):
        path=output/f'gba_{stem}_resources.h'
        if not path.exists():
            path=ROOT/'assets/generated/gba/area0'/f'gba_{stem}_resources.h'
        text=path.read_text().replace('gba_','snes_').replace('GBA_','SNES_').replace('Gba','Snes')
        (output/f'snes_{stem}_resources.h').write_text(text)
    header=['#ifndef SNES_ASSETS_H','#define SNES_ASSETS_H','#include "deceptus/adventure.h"',
            '#define DECEPTUS_SNES_OPENING 1',f'#define SNES_STAGE_COUNT {rooms}',f'#define SNES_FONT_BYTES {font_bytes}',
            f'#define SNES_FONT_TILE_BASE {FONT_TILE_BASE}',f'#define SNES_SPRITE_COUNT {shared_sprite_count()}',f'#define SNES_ACTOR_COUNT {ACTOR_FRAMES}',
            f'#define SNES_SPRITE_RESOURCE_COUNT {sprite_resource_count()}','#define SNES_ACTOR_FIRST 0',
            '#define SNES_SPRITE_OPAQUE_MASK 1',
            '#define SNES_SPRITE_QUADS 1',
            'typedef struct SnesRomBlob { const DeceptusU8 *const *chunks; DeceptusU32 bytes; } SnesRomBlob;',
            'typedef struct SnesBackgroundAnimation { DeceptusU16 left,top,columns,rows,frames,frame_ticks,required_flags,forbidden_flags; const DeceptusU16 *durations; SnesRomBlob cells; DeceptusU8 plane; } SnesBackgroundAnimation;',
            'typedef struct SnesStage { SnesRomBlob patterns,background,foreground; const DeceptusU8 *palette; DeceptusU16 columns,rows,pattern_count; const SnesBackgroundAnimation *animations; DeceptusU8 animation_count; const char *title; DeceptusU16 pool_first,pool_end; const DeceptusU8 *storm_entries; DeceptusU8 storm_count; const DeceptusU8 *shared_patterns; } SnesStage;',
            'typedef struct SnesSpriteResource { const DeceptusU8 *graphics; const DeceptusU16 *palette; DeceptusU16 bytes; DeceptusU8 columns,rows,trim_x,trim_y; } SnesSpriteResource;',
            'typedef struct SnesFontGlyph { DeceptusU16 layout; DeceptusU8 columns; } SnesFontGlyph;',
            'extern const SnesStage snes_stages[SNES_STAGE_COUNT];','extern const SnesSpriteResource snes_sprite_resources[SNES_SPRITE_RESOURCE_COUNT];',
            'extern const DeceptusU8 snes_sprite_opaque[SNES_SPRITE_RESOURCE_COUNT][8];',
            'extern const DeceptusU16 snes_sprite_quad_offsets[SNES_SPRITE_RESOURCE_COUNT];','extern const DeceptusU8 snes_sprite_quads[];',
            '#define snes_actors (snes_sprite_resources)','#define snes_sprites (snes_sprite_resources+26)',
            'extern const SnesFontGlyph snes_font_glyphs[95];','extern const DeceptusU16 snes_font_layout[];','extern const DeceptusU8 snes_font[];','extern const DeceptusU16 snes_ui_palette[16];',
            'extern const DeceptusCampaignDef snes_campaign_definition;','extern const DeceptusAdventureDef snes_tutorial_definition;']
    # logical resource family prefixes are shared, never their target pixel encodings.
    gba_header=(ROOT/'assets/generated/gba/gba_assets.h').read_text()
    for name,value in re.findall(r'#define (GBA_\w+_FIRST) (\d+)',gba_header):
        header.append('#define '+name.replace('GBA_','SNES_').replace('Gba','Snes')+' '+str(int(value)+26))
    header+=['#endif'];(output/'snes_assets.h').write_text('\n'.join(header)+'\n')
    resource='#include "snes_assets.h"\n'+'\n'.join(writer.externs+writer.tables+animation_lines+font_lines+sprite_lines+['const SnesStage snes_stages[SNES_STAGE_COUNT] = {',*stage_lines,'};'])+'\n'
    (output/'opening_resources.c').write_text(resource)
    writer.finish()
    report=dict(full_game=False,rooms=reports,adventure_rooms=26,graphics_rooms=rooms,sprites=sprite_report,
                binary_bytes=writer.total,source_identity=identity,
                snes_converter_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
                target_palette_banks=8,world_palette_banks=7,
                pixel_scale='1:1',dithering=False,used_reduced_gba_images=False,
                c_sources=worlds+['opening_resources.c'],
                limitations=['lossless source imports bootstrap automatically when absent or stale; target-reduced GBA image data is never read',
                             'Mode1 world color conversion uses7banks withUIbank0 reserved',
                             'graphics rooms beyond graphics_rooms are unavailable in partial bootstrap builds'])
    (output/'build.json').write_text(json.dumps(report,indent=2)+'\n')
    print(f'SNES assets ready: {rooms}graphics rooms, {writer.total}binarybytes',flush=True)
    return report


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--data',type=Path,default=ROOT / 'assets/game/data')
    parser.add_argument('--output',type=Path,default=ROOT/'assets/generated/snes')
    parser.add_argument('--rooms',type=int,default=26)
    parser.add_argument('--no-sprites',action='store_true')
    args=parser.parse_args()
    if not 1<=args.rooms<=26:
        parser.error('--rooms must be1..26')
    compile_tutorial(args.data,args.output,args.rooms,not args.no_sprites)

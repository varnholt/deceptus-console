"""Convert the original opening to native Mega Drive graphics and portable metadata."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import zlib

import numpy as np
from PIL import Image
from assets import ROOT
from palettes import banked_background
import storm_sky
from pixel_font import NativePixelFont
import rope_assets
from smd_assets import array,fit_rgb333_palette,packed_tile,palette_word,rgb333,sprite_chunks,words
from snes_tutorial_assets import export_opening_worlds,original_imports,source_clips
from source_sprites import source_sprites, sprite_resource_count
from rle import packbits


def converter_identity():
    names = ('smd_opening_assets.py', 'smd_assets.py', 'source_sprites.py', 'rle.py', 'storm_sky.py')
    return hashlib.sha256(b''.join((ROOT / 'tools' / name).read_bytes()
                                  for name in names)).hexdigest()



# a block's start is bases[block >> shift] + offsets[block]: 16-bit offsets within groups of up to
# 1 << MAX_GROUP_SHIFT blocks, so a pattern costs two offset bytes instead of four. the converter picks
# the largest group whose offsets still fit 16 bits.
MAX_GROUP_SHIFT=8
# the unit_bytes of a blob of tiles packed as row codes (Writer.tile_rows) instead of byte runs.
TILE_ROW_CODES=32


def group_offsets(name,offsets):
    for shift in range(MAX_GROUP_SHIFT,-1,-1):
        bases=[offsets[group<<shift] for group in range(((len(offsets)-1)>>shift)+1)]
        relative=[offset-bases[index>>shift] for index,offset in enumerate(offsets)]
        if max(relative)<65536:
            return shift,bases,relative
    raise ValueError(f'{name}: one packed Mega Drive ROM block exceeds 64KiB')


class Writer:
    def __init__(self,output):
        self.output=Path(output);self.assembly=['.section .rodata'];self.externs=[]
        self.raw_bytes=0;self.rle_bytes=0;self.zlib_bytes=0;self.offset_bytes=0

    def blob(self,name,payload,block_bytes,unit_bytes=1):
        if not block_bytes or len(payload)%block_bytes or len(payload)//block_bytes>65535:
            raise ValueError('invalid bounded Mega Drive ROM block layout')
        (self.output/(name+'.bin')).write_bytes(payload)
        packed=bytearray();offsets=[0]
        for start in range(0,len(payload),block_bytes):
            packed.extend(packbits(payload[start:start+block_bytes],unit_bytes));offsets.append(len(packed))
        return self.tables(name,payload,packed,offsets,block_bytes,unit_bytes)

    def tables(self,name,payload,packed,offsets,block_bytes,unit_bytes):
        shift,bases,relative=group_offsets(name,offsets)
        tables=(('_rle',bytes(packed),'u8'),('_bases',struct.pack('>'+str(len(bases))+'I',*bases),'u32'),
                ('_offsets',struct.pack('>'+str(len(relative))+'H',*relative),'u16'))
        for suffix,data,kind in tables:
            label=name+suffix;path=self.output/(label+'.bin');path.write_bytes(data)
            self.assembly+=['.balign 4','.global '+label,label+':','.incbin "'+path.as_posix()+'"']
            self.externs.append('extern const Deceptus'+kind.capitalize()+' '+label+'[];')
        self.raw_bytes+=len(payload);self.rle_bytes+=len(packed);self.offset_bytes+=len(tables[1][1])+len(tables[2][1])
        self.zlib_bytes+=len(zlib.compress(payload,9))
        return '{'+name+'_rle,'+name+'_bases,'+name+'_offsets,'+','.join(map(str,[block_bytes,len(offsets)-1,unit_bytes,shift]))+'}'

    def tile_rows(self,name,payload,block_bytes=32):
        # tiles the cartridge unpacks by the dozen in a blank (room tiles, sprite pieces of block_bytes
        # each): each tile a big-endian word of 2-bit codes, row 0 in the top bits, then the long words
        # of its new rows. 00 repeats the row above (a zero row above row 0), 01 is a zero row, 10 a
        # new row. unpacking costs a test and a long move per row, where byte runs cost a step per byte.
        if block_bytes%32 or len(payload)%block_bytes or len(payload)//block_bytes>65535:
            raise ValueError('invalid bounded Mega Drive tile layout')
        (self.output/(name+'.bin')).write_bytes(payload)
        packed=bytearray();offsets=[0]
        for start in range(0,len(payload),32):
            if start and not start%block_bytes:
                offsets.append(len(packed))
            code=0;rows=bytearray();above=bytes(4)
            for row in range(8):
                value=payload[start+row*4:start+row*4+4];code<<=2
                if value!=above:
                    if value==bytes(4):
                        code|=1
                    else:
                        code|=2;rows+=value
                above=value
            packed+=struct.pack('>H',code)+rows
        offsets.append(len(packed))
        return self.tables(name,payload,packed,offsets,block_bytes,TILE_ROW_CODES)

    def raw(self,name,payload):
        # stored as is, for data the 68000 reads in place.
        (self.output/(name+'.bin')).write_bytes(payload)
        self.assembly+=['.balign 4','.global '+name,name+':','.incbin "'+(self.output/(name+'.bin')).as_posix()+'"']
        self.externs.append('extern const DeceptusU32 '+name+'[];')
        self.rle_bytes+=len(payload)

    def finish(self):
        (self.output/'data.s').write_text('\n'.join(self.assembly)+'\n')


# a clip whose steps change many cells keeps its tiles unpacked in ROM, with a table of each cell's
# tile per frame: the Mega Drive then rewrites the changed tiles in place, where hashing them into
# the tile cache and unpacking them from the room's packed patterns cost more than the rest of the
# clip's upkeep. each cell holds a video memory slot of its own, so a large clip (the long water
# surfaces) would crowd out the rest of the room, and a clip with more unpacked tiles than the cap
# stays packed because ROM is nearly full.
FIXED_CLIP_CHANGES=16
FIXED_CLIP_CELLS=64
FIXED_CLIP_RAW_BYTES=32768


def fixed_clip_tiles(cells,frames):
    """the clip's room patterns in order, and each cell's index among them per frame; None when the clip
    changes too few cells per step, has too many cells, or too many tiles to keep unpacked."""
    numbers=cells[:,:,0].reshape(frames,-1).astype(int)
    if frames<2 or numbers.shape[1]>FIXED_CLIP_CELLS or (numbers!=np.roll(numbers,-1,axis=0)).sum()/frames<FIXED_CLIP_CHANGES:
        return None
    unique=sorted(set(numbers.ravel().tolist()))
    if len(unique)*32>FIXED_CLIP_RAW_BYTES:
        return None
    order={number:index for index,number in enumerate(unique)}
    return unique,[order[number] for number in numbers.ravel().tolist()]


# an animated clip's frames are compared on the cartridge row by row, reading both frames' cells,
# about 3,500 cycles per row. the converter lists the cells that differ from the frame before
# instead, three words each, for every clip whose list fits this cap. the Altar's clips, which
# change a few cells per step, gained from it; the wide water clips of the Main Hall and the Sewers,
# which change a fifth of theirs, gained nothing measurable for 14 KB of the nearly full ROM. a fast
# clip always has its list.
CLIP_CHANGE_BYTES=2048


def clip_changes(cells,frames,fixed):
    """per frame, the cells that differ from the frame before (the last frame before the first), in
    cell order: the cell's index, plus 0x8000 when its pattern changed, its pattern and its
    attributes; with each frame's first entry and the entry count. None for a still clip, or a list
    over CLIP_CHANGE_BYTES of a clip that is not fast."""
    if frames<2:
        return None
    cells=cells.reshape(frames,-1,2).astype(int);changes=[];starts=[]
    for frame in range(frames):
        starts.append(len(changes)//3)
        for index,(now,before) in enumerate(zip(cells[frame],cells[frame-1])):
            if now[0]!=before[0] or now[1]!=before[1]:
                changes+=[index|(0x8000 if now[0]!=before[0] else 0),now[0],now[1]]
    starts.append(len(changes)//3)
    if len(changes)*2>CLIP_CHANGE_BYTES and not fixed:
        return None
    return changes,starts


def compile_background(image,foreground,clips,storm_mask=None,banks=2):
    height=image.height*2+sum(clip['bounds'][3]*clip['frame_count'] for clip in clips)
    atlas=Image.new('RGB',(image.width,height));atlas.paste(image,(0,0));atlas.paste(foreground.convert('RGB'),(0,image.height))
    cursor=image.height*2
    for clip in clips:
        clip['atlas_y']=cursor
        for frame in clip['frames']:
            atlas.paste(frame,(0,cursor));cursor+=frame.height
    converted,assignments,metrics=banked_background(rgb333(atlas),bank_count=banks)
    storm_entries=storm_sky.banked_entries(converted,storm_mask) if storm_mask is not None else []
    pixels=np.asarray(converted).copy()
    pixels[image.height:image.height*2][np.asarray(foreground)[:,:,3]<128]=0
    for clip in clips:
        if clip.get('plane',0):
            for index,frame in enumerate(clip['frames']):
                top=clip['atlas_y']+index*frame.height
                pixels[top:top+frame.height,:frame.width][np.asarray(frame.convert('RGBA'))[:,:,3]<128]=0
    patterns=[bytes(32)];lookup={patterns[0]:(0,0)}
    def region(top,width,height,plane):
        cells=[]
        for y in range(0,height,8):
            for x in range(0,width,8):
                tile=pixels[top+y:top+y+8,x:x+8];packed=packed_tile(tile)
                if packed not in lookup:
                    number=len(patterns);patterns.append(packed);lookup[packed]=(number,0)
                    for transformed,flag in ((tile[:,::-1],0x0800),(tile[::-1,:],0x1000),(tile[::-1,::-1],0x1800)):
                        lookup.setdefault(packed_tile(transformed),(number,flag))
                number,flags=lookup[packed]
                bank=assignments[((top+y)//8)*(image.width//8)+x//8]
                cells.extend((number,flags|(bank<<13)|(0x8000 if plane else 0)))
        return np.asarray(cells,dtype=np.uint16).reshape(height//8,width//8,2)
    background=region(0,image.width,image.height,0);front=region(image.height,image.width,image.height,1)
    animations=[region(clip['atlas_y'],clip['bounds'][2],clip['bounds'][3]*clip['frame_count'],clip.get('plane',0)) for clip in clips]
    palette=converted.getpalette();colors=[palette_word(*palette[index*3:index*3+3]) for index in range(banks*16)]
    preview=Image.fromarray(pixels[:image.height]);preview.putpalette(palette)
    return dict(patterns=b''.join(patterns),background=background,foreground=front,animations=animations,
                palette=colors,preview=preview,pattern_count=len(patterns),metrics=metrics,storm_entries=storm_entries)


def viewport_peak(background,foreground,width=41,height=29):
    rows,columns=background.shape[:2];maximum=(0,0,0)
    for top in range(max(1,rows-height+1)):
        for left in range(max(1,columns-width+1)):
            count=len(np.unique(np.concatenate((background[top:top+height,left:left+width,0].ravel(),
                                                foreground[top:top+height,left:left+width,0].ravel()))))
            if count>maximum[0]:
                maximum=(count,left,top)
    return dict(patterns=maximum[0],left=maximum[1],top=maximum[2],viewport=[width,height],includes_blank=True)


def portable_metadata(source,output):
    files=[]
    for filename in ['opening_area'+str(index)+'.c' for index in range(26)]+['opening_adventure.c']:
        text=(source/filename).read_text().replace('snes_','smd_').replace('SNES_','SMD_')
        if 'smd_sprite' in text or 'SmdStage' in text:
            raise ValueError('graphics declarations leaked into portable opening metadata')
        (output/filename).write_text(text);files.append(filename)
    return files



# the player's own art, drawn with the actor palette: player.png and the rope climb sheet made from it. the
# palette is fitted to player.png's frames only; the climb uses the same colours and keeps it unchanged.
PLAYER_SOURCES=('player.png',rope_assets.PLAYER_SHEET)
# the player's basic frames come first and make up most of the sprite pieces sent on the way through the
# rooms: they are kept unpacked in ROM instead, so sending one is a copy instead of an unpack.
ACTOR_RESOURCES=26
# smd_sprite_raw_pieces of a frame kept only packed.
SPRITE_PACKED_ONLY=65535
# ROM for the crumbling platform's unpacked pieces (compile_sprites).
UNPACKED_COLLAPSE_BYTES=40*1024


def gba_sprite_first(name):
    # a sprite family's first resource on the Mega Drive: the GBA's index behind the 26 player frames.
    return int(re.search(r'#define GBA_'+name+r'_FIRST (\d+)',(ROOT/'assets/generated/gba/gba_assets.h').read_text()).group(1))+ACTOR_RESOURCES

def compile_sprites(data,output,writer):
    images,records=source_sprites(data,output)
    # frames kept unpacked in ROM instead of packed: all of the player's, and the crumbling platform's
    # while UNPACKED_COLLAPSE_BYTES last. its 152 frames share few pieces, so nearly every piece the
    # crypt shows is sent anew; a copy is quicker than an unpack.
    unpacked=set(range(ACTOR_RESOURCES));collapse=range(gba_sprite_first('COLLAPSE'),gba_sprite_first('RAT'))
    actor_images=[]
    for image,record in zip(images,records):
        if record['source']=='player.png':
            pixels=np.asarray(image).copy();black=np.all(((pixels[:,:,:3].astype(np.uint16)*7+127)//255)==0,axis=2)
            pixels[black,3]=0;actor_images.append(Image.fromarray(pixels))
    palettes={2:np.concatenate((np.zeros((1,3),dtype=np.int16),fit_rgb333_palette(actor_images,13))),
              3:fit_rgb333_palette([image for image,record in zip(images,records) if record['source'] not in PLAYER_SOURCES],15)}
    lines=[]
    for bank,palette in palettes.items():
        colors=[0]+[int(r)<<1|int(g)<<5|int(b)<<9 for r,g,b in palette]
        if bank==2:
            colors.append(0x0eee)
        lines.append(array('smd_sprite_palette'+str(bank),colors,'u16',16))
    descriptors=[];quads=bytearray();offsets=[];masks=[];dedup={};raw=bytearray();raw_offsets=[];raw_map=[];raw_dedup={}
    chunks=[sprite_chunks(image,palettes[2 if record['source'] in PLAYER_SOURCES else 3]) for image,record in zip(images,records)]
    seen=set();collapse_bytes=0
    for index in collapse:
        packed=chunks[index][0];fresh={packed[start:start+128] for start in range(0,len(packed),128)}-seen
        if collapse_bytes+128*len(fresh)>UNPACKED_COLLAPSE_BYTES:
            break
        seen|=fresh;collapse_bytes+=128*len(fresh);unpacked.add(index)
    for index,(image,record) in enumerate(zip(images,records)):
        bank=2 if record['source'] in PLAYER_SOURCES else 3
        packed,columns,rows,occupied=chunks[index];digest=hashlib.sha256(packed).hexdigest()
        if index<ACTOR_RESOURCES and record['source']!='player.png':
            raise ValueError('the unpacked actor frames must be the player\'s')
        if index in unpacked:
            # each piece once: smd_sprite_raw_map holds a frame's pieces' places in smd_sprite_raw.
            raw_offsets.append(len(raw_map))
            for start in range(0,len(packed),128):
                piece=packed[start:start+128]
                if piece not in raw_dedup:
                    raw_dedup[piece]=len(raw)//128;raw.extend(piece)
                raw_map.append(raw_dedup[piece])
            # sent from the unpacked copy alone: no packed data (no blocks, so a read of it fails cleanly).
            name='{0,0,0,128,0,1,0}'
        else:
            if digest not in dedup:
                dedup[digest]=writer.tile_rows('smd_sprite_gfx'+str(len(dedup)),packed,128)
            raw_offsets.append(SPRITE_PACKED_ONLY);name=dedup[digest]
        trim=record.get('trim_offset',[0,0])
        descriptors.append('{'+name+','+','.join(map(str,[len(packed),columns,rows,*trim,bank]))+'}')
        offsets.append(len(quads));quads.extend(occupied);mask=bytearray(8)
        for index,value in enumerate(occupied):
            if value:
                mask[index//8]|=1<<(index%8)
        masks.append(mask)
    lines+=[f'const SmdSpriteResource smd_sprite_resources[{len(descriptors)}] = {{',*['    '+value+',' for value in descriptors],'};',
            f'const DeceptusU8 smd_sprite_opaque[{len(masks)}][8] = {{',*['{'+','.join(map(str,mask))+'},' for mask in masks],'};',
            array('smd_sprite_quad_offsets',offsets,'u16',16),array('smd_sprite_quads',quads,'u8',32),
            array('smd_sprite_raw_pieces',raw_offsets,'u16',16),array('smd_sprite_raw_map',raw_map,'u16',16)]
    writer.raw('smd_sprite_raw',bytes(raw))
    return lines,dict(raw_actor_bytes=len(raw),resources=len(images),unique_graphics=len(dedup),pieces=len(quads),actor_colors=13,actor_black_slot=33,common_colors=15,ui_white_slot=47)


def compile_font(data,writer):
    font=NativePixelFont(data/'fonts');payload=bytearray(bytes([0x11])*32);glyphs=[]
    for code in range(32,127):
        source=font.glyph(chr(code));bounds=source.getbbox();width=bounds[2]-bounds[0] if bounds else 1
        if bounds and (bounds[1]<3 or bounds[3]>17):
            raise ValueError('native font ink no longer fits the common source rows3..16')
        columns=max(1,(width+7)//8);image=Image.new('L',(columns*8,16),1)
        if bounds:
            image.paste(15,(0,0,width,14),source.getchannel('A').crop((bounds[0],3,bounds[2],17)))
        glyphs.append((len(payload)//32,columns))
        for top in range(0,16,8):
            for left in range(0,columns*8,8):
                payload.extend(packed_tile(image.crop((left,top,left+8,top+8))))
    blob=writer.blob('smd_font',payload,32)
    return ['const SmdRomBlob smd_font = '+blob+';',
            'const SmdFontGlyph smd_font_glyphs[95] = {'+','.join('{'+str(tile)+','+str(columns)+'}' for tile,columns in glyphs)+'};'],len(payload)//32


# grab rope physics runs every tick per node while the rope moves, so the 68000 caps the nodes as on
# the Amiga (AMIGA_ROPE_SEGMENTS): fewer than 12 never come to rest and cost their full tick forever.
SMD_ROPE_SEGMENTS=12


def compile_opening(data,output,metadata_source,rooms=26):
    data,output,metadata_source=Path(data).resolve(),Path(output).resolve(),Path(metadata_source).resolve()
    output.mkdir(parents=True,exist_ok=True);recipes,identity=original_imports(data)
    files=portable_metadata(metadata_source,output)
    # the room declarations are exported again with the Mega Drive's own limits: the 68000 caps
    # grab ropes like the Amiga (SMD_ROPE_SEGMENTS), not like the SNES.
    export_opening_worlds(recipes,output,output/'worlds','smd',SMD_ROPE_SEGMENTS)
    writer=Writer(output);stages=[];lines=[];reports=[]
    for index,(recipe,source) in enumerate(recipes[:rooms]):
        image=Image.open(source/'catacombs.png').convert('RGB');front=Image.open(source/'foreground.png').convert('RGBA')
        clips=source_clips(data,recipe,image);result=compile_background(image,front,clips,Image.open(source/storm_sky.MASK))
        prefix='smd_area'+str(index);result['preview'].save(output/(prefix+'-preview.png'))
        patterns=writer.tile_rows(prefix+'_patterns',result['patterns'])
        bg=writer.blob(prefix+'_background',result['background'].astype('>u2').tobytes(),image.width//8*4,4)
        fg=writer.blob(prefix+'_foreground',result['foreground'].astype('>u2').tobytes(),image.width//8*4,4)
        lines.append(array(prefix+'_palette',result['palette'],'u16',16));animations=[]
        for clip_index,(clip,cells) in enumerate(zip(clips,result['animations'])):
            name=prefix+'_animation'+str(clip_index);blob=writer.blob(name,cells.astype('>u2').tobytes(),clip['bounds'][2]//8*4,4)
            duration='0'
            if clip.get('frame_durations'):
                duration=name+'_durations';lines.append(array(duration,clip['frame_durations'],'u16',32))
            tiles=raw=changes=change_offsets='0'
            fixed=fixed_clip_tiles(cells,clip['frame_count'])
            if fixed:
                tiles=name+'_tiles';lines.append(array(tiles,fixed[1],'u16',32))
                raw=name+'_raw';writer.raw(raw,b''.join(result['patterns'][number*32:number*32+32] for number in fixed[0]))
            listed=clip_changes(cells,clip['frame_count'],bool(fixed))
            if listed:
                changes=name+'_changes';lines.append(array(changes,listed[0],'u16',30))
                change_offsets=name+'_change_offsets';lines.append(array(change_offsets,listed[1],'u16',32))
            x,y,width,height=clip['bounds']
            animations.append('{'+','.join(map(str,[x//8,y//8,width//8,height//8,clip['frame_count'],clip['frame_ticks'],clip.get('required_flags',0),clip.get('forbidden_flags',0)]))+','+duration+','+blob+','+str(clip.get('plane',0))+','+tiles+','+raw+','+changes+','+change_offsets+'}')
        pointer='0'
        if animations:
            pointer=prefix+'_animations';lines+=['static const SmdBackgroundAnimation '+pointer+'[] = {',*['    '+value+',' for value in animations],'};']
        storm='0'
        if result['storm_entries']:
            storm=prefix+'_storm_entries';lines.append('static const DeceptusU8 '+storm+'[] = {'+','.join(map(str,result['storm_entries']))+'};')
        stages.append('{'+patterns+','+bg+','+fg+','+prefix+'_palette,'+','.join(map(str,[image.width//8,image.height//8,result['pattern_count']]))+','+pointer+','+str(len(animations))+','+json.dumps(recipe['title'])+','+storm+','+str(len(result['storm_entries']))+'}')
        peak=viewport_peak(result['background'],result['foreground'])
        reports.append(dict(room=index,patterns=result['pattern_count'],raw_pattern_bytes=len(result['patterns']),static_peak=peak,color_fidelity=result['metrics'],animation_frames=[clip['frame_count'] for clip in clips]))
        print(f'MD room{index}: {result["pattern_count"]}patterns,staticviewport{peak["patterns"]}',flush=True)
    sprite_lines,sprite_report=compile_sprites(data,output,writer);font_lines,font_tiles=compile_font(data,writer)
    header=['#ifndef SMD_ASSETS_H','#define SMD_ASSETS_H','#include "deceptus/adventure.h"',
            '#define SMD_OPENING 1',f'#define SMD_STAGE_COUNT {rooms}',f'#define SMD_SPRITE_RESOURCE_COUNT {sprite_resource_count()}',
            '#define SMD_ACTOR_FIRST 0',f'#define SMD_SPRITE_PACKED_ONLY {SPRITE_PACKED_ONLY}','#define SMD_SPRITE_QUADS 1','#define SMD_SPRITE_OPAQUE_MASK 1',f'#define SMD_FONT_TILES {font_tiles}',
            '#define SMD_FONT_ROWS 2','#define SMD_FONT_SOURCE_TOP 3','#define SMD_ROM_BLOB_RLE 1',f'#define SMD_TILE_ROW_CODES {TILE_ROW_CODES}',
            'typedef struct SmdRomBlob { const DeceptusU8 *data; const DeceptusU32 *bases; const DeceptusU16 *offsets; DeceptusU16 block_bytes,blocks; DeceptusU8 unit_bytes,group_shift; } SmdRomBlob;',
            'typedef struct SmdBackgroundAnimation { DeceptusU16 left,top,columns,rows,frames,frame_ticks,required_flags,forbidden_flags; const DeceptusU16 *durations; SmdRomBlob cells; DeceptusU8 plane; const DeceptusU16 *tiles; const DeceptusU32 *raw; const DeceptusU16 *changes,*change_offsets; } SmdBackgroundAnimation;',
            'typedef struct SmdStage { SmdRomBlob patterns,background,foreground; const DeceptusU16 *palette; DeceptusU16 columns,rows,pattern_count; const SmdBackgroundAnimation *animations; DeceptusU8 animation_count; const char *title; const DeceptusU8 *storm_entries; DeceptusU8 storm_count; } SmdStage;',
            'typedef struct SmdSpriteResource { SmdRomBlob graphics; DeceptusU16 bytes; DeceptusU8 columns,rows,trim_x,trim_y,palette_bank; } SmdSpriteResource;',
            'typedef struct SmdFontGlyph { DeceptusU16 tile; DeceptusU8 columns; } SmdFontGlyph;',
            'extern const SmdStage smd_stages[SMD_STAGE_COUNT];','extern const SmdSpriteResource smd_sprite_resources[SMD_SPRITE_RESOURCE_COUNT];',
            'extern const DeceptusU8 smd_sprite_opaque[SMD_SPRITE_RESOURCE_COUNT][8],smd_sprite_quads[];','extern const DeceptusU16 smd_sprite_quad_offsets[SMD_SPRITE_RESOURCE_COUNT],smd_sprite_palette2[16],smd_sprite_palette3[16];',
            'extern const DeceptusU16 smd_sprite_raw_pieces[SMD_SPRITE_RESOURCE_COUNT],smd_sprite_raw_map[];','extern const DeceptusU32 smd_sprite_raw[];',
            'extern const SmdRomBlob smd_font;','extern const SmdFontGlyph smd_font_glyphs[95];',
            'extern const DeceptusCampaignDef smd_campaign_definition;','extern const DeceptusAdventureDef smd_tutorial_definition;']
    for name,value in re.findall(r'#define (GBA_\w+_FIRST) (\d+)',(ROOT/'assets/generated/gba/gba_assets.h').read_text()):
        header.append('#define '+name.replace('GBA_','SMD_').replace('Gba','Smd')+' '+str(int(value)+26))
    (output/'smd_assets.h').write_text('\n'.join(header+['#endif'])+'\n')
    for stem in ('sword','headtorch','rope'):
        path=output/f'gba_{stem}_resources.h'
        if not path.exists():
            path=ROOT/'assets/generated/gba/area0'/f'gba_{stem}_resources.h'
        (output/f'smd_{stem}_resources.h').write_text(path.read_text().replace('gba_','smd_').replace('GBA_','SMD_').replace('Gba','Smd'))
    resources='#include "smd_assets.h"\n'+'\n'.join(writer.externs+lines+sprite_lines+font_lines+['const SmdStage smd_stages[SMD_STAGE_COUNT] = {',*['    '+stage+',' for stage in stages],'};'])
    (output/'opening_resources.c').write_text(resources);writer.finish()
    report=dict(full_game=False,graphics_rooms=rooms,adventure_rooms=26,source_identity=identity,
                converter_sha256=converter_identity(),
                metadata_source=str(metadata_source),metadata_sha256={name:hashlib.sha256((metadata_source/name).read_bytes()).hexdigest() for name in files},
                c_sources=files+['opening_resources.c'],binary_bytes=writer.raw_bytes,rle_bytes=writer.rle_bytes,rle_offset_bytes=writer.offset_bytes,rom_graphics_bytes=writer.rle_bytes+writer.offset_bytes,zlib_reference_bytes=writer.zlib_bytes,
                sprite_metadata=sprite_report,rooms=reports,pixel_scale='1:1',dithering=False,
                limitations=['static viewport audit excludes animated frames until full animation audit',
                             'actor palette black plus13source colors plus dedicatedwhite; other sprites share15opaque colors',
                             '4MiB fit includes compressed graphics only until code/link metadata are measured'])
    (output/'build.json').write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps({key:report[key] for key in ('binary_bytes','rom_graphics_bytes','zlib_reference_bytes')},indent=2),flush=True)
    return report


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--data',type=Path,default=ROOT / 'assets/game/data')
    parser.add_argument('--output',type=Path,default=ROOT/'build/smd-opening-assets')
    parser.add_argument('--metadata-source',type=Path,default=ROOT/'assets/generated/snes')
    parser.add_argument('--rooms',type=int,default=26)
    args=parser.parse_args()
    if not 1<=args.rooms<=26:
        parser.error('--rooms must be1..26')
    compile_opening(args.data,args.output,args.metadata_source,args.rooms)

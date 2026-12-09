"""Package flattened OCS room layers for the streaming renderer.

Rooms keep 16x16 cells for scrolling, dirty tracking and animation, but each cell refers to
four entries of an 8x8 dictionary. Small tiles repeat far more often in hand-drawn rooms, so
the dictionary and its decode cache fit the A500's memory; the CPU combines two 8x8 rows
into one bitplane word when painting, so dictionary data needs no Chip RAM.
"""

import struct

import numpy as np

from lz4_block import encode_block


TILES_PER_BANK = 32
# playfield bitplanes. lowres OCS DMA for up to four planes uses only cycles the CPU never needs;
# a fifth plane takes CPU bus slots on every visible line, slowing all code and slow-RAM access.
PLANES = 4
COLOR_TILE_BYTES = 8 * PLANES
MASK_TILE_BYTES = 8
BLOCK_CELLS = 4
# a cell number with this bit names a colour quad whose mask covers the whole cell.
OPAQUE = 0x8000
HEADER = '>4s9H7I'


# banks stored raw are read in place: no decode time and no cache memory at runtime. the banks LZ4
# helps least go raw first, until raw storage has grown the archive by RAW_GROWTH_BYTES.
RAW_GROWTH_BYTES = 40 * 1024


def tile_banks(tiles, raw_growth=RAW_GROWTH_BYTES):
    """Bound each independent decode to TILES_PER_BANK tiles; the last bank holds only the rest.

    A bank stored with exactly its raw size is raw. A stored LZ4 block is always shorter than its
    input (a block that is not is stored raw at no growth), so the two never collide; a raw bank
    that would start at an odd offset takes one leading pad byte (span = raw size + 1)."""
    groups = [b''.join(tiles[first:first + TILES_PER_BANK]) for first in range(0, len(tiles), TILES_PER_BANK)]
    blocks = [encode_block(group) for group in groups]
    raw = [len(block) >= len(group) for group, block in zip(groups, blocks)]
    growth = 0
    for index in sorted(range(len(groups)), key=lambda index: len(groups[index]) - len(blocks[index])):
        cost = len(groups[index]) - len(blocks[index])
        if not raw[index] and growth + cost <= raw_growth:
            raw[index] = True
            growth += cost
    payload, offsets = bytearray(), [0]
    for group, block, stored in zip(groups, blocks, raw):
        if stored and len(payload) % 2:
            # raw tiles are read in place with long moves: one leading pad byte keeps them word aligned.
            payload.append(0)
        payload.extend(group if stored else block)
        offsets.append(len(payload))
    return bytes(payload), offsets


def _plane_bytes(pixels, planes):
    """Return (planes, height, width / 8) bitplane bytes."""
    return np.stack([np.packbits((pixels >> plane) & 1, axis=1) for plane in range(planes)])


class Dictionary:
    """Deduplicated 8x8 tiles; an optional reserved first tile keeps id 0 meaningful."""

    def __init__(self, reserved=None, limit=65536):
        self.tiles, self.lookup, self.limit = [], {}, limit
        if reserved is not None:
            self.intern(reserved)

    def intern(self, tile):
        tile_id = self.lookup.get(tile)
        if tile_id is None:
            tile_id = len(self.tiles)
            if tile_id >= self.limit:
                raise ValueError(f'native 8x8 dictionary exceeds {self.limit} entries')
            self.lookup[tile] = tile_id
            self.tiles.append(tile)
        return tile_id


class CellNumbers:
    """Numbers a room's 16x16 cells by colour quad and by masked cell (colour quad + mask quad).

    The renderer caches composed cells by these numbers: a lookup is a table read, with no hashing
    or key compares. Mask quad 0 is the empty quad, and masked cell 0 means nothing to draw. A cell
    whose mask covers it whole is named by its colour quad with OPAQUE set: the renderer draws it as
    a plain cell, with one blit source instead of three and nothing painted under it."""

    def __init__(self):
        self.colors = Dictionary()
        self.masks = Dictionary((0, 0, 0, 0))
        self.cells = Dictionary((0, 0))

    def color_id(self, color_ids):
        return self.colors.intern(tuple(color_ids))

    def masked_id(self, color_ids, mask_ids, opaque=False):
        if opaque:
            return self.color_id(color_ids) | OPAQUE
        mask = self.masks.intern(tuple(mask_ids))
        return self.cells.intern((self.color_id(color_ids), mask)) if mask else 0

    def check(self):
        if len(self.colors.tiles) > OPAQUE or len(self.cells.tiles) > OPAQUE:
            raise ValueError(f'a room exceeds {OPAQUE} distinct cells')


def _opaque(mask_plane, cell_x, cell_y):
    """Whether the one-plane mask covers the whole 16x16 cell."""
    return bool((mask_plane[cell_y * 16:cell_y * 16 + 16, cell_x * 2:cell_x * 2 + 2] == 255).all())


def _cell_tiles(colors, masks, image_planes, mask_plane, cell_x, cell_y):
    """Intern the four 8x8 quarters of one 16x16 cell, top-left first."""
    color_ids, mask_ids = [], []
    for dy in (0, 1):
        for dx in (0, 1):
            top, column = cell_y * 16 + dy * 8, cell_x * 2 + dx
            # rows outermost, then planes: one byte per plane row.
            color_ids.append(colors.intern(image_planes[:, top:top + 8, column].T.tobytes()))
            mask_ids.append(masks.intern(mask_plane[top:top + 8, column].tobytes()))
    return color_ids, mask_ids


def _block_order(columns, rows):
    return [(x, y) for top in range(0, rows, BLOCK_CELLS) for left in range(0, columns, BLOCK_CELLS)
            for y in range(top, min(top + BLOCK_CELLS, rows)) for x in range(left, min(left + BLOCK_CELLS, columns))]


def _room_tiles(base, width, height, world=None, overlays=None, raw_growth=RAW_GROWTH_BYTES):
    """Keep PLANES-plane 8x8 tiles and one-plane foreground masks in separate dictionaries."""
    row_bytes = ((width + 15) // 16) * 2
    if width <= 0 or height <= 0 or len(base) != 6 * row_bytes * height:
        raise ValueError('invalid flattened room dimensions or plane data')
    planes = np.frombuffer(base, dtype=np.uint8).reshape(6, height, row_bytes)
    rows = (height + 15) // 16
    padded = np.pad(planes, ((0, 0), (0, rows * 16 - height), (0, 0)))
    columns = row_bytes // 2
    colors = Dictionary()
    # mask id 0 is always the empty mask so the renderer can skip foreground work without a lookup.
    masks = Dictionary(bytes(MASK_TILE_BYTES))
    color_cells = [None] * (columns * rows)
    mask_cells = [None] * (columns * rows)
    # 4x4-cell blocks keep neighbouring cells in few decode banks, so scrolling touches few banks.
    for x, y in _block_order(columns, rows):
        color_cells[y * columns + x], mask_cells[y * columns + x] = _cell_tiles(
            colors, masks, padded[:PLANES], padded[5], x, y)
    numbers = CellNumbers()
    cells = [numbers.color_id(cell) for cell in color_cells]
    foreground = [numbers.masked_id(color_cells[index], mask_cells[index], _opaque(padded[5], index % columns, index // columns))
                  for index in range(columns * rows)]
    catalogue = b''
    if world is not None:
        bits = np.unpackbits(planes[5], axis=1)
        catalogue = animation_tiles(world, overlays, bits, colors, masks, numbers)
    numbers.check()
    header_size = struct.calcsize(HEADER)
    color_map = header_size
    foreground_map = color_map + len(cells) * 2
    cell_table = foreground_map + len(foreground) * 2
    quad_table = cell_table + len(numbers.colors.tiles) * 8
    masked_table = quad_table + len(numbers.masks.tiles) * 8
    color_data, color_offsets = tile_banks(colors.tiles, raw_growth)
    mask_data, mask_offsets = tile_banks(masks.tiles)
    color_table = masked_table + len(numbers.cells.tiles) * 4
    mask_table = color_table + len(color_offsets) * 4
    header = struct.pack(HEADER, b'AT06', width, height, columns, rows,
                         len(colors.tiles), len(masks.tiles), len(numbers.colors.tiles), len(numbers.masks.tiles),
                         len(numbers.cells.tiles), color_map, foreground_map, cell_table, quad_table, masked_table,
                         color_table, mask_table)
    maps = (struct.pack(f'>{len(cells)}H', *cells)
            + struct.pack(f'>{len(foreground)}H', *foreground)
            + b''.join(struct.pack('>4H', *quad) for quad in numbers.colors.tiles)
            + b''.join(struct.pack('>4H', *quad) for quad in numbers.masks.tiles)
            + b''.join(struct.pack('>2H', *cell) for cell in numbers.cells.tiles))
    offsets = color_offsets + [offset + len(color_data) for offset in mask_offsets]
    tables = struct.pack(f'>{len(offsets)}I', *offsets)
    return header + maps + tables + color_data + mask_data, catalogue


def animation_tiles(world, overlays, foreground, colors, masks, numbers):
    """Intern changed-cell frame sets into the room's 8x8 dictionaries; each cell of a frame is
    stored as its masked cell number."""
    header = struct.unpack_from('>4s6H8I', world)
    count, table = header[5], header[12]
    data_start = 8 + (count + 1) * 4
    records, offsets = bytearray(), [0]
    for index in range(count):
        clip = struct.unpack_from('>4h4H2B2I', world, table + index * 26)
        x, y, width, height, frames = clip[:5]
        left, top = x // 16, y // 16
        row_bytes = ((x % 16 + width + 15) // 16) * 2
        columns = row_bytes // 2
        rows = (y % 16 + height + 15) // 16
        first, last = struct.unpack_from('>2I', overlays, 8 + index * 4)
        pixels = np.frombuffer(overlays[data_start + first:data_start + last],
                               dtype=np.uint8).reshape(frames, 6, height, row_bytes)
        records.extend(struct.pack('>2h3H', left, top, columns, rows, frames))
        for frame in pixels:
            bits = np.unpackbits(frame, axis=2)
            image = np.zeros((height, row_bytes * 8), dtype=np.uint8)
            for plane in range(5):
                image |= bits[plane] << plane
            alpha = bits[5].copy()
            if not clip[8]:
                # static foreground remains visible above a background animation.
                fx, fy = left * 16, y
                x0, x1 = max(0, fx), min(foreground.shape[1], fx + image.shape[1])
                y0, y1 = max(0, fy), min(foreground.shape[0], fy + height)
                if x0 < x1 and y0 < y1:
                    alpha[y0 - fy:y1 - fy, x0 - fx:x1 - fx] &= 1 - foreground[y0:y1, x0:x1]
            padding = ((y % 16, rows * 16 - y % 16 - height), (0, 0))
            image = np.pad(np.where(alpha, image, 0), padding)
            alpha = np.pad(alpha, padding)
            image_planes = _plane_bytes(image, PLANES)
            mask_plane = np.packbits(alpha, axis=1)
            for cell_y in range(rows):
                for cell_x in range(columns):
                    color_ids, mask_ids = _cell_tiles(colors, masks, image_planes, mask_plane, cell_x, cell_y)
                    records.extend(struct.pack('>H', numbers.masked_id(color_ids, mask_ids, _opaque(mask_plane, cell_x, cell_y))))
        offsets.append(len(records))
    return (struct.pack('>4s2H', b'AA03', count, 0)
            + struct.pack(f'>{len(offsets)}I', *offsets) + records)


def room_tiles(base, width, height):
    """Package a flattened static room without animated frame sets."""
    return _room_tiles(base, width, height)[0]


def opening_tiles(base, width, height, world, overlays, raw_growth=RAW_GROWTH_BYTES):
    """Return a shared native atlas and its separate animation-cell catalogue."""
    return _room_tiles(base, width, height, world, overlays, raw_growth)

"""Word-granular LZ blocks for the Amiga's blitter frames.

The frames are interleaved planes and a mask of whole 16-pixel words, so every literal run, match
and match distance is counted in words. The 68000 then copies them with word and long moves instead
of byte moves, and everything it reads stays at even addresses. Most matches repeat a row a few rows
back, so a distance below 256 words takes one byte instead of two; that keeps the blocks smaller than
LZ4 blocks of the same frames.

Block layout (big-endian):
  word      size of the token stream in bytes (even; a pad byte may end it)
  tokens    per token: LLLSMMMM, then the extra bytes its fields need in this order:
              literal words L (7: add the bytes that follow, while a byte is 255),
              the short distance in words when S is set (one byte, 1-255),
              match words M + 2 (15: add the bytes that follow, while a byte is 255)
  words     per token: L literal words, then the distance in words when S is clear
A block ends with a token whose literals fill the output; it has no match.
"""
import struct

LITERAL_FIELD = 7
MATCH_FIELD = 15
MINIMUM_MATCH = 2
SHORT_DISTANCE = 256
LONGEST_DISTANCE = 65535
CANDIDATES = 32


def _extra_length(tokens, value):
    while value >= 255:
        tokens.append(255)
        value -= 255
    tokens.append(value)


def encode_block(payload):
    payload = bytes(payload)
    if len(payload) & 1:
        raise ValueError('word LZ payloads hold whole words')
    words = struct.unpack(f'>{len(payload) // 2}H', payload)
    count = len(words)
    tokens, data = bytearray(), []
    positions = {}

    def longest(index):
        best, length = 0, 0
        for candidate in reversed(positions.get(words[index:index + 2], ())):
            if index - candidate > LONGEST_DISTANCE:
                break
            run = MINIMUM_MATCH
            while index + run < count and words[candidate + run] == words[index + run]:
                run += 1
            # an equally long match nearer than SHORT_DISTANCE costs one byte less.
            if run > length or (run == length and index - candidate < SHORT_DISTANCE <= index - best):
                best, length = candidate, run
        return best, length

    def remember(index):
        if index + 1 < count:
            known = positions.setdefault(words[index:index + 2], [])
            known.append(index)
            if len(known) > CANDIDATES:
                del known[0]

    anchor = index = 0
    while index <= count - MINIMUM_MATCH:
        best, length = longest(index)
        if length >= MINIMUM_MATCH:
            # one literal now may uncover a longer match at the next word.
            remember(index)
            later, later_length = longest(index + 1)
            if later_length > length + 1:
                index += 1
                best, length = later, later_length
        if length < MINIMUM_MATCH:
            remember(index)
            index += 1
            continue
        literals = index - anchor
        distance = index - best
        short = distance < SHORT_DISTANCE
        tokens.append(min(literals, LITERAL_FIELD) << 5 | (16 if short else 0)
                      | min(length - MINIMUM_MATCH, MATCH_FIELD))
        if literals >= LITERAL_FIELD:
            _extra_length(tokens, literals - LITERAL_FIELD)
        if short:
            tokens.append(distance)
        if length - MINIMUM_MATCH >= MATCH_FIELD:
            _extra_length(tokens, length - MINIMUM_MATCH - MATCH_FIELD)
        data.extend(words[anchor:index])
        if not short:
            data.append(distance)
        for position in range(index, index + length):
            remember(position)
        index = anchor = index + length
    literals = count - anchor
    tokens.append(min(literals, LITERAL_FIELD) << 5)
    if literals >= LITERAL_FIELD:
        _extra_length(tokens, literals - LITERAL_FIELD)
    data.extend(words[anchor:])
    if len(tokens) & 1:
        tokens.append(0)
    return struct.pack('>H', len(tokens)) + bytes(tokens) + struct.pack(f'>{len(data)}H', *data)


def decode_block(block, size):
    """The inverse of encode_block, for tools and checks; size is the decoded size in bytes."""
    token_bytes = struct.unpack_from('>H', block)[0]
    tokens = block[2:2 + token_bytes]
    cursor, data = 0, 2 + token_bytes
    words = []

    def extra(value):
        nonlocal cursor
        while True:
            byte = tokens[cursor]
            cursor += 1
            value += byte
            if byte != 255:
                return value

    while True:
        token = tokens[cursor]
        cursor += 1
        literals = token >> 5
        if literals == LITERAL_FIELD:
            literals = extra(LITERAL_FIELD)
        distance = 0
        if token & 16:
            distance = tokens[cursor]
            cursor += 1
        length = (token & 15) + MINIMUM_MATCH
        if token & 15 == MATCH_FIELD:
            length = extra(MATCH_FIELD + MINIMUM_MATCH)
        words.extend(struct.unpack_from(f'>{literals}H', block, data))
        data += 2 * literals
        if 2 * len(words) >= size:
            break
        if not token & 16:
            distance = struct.unpack_from('>H', block, data)[0]
            data += 2
        if not distance or distance > len(words):
            raise ValueError('word LZ distance before the block start')
        start = len(words) - distance
        for offset in range(length):
            words.append(words[start + offset])
    if 2 * len(words) != size:
        raise ValueError('word LZ block does not fill its output')
    return struct.pack(f'>{len(words)}H', *words)

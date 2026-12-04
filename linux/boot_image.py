"""PDCKBOOT image headers shared by Linux and full SD package builds."""
import struct
import zlib

LAYOUT = {1: (0x06000000, 0x06000000, 0x800000),
          2: (0x07c00000, 0x07c00000, 0x2000000),
          3: (0xa0000000, 0xa000000c, 0x10000),
          4: (0xa0000000, 0xa000000c, 0x10000),
          5: (0x04000000, 0, 0x800000), 6: (0x05000000, 0, 0x800000)}


def wrap(data, kind):
    base, entry, maximum = LAYOUT[kind]
    if not data or len(data) > maximum or (entry and entry - base >= len(data)):
        raise ValueError('Image vide, trop grande ou entrée hors image')
    header = b'PDCKBOOT' + struct.pack('<7I', 1, kind, base, entry, len(data), zlib.crc32(data), 0x1ff)
    return header + struct.pack('<I', zlib.crc32(header)) + data

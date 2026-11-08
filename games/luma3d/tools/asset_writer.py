"""Emit numeric resources and native catalogues from authored world values.

The existing art resources remain byte-identical. Numeric world arrays are
regenerated directly into the pack; pointers and strings remain native C.
"""
import hashlib
import json
import math
from pathlib import Path
import re
import struct
import asset_pack

SCHEMAS = {
    'uint8_t': ('B',), 'uint16_t': ('H',), 'uint32_t': ('I',),
    'float': ('f',), 'L3Vec3': ('f', 'f', 'f'),
    'L3AssetPoint2': ('f', 'f'), 'L3AssetPart': ('H', 'H', 'f', 'f', 'f'),
}
ORIGINS = ('games/luma3d/world/data.c', 'games/luma3d/world/export_c.py')


class WorldResources:
    """One export transaction, with explicit immutable art inputs."""
    def __init__(self, pack_path, index_path):
        rows = asset_pack.unpack(Path(pack_path).read_bytes())
        index = json.loads(Path(index_path).read_text())
        if len(rows) != len(index) or len({r['name'] for r in index}) != len(index):
            raise ValueError('Resource index count or uniqueness mismatch')
        self.art, self.art_metadata = [], []
        self.existing = {}
        self.resources, self.metadata, self.names = [], [], set()
        for row, meta in zip(rows, index):
            if (row['name'] != meta['name'] or row['size'] != meta['size'] or
                    row['sha256'] != meta['sha256'] or row['offset'] != meta['offset']):
                raise ValueError('Resource index disagrees with pack: ' + row['name'])
            self.existing[row['name']] = (row, dict(meta))
            if meta['source'] not in ORIGINS:
                self.art.append({k: row[k] for k in ('name', 'dtype', 'alignment', 'data')})
                self.art_metadata.append(dict(meta))

    def texture(self, name, width, height):
        """Retain an authored RGB565 texture explicitly identified by the catalogue.

        The pack is the single pixel-data source. This path does not consult
        old optional RGB565 files and cannot silently substitute missing art.
        """
        row, meta = self.existing[name]
        if (name in self.names or meta['ctype'] != 'uint16_t' or
                meta['shape'] != [width * height] or row['size'] != width * height * 2):
            raise ValueError('Invalid or duplicate texture resource ' + name)
        self.resources.append({k: row[k] for k in ('name', 'dtype', 'alignment', 'data')})
        self.metadata.append(meta)
        self.names.add(name)
        return meta['declaration']

    def add(self, name, ctype, values, shape=None):
        """values are scalar fields; floating fields keep the former 7dp export."""
        fields = SCHEMAS[ctype]
        if name in self.names or any(r['name'] == name for r in self.art):
            raise ValueError('Duplicate resource ' + name)
        if not values or len(values) % len(fields):
            raise ValueError('Incomplete typed resource ' + name)
        count = len(values) // len(fields)
        shape = list(shape) if shape is not None else [count]
        if any(type(x) is not int or x <= 0 for x in shape) or math.prod(shape) != count:
            raise ValueError('Invalid dimensions for ' + name)
        codec = struct.Struct('<' + ''.join(fields))
        payload = bytearray()
        for start in range(0, len(values), len(fields)):
            record = []
            for value, kind in zip(values[start:start + len(fields)], fields):
                if kind == 'f':
                    if not math.isfinite(value):
                        raise ValueError('Nonfinite resource ' + name)
                    value = float(f'{value:.7f}')
                record.append(value)
            payload.extend(codec.pack(*record))
        declaration = f'extern const {ctype} {name}' + ''.join(f'[{n}]' for n in shape) + ';'
        dtype = {'uint8_t': 'u8', 'uint16_t': 'u16', 'uint32_t': 'u32', 'float': 'f32'}.get(ctype, 'u8')
        self.resources.append(dict(name=name, dtype=dtype, alignment=32, data=bytes(payload)))
        self.metadata.append(dict(name=name, ctype=ctype, shape=shape,
            element_bytes=codec.size, wire_fields=list(fields), declaration=declaration,
            source=ORIGINS[1]))
        self.names.add(name)
        return declaration

    def render(self, catalogue):
        """Validate all outputs before returning their bytes to the exporter."""
        rows = self.resources + self.art
        metadata = self.metadata + self.art_metadata
        blob = asset_pack.pack(rows)
        decoded = asset_pack.unpack(blob)
        for row, meta in zip(decoded, metadata):
            meta.update(offset=row['offset'], size=row['size'], sha256=row['sha256'])
        assembly = [
            '/* One immutable LE pack, aliases preserve typed C APIs. */',
            '.section .rodata.l3assets,"a",@progbits', '.balign 32',
            '.global l3_resource_blob', '.type l3_resource_blob,@object', 'l3_resource_blob:',
            '.incbin "assets/game_assets.l3ap"', '.size l3_resource_blob, .-l3_resource_blob',
            '.macro RESOURCE name, offset, bytes', '.global \\name', '.type \\name,@object',
            '.set \\name,l3_resource_blob+\\offset', '.size \\name,\\bytes', '.endm',
        ]
        assembly += [f'RESOURCE {r["name"]}, {r["offset"]}, {r["size"]}' for r in metadata]
        assembly += ['.section .note.GNU-stack,"",@progbits']
        declarations = re.findall(r'^extern const .*;$', catalogue, re.M)
        text = re.sub(r'^extern const .*;\n?', '', catalogue, flags=re.M)
        first = text.index('const L3AssetTexture l3_asset_textures')
        geometry = text.index('const L3AssetGroup l3_asset_groups')
        scene = text.index('const L3AssetInstance l3_asset_instances')
        common = '#include "generated.h"\n#include "packed_world.h"\n'
        header = ['#ifndef L3_PACKED_WORLD_H', '#define L3_PACKED_WORLD_H',
                  '#include "generated.h"', *declarations,
                  '#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__',
                  '#error packed assets require a little-endian target', '#endif']
        for ctype in sorted({r['ctype'] for r in self.metadata}):
            size = struct.calcsize('<' + ''.join(SCHEMAS[ctype]))
            header.append(f'_Static_assert(sizeof({ctype})=={size},"packed {ctype} layout");')
        header.append('#endif')
        files = {
            'world/packed_world.h': '\n'.join(header) + '\n',
            'world/packed_materials.c': common + text[first:geometry],
            'world/packed_meshes.c': common + text[geometry:scene],
            'world/packed_scene.c': common + text[scene:],
            'assets/packed_assets.S': '\n'.join(assembly) + '\n',
        }
        for name, content in files.items():
            if len(content.splitlines()) > 1000:
                raise ValueError('Generated code exceeds 1000 lines: ' + name)
        output = {name: data.encode() for name, data in files.items()}
        output['assets/game_assets.l3ap'] = blob
        output['assets/resource_index.json'] = (json.dumps(metadata, indent=2) + '\n').encode()
        return output


def write_outputs(output_root, files):
    """Write an already validated export; caller chooses its destination."""
    for name, data in files.items():
        path = Path(output_root) / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    return {name: hashlib.sha256(data).hexdigest() for name, data in files.items()}

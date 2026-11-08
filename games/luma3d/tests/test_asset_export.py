#!/usr/bin/env python3
"""Validate direct packing against the qualified runtime resources and bad inputs.

No canonical file is written. Authored JSON fixtures and generated test outputs
are temporary; original pixels are referenced once from the qualified pack.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

GAME = Path(__file__).resolve().parents[1]
EXPORT = GAME/'world/export_c.py'
PACK = GAME/'assets/game_assets.l3ap'
INDEX = GAME/'assets/resource_index.json'
TEXTURES = GAME/'assets/world_textures.json'


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out',type=Path,required=True)
    args=parser.parse_args()
    results = []
    started = time.monotonic()
    with tempfile.TemporaryDirectory(prefix='luma-pack-') as temporary:
        tmp = Path(temporary)
        world = tmp/'authored/world'
        world.mkdir(parents=True)
        (world.parent/'art').mkdir()
        for name in ('scene.json', 'meshes.json', 'heightfield.json', 'generated.h'):
            shutil.copyfile(GAME/'world'/name, world/name)
        shutil.copyfile(GAME/'art/material_selection.json', world.parent/'art/material_selection.json')
        original = {str(p):digest(p) for p in (PACK, INDEX, TEXTURES,
                    *[GAME/'world'/n for n in ('scene.json','meshes.json','heightfield.json')])}

        def run(name, extra=(), ok=True):
            out = tmp/name
            command = [sys.executable, '-B', str(EXPORT), '--world-dir', str(world),
                       '--pack', str(PACK), '--index', str(INDEX),
                       '--textures', str(TEXTURES), '--output-dir', str(out), *map(str,extra)]
            then = time.monotonic()
            r = subprocess.run(command, capture_output=True, text=True, timeout=60)
            assert (r.returncode == 0) == ok, (name, r.stdout, r.stderr)
            if not ok:
                assert not out.exists(), (name, 'Invalid export wrote output')
            results.append(dict(name=name, expected_success=ok, status=r.returncode,
                                seconds=time.monotonic()-then))
            return out

        exact = run('exact')
        assert digest(exact/'assets/game_assets.l3ap') == digest(PACK)
        a = json.loads(INDEX.read_text())
        b = json.loads((exact/'assets/resource_index.json').read_text())
        assert len(a) == len(b)
        assert all((x['name'],x['size'],x['sha256']) == (y['name'],y['size'],y['sha256'])
                   for x,y in zip(a,b))
        for name in ('packed_materials.c','packed_meshes.c','packed_scene.c'):
            assert (exact/'world'/name).read_bytes() == (GAME/'world'/name).read_bytes()
        for path in exact.rglob('*'):
            if path.suffix in ('.c','.h','.S'):
                assert len(path.read_text().splitlines()) <= 1000, path
        again = run('repeat')
        assert (exact/'assets/game_assets.l3ap').read_bytes() == (again/'assets/game_assets.l3ap').read_bytes()
        meshes = json.loads((world/'meshes.json').read_text())
        next(iter(meshes['meshes'].values()))['vertices'][0][0] += .125
        (world/'meshes.json').write_text(json.dumps(meshes))
        changed = run('mesh_edit')
        c = json.loads((changed/'assets/resource_index.json').read_text())
        delta = [x['name'] for x,y in zip(a,c) if x['sha256'] != y['sha256']]
        assert delta and all(n.startswith(('l3_vertices_', 'l3_faces_')) for n in delta), delta
        shutil.copyfile(GAME/'world/meshes.json', world/'meshes.json')
        bank = tmp/'texture'; bank.mkdir()
        raw = bytearray((GAME/'art/grass.rgb565').read_bytes()); raw[0] ^= 1
        (bank/'grass.rgb565').write_bytes(raw)
        changed = run('texture_edit', ['--texture-dir',bank,'--texture-id','grass'])
        c = json.loads((changed/'assets/resource_index.json').read_text())
        assert [x['name'] for x,y in zip(a,c) if x['sha256'] != y['sha256']] == ['l3_tex_0']
        run('unknown_texture', ['--texture-dir',bank,'--texture-id','missing'], False)
        run('duplicate_texture', ['--texture-dir',bank,'--texture-id','grass','--texture-id','grass'], False)
        run('missing_file', ['--texture-dir',bank,'--texture-id','roof'], False)
        run('implicit_replacement', ['--texture-dir',bank], False)
        (bank/'grass.rgb565').write_bytes(b'\x00')
        run('short_texture', ['--texture-dir',bank,'--texture-id','grass'], False)
        damaged = tmp/'damaged.l3ap'
        raw = bytearray(PACK.read_bytes()); raw[-1] ^= 1; damaged.write_bytes(raw)
        run('bad_pack', ['--pack',damaged], False)
        wrong = tmp/'bad_index.json'; entries=json.loads(INDEX.read_text())
        entries[0]['sha256']='0'*64; wrong.write_text(json.dumps(entries))
        run('bad_index', ['--index',wrong], False)
        texture_list=json.loads(TEXTURES.read_text()); texture_list['textures'][0]['width'] += 1
        wrong.write_text(json.dumps(texture_list))
        run('bad_dimensions', ['--textures',wrong], False)
        texture_list=json.loads(TEXTURES.read_text()); texture_list['textures'][0]['resource']='l3_tex_1'
        wrong.write_text(json.dumps(texture_list))
        run('bad_order', ['--textures',wrong], False)
        assert original == {path:digest(Path(path)) for path in original}
    result=dict(passed=True,hardware=False,seconds=time.monotonic()-started,
                resources=len(a),catalogues_byte_identical=3,records=results,
                inputs={str(p):digest(p) for p in (EXPORT,GAME/'tools/asset_writer.py',
                        GAME/'tools/asset_pack.py',TEXTURES,PACK,INDEX)})
    args.out.parent.mkdir(parents=True,exist_ok=True)
    args.out.write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(dict(passed=True,scenarios=len(results),seconds=result['seconds'])))


if __name__=='__main__':
    main()

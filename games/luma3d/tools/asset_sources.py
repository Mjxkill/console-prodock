"""World linker inputs for current assets or an explicit historical source tree.

Historical renderer tests accept frozen pre-pack trees. Ambiguous mixed layouts
are rejected; the maintained layout is always the packed one.
"""
from pathlib import Path


def world_sources(game):
    game=Path(game)
    legacy=game/'world/data.c'
    assembly=game/'assets/packed_assets.S'
    if legacy.exists():
        if assembly.exists():
            raise ValueError('Mixed legacy and packed world sources: '+str(game))
        return [legacy]
    result=[game/'world'/name for name in
            ('packed_materials.c','packed_meshes.c','packed_scene.c')]+[assembly]
    for path in result+[game/'assets/game_assets.l3ap',game/'world/packed_world.h']:
        if not path.is_file():
            raise FileNotFoundError(path)
    return result


def world_inputs(game):
    sources=world_sources(game)
    if sources[0].name=='data.c':
        return sources
    return sources+[Path(game)/'assets/game_assets.l3ap',Path(game)/'world/packed_world.h']

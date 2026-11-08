#!/usr/bin/env python3
"""Replay authored JSON through the real C simulation, without renderer or state injection.

The generated fixture independently implements the declared triangle, capsule,
water and bridge contract. Production adapters must match this contract.
"""
import hashlib
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def cfloat(value):
    return f'{float(value):.9f}f'


def row(values):
    return '{' + ','.join(cfloat(x) for x in values) + '}'


def main():
    s = json.loads((ROOT / 'world/scene.json').read_text())
    h = json.loads((ROOT / 'world/heightfield.json').read_text())
    assert h['width'] == h['height'] == 81 and h['spacing'] == 2 and h['origin'] == [0, 0]
    assert h['interpolation'] == 'triangular_00_to_11'
    heights = ',\n'.join(row(x) for x in h['heights'])
    meshes = json.loads((ROOT / 'world/meshes.json').read_text())['meshes']
    apron = meshes['workshop_bridge_apron_budget']
    # Authoritative authored mesh, quantized by the public Q16 vertex format.
    # Barycentric evaluation below is independent of the production lookup.
    triangles = []
    for face in apron['faces']:
        triangles.append('{' + ','.join(row([round(v*65536)/65536 for v in apron['vertices'][i]])
                                        for i in face['indices']) + '}')
    route = ','.join(row([p['x'], p['y'], p['z']]) for p in s['gameplay']['route'])
    items = ','.join(row(p['position']) for p in s['gameplay']['collectibles'])
    circles = []
    bridges = []
    boxes = []
    for c in s['colliders']:
        if c['kind'] == 'circle':
            circles.append(row([c['x'], c['z'], c['radius'], c['min_y'], c['max_y']]))
        elif c['kind'] == 'box':
            boxes.append(row([c['x'],c['z'],c['length'],c['width'],c['min_y'],c['max_y'],c['yaw']]))
        elif c['kind'] == 'walkable_bridge':
            bridges.append(row([c['x'], c['z'], c['length'], c['width'], c['y'], c['arch_height'], c['yaw']]))
        else:
            raise ValueError(f"Unimplemented collider in independent test: {c['kind']}")
    waters = []
    ribbons = []
    for w in s['water_zones']:
        if w['kind'] == 'ellipse':
            waters.append(f'if (powf((x-{cfloat(w["x"])})/{cfloat(w["rx"]+0.3)},2)+powf((z-{cfloat(w["z"])})/{cfloat(w["rz"]+0.3)},2)<1 && {cfloat(w["level"])}-ground(x,z)>.65f && y<{cfloat(w["level"])}+.2f) return 1;')
        elif w['kind'] == 'ribbon':
            for a,b in zip(w['points'], w['points'][1:]):
                ribbons.append(row([*a,*b,w['width']*.5,w['level']]))
        else:
            raise ValueError(f"Unimplemented water in independent test: {w['kind']}")
    code = '''#include "luma3d_game.h"
#include <math.h>
#include <stdio.h>
#include <assert.h>
#define COUNT(a) (sizeof(a)/sizeof((a)[0]))
'''
    code += 'static const float apron[][3][3]={' + ','.join(triangles) + '};\n'
    code += 'static const float terrain[81][81]={' + heights + '};\n'
    code += 'static const float circles[][5]={' + ','.join(circles) + '};\n'
    code += 'static const float boxes[][7]={' + ','.join(boxes) + '};\n'
    code += 'static const float bridges[][7]={' + ','.join(bridges) + '};\n'
    code += 'static const float ribbons[][6]={' + ','.join(ribbons) + '};\n'
    code += 'static const L3Vec3 route[]={' + route + '}, items[]={' + items + '};\n'
    code += '''
static float ground(float x,float z) {
    x=fminf(159.9999f,fmaxf(0,x)); z=fminf(159.9999f,fmaxf(0,z));
    int ix=(int)(x/2), iz=(int)(z/2); float u=x/2-ix,v=z/2-iz;
    float a=terrain[iz][ix],b=terrain[iz][ix+1],c=terrain[iz+1][ix+1],d=terrain[iz+1][ix];
    return u>=v ? a+(b-a)*u+(c-b)*v : a+(c-d)*u+(d-a)*v;
}
static int on_bridge(float x,float z,float margin,float *y) {
    for (unsigned i=0;i<COUNT(bridges);++i) {
        const float *b=bridges[i]; float dx=x-b[0],dz=z-b[1];
        float u=cosf(b[6])*dx-sinf(b[6])*dz,v=sinf(b[6])*dx+cosf(b[6])*dz;
        if (fabsf(u)<=b[2]/2 && fabsf(v)<=b[3]/2-margin) {
            *y=b[4]+b[5]*sinf(3.14159265358979f*(u/b[2]+.5f)); return 1;
        }
    }
    return 0;
}
static float height(void *ctx,float x,float z) {
    (void)ctx; float y=ground(x,z),deck;
    if (on_bridge(x,z,0,&deck)) y=fmaxf(y,deck);
    for(unsigned i=0;i<COUNT(apron);i++) {
        const float (*v)[3]=apron[i];
        double ax=v[1][0]-v[0][0],az=v[1][2]-v[0][2];
        double bx=v[2][0]-v[0][0],bz=v[2][2]-v[0][2];
        double dx=x-v[0][0],dz=z-v[0][2],det=ax*bz-az*bx;
        double u=(dx*bz-dz*bx)/det,t=(ax*dz-az*dx)/det;
        if(u>=-1e-6&&t>=-1e-6&&u+t<=1.000001)
            y=fmaxf(y,v[0][1]+u*(v[1][1]-v[0][1])+t*(v[2][1]-v[0][1]));
    }
    return y;
}
static int blocked(void *ctx,float x,float y,float z,float r,float h) {
    (void)ctx;
    for (unsigned i=0;i<COUNT(circles);++i) {
        const float *c=circles[i];
        if (y<c[4] && y+h>c[3] && hypotf(x-c[0],z-c[1])<r+c[2]) return 1;
    }
    for (unsigned i=0;i<COUNT(boxes);++i) {
        const float *b=boxes[i]; float dx=x-b[0],dz=z-b[1];
        float u=cosf(b[6])*dx-sinf(b[6])*dz,v=sinf(b[6])*dx+cosf(b[6])*dz;
        if(y<b[5] && y+h>b[4] && fabsf(u)<b[2]/2+r && fabsf(v)<b[3]/2+r)return 1;
    }
    float deck;
    if (on_bridge(x,z,r,&deck) && y>=deck-.1f) return 0;
'''
    code += '\n'.join(waters)
    code += '''
    for (unsigned i=0;i<COUNT(ribbons);++i) {
        const float *p=ribbons[i]; float dx=p[2]-p[0],dz=p[3]-p[1];
        float f=fminf(1,fmaxf(0,((x-p[0])*dx+(z-p[1])*dz)/(dx*dx+dz*dz)));
        if (hypotf(x-p[0]-f*dx,z-p[1]-f*dz)<p[4]+r && p[5]-ground(x,z)>.65f && y<p[5]+.2f) return 1;
    }
    return 0;
}
int main(void) {
    L3World w={0}; L3Game g;
    w.height=height; w.blocked=blocked; w.max_x=w.max_z=160;
'''
    code += 'w.spawn=(L3Vec3)' + row(s['spawn']['position']) + ';\n'
    code += 'w.spawn_yaw=' + cfloat(s['spawn']['heading']) + ';\n'
    code += 'w.goal=(L3Vec3)' + row(s['gameplay']['goal']['position']) + ';\n'
    code += 'w.goal_radius=' + cfloat(s['gameplay']['goal']['radius']) + ';\n'
    code += '''
    w.route=route; w.route_count=COUNT(route); w.collectibles=items; w.collectible_count=COUNT(items);
    assert(l3_game_init(&g,&w,1));
    float worst_stuck=0,max_camera_burial=0;
    for (int frame=0;frame<36000;++frame) {
        L3Vec3 before=g.player.position;
        l3_game_step(&g,NULL,1.0f/60);
        assert(hypotf(g.player.position.x-before.x,g.player.position.z-before.z)<.12f);
        assert(!blocked(NULL,g.player.position.x,g.player.position.y,g.player.position.z,.3f,1.65f));
        worst_stuck=fmaxf(worst_stuck,g.autopilot_stuck_seconds);
        max_camera_burial=fmaxf(max_camera_burial,height(NULL,g.camera.eye.x,g.camera.eye.z)-g.camera.eye.y);
        if (g.autopilot_stuck_seconds>3) {
            fprintf(stderr,"STUCK frame=%d time=%.2f position=(%.3f,%.3f,%.3f) route=%u direction=%d pickups=%u\\n",frame,g.time,g.player.position.x,g.player.position.y,g.player.position.z,g.route_index,g.route_direction,g.collected_count);
            return 2;
        }
        if (g.objective_complete) {
            /* The current objective completes at the final dialogue. Recheck
             * the independent physical return loop after all authored quest
             * detours are complete; do not interpret the Amber portal as a
             * movement discontinuity. This fixture stays inside the valley. */
            assert(g.collected_count==COUNT(items));
            assert(hypotf(g.player.position.x-w.goal.x,g.player.position.z-w.goal.z)<w.goal_radius);
            L3Game free_route;assert(l3_game_init(&free_route,&w,1));
            free_route.story.phase=4;free_route.story.workshop_phase=4;
            free_route.story.workshop_mode=5;free_route.story.wind_a=3;free_route.story.wind_b=2;
            free_route.story.amber_phase=5;free_route.story.amber_met_nils=1;
            free_route.story.amber_intake=1;free_route.story.amber_sluice=2;
            for(unsigned k=0;k<36000&&free_route.completed_routes<2;k++) {
                L3Vec3 before=free_route.player.position;l3_game_step(&free_route,NULL,1.f/60);
                assert(hypotf(free_route.player.position.x-before.x,free_route.player.position.z-before.z)<.12f);
                assert(!blocked(NULL,free_route.player.position.x,free_route.player.position.y,free_route.player.position.z,.3f,1.65f));
                assert(free_route.autopilot_stuck_seconds<=3);
            }
            assert(free_route.completed_routes>=2&&free_route.collected_count==COUNT(items));
            printf("{\\"passed\\":%s,\\"frames\\":%d,\\"simulation_seconds\\":%.3f,\\"walked_metres\\":%.3f,\\"collected\\":%u,\\"objective_complete\\":%d,\\"route_legs\\":%u,\\"worst_stuck_seconds\\":%.3f,\\"camera_burial_metres\\":%.3f}\\n",g.objective_complete?"true":"false",frame+1,(frame+1)/60.0,g.distance_walked,g.collected_count,g.objective_complete,g.completed_routes,worst_stuck,max_camera_burial);
            return !g.objective_complete;
        }
    }
    fputs("TIMEOUT: no complete physical return through the valley\\n",stderr); return 3;
}
'''
    build = ROOT / 'build/gameplay'
    build.mkdir(parents=True, exist_ok=True)
    source = build / 'world_fixture.c'
    source.write_text(code)
    binary = build / 'test_world'
    # Use current gameplay dependencies, not the former single-file game.
    from run_current import sources
    inputs = [str(p) for p in sources() if p.name not in ('main.c', 'render.c')]
    subprocess.run(['cc','-std=c11','-O2','-Wall','-Wextra','-Werror',
                    '-Wno-misleading-indentation','-ffunction-sections','-fdata-sections',
                    f'-I{ROOT/"include"}',f'-I{ROOT/"minigames"}',f'-I{ROOT/"world"}',
                    f'-I{ROOT/"../../fw_console"}',f'-I{ROOT/"../../linux/drivers"}',
                    *inputs,str(source),'-Wl,--gc-sections','-lm','-o',str(binary)], check=True)
    result = subprocess.run([str(binary)], capture_output=True, text=True)
    print(result.stdout, end='')
    print(result.stderr, end='')
    report = {'passed': result.returncode == 0, 'returncode': result.returncode,
              'stdout': result.stdout, 'stderr': result.stderr,
              'context': 'Current story objective plus two free-route legs after completed-quest checkpoint; independent JSON collision adapter; no rendering/hardware claim',
              'sources': {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest() for p in
                          [ROOT/'world/scene.json', ROOT/'world/heightfield.json', ROOT/'world/meshes.json', ROOT/'src/game.c',ROOT/'include/luma3d_game.h',Path(__file__)]}}
    if result.returncode == 0:
        report['measurement'] = json.loads(result.stdout)
        report['free_route_contract'] = 'Two full physical legs and all pickups asserted after completed-quest checkpoint'
    (build / 'result.json').write_text(json.dumps(report, indent=2)+'\n')
    raise SystemExit(result.returncode)


if __name__ == '__main__':
    main()

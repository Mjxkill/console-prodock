/* Include ONCE after mini_ui.c's existing static artwork functions. This
 * adds no independent palette/font copy. Ordinary mini_ui remains unchanged. */
#include "l3_puzzle_presentation.h"
#include <math.h>
static uint16_t puzzle_565(unsigned v)
{unsigned r=(v>>12)&63,g=(v>>6)&63,b=v&63;return (uint16_t)((((r*31+31)/63)<<11)|(g<<5)|((b*31+31)/63));}
static void puzzle_publish(L3Render *r,unsigned offset,const void *data,unsigned bytes,L3PuzzleUiCache *cache)
{
    const uint8_t *src=data;for(unsigned i=0;i<bytes;i+=4){uint32_t v;memcpy(&v,src+i,4);*(volatile uint32_t *)(r->memory+offset+i)=v;}
    cache->asset_bytes+=bytes;
}
static void puzzle_restore(Canvas *c,int x,int y,int w,int h)
{
    const uint8_t *background=c->w==800?puzzle_background_800:puzzle_background_1280;
    for(int yy=y;yy<y+h;yy++)memcpy(c->pixels+(size_t)yy*c->w+x,background+(size_t)yy*c->w+x,(size_t)w);
}
static void puzzle_numbers(Canvas *c,const L3MiniView *v,int sx)
{
    int x=sx+unit(c,17),y=unit(c,123),w=c->w-sx-unit(c,28)-2*unit(c,17),f=font_index(c,0),body=font_index(c,1);char n[48];
    snprintf(n,sizeof(n),"%u / %u",v->progress,v->target);int number=font_index(c,2);if(text_width(number,n)>w)number=body;label(c,x,y,number,n,WHITE);
    meter(c,x,unit(c,161),w,v->progress,v->target,v->status==L3_MINI_WON?GREEN:GOLD);
    snprintf(n,sizeof(n),"SCORE  %u",v->score);label(c,x,unit(c,181),f,n,MUTED);
}
static L3PuzzleChromeKey puzzle_key(const L3Game *g,const L3MiniView *v)
{return (L3PuzzleChromeKey){v->kind,v->status,v->score,v->target,v->lives,v->progress,g->activities.arcade.won,g->showcase_status,g->showcase_stage};}
static void puzzle_body(Canvas *base,uint8_t *pixels,unsigned kind,unsigned cell,unsigned id)
{
    Canvas c=*base;c.pixels=pixels;c.w=c.h=128;memset(pixels,0,128*128);
    static const unsigned colors[10]={0,0,4,1,6,3,2,7,5,5};
    tile(&c,0,0,(int)cell,kind==L3_MINI_BLOCKS?id%8:colors[id],kind==L3_MINI_BLOCKS&&id>=8);
    if(kind==L3_MINI_MERGE1024){
        unsigned value=2u<<id,exponent=id+1;char number[12];snprintf(number,sizeof(number),"%u",value);
        int f=font_index(&c,3);if(text_width(f,number)>(int)cell-unit(&c,14))f=font_index(&c,2);if(text_width(f,number)>(int)cell-unit(&c,14))f=font_index(&c,4);
        centered(&c,0,((int)cell-(int)puzzle_fonts[f].height)/2-1,(int)cell,f,number,exponent<=2?INK:WHITE);
        if(value>=512)box(&c,(int)cell/3,(int)cell-unit(&c,10),(int)cell/3,1,exponent==10?WHITE:GOLD_LIGHT);
    }
    for(unsigned i=0;i<128*128;i++)if(pixels[i]==SHADOW)pixels[i]=0;
}
int l3_puzzle_ui_bake(L3Render *r,const L3Game *g,const L3MiniView *v,const L3PuzzleLayout *l,L3PuzzleGpuAssets *a,L3PuzzleUiCache *cache)
{
    if(!r || !g || !v || !l || !a || !cache || !r->mini_pixels || !r->memory)return 0;
    Canvas c={r,r->mini_pixels,(int)r->width*2,(int)r->height*2,r->height==360?3:2,r->height==360};int sx=c.w-unit(&c,244);
    memcpy(c.pixels,c.w==800?puzzle_background_800:puzzle_background_1280,(size_t)c.w*c.h);
    header(&c,v->kind,v->status,g->activities.arcade.won&(1u<<v->kind));L3MiniView empty=*v;memset(empty.cells,0,sizeof(empty.cells));board(&c,&empty,sx);footer(&c,g);
    cache->nx=(unsigned)(sx+unit(&c,17));cache->ny=(unsigned)unit(&c,123);cache->nw=(unsigned)(c.w-sx-unit(&c,28)-2*unit(&c,17));cache->nh=(unsigned)unit(&c,80);
    uint8_t *back=realloc(cache->number_back,cache->nw*cache->nh);if(!back)return 0;cache->number_back=back;
    glass_panel(&c,sx,unit(&c,86),c.w-sx-unit(&c,28),c.h-unit(&c,140));
    for(unsigned y=0;y<cache->nh;y++)memcpy(back+y*cache->nw,c.pixels+(y+cache->ny)*(unsigned)c.w+cache->nx,cache->nw);
    puzzle_restore(&c,sx,unit(&c,86),c.w-sx-unit(&c,28),c.h-unit(&c,140));sidebar(&c,g,v,sx);
    memset(a,0,sizeof(*a));unsigned stride=(l->window_width*2+31)&~31u;unsigned bgbytes=stride*l->window_height;
    uint16_t *work=calloc(1,bgbytes>512*512*2?bgbytes:512*512*2);if(!work)return 0;
    a->background=(gpu_target){PRODOCK_GPU_BASE+(14u<<20),0,l->window_width,l->window_height,stride,stride};
    unsigned slot=v->kind==L3_MINI_BLOCKS?64:128,aw=slot*4,ah=slot*(v->kind==L3_MINI_BLOCKS?4:3),atlasbytes=aw*ah*2;
    unsigned bodyoff=(14u<<20)+bgbytes,shadowoff=bodyoff+atlasbytes;
    if(shadowoff+32768>(15u<<20)){free(work);return 0;}
    a->bodies=(gpu_texture_level){PRODOCK_GPU_BASE+bodyoff,aw,ah,aw*2,GPU_RGB565,0,0,0};
    a->shadow=(gpu_texture_level){PRODOCK_GPU_BASE+shadowoff,128,128,256,GPU_ARGB4444,0,0,0};a->body_width=a->body_height=l->cell;
    for(unsigned y=0;y<l->window_height;y++)for(unsigned x=0;x<l->window_width;x++)work[y*stride/2+x]=puzzle_565(r->hud_palette.rgb[c.pixels[(y+l->window_y)*(unsigned)c.w+x+l->window_x]]);
    puzzle_publish(r,14u<<20,work,bgbytes,cache);memset(work,0,512*512*2);uint8_t pixels[128*128];
    for(unsigned i=0;i<(v->kind==L3_MINI_BLOCKS?16u:10u);i++){
        puzzle_body(&c,pixels,v->kind,l->cell,i);a->uv_x[i]=(i%4)*slot;a->uv_y[i]=(i/4)*slot;
        for(unsigned y=0;y<slot;y++)for(unsigned x=0;x<slot;x++){unsigned index=pixels[y*128+x];uint16_t color=index?puzzle_565(r->hud_palette.rgb[index]):0;work[(a->uv_y[i]+y)*aw+a->uv_x[i]+x]=index && !color?1:color;}
    }
    puzzle_publish(r,bodyoff,work,atlasbytes,cache);
    for(unsigned y=0;y<128;y++)for(unsigned x=0;x<128;x++){
        double dx=fmax(fabs((double)x-63.5)-42,0),dy=fmax(fabs((double)y-63.5)-42,0),d=sqrt(dx*dx+dy*dy),alpha=fmax(0,fmin(1,(17-d)/17));work[y*128+x]=(uint16_t)((unsigned)(alpha*15+.5)<<12);
    }
    puzzle_publish(r,shadowoff,work,32768,cache);free(work);
    for(unsigned y=0;y<l->window_height;y++)memset(c.pixels+(y+l->window_y)*(unsigned)c.w+l->window_x,0,l->window_width);
    cache->key=puzzle_key(g,v);cache->valid=1;cache->revision++;if(!cache->revision)cache->revision=1;cache->page_revision[0]=cache->page_revision[1]=0;
    cache->rasterized_pixels+=(unsigned)c.w*c.h;r->mini_canvas_stamp=r->mini_stamp[0]=r->mini_stamp[1]=0;return 1;
}
static void puzzle_upload_rect(Canvas *c,L3PuzzleUiCache *cache,unsigned page,int x,int y,int w,int h,int force)
{
    int end=(x+w+3)&~3;x&=~3;w=end-x; /* actual rectangles below are expanded at the right too */
    if(x+w>c->w)w=c->w-x;
    for(int yy=y;yy<y+h;yy++){
        size_t at=(size_t)yy*c->w+x;const uint8_t *src=c->pixels+at;uint8_t *old=c->r->mini_shadow[page]+at;cache->scanned_bytes+=(unsigned)w;
        for(int xx=0;xx<w;xx+=4){uint32_t a,b;memcpy(&a,src+xx,4);memcpy(&b,old+xx,4);if(force||a!=b){*(volatile uint32_t *)(c->r->memory+MINI_BASE+page*MINI_PAGE+at+(unsigned)xx)=a;memcpy(old+xx,&a,4);cache->published_bytes+=4;c->r->mini_bytes+=4;}}
    }
}
int l3_puzzle_ui_chrome(L3Render *r,const L3Game *g,const L3MiniView *v,struct prodock_scene *scene,L3PuzzleUiCache *cache)
{
    if(!r || !g || !v || !scene || !cache || !cache->valid)return 0;
    Canvas c={r,r->mini_pixels,(int)r->width*2,(int)r->height*2,r->height==360?3:2,r->height==360};int sx=c.w-unit(&c,244);L3PuzzleChromeKey key=puzzle_key(g,v),old=cache->key;
    if(memcmp(&key,&old,sizeof(key))){
        if(key.status!=old.status || key.won!=old.won){puzzle_restore(&c,0,0,c.w,unit(&c,72));header(&c,key.kind,key.status,key.won&(1u<<key.kind));cache->rasterized_pixels+=(unsigned)c.w*unit(&c,72);}
        if(key.status!=old.status){puzzle_restore(&c,sx,unit(&c,86),c.w-sx-unit(&c,28),c.h-unit(&c,140));sidebar(&c,g,v,sx);cache->rasterized_pixels+=(unsigned)(c.w-sx-unit(&c,28))*(c.h-unit(&c,140));}
        else if(key.score!=old.score || key.progress!=old.progress || key.target!=old.target){
            for(unsigned y=0;y<cache->nh;y++)memcpy(c.pixels+(y+cache->ny)*(unsigned)c.w+cache->nx,cache->number_back+y*cache->nw,cache->nw);
            puzzle_numbers(&c,v,sx);cache->rasterized_pixels+=cache->nw*cache->nh;
        }
        if(key.showcase!=old.showcase || key.stage!=old.stage){puzzle_restore(&c,0,c.h-unit(&c,36),c.w,unit(&c,36));footer(&c,g);cache->rasterized_pixels+=(unsigned)c.w*unit(&c,36);}
        cache->key=key;cache->revision++;if(!cache->revision){cache->revision=1;cache->page_revision[0]=cache->page_revision[1]=0;}
    }
    unsigned page=r->frame&1;if(cache->page_revision[page]!=cache->revision){
        if(!cache->page_revision[page])puzzle_upload_rect(&c,cache,page,0,0,c.w,c.h,1);
        else {puzzle_upload_rect(&c,cache,page,0,0,c.w,unit(&c,72),0);puzzle_upload_rect(&c,cache,page,sx,unit(&c,86),c.w-sx, c.h-unit(&c,140),0);puzzle_upload_rect(&c,cache,page,0,c.h-unit(&c,36),c.w,unit(&c,36),0);}
        cache->page_revision[page]=cache->revision;r->mini_uploads++;
    }
    uint32_t *layer=scene->layers[0];layer[0]=PRODOCK_GPU_BASE+MINI_BASE+page*MINI_PAGE;layer[1]=(unsigned)c.w|((unsigned)c.h<<16);layer[2]=0;layer[3]=layer[1];layer[4]=0;layer[5]=(unsigned)c.w;layer[6]=3;scene->layers_enabled=1;return 1;
}

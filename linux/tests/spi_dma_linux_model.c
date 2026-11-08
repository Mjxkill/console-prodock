// SPDX-License-Identifier: GPL-2.0-or-later
/* Actual Linux adapter/probe/pages/bridge, with kernel and shared transfer
 * dependencies modeled. The shared sequencer has its own real-core tests. */
#include "kernel.h"
#include "dma-probe.h"
#include "prodock-spi-pio.h"
#include <stdio.h>
#include <stdlib.h>
static struct spi_controller ctlr;
static struct platform_device platform;
static unsigned regs[1024],gpio[32],dmaregs[1024];
static struct resource dma_resource={0xf0c00000,0xf0c00fff};
static struct resource spi_resource={0xf0b00000,0xf0b00fff};
static int missing,region_busy,map_fail,alloc_fail,pages_fail,cpus=1;
static int cap_error,cap_bad,sync_error,init_error,recovery_error,register_error;
static int exchange_error,speed_error,unsafe_init,unsafe_register;
static unsigned claims,releases,unmaps,frees,page_frees,spi_inits;
static unsigned registers,cache_calls,cap_calls,exchanges,recoveries,speeds,writes;
static unsigned checks,reads,configured=80000000;
static uint64_t physical=0x10000000;
static struct sd_dma *last_dma;
static unsigned char *allocation;
static void inject_unsafe(int mode);
static void check(int ok,const char *s)
{ ++checks;if(!ok){fprintf(stderr,"FAIL: %s\n",s);exit(1);} }
struct spi_controller *devm_spi_alloc_host(struct device *d,size_t n)
{(void)d;free(ctlr.data);memset(&ctlr,0,sizeof(ctlr));ctlr.data=calloc(1,n);return &ctlr;}
void *spi_controller_get_devdata(struct spi_controller *c){return c->data;}
void *devm_platform_ioremap_resource(struct platform_device *p,unsigned n)
{(void)p;return n?gpio:regs;}
int device_property_read_u32(struct device *d,const char *name,u32 *v)
{(void)d;check(!strcmp(name,"clock-frequency"),"clock property");*v=configured;return 0;}
int devm_spi_register_controller(struct device *d,struct spi_controller *c)
{(void)d;(void)c;++registers;inject_unsafe(unsafe_register);return register_error;}
bool IS_ERR(const void *p){(void)p;return false;}
int PTR_ERR(const void *p){(void)p;return -EIO;}
u32 readl(const void *p){++reads;return *(const u32 *)p;}
void writel(u32 v,void *p){++writes;*(u32 *)p=v;}
void dev_err(struct device *d,const char *s,...){(void)d;(void)s;}
struct resource *platform_get_resource_byname(struct platform_device *p,unsigned t,const char *n)
{(void)p;check(t==IORESOURCE_MEM && !strcmp(n,"dma"),"named DMA only");return missing?NULL:&dma_resource;}
struct resource *platform_get_resource(struct platform_device *p,unsigned t,unsigned n)
{(void)p;check(t==IORESOURCE_MEM && !n,"SPI resource index");return &spi_resource;}
uint64_t resource_size(const struct resource *r){return r->end-r->start+1;}
void *request_mem_region(uint64_t b,uint64_t n,const char *name)
{check(b==0xf0c00000 && n==4096 && !strcmp(name,"prodock-spi-dma"),"reservation range");++claims;return region_busy?NULL:&dma_resource;}
void release_mem_region(uint64_t b,uint64_t n)
{check(b==0xf0c00000 && n==4096,"release region");++releases;}
void *ioremap(uint64_t b,uint64_t n)
{check(b==0xf0c00000 && n==4096,"map range");return map_fail?NULL:dmaregs;}
void iounmap(void *p){check(p==dmaregs,"unmap DMA");++unmaps;}
void *kzalloc(size_t n,unsigned flags){(void)flags;return alloc_fail?NULL:calloc(1,n);}
void kfree(void *p){++frees;free(p);}
unsigned long __get_free_pages(unsigned flags,unsigned order)
{check(flags==(GFP_KERNEL|__GFP_ZERO)&&order==1,"private two pages");if(pages_fail)return 0;allocation=aligned_alloc(4096,8192);memset(allocation,0,8192);return (unsigned long)allocation;}
void free_pages(unsigned long p,unsigned order)
{check(order==1 && p==(unsigned long)allocation,"release exact pages");++page_frees;free((void *)p);allocation=NULL;}
phys_addr_t virt_to_phys(const void *p){check(p==allocation,"physical of allocation");return physical;}
int num_online_cpus(void){return cpus;}
struct sbiret sbi_ecall(int eid,int fid,unsigned long a,unsigned long b,unsigned long c,unsigned long d,unsigned long e,unsigned long f)
{
 check(eid==0x0900031e && !(a|b|c|d|e|f),"real SBI ABI");
 if(fid==0x101){++cap_calls;return (struct sbiret){cap_error,cap_bad?0:0x50444301};}
 check(fid==0x100,"whole-L1D cache FID");++cache_calls;
 return (struct sbiret){sync_error,0};
}
ktime_t ktime_get(void){return 1000;}
long long ktime_to_us(ktime_t t){return t;}
void cpu_relax(void){}
int atcspi200_init(struct atcspi200 *s,void *base,unsigned hz,unsigned requested)
{
 ++spi_inits;check(base==regs && hz==80000000 && requested==400000,"SPI init400k");
 check(claims && !dmaregs[0x34/4],"reserve and prove DMA inactive before SPI init");
 check(gpio[0x30/4]==1 && (gpio[0x28/4]&1),"CS inactive before init");
 s->ready=1;s->actual_hz=400000;return 0;
}
int atcspi200_set_speed(struct atcspi200 *s,unsigned hz)
{++speeds;if(!speed_error)s->actual_hz=hz;return speed_error;}
int atcspi200_recover(struct atcspi200 *s)
{++recoveries;check(gpio[0x30/4]==1,"CS inactive before recover");s->ready=!recovery_error;return recovery_error;}
int SPI_Master_send_receive(struct atcspi200 *s,const unsigned char *t,unsigned char *r,unsigned n)
{(void)s;(void)t;(void)r;(void)n;check(0,"enabled Linux adapter must select shared dispatcher");return 0;}
int sd_dma_init(struct sd_dma *d,void *s,unsigned bus,void *map,const struct sd_dma_memory *m)
{
 last_dma=d;check(s==regs && bus==spi_resource.start && map==dmaregs,"native init addresses");
 check(m->ready && m->capacity==512 && m->publish && m->acquire,"ready private memory");
 check(!cache_calls,"probe must not publish/acquire or run copies");
 d->spi_base=s;d->spi_bus=bus;d->dma_base=map;d->memory=*m;
 d->ready=!init_error;inject_unsafe(unsafe_init);return init_error;
}
int prodock_spi_dma_transfer(struct sd_dma *d,struct atcspi200 *s,const unsigned char *t,unsigned char *r,unsigned n)
{
 (void)t;(void)r;if(!n)return 0;
 if(!s->ready || !d->ready || d->poisoned)return -EIO;
 ++exchanges;return exchange_error;
}
static void inject_unsafe(int mode)
{
 if(!mode)return;
 check(last_dma!=NULL,"unsafe state has actual context");
 if(mode==1)dmaregs[0x34/4]=1;
 if(mode==2)((struct prodock_dma_ctx *)last_dma)->pages.published=1;
 if(mode==3)last_dma->poisoned=1;
}
static void reset(void)
{
 memset(regs,0,sizeof(regs));memset(gpio,0,sizeof(gpio));memset(dmaregs,0,sizeof(dmaregs));
 missing=region_busy=map_fail=alloc_fail=pages_fail=cap_error=cap_bad=sync_error=0;
 init_error=recovery_error=register_error=exchange_error=speed_error=0;
 unsafe_init=unsafe_register=0;
 claims=releases=unmaps=frees=page_frees=spi_inits=registers=cache_calls=cap_calls=0;
 exchanges=recoveries=speeds=writes=reads=0;cpus=1;configured=80000000;physical=0x10000000;
 dma_resource=(struct resource){0xf0c00000,0xf0c00fff};last_dma=NULL;
}
static void probe_failures(void)
{
 reset();missing=1;check(test_driver->probe(&platform)==-ENODEV && !spi_inits && !writes,"missing DMA fails before MMIO");
 reset();dma_resource.start++;check(test_driver->probe(&platform)==-EINVAL && !claims && !writes,"wrong DMA base");
 reset();dma_resource.end--;check(test_driver->probe(&platform)==-EINVAL && !claims,"wrong DMA size");
 reset();region_busy=1;check(test_driver->probe(&platform)==-EBUSY && !writes && !releases,"exclusive claim failure");
 reset();map_fail=1;check(test_driver->probe(&platform)==-ENOMEM && releases==1 && !writes,"map failure releases claim");
 reset();alloc_fail=1;check(test_driver->probe(&platform)==-ENOMEM && !claims,"context allocation failure");
 reset();dmaregs[0x34/4]=4;check(test_driver->probe(&platform)==-EBUSY && !writes && !spi_inits && !releases && !unmaps && !frees,"foreign active DMA retains claim before SPI reset");
 /* The deliberately retained context is a modeled built-in lifetime leak. */
 reset();cap_error=-1;check(test_driver->probe(&platform)==-ENODEV && !registers && releases==1 && unmaps==1,"unsupported cache capability cleans idle claim");
 reset();cap_bad=1;check(test_driver->probe(&platform)==-ENODEV && !registers,"wrong cache capability");
 reset();cpus=2;check(test_driver->probe(&platform)==-EINVAL && !cap_calls && !registers,"SMP rejected");
 reset();pages_fail=1;check(test_driver->probe(&platform)==-ENOMEM && releases==1,"pages allocation failure");
 reset();physical=0x07fff000;check(test_driver->probe(&platform)==-ERANGE && page_frees==1 && releases==1,"out of DDR range");
 reset();init_error=-EIO;check(test_driver->probe(&platform)==-EIO && page_frees==1 && releases==1 && !registers,"core init error propagated and idle resources freed");
 reset();register_error=-EAGAIN;check(test_driver->probe(&platform)==-EAGAIN && page_frees==1 && releases==1,"registration error preserved and freed");
}
static void unsafe_unwind(void)
{
 /* Inject these adversarial states at each stubbed dependency boundary.
  * They test real cleanup, not a claim that probe normally publishes DMA. */
 for(unsigned stage=0;stage<2;++stage) {
  for(int state=1;state<=3;++state) {
   struct prodock_dma_ctx *ctx;
   reset();
   if(stage){register_error=-EAGAIN;unsafe_register=state;}
   else {init_error=-ENOSPC;unsafe_init=state;}
   check(test_driver->probe(&platform)==(stage?-EAGAIN:-ENOSPC),
         "unsafe unwind preserves original error");
   ctx=(struct prodock_dma_ctx *)last_dma;
   check(ctx->retained && !page_frees && !releases && !unmaps && !frees,
         "unsafe unwind retains every DMA-owned resource");
   /* Clear only the synthetic condition to release the host fixture. */
   dmaregs[0x34/4]=0;ctx->pages.published=0;ctx->dma.poisoned=0;
   check(!prodock_dma_release_idle(ctx),"fixture idle release");
  }
 }
}
static void ownership_and_adapter(void)
{
 struct spi_device dev={.controller=&ctlr,.max_speed_hz=400000};
 struct spi_transfer x={.len=512,.bits_per_word=8,.speed_hz=400000};
 struct spi_message msg={.status=-ETIMEDOUT};
 struct prodock_dma_ctx *ctx;
 struct prodock_dma_pages *p;
 unsigned before;
 reset();check(!test_driver->probe(&platform) && registers==1,"production probe succeeds");
 ctx=(struct prodock_dma_ctx *)last_dma;p=&ctx->pages;
 check(cap_calls==1 && !cache_calls && !exchanges,"probe has no diagnostic transfers/cache calls");
 before=reads;check(!ctlr.setup(&dev) && !speeds && reads==before,"unchanged setup no MMIO");
 dev.max_speed_hz=20000000;check(!ctlr.setup(&dev) && speeds==1,"operating clock setup20MHz");
 for(unsigned i=0;i<10;++i){
  x.speed_hz=i&1?20000000:400000;
  check(!ctlr.transfer_one(&ctlr,&dev,&x),"reused transfer metadata accepted");
  before=reads;check(!ctlr.setup(&dev) && reads==before,"CS-release setup avoids MMIO");
 }
 check(speeds==1 && exchanges==10 && x.effective_speed_hz==20000000,"no per-transfer speed or hidden PIO");
 exchange_error=-ETIMEDOUT;check(ctlr.transfer_one(&ctlr,&dev,&x)==-ETIMEDOUT,"DMA error propagated");exchange_error=0;
 x.bits_per_word=16;before=exchanges;check(ctlr.transfer_one(&ctlr,&dev,&x)==-EINVAL && exchanges==before,"unsupported word width rejected");x.bits_per_word=8;
 sync_error=-1;check(p->memory.publish(p)==-EIO && !p->published,"failed publication preserves CPU owner");sync_error=0;
 check(!p->memory.publish(p) && p->published,"successful publication transfers ownership");
 before=cache_calls;check(p->memory.publish(p)==-EBUSY && cache_calls==before,"double publication rejected");
 check(!prodock_dma_recover_allowed(ctx),"published memory blocks recovery");
 check(prodock_dma_release_idle(ctx)==-EBUSY && !page_frees && !releases && !unmaps,"published memory blocks all release");
 check(ctlr.setup(&dev)==-EBUSY,"published memory blocks setup");
 before=exchanges;check(ctlr.transfer_one(&ctlr,&dev,&x)==-EBUSY && exchanges==before,"failed setup blocks subsequent transfer");
 before=writes;ctlr.handle_err(&ctlr,&msg);
 check(!recoveries && writes==before && msg.status==-ETIMEDOUT,"no SPI reset/CS change while memory published");
 dmaregs[0x34/4]=3;before=cache_calls;check(p->memory.acquire(p)==-EBUSY && p->published && cache_calls==before,"active DMA blocks acquire");
 dmaregs[0x34/4]=0;sync_error=-1;check(p->memory.acquire(p)==-EIO && p->published,"failed acquire retains DMA ownership");sync_error=0;
 check(!p->memory.acquire(p) && !p->published,"acquire restores CPU ownership only after sync");
 check(p->memory.acquire(p)==-EINVAL,"double acquire rejected");
 check(!ctlr.setup(&dev),"explicit setup restores operation after acquire");
 dev.max_speed_hz=400000;dmaregs[0x34/4]=1;before=speeds;
 check(ctlr.setup(&dev)==-EBUSY && speeds==before,"active DMA rejects actual speed change");
 dmaregs[0x34/4]=0;before=exchanges;
 check(ctlr.transfer_one(&ctlr,&dev,&x)==-EBUSY && exchanges==before,
       "clearing active DMA alone does not erase setup error");
 speed_error=-ERANGE;
 check(ctlr.setup(&dev)==-ERANGE,"set_speed error propagated");
 check(ctlr.transfer_one(&ctlr,&dev,&x)==-ERANGE,"set_speed failure blocks transfer");
 speed_error=0;check(!ctlr.setup(&dev),"explicit successful setup clears error");
 ctx->dma.poisoned=1;x.len=1;before=exchanges;
 check(ctlr.transfer_one(&ctlr,&dev,&x)==-EIO && exchanges==before,"poisoned short transfer refused");
 ctlr.handle_err(&ctlr,&msg);check(!recoveries,"poisoned DMA cannot reset SPI");
 check(prodock_dma_release_idle(ctx)==-EBUSY && !page_frees && !unmaps,"poisoned context retained");
 ctx->dma.poisoned=0;dmaregs[0x34/4]=4;
 check(prodock_dma_release_idle(ctx)==-EBUSY && !page_frees,"foreign DMA channel retains pages");
 dmaregs[0x34/4]=0;recovery_error=-EIO;ctlr.handle_err(&ctlr,&msg);
 check(recoveries==1 && msg.status==-ETIMEDOUT,"failed recovery preserves original message error");
 x.len=512;check(ctlr.transfer_one(&ctlr,&dev,&x)==-EIO,"unready SPI rejects later DMA");
 check(!prodock_dma_release_idle(ctx) && page_frees==1 && releases==1 && unmaps==1,"known idle CPU owner releases once");
}
int main(void)
{
 probe_failures();unsafe_unwind();ownership_and_adapter();free(ctlr.data);
 printf("PASS %u checks: Linux DMA ownership, probe and adapter (shared sequencer modeled)\n",checks);
 return 0;
}

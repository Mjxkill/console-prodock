/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual U-Boot adapter/backend, with modeled U-Boot API and shared core.
 * Core sequencing has its own independent test; this model never claims DMA
 * bus/cache hardware qualification. */
#define _GNU_SOURCE
#include "spi_uboot_dma_shim.h"
#include "prodock-spi-pio.h"
#include "prodock_spi_dma.h"
#include <stdio.h>
#include <sys/mman.h>
#undef free

static unsigned checks, gpio_writes, pio_calls, recoveries, dispatches;
static unsigned frees, allocations, cache_commands, barriers, masked, restored;
static unsigned dma_channels, dma_status, cache_control, satp, mstatus;
static unsigned requested_hz, resource_bad, alloc_bad, map_bad, poisoned_error;
static int init_error, dispatch_error, idle_error;
static uint64_t ticks;
static unsigned long timer_hz;
static void *allocation;
static struct sd_dma *active;
static struct udevice bus, child;

static void check(int ok, const char *why)
{
    ++checks;
    if (!ok) { fprintf(stderr,"FAIL: %s\n",why); exit(1); }
}
void *dev_get_priv(struct udevice *d) { return d->priv; }
void *dev_read_addr_index_ptr(struct udevice *d, unsigned index)
{ (void)d; return (void *)(uintptr_t)(index ? 0xf0700000UL : 0xf0f00000UL); }
int dev_read_resource_byname(struct udevice *d, const char *name, struct resource *r)
{
    (void)d;check(!strcmp(name,"dma"),"named resource");
    if (resource_bad==1) return -ENOENT;
    r->start=resource_bad==2 ? 0xf0b00000UL : 0xf0c00000UL;
    r->end=r->start+(resource_bad==3 ? 0xff : 0xfff);return 0;
}
unsigned spi_chip_select(struct udevice *d) { return d->cs; }
void *map_physmem(phys_addr_t a, unsigned long n, unsigned long flags)
{ (void)flags;check(a==0xf0c00000UL && n==0x1000,"map range");return (void *)a; }
phys_addr_t map_to_sysmem(const void *p) { return (uintptr_t)p+(map_bad ? 64 : 0); }
void *test_alloc(size_t alignment, size_t size)
{
    check(alignment==64 && size==1024,"private aligned size");++allocations;
    if (alloc_bad==1) return NULL;
    allocation=mmap((void *)0x10000000,4096,PROT_READ|PROT_WRITE,
                    MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    check(allocation!=(void *)-1,"native low-address test mapping");
    return (unsigned char *)allocation+(alloc_bad==2);
}
void test_free(void *p)
{ check(p!=NULL && allocation!=NULL,"valid allocation free");++frees;munmap(allocation,4096);allocation=NULL; }
uint32_t readl(const volatile void *p)
{
    uintptr_t a=(uintptr_t)p;
    if (a==0xf0c00034UL) return dma_channels;
    if (a==0xf0c00030UL) return dma_status;
    return 0;
}
void writel(uint32_t value, volatile void *p)
{ (void)value;if ((uintptr_t)p>=0xf0700000UL && (uintptr_t)p<0xf0700100UL) ++gpio_writes; }
unsigned long get_tbclk(void) { return timer_hz; }
uint64_t get_ticks(void) { return ticks; }
unsigned long model_csr_read(unsigned r)
{ if(r==0x7ca)return cache_control;if(r==CSR_SATP)return satp;check(0,"unexpected CSR read");return 0; }
unsigned long model_csr_clear(unsigned r,unsigned long value)
{ unsigned old=mstatus;check(r==CSR_MSTATUS && value==8,"mask MIE only");mstatus&=~8U;++masked;return old; }
void model_csr_write(unsigned r,unsigned long value)
{ check(r==0x7cc && value==6 && !(mstatus&8),"WBINVAL6 while IRQ masked");check(barriers==cache_commands*2+1,"fence before cache");++cache_commands; }
void model_csr_set(unsigned r,unsigned long value)
{ check(r==CSR_MSTATUS && value==8 && barriers==cache_commands*2,"restore MIE after fence");mstatus|=8;++restored; }
void model_barrier(void) { ++barriers; }
int atcspi200_init(struct atcspi200 *p,void *base,unsigned hz,unsigned requested)
{ check(hz==80000000 && requested==400000,"SPI initial400k");p->base=base;p->ready=1;requested_hz=requested;return 0; }
int atcspi200_set_speed(struct atcspi200 *p,unsigned hz)
{ (void)p;requested_hz=hz;return hz ? 0 : -EINVAL; }
int atcspi200_recover(struct atcspi200 *p) { (void)p;++recoveries;return 0; }
int SPI_Master_send_receive(struct atcspi200 *p,const unsigned char *tx,unsigned char *rx,unsigned n)
{ (void)p;check(n==1 && !tx && !rx,"only trailing clock direct PIO");++pio_calls;return 0; }
int sd_dma_init(struct sd_dma *d,void *spi,unsigned spi_bus,void *dma,const struct sd_dma_memory *m)
{
    check(spi_bus==0xf0f00000 && m->ready && m->capacity==512,"memory ABI");
    check(m->tx_bus==0x10000000 && m->rx_bus==0x10000200,"identity bus buffers");
    d->spi_base=spi;d->spi_bus=spi_bus;d->dma_base=dma;d->memory=*m;d->ready=1;active=d;
    if(init_error){d->ready=0;return init_error;}return 0;
}
int sd_dma_idle(struct sd_dma *d)
{ if(!d->ready||d->poisoned)return -EIO;if(idle_error)return idle_error;return dma_channels||dma_status ? -EBUSY : 0; }
int sd_dma_stop(struct sd_dma *d)
{ int ret=sd_dma_idle(d);if(!ret)d->ready=0;return ret; }
int prodock_spi_dma_transfer(struct sd_dma *d,struct atcspi200 *p,
                            const unsigned char *tx,unsigned char *rx,unsigned n)
{
    (void)p;(void)tx;(void)rx;++dispatches;
    check(d->ready&&!d->poisoned,"dispatch live context");
    if(poisoned_error){d->poisoned=1;return -ETIMEDOUT;}
    if(dispatch_error)return dispatch_error;
    if(!n)return 0;
    check(d->memory.publish(d->memory.context)==0,"real publish");
    check(d->memory.acquire(d->memory.context)==0,"real acquire");return 0;
}

static void reset(void)
{
    if(allocation){munmap(allocation,4096);allocation=NULL;}
    free(bus.priv);memset(&bus,0,sizeof(bus));memset(&child,0,sizeof(child));
    bus.priv=calloc(1,prodock_spi.priv_auto);check(bus.priv!=NULL,"private state");child.parent=&bus;
    gpio_writes=pio_calls=recoveries=dispatches=frees=allocations=0;
    cache_commands=barriers=masked=restored=dma_channels=dma_status=satp=mstatus=0;
    resource_bad=alloc_bad=map_bad=poisoned_error=0;init_error=dispatch_error=idle_error=0;
    cache_control=3;timer_hz=80000000;active=NULL;ticks=0;
}
static void ready(void) { reset();check(prodock_spi.probe(&bus)==0,"probe success");check(!cache_commands,"no probe selftest/publication"); }
int main(void)
{
    const struct dm_spi_ops *ops=prodock_spi.ops;unsigned before;
    for(unsigned i=1;i<=3;++i){reset();resource_bad=i;check(prodock_spi.probe(&bus)<0&&!gpio_writes&&!allocations,"bad resource before writes");}
    reset();dma_channels=4;check(prodock_spi.probe(&bus)==-EBUSY&&!gpio_writes,"foreign DMA untouched");
    reset();dma_status=1;check(prodock_spi.probe(&bus)==-EIO&&!gpio_writes,"foreign status untouched");
    reset();cache_control=1;check(prodock_spi.probe(&bus)==-EOPNOTSUPP&&!allocations,"cache capability");
    reset();satp=1;check(prodock_spi.probe(&bus)==-EOPNOTSUPP&&!allocations,"bare mapping");
    reset();timer_hz=0;check(prodock_spi.probe(&bus)==-EINVAL&&!allocations,"timer capability");
    reset();alloc_bad=1;check(prodock_spi.probe(&bus)==-ENOMEM&&!frees,"alloc failure");
    reset();alloc_bad=2;check(prodock_spi.probe(&bus)==-ERANGE&&frees==1,"unaligned rejected");
    reset();map_bad=1;check(prodock_spi.probe(&bus)==-ERANGE&&frees==1,"nonidentity rejected");
    reset();init_error=-ENODEV;check(prodock_spi.probe(&bus)==-ENODEV&&frees==1,"init failure cleanup");
    ready();check(ops->set_speed(&bus,50000000)==0&&requested_hz==20000000,"20MHz cap");
    check(ops->claim_bus(&child)==0&&active->ready,"claim retains ready");
    mstatus=8;check(ops->xfer(&child,4096,NULL,NULL,3)==0,"block transfer");
    check(dispatches==1&&pio_calls==1&&cache_commands==2&&mstatus==8&&restored==2,"cache+tail semantics");
    check(ops->xfer(&child,4096,NULL,NULL,3)==0&&active->ready,"second transfer live");
    check(requested_hz==20000000,"transfer leaves clock");
    check(ops->xfer(&child,7,NULL,NULL,0)==-EINVAL,"nonbyte refused");
    before=cache_commands;check(ops->xfer(&child,0,NULL,NULL,0)==0&&cache_commands==before,"zero no cache work");
    ticks=((1ULL<<32)+7)*80;check(sd_dma_time_us(active)==(1ULL<<32)+7,"64bit microseconds");
    idle_error=-EBUSY;before=gpio_writes;check(ops->release_bus(&child)==-EBUSY&&gpio_writes==before,"busy release no CS");
    check(ops->set_speed(&bus,400000)==-EBUSY&&requested_hz==20000000,"busy setup untouched");idle_error=0;
    dispatch_error=-EIO;before=pio_calls;check(ops->xfer(&child,4096,NULL,NULL,3)==-EIO&&pio_calls==before&&!recoveries,"DMA error no fallback/reset");
    poisoned_error=1;before=gpio_writes;check(ops->xfer(&child,4096,NULL,NULL,0)==-ETIMEDOUT&&gpio_writes==before,"poison no CS");
    check(prodock_spi.remove(&bus)<0&&!frees,"poison retains buffer");
    ready();check(active->memory.publish(active->memory.context)==0,"explicit publish");
    check(active->memory.publish(active->memory.context)==-EINVAL,"duplicate publish");
    check(prodock_spi.remove(&bus)==-EBUSY&&!frees,"published retains buffer");
    check(active->memory.acquire(active->memory.context)==0&&!restored,"initial IRQ disabled retained");
    check(active->memory.acquire(active->memory.context)==-EINVAL,"duplicate acquire");
    check(prodock_spi.remove(&bus)==0&&frees==1&&!active->ready,"idle teardown");
    check(prodock_spi.remove(&bus)==0&&frees==1,"remove twice safe");
    reset();free(bus.priv);bus.priv=NULL;
    printf("UBOOT DMA PASS %u checks; real adapter/backend, shared core modeled\n",checks);return 0;
}

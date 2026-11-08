/* Native U-Boot API declarations only; implementations live in the model C. */
#ifndef SPI_UBOOT_DMA_SHIM_H
#define SPI_UBOOT_DMA_SHIM_H
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
typedef unsigned uint;
typedef unsigned long ulong;
typedef uintptr_t phys_addr_t;
typedef uint64_t u64;
#define __iomem
#define SPI_MODE_0 0
#define SPI_XFER_BEGIN 1U
#define SPI_XFER_END 2U
#define UCLASS_SPI 1
#define MAP_NOCACHE 0
#define CSR_SATP 0x180
#define CSR_MSTATUS 0x300
struct resource { unsigned long start, end; };
#define resource_size(r) ((r)->end-(r)->start+1)
struct udevice { struct udevice *parent; void *priv; unsigned cs; };
struct dm_spi_ops {
 int (*claim_bus)(struct udevice *); int (*release_bus)(struct udevice *);
 int (*xfer)(struct udevice *, unsigned, const void *, void *, unsigned long);
 int (*set_speed)(struct udevice *, unsigned); int (*set_mode)(struct udevice *, unsigned);
};
struct udevice_id { const char *compatible; };
struct test_driver {
 const char *name; int id; const struct udevice_id *of_match;
 int (*probe)(struct udevice *); const struct dm_spi_ops *ops; size_t priv_auto;
 int (*remove)(struct udevice *);
};
#define U_BOOT_DRIVER(name) struct test_driver name
extern struct test_driver prodock_spi;
void *dev_get_priv(struct udevice *);
void *dev_read_addr_index_ptr(struct udevice *, unsigned);
int dev_read_resource_byname(struct udevice *, const char *, struct resource *);
unsigned spi_chip_select(struct udevice *);
void *map_physmem(phys_addr_t, unsigned long, unsigned long);
phys_addr_t map_to_sysmem(const void *);
void *test_alloc(size_t, size_t);
void test_free(void *);
#define memalign test_alloc
#define free test_free
uint32_t readl(const volatile void *);
void writel(uint32_t, volatile void *);
unsigned long get_tbclk(void);
uint64_t get_ticks(void);
unsigned long model_csr_read(unsigned);
unsigned long model_csr_clear(unsigned, unsigned long);
void model_csr_write(unsigned, unsigned long);
void model_csr_set(unsigned, unsigned long);
void model_barrier(void);
#define csr_read(r) model_csr_read(r)
#define csr_read_clear(r,v) model_csr_clear(r,v)
#define csr_write(r,v) model_csr_write(r,v)
#define csr_set(r,v) model_csr_set(r,v)
#define mb() model_barrier()
#define barrier() ((void)0)
#endif

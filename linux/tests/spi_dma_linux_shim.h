
#ifndef SPI_LINUX_TEST_H
#define SPI_LINUX_TEST_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
typedef uint32_t u32;
#define __iomem
#define __force
#define MODULE_LICENSE(x)
#define builtin_platform_driver(x) struct platform_driver *test_driver = &(x)
#define SPI_CS_HIGH 4
#define SPI_BPW_MASK(x) (1U << ((x)-1))
#define DIV_ROUND_UP(a,b) (((a)+(b)-1)/(b))
struct device { void *of_node; };
struct platform_device { struct device dev; };
struct spi_controller;
struct spi_device { struct spi_controller *controller; unsigned max_speed_hz; };
struct spi_message { int status; };
struct spi_transfer {
 const void *tx_buf; void *rx_buf;
 unsigned len, bits_per_word, speed_hz, effective_speed_hz;
};
struct spi_controller {
 struct device dev; void *data;
 unsigned num_chipselect, mode_bits, bits_per_word_mask, min_speed_hz, max_speed_hz;
 int (*setup)(struct spi_device *);
 void (*set_cs)(struct spi_device *,bool);
 int (*transfer_one)(struct spi_controller *,struct spi_device *,struct spi_transfer *);
 void (*handle_err)(struct spi_controller *,struct spi_message *);
};
struct of_device_id { const char *compatible; };
struct platform_driver {
 int (*probe)(struct platform_device *);
 struct { const char *name; const struct of_device_id *of_match_table;
          bool suppress_bind_attrs; } driver;
};
extern struct platform_driver *test_driver;
struct spi_controller *devm_spi_alloc_host(struct device *,size_t);
void *spi_controller_get_devdata(struct spi_controller *);
void *devm_platform_ioremap_resource(struct platform_device *,unsigned);
int device_property_read_u32(struct device *,const char *,u32 *);
int devm_spi_register_controller(struct device *,struct spi_controller *);
bool IS_ERR(const void *);
int PTR_ERR(const void *);
u32 readl(const void *);
void writel(u32,void *);
void dev_err(struct device *,const char *,...);
typedef uint64_t phys_addr_t;
typedef int64_t ktime_t;
struct resource { uint64_t start, end; };
struct sbiret { long error, value; };
#define IORESOURCE_MEM 1
#define GFP_KERNEL 1
#define __GFP_ZERO 2
#define PAGE_SIZE 4096
struct resource *platform_get_resource_byname(struct platform_device *,unsigned,const char *);
struct resource *platform_get_resource(struct platform_device *,unsigned,unsigned);
uint64_t resource_size(const struct resource *);
void *request_mem_region(uint64_t,uint64_t,const char *);
void release_mem_region(uint64_t,uint64_t);
void *ioremap(uint64_t,uint64_t);
void iounmap(void *);
void *kzalloc(size_t,unsigned);
void kfree(void *);
unsigned long __get_free_pages(unsigned,unsigned);
void free_pages(unsigned long,unsigned);
phys_addr_t virt_to_phys(const void *);
int num_online_cpus(void);
struct sbiret sbi_ecall(int,int,unsigned long,unsigned long,unsigned long,unsigned long,unsigned long,unsigned long);
ktime_t ktime_get(void);
long long ktime_to_us(ktime_t);
void cpu_relax(void);
#include <string.h>
#endif

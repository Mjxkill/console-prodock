obj-$(CONFIG_PRODOCK) += prodock-spi-host.o prodock-gpu.o
prodock-spi-host-y := prodock-spi.o prodock-spi-pio.o
prodock-spi-host-$(CONFIG_PRODOCK_SPI_DMA) += dma-transfer.o dma-dispatch.o \
    prodock-spi-dma.o dma-memory-linux.o dma-probe.o
obj-$(CONFIG_NEO_GAMEPADS) += neo-gamepads.o
obj-$(CONFIG_PRODOCK_KUNIT_TEST) += prodock-kunit.o

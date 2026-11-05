#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct { unsigned size, chain, dreq; bool read_increment, write_increment; } dma_channel_config;
#define DMA_SIZE_8 0
#define DMA_SIZE_16 1
#define DREQ_ADC 36
int dma_claim_unused_channel(bool required);
dma_channel_config dma_channel_get_default_config(unsigned channel);
dma_channel_config dma_get_channel_config(unsigned channel);
void channel_config_set_transfer_data_size(dma_channel_config *cfg, unsigned size);
void channel_config_set_read_increment(dma_channel_config *cfg, bool enable);
void channel_config_set_write_increment(dma_channel_config *cfg, bool enable);
void channel_config_set_dreq(dma_channel_config *cfg, unsigned request);
void channel_config_set_chain_to(dma_channel_config *cfg, unsigned channel);
void dma_channel_configure(unsigned channel, const dma_channel_config *cfg, void *write,
                           const volatile void *read, unsigned count, bool trigger);
void dma_channel_set_irq0_enabled(unsigned channel, bool enabled);
void dma_channel_set_irq1_enabled(unsigned channel, bool enabled);
bool dma_channel_get_irq0_status(unsigned channel);
void dma_channel_acknowledge_irq0(unsigned channel);
void dma_channel_acknowledge_irq1(unsigned channel);
void dma_channel_set_write_addr(unsigned channel, void *write, bool trigger);
void dma_channel_set_config(unsigned channel, const dma_channel_config *cfg, bool trigger);
void dma_channel_start(unsigned channel);
void dma_channel_abort(unsigned channel);

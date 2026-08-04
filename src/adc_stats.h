/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ADC_STATS_H
#define ADC_STATS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ADC_DISCOVERY_CHANNELS 10U

struct adc_online_stats {
	uint32_t count;
	uint16_t min;
	uint16_t max;
	uint16_t first;
	uint16_t last;
	uint64_t sum;
	uint64_t sum_sq;
};

struct adc_pair_stats {
	uint32_t count;
	uint64_t sum_x;
	uint64_t sum_y;
	uint64_t sum_x2;
	uint64_t sum_y2;
	uint64_t sum_xy;
};

void adc_stats_reset(struct adc_online_stats *stats);
void adc_stats_push(struct adc_online_stats *stats, uint16_t value);
uint16_t adc_stats_mean(const struct adc_online_stats *stats);
uint16_t adc_stats_noise(const struct adc_online_stats *stats);
int adc_stats_direction(const struct adc_online_stats *stats);
void adc_rank_channels(const struct adc_online_stats stats[], uint8_t rank[], size_t count);
void adc_pair_reset(struct adc_pair_stats *stats);
void adc_pair_push(struct adc_pair_stats *stats, uint16_t x, uint16_t y);
int adc_pair_direction(const struct adc_pair_stats *stats);
bool adc_threshold_crossed(uint16_t previous, uint16_t current, uint16_t threshold);
int adc_parse_u32(const char *text, uint32_t min, uint32_t max, uint32_t *value);

#endif

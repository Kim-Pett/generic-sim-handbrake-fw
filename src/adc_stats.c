/* SPDX-License-Identifier: Apache-2.0 */

#include "adc_stats.h"

#include <errno.h>
#include <stdlib.h>

void adc_stats_reset(struct adc_online_stats *s)
{
	*s = (struct adc_online_stats){ .min = UINT16_MAX };
}

void adc_stats_push(struct adc_online_stats *s, uint16_t v)
{
	if (s->count == 0U) {
		s->first = v;
	}
	s->last = v;
	s->min = v < s->min ? v : s->min;
	s->max = v > s->max ? v : s->max;
	s->sum += v;
	s->sum_sq += (uint64_t)v * v;
	s->count++;
}

uint16_t adc_stats_mean(const struct adc_online_stats *s)
{
	return s->count ? (uint16_t)(s->sum / s->count) : 0U;
}

uint16_t adc_stats_noise(const struct adc_online_stats *s)
{
	if (s->count < 2U) {
		return 0U;
	}
	uint64_t mean_sq = (s->sum * s->sum) / s->count;
	uint64_t variance = (s->sum_sq - mean_sq) / (s->count - 1U);
	uint32_t root = 0U;
	while ((uint64_t)(root + 1U) * (root + 1U) <= variance) {
		root++;
	}
	return (uint16_t)root;
}

int adc_stats_direction(const struct adc_online_stats *s)
{
	return (s->last > s->first) - (s->last < s->first);
}

void adc_rank_channels(const struct adc_online_stats s[], uint8_t rank[], size_t count)
{
	for (size_t i = 0; i < count; i++) {
		rank[i] = (uint8_t)i;
	}
	for (size_t i = 1; i < count; i++) {
		uint8_t key = rank[i];
		uint16_t range = s[key].max - s[key].min;
		size_t j = i;
		while (j && (s[rank[j - 1]].max - s[rank[j - 1]].min) < range) {
			rank[j] = rank[j - 1];
			j--;
		}
		rank[j] = key;
	}
}

void adc_pair_reset(struct adc_pair_stats *s) { *s = (struct adc_pair_stats){}; }

void adc_pair_push(struct adc_pair_stats *s, uint16_t x, uint16_t y)
{
	s->count++;
	s->sum_x += x; s->sum_y += y;
	s->sum_x2 += (uint64_t)x * x; s->sum_y2 += (uint64_t)y * y;
	s->sum_xy += (uint64_t)x * y;
}

int adc_pair_direction(const struct adc_pair_stats *s)
{
	if (s->count < 2U) { return 0; }
	int64_t covariance = (int64_t)(s->count * s->sum_xy) -
		(int64_t)(s->sum_x * s->sum_y);
	return (covariance > 0) - (covariance < 0);
}

bool adc_threshold_crossed(uint16_t a, uint16_t b, uint16_t threshold)
{
	return (a > b ? a - b : b - a) >= threshold;
}

int adc_parse_u32(const char *text, uint32_t min, uint32_t max, uint32_t *value)
{
	char *end;
	errno = 0;
	unsigned long parsed = strtoul(text, &end, 0);
	if (errno || end == text || *end != '\0' || parsed < min || parsed > max) {
		return -EINVAL;
	}
	*value = (uint32_t)parsed;
	return 0;
}

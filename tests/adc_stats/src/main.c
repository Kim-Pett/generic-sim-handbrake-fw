/* SPDX-License-Identifier: Apache-2.0 */

#include <errno.h>
#include <zephyr/ztest.h>
#include "adc_stats.h"

ZTEST(adc_stats, test_argument_parsing)
{
	uint32_t value;
	zassert_ok(adc_parse_u32("9", 0, 9, &value));
	zassert_equal(value, 9);
	zassert_equal(adc_parse_u32("10", 0, 9, &value), -EINVAL);
	zassert_equal(adc_parse_u32("2x", 0, 9, &value), -EINVAL);
}

ZTEST(adc_stats, test_threshold)
{
	zassert_false(adc_threshold_crossed(100, 107, 8));
	zassert_true(adc_threshold_crossed(100, 108, 8));
	zassert_true(adc_threshold_crossed(108, 100, 8));
}

ZTEST(adc_stats, test_statistics_and_ranking)
{
	struct adc_online_stats stats[3];
	uint8_t rank[3];
	for (int i = 0; i < 3; i++) { adc_stats_reset(&stats[i]); }
	adc_stats_push(&stats[0], 100); adc_stats_push(&stats[0], 110);
	adc_stats_push(&stats[1], 100); adc_stats_push(&stats[1], 500);
	adc_stats_push(&stats[2], 100); adc_stats_push(&stats[2], 120);
	zassert_equal(adc_stats_mean(&stats[0]), 105);
	adc_rank_channels(stats, rank, 3);
	zassert_equal(rank[0], 1); zassert_equal(rank[1], 2); zassert_equal(rank[2], 0);
}

ZTEST(adc_stats, test_pair_direction)
{
	struct adc_pair_stats pair;
	adc_pair_reset(&pair);
	adc_pair_push(&pair, 100, 100); adc_pair_push(&pair, 200, 200);
	zassert_equal(adc_pair_direction(&pair), 1);
	adc_pair_reset(&pair);
	adc_pair_push(&pair, 100, 200); adc_pair_push(&pair, 200, 100);
	zassert_equal(adc_pair_direction(&pair), -1);
}

ZTEST_SUITE(adc_stats, NULL, NULL, NULL, NULL, NULL);

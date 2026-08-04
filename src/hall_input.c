/* SPDX-License-Identifier: Apache-2.0 */

#include "adc_discovery.h"

#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/kernel.h>

#define HALL_INPUTS_NODE DT_NODELABEL(hall_inputs)
#define HALL_COUNT 2U
#define SAMPLE_COUNT 8U

static const struct adc_dt_spec halls[HALL_COUNT] = {
	ADC_DT_SPEC_GET_BY_NAME(HALL_INPUTS_NODE, hall0),
	ADC_DT_SPEC_GET_BY_NAME(HALL_INPUTS_NODE, hall1),
};

static struct k_mutex adc_lock;

static int read_average(const struct adc_dt_spec *spec, uint16_t *average)
{
	int32_t sum = 0;
	int16_t raw;
	struct adc_sequence sequence = {
		.channels = BIT(spec->channel_id),
		.buffer = &raw,
		.buffer_size = sizeof(raw),
		.resolution = 12,
	};

	k_mutex_lock(&adc_lock, K_FOREVER);
	for (size_t i = 0; i < SAMPLE_COUNT; i++) {
		int ret = adc_read(spec->dev, &sequence);

		if (ret != 0) {
			k_mutex_unlock(&adc_lock);
			return ret;
		}
		sum += raw;
	}
	k_mutex_unlock(&adc_lock);
	*average = (uint16_t)(sum / SAMPLE_COUNT);
	return 0;
}

int adc_discovery_init(void)
{
	k_mutex_init(&adc_lock);
	for (size_t i = 0; i < HALL_COUNT; i++) {
		if (!adc_is_ready_dt(&halls[i])) {
			return -ENODEV;
		}
		int ret = adc_channel_setup_dt(&halls[i]);
		if (ret != 0) {
			return ret;
		}
	}
	return 0;
}

int adc_discovery_read_pair(uint16_t *hall0, uint16_t *hall1)
{
	int ret = read_average(&halls[0], hall0);

	return ret != 0 ? ret : read_average(&halls[1], hall1);
}

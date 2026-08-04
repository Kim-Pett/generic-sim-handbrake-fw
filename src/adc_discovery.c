/* SPDX-License-Identifier: Apache-2.0 */

#include "adc_stats.h"
#include "adc_discovery.h"

#include <errno.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/shell/shell_uart.h>

#define ADC_NODE DT_NODELABEL(adc1)
#define HALL_INPUTS_NODE DT_NODELABEL(hall_inputs)
#define SAMPLE_COUNT 12U
#define WATCH_PERIOD_DEFAULT_MS 100U
#define WATCH_PERIOD_MIN_MS 20U
#define WATCH_PERIOD_MAX_MS 5000U
#define WATCH_THRESHOLD_DEFAULT 8U
#define CHARACTERIZE_DEFAULT_MS 10000U
#define CHARACTERIZE_MAX_MS 60000U
#define CHARACTERIZE_PERIOD_MS 50U
#define ACTIVE_CHANNEL_COUNT 2U
#define WATCH_WORKQUEUE_STACK_SIZE 1024U

static const struct device *const adc_dev = DEVICE_DT_GET(ADC_NODE);
static const char *const pin_names[ADC_DISCOVERY_CHANNELS] = {
	"PA0", "PA1", "PA2", "PA3", "PA4", "PA5", "PA6", "PA7", "PB0", "PB1"
};
static const struct adc_dt_spec hall_specs[ACTIVE_CHANNEL_COUNT] = {
	ADC_DT_SPEC_GET_BY_NAME(HALL_INPUTS_NODE, hall0),
	ADC_DT_SPEC_GET_BY_NAME(HALL_INPUTS_NODE, hall1),
};
static bool channel_ready[ADC_DISCOVERY_CHANNELS];
K_THREAD_STACK_DEFINE(watch_workqueue_stack, WATCH_WORKQUEUE_STACK_SIZE);

struct scanner_state {
	struct k_mutex lock;
	struct k_mutex adc_lock;
	struct k_work_q watch_queue;
	struct k_work_delayable watch_work;
	bool watching;
	uint32_t period_ms;
	uint16_t threshold;
	uint16_t previous[ADC_DISCOVERY_CHANNELS];
	bool previous_valid;
	uint64_t sample_sets;
	uint32_t adc_errors;
	uint8_t likely[2];
};

static struct scanner_state scanner;

static int sample_channel(uint8_t channel, uint16_t raw[SAMPLE_COUNT],
			  struct adc_online_stats *summary)
{
	struct adc_sequence sequence = {
		.channels = BIT(channel),
		.buffer_size = sizeof(uint16_t),
		.resolution = 12,
	};
	int16_t value;

	if (channel >= ADC_DISCOVERY_CHANNELS || !channel_ready[channel]) {
		return -ENODEV;
	}
	k_mutex_lock(&scanner.adc_lock, K_FOREVER);
	adc_stats_reset(summary);
	for (size_t i = 0; i < SAMPLE_COUNT; i++) {
		sequence.buffer = &value;
		int ret = adc_read(adc_dev, &sequence);
		if (ret) {
			k_mutex_unlock(&scanner.adc_lock);
			k_mutex_lock(&scanner.lock, K_FOREVER);
			scanner.adc_errors++;
			k_mutex_unlock(&scanner.lock);
			return ret;
		}
		raw[i] = (uint16_t)value;
		adc_stats_push(summary, raw[i]);
	}
	k_mutex_unlock(&scanner.adc_lock);
	return 0;
}

static int sample_average(uint8_t channel, uint16_t *average)
{
	uint16_t raw[SAMPLE_COUNT];
	struct adc_online_stats stats;
	int ret = sample_channel(channel, raw, &stats);
	if (!ret) {
		*average = adc_stats_mean(&stats);
	}
	return ret;
}

static bool cdc_dtr_ready(void)
{
	const struct device *dev = DEVICE_DT_GET(DT_CHOSEN(zephyr_shell_uart));
	uint32_t dtr = 0U;
	return device_is_ready(dev) && uart_line_ctrl_get(dev, UART_LINE_CTRL_DTR, &dtr) == 0 && dtr;
}

static void watch_handler(struct k_work *work)
{
	const struct shell *sh = shell_backend_uart_get_ptr();
	uint16_t now[ADC_DISCOVERY_CHANNELS];
	bool valid[ADC_DISCOVERY_CHANNELS] = { 0 };
	uint32_t period;
	uint16_t threshold;
	bool emit;

	ARG_UNUSED(work);
	k_mutex_lock(&scanner.lock, K_FOREVER);
	if (!scanner.watching) {
		k_mutex_unlock(&scanner.lock);
		return;
	}
	period = scanner.period_ms;
	threshold = scanner.threshold;
	emit = scanner.previous_valid && cdc_dtr_ready();
	k_mutex_unlock(&scanner.lock);

	for (size_t i = 0; i < ACTIVE_CHANNEL_COUNT; i++) {
		uint8_t ch = hall_specs[i].channel_id;
		valid[ch] = sample_average(ch, &now[ch]) == 0;
	}

	k_mutex_lock(&scanner.lock, K_FOREVER);
	for (size_t i = 0; i < ACTIVE_CHANNEL_COUNT; i++) {
		uint8_t ch = hall_specs[i].channel_id;
		if (valid[ch] && emit &&
		    adc_threshold_crossed(scanner.previous[ch], now[ch], threshold)) {
			shell_print(sh, "WATCH t=%lld ch=%u pin=%s avg=%u delta=%d",
				    k_uptime_get(), ch, pin_names[ch], now[ch],
				    (int)now[ch] - scanner.previous[ch]);
		}
		if (valid[ch]) {
			scanner.previous[ch] = now[ch];
		}
	}
	scanner.previous_valid = true;
	scanner.sample_sets++;
	bool reschedule = scanner.watching;
	k_mutex_unlock(&scanner.lock);
	if (reschedule) {
		k_work_reschedule_for_queue(&scanner.watch_queue, &scanner.watch_work,
					    K_MSEC(period));
	}
}

static int cmd_list(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc); ARG_UNUSED(argv);
	shell_print(sh, "channel pin configured");
	for (size_t i = 0; i < ACTIVE_CHANNEL_COUNT; i++) {
		uint8_t ch = hall_specs[i].channel_id;
		shell_print(sh, "%7u %-3s %s", ch, pin_names[ch], channel_ready[ch] ? "yes" : "no");
	}
	return 0;
}

static int print_one(const struct shell *sh, uint8_t ch, bool samples)
{
	uint16_t raw[SAMPLE_COUNT];
	struct adc_online_stats stats;
	int ret = sample_channel(ch, raw, &stats);
	if (ret) {
		shell_error(sh, "channel %u read failed: %d", ch, ret);
		return ret;
	}
	if (samples) {
		shell_fprintf(sh, SHELL_NORMAL, "ch%u %s raw:", ch, pin_names[ch]);
		for (size_t i = 0; i < SAMPLE_COUNT; i++) {
			shell_fprintf(sh, SHELL_NORMAL, " %u", raw[i]);
		}
		shell_fprintf(sh, SHELL_NORMAL, "\n");
	}
	shell_print(sh, "ch%u %-3s avg=%u min=%u max=%u", ch, pin_names[ch],
		    adc_stats_mean(&stats), stats.min, stats.max);
	return 0;
}

static int cmd_read(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	if (!strcmp(argv[1], "all")) {
		shell_print(sh, "channel pin average minimum maximum");
		int result = 0;
		for (size_t i = 0; i < ACTIVE_CHANNEL_COUNT; i++) {
			uint8_t ch = hall_specs[i].channel_id;
			int ret = print_one(sh, ch, false);
			if (ret) { result = ret; }
		}
		return result;
	}
	uint32_t channel;
	if (adc_parse_u32(argv[1], 6, 7, &channel)) {
		shell_error(sh, "channel must be 6, 7, or all");
		return -EINVAL;
	}
	return print_one(sh, (uint8_t)channel, true);
}

static int cmd_watch_start(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t period = WATCH_PERIOD_DEFAULT_MS;
	uint32_t threshold = WATCH_THRESHOLD_DEFAULT;
	if (argc > 1 && adc_parse_u32(argv[1], WATCH_PERIOD_MIN_MS, WATCH_PERIOD_MAX_MS, &period)) {
		shell_error(sh, "period must be %u-%u ms", WATCH_PERIOD_MIN_MS, WATCH_PERIOD_MAX_MS);
		return -EINVAL;
	}
	if (argc > 2 && adc_parse_u32(argv[2], 1, 4095, &threshold)) {
		shell_error(sh, "threshold must be 1-4095 counts");
		return -EINVAL;
	}
	k_mutex_lock(&scanner.lock, K_FOREVER);
	if (scanner.watching) {
		k_mutex_unlock(&scanner.lock);
		shell_warn(sh, "watch already running");
		return -EALREADY;
	}
	scanner.watching = true;
	scanner.period_ms = period;
	scanner.threshold = (uint16_t)threshold;
	scanner.previous_valid = false;
	k_mutex_unlock(&scanner.lock);
	k_work_reschedule_for_queue(&scanner.watch_queue, &scanner.watch_work, K_NO_WAIT);
	shell_print(sh, "watch started: period=%u ms threshold=%u", period, threshold);
	return 0;
}

static int cmd_watch_stop(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc); ARG_UNUSED(argv);
	k_mutex_lock(&scanner.lock, K_FOREVER);
	bool was_running = scanner.watching;
	scanner.watching = false;
	k_mutex_unlock(&scanner.lock);
	k_work_cancel_delayable(&scanner.watch_work);
	shell_print(sh, was_running ? "watch stopped" : "watch already stopped");
	return 0;
}

static int cmd_characterize(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t duration = CHARACTERIZE_DEFAULT_MS;
	struct adc_online_stats stats[ACTIVE_CHANNEL_COUNT];
	struct adc_pair_stats pair;
	uint8_t rank[ACTIVE_CHANNEL_COUNT];
	uint32_t iterations;

	if (argc > 1 && adc_parse_u32(argv[1], 1000, CHARACTERIZE_MAX_MS, &duration)) {
		shell_error(sh, "duration must be 1000-%u ms", CHARACTERIZE_MAX_MS);
		return -EINVAL;
	}
	k_mutex_lock(&scanner.lock, K_FOREVER);
	if (scanner.watching) {
		k_mutex_unlock(&scanner.lock);
		shell_error(sh, "stop watch before characterize");
		return -EBUSY;
	}
	k_mutex_unlock(&scanner.lock);
	for (size_t i = 0; i < ACTIVE_CHANNEL_COUNT; i++) { adc_stats_reset(&stats[i]); }
	adc_pair_reset(&pair);
	iterations = duration / CHARACTERIZE_PERIOD_MS;
	shell_print(sh, "characterizing for %u ms; move released -> pulled -> released", duration);
	for (uint32_t n = 0; n < iterations; n++) {
		uint16_t value[ACTIVE_CHANNEL_COUNT] = { 0 };
		for (size_t i = 0; i < ACTIVE_CHANNEL_COUNT; i++) {
			if (!sample_average(hall_specs[i].channel_id, &value[i])) {
				adc_stats_push(&stats[i], value[i]);
			}
		}
		adc_pair_push(&pair, value[0], value[1]);
		k_sleep(K_MSEC(CHARACTERIZE_PERIOD_MS));
	}
	adc_rank_channels(stats, rank, ACTIVE_CHANNEL_COUNT);
	k_mutex_lock(&scanner.lock, K_FOREVER);
	scanner.likely[0] = hall_specs[rank[0]].channel_id;
	scanner.likely[1] = hall_specs[rank[1]].channel_id;
	scanner.sample_sets += iterations;
	k_mutex_unlock(&scanner.lock);
	shell_print(sh, "rank ch pin min max range mean noise end_dir");
	for (uint8_t i = 0; i < ACTIVE_CHANNEL_COUNT; i++) {
		uint8_t stat_index = rank[i];
		uint8_t ch = hall_specs[stat_index].channel_id;
		shell_print(sh, "%4u %2u %-3s %4u %4u %5u %4u %5u %+d", i + 1, ch,
			    pin_names[ch], stats[stat_index].min, stats[stat_index].max,
			    stats[stat_index].max - stats[stat_index].min,
			    adc_stats_mean(&stats[stat_index]),
			    adc_stats_noise(&stats[stat_index]),
			    adc_stats_direction(&stats[stat_index]));
	}
	int dir = adc_pair_direction(&pair);
	shell_print(sh, "candidate pair ch6/ch7 covariance=%s",
		    dir > 0 ? "same-direction" : dir < 0 ? "opposite-direction" : "indeterminate");
	return 0;
}

static int cmd_status(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc); ARG_UNUSED(argv);
	k_mutex_lock(&scanner.lock, K_FOREVER);
	shell_print(sh, "watch=%s period_ms=%u threshold=%u sample_sets=%llu adc_errors=%u likely=ch%u,ch%u",
		    scanner.watching ? "on" : "off", scanner.period_ms, scanner.threshold,
		    scanner.sample_sets, scanner.adc_errors, scanner.likely[0], scanner.likely[1]);
	k_mutex_unlock(&scanner.lock);
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(watch_cmds,
	SHELL_CMD_ARG(start, NULL, "[period_ms] [threshold]", cmd_watch_start, 1, 2),
	SHELL_CMD_ARG(stop, NULL, "Stop background sampling", cmd_watch_stop, 1, 0),
	SHELL_SUBCMD_SET_END);
SHELL_STATIC_SUBCMD_SET_CREATE(adc_cmds,
	SHELL_CMD(list, NULL, "List ADC1 channels and pins", cmd_list),
	SHELL_CMD_ARG(read, NULL, "<channel|all>", cmd_read, 2, 0),
	SHELL_CMD(watch, &watch_cmds, "Background change reporting", NULL),
	SHELL_CMD_ARG(characterize, NULL, "[duration_ms]", cmd_characterize, 1, 1),
	SHELL_CMD(status, NULL, "Show scanner state", cmd_status),
	SHELL_SUBCMD_SET_END);
SHELL_CMD_REGISTER(adc, &adc_cmds, "ADC1 channel 0-9 discovery", NULL);

int adc_discovery_read_pair(uint16_t *hall0, uint16_t *hall1)
{
	int ret = sample_average(6U, hall0);

	if (ret == 0) {
		ret = sample_average(7U, hall1);
	}
	return ret;
}

int adc_discovery_init(void)
{
	k_mutex_init(&scanner.lock);
	k_mutex_init(&scanner.adc_lock);
	k_work_init_delayable(&scanner.watch_work, watch_handler);
	k_work_queue_start(&scanner.watch_queue, watch_workqueue_stack,
			   K_THREAD_STACK_SIZEOF(watch_workqueue_stack),
			   K_PRIO_COOP(7), NULL);
	k_thread_name_set(k_work_queue_thread_get(&scanner.watch_queue), "adc_watch");
	scanner.period_ms = WATCH_PERIOD_DEFAULT_MS;
	scanner.threshold = WATCH_THRESHOLD_DEFAULT;

	if (!device_is_ready(adc_dev)) {
		return -ENODEV;
	}
	for (size_t i = 0; i < ACTIVE_CHANNEL_COUNT; i++) {
		uint8_t ch = hall_specs[i].channel_id;
		channel_ready[ch] = adc_channel_setup_dt(&hall_specs[i]) == 0;
	}

	return 0;
}

#if !defined(CONFIG_APP_HID_GAMEPAD)
int main(void)
{
	int ret = adc_discovery_init();

	if (ret) { return ret; }
	k_sleep(K_MSEC(1500));
	shell_print(shell_backend_uart_get_ptr(), "ADC shell ready; type: adc list");
	return 0;
}
#endif

/* SPDX-License-Identifier: Apache-2.0 */

#include "gamepad_settings.h"

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/byteorder.h>

#define SETTINGS_FORMAT 1U
#define SETTINGS_KEY "handbrake/calibration"
#define MIN_SENSOR_SPAN 128U
#define CALIBRATED_ENDPOINT_DEADZONE 2048U
#define CALIBRATED_BUTTON_ON 32768U
#define CALIBRATED_BUTTON_OFF 30720U

struct stored_settings {
	struct gamepad_calibration calibration;
	uint32_t crc;
} __packed;

struct calibration_capture {
	uint16_t min0;
	uint16_t max0;
	uint16_t min1;
	uint16_t max1;
	uint32_t samples;
};

static struct gamepad_calibration active;
static struct gamepad_calibration staged;
static struct calibration_capture capture;
static struct k_mutex lock;
static bool calibrating;
static bool commit_pending;
static bool settings_loaded;
static uint8_t last_command = GAMEPAD_CMD_INFO;
static uint8_t last_status = GAMEPAD_STATUS_OK;
static int32_t storage_error;
static uint16_t current_raw0;
static uint16_t current_raw1;
static uint16_t current_axis;

static const struct gamepad_calibration defaults = {
	.hall0_released = CONFIG_APP_GAMEPAD_RELEASED_RAW,
	.hall0_pulled = CONFIG_APP_GAMEPAD_PULLED_RAW,
	.hall1_released = 2946,
	.hall1_pulled = 2205,
	.deadzone_released = CALIBRATED_ENDPOINT_DEADZONE,
	.deadzone_pulled = CALIBRATED_ENDPOINT_DEADZONE,
	.button_on = CONFIG_APP_GAMEPAD_BUTTON_ON,
	.button_off = CONFIG_APP_GAMEPAD_BUTTON_OFF,
	.processing_mode = 0,
	.flags = 0,
	.generation = 0,
};

static bool valid(const struct gamepad_calibration *s)
{
	uint16_t span0 = s->hall0_released > s->hall0_pulled ?
		(s->hall0_released - s->hall0_pulled) :
		(s->hall0_pulled - s->hall0_released);
	uint16_t span1 = s->hall1_released > s->hall1_pulled ?
		(s->hall1_released - s->hall1_pulled) :
		(s->hall1_pulled - s->hall1_released);

	return span0 >= MIN_SENSOR_SPAN && span1 >= MIN_SENSOR_SPAN &&
		s->deadzone_released < 16384U && s->deadzone_pulled < 16384U &&
		s->button_off < s->button_on && s->processing_mode == 0U;
}

static uint32_t settings_crc(const struct gamepad_calibration *s)
{
	return crc32_ieee((const uint8_t *)s, sizeof(*s));
}

static int load_settings(const char *name, size_t len, settings_read_cb read_cb,
			 void *cb_arg)
{
	struct stored_settings stored;
	ssize_t got;

	if (strcmp(name, "calibration") != 0 || len != sizeof(stored)) {
		return 0;
	}
	got = read_cb(cb_arg, &stored, sizeof(stored));
	if (got == sizeof(stored) && stored.crc == settings_crc(&stored.calibration) &&
	    valid(&stored.calibration)) {
		active = stored.calibration;
		staged = active;
		settings_loaded = true;
	}
	return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(handbrake, "handbrake", NULL, load_settings,
			       NULL, NULL);

int gamepad_settings_init(void)
{
	int ret;

	k_mutex_init(&lock);
	active = defaults;
	staged = defaults;
	ret = settings_subsys_init();
	if (ret == 0) {
		ret = settings_load_subtree("handbrake");
	}
	storage_error = ret;
	return ret;
}

void gamepad_settings_process(uint16_t hall0, uint16_t hall1)
{
	k_mutex_lock(&lock, K_FOREVER);
	current_raw0 = hall0;
	current_raw1 = hall1;
	if (calibrating) {
		if (capture.samples == 0U) {
			capture.min0 = capture.max0 = hall0;
			capture.min1 = capture.max1 = hall1;
		} else {
			capture.min0 = MIN(capture.min0, hall0);
			capture.max0 = MAX(capture.max0, hall0);
			capture.min1 = MIN(capture.min1, hall1);
			capture.max1 = MAX(capture.max1, hall1);
		}
		capture.samples++;
	}
	k_mutex_unlock(&lock);
}

uint16_t gamepad_settings_scale(uint16_t raw)
{
	struct gamepad_calibration s;
	int32_t numerator;
	int32_t denominator;
	uint32_t axis;

	k_mutex_lock(&lock, K_FOREVER);
	s = active;
	k_mutex_unlock(&lock);
	denominator = (int32_t)s.hall0_released - s.hall0_pulled;
	numerator = ((int32_t)s.hall0_released - raw) * 65535;
	if (denominator == 0 || (numerator <= 0 && denominator > 0) ||
	    (numerator >= 0 && denominator < 0)) {
		axis = 0;
	} else if ((denominator > 0 && numerator >= denominator * 65535) ||
		   (denominator < 0 && numerator <= denominator * 65535)) {
		axis = 65535;
	} else {
		axis = (uint32_t)(numerator / denominator);
	}
	if (axis <= s.deadzone_released) {
		axis = 0;
	} else if (axis >= 65535U - s.deadzone_pulled) {
		axis = 65535U;
	} else {
		axis = (axis - s.deadzone_released) * 65535U /
			(65535U - s.deadzone_released - s.deadzone_pulled);
	}
	if (s.flags & 1U) {
		axis = 65535U - axis;
	}
	k_mutex_lock(&lock, K_FOREVER);
	current_axis = (uint16_t)axis;
	k_mutex_unlock(&lock);
	return (uint16_t)axis;
}

bool gamepad_settings_button(bool previous, uint16_t axis)
{
	uint16_t on, off;
	k_mutex_lock(&lock, K_FOREVER);
	on = active.button_on;
	off = active.button_off;
	k_mutex_unlock(&lock);
	return previous ? axis > off : axis >= on;
}

static void put_settings(uint8_t *payload, const struct gamepad_calibration *s)
{
	memcpy(payload, s, sizeof(*s));
}

int gamepad_feature_get(uint8_t *buf, uint16_t len)
{
	if (len < GAMEPAD_FEATURE_SIZE) { return -EMSGSIZE; }
	k_mutex_lock(&lock, K_FOREVER);
	memset(buf, 0, GAMEPAD_FEATURE_SIZE);
	buf[0] = GAMEPAD_PROTOCOL_VERSION;
	buf[1] = last_command;
	buf[2] = last_status;
	buf[3] = settings_loaded ? 1U : 0U;
	if (last_command == GAMEPAD_CMD_GET_SETTINGS || last_command == GAMEPAD_CMD_STAGE_SETTINGS ||
	    last_command == GAMEPAD_CMD_COMMIT || last_command == GAMEPAD_CMD_DEFAULTS ||
	    last_command == GAMEPAD_CMD_CAL_FINISH) {
		put_settings(&buf[4], &staged);
	} else if (last_command == GAMEPAD_CMD_STATUS) {
		sys_put_le16(current_raw0, &buf[4]);
		sys_put_le16(current_raw1, &buf[6]);
		sys_put_le16(current_axis, &buf[8]);
		buf[10] = calibrating;
		sys_put_le32(capture.samples, &buf[12]);
		sys_put_le16(capture.min0, &buf[16]);
		sys_put_le16(capture.max0, &buf[18]);
		sys_put_le16(capture.min1, &buf[20]);
		sys_put_le16(capture.max1, &buf[22]);
		sys_put_le32((uint32_t)storage_error, &buf[24]);
	} else {
		buf[4] = SETTINGS_FORMAT;
		buf[5] = sizeof(struct gamepad_calibration);
		buf[6] = GAMEPAD_FEATURE_SIZE;
		buf[7] = 2U;
	}
	k_mutex_unlock(&lock);
	return GAMEPAD_FEATURE_SIZE;
}

int gamepad_feature_set(const uint8_t *buf, uint16_t len)
{
	uint8_t command;
	if (len != GAMEPAD_FEATURE_SIZE) { return -EMSGSIZE; }
	k_mutex_lock(&lock, K_FOREVER);
	command = buf[1];
	last_command = command;
	last_status = GAMEPAD_STATUS_OK;
	if (buf[0] != GAMEPAD_PROTOCOL_VERSION) {
		last_status = GAMEPAD_STATUS_BAD_VERSION;
	} else if (command == GAMEPAD_CMD_STAGE_SETTINGS) {
		struct gamepad_calibration candidate;
		memcpy(&candidate, &buf[4], sizeof(candidate));
		if (!valid(&candidate)) { last_status = GAMEPAD_STATUS_BAD_SETTINGS; }
		else { staged = candidate; }
	} else if (command == GAMEPAD_CMD_COMMIT) {
		if (!valid(&staged)) { last_status = GAMEPAD_STATUS_BAD_SETTINGS; }
		else if (commit_pending) { last_status = GAMEPAD_STATUS_BUSY; }
		else { commit_pending = true; }
	} else if (command == GAMEPAD_CMD_DEFAULTS) {
		staged = defaults;
	} else if (command == GAMEPAD_CMD_CAL_START) {
		memset(&capture, 0, sizeof(capture)); calibrating = true;
	} else if (command == GAMEPAD_CMD_CAL_CANCEL) {
		calibrating = false;
	} else if (command == GAMEPAD_CMD_CAL_FINISH) {
		if (!calibrating || capture.samples < 10U) {
			last_status = GAMEPAD_STATUS_NOT_CALIBRATING;
		} else {
			calibrating = false;
			staged.hall0_released = capture.max0;
			staged.hall0_pulled = capture.min0;
			staged.hall1_released = capture.max1;
			staged.hall1_pulled = capture.min1;
			/* Allow for mechanical endpoint and Hall return variation. */
			staged.deadzone_released = CALIBRATED_ENDPOINT_DEADZONE;
			staged.deadzone_pulled = CALIBRATED_ENDPOINT_DEADZONE;
			/*
			 * The button is derived from the normalized axis.  Assert at
			 * half travel and release slightly below it to avoid chatter.
			 */
			staged.button_on = CALIBRATED_BUTTON_ON;
			staged.button_off = CALIBRATED_BUTTON_OFF;
			if (!valid(&staged)) { last_status = GAMEPAD_STATUS_BAD_SETTINGS; }
		}
	} else if (command != GAMEPAD_CMD_INFO && command != GAMEPAD_CMD_GET_SETTINGS &&
		   command != GAMEPAD_CMD_STATUS) {
		last_status = GAMEPAD_STATUS_BAD_COMMAND;
	}
	k_mutex_unlock(&lock);
	return 0;
}

void gamepad_settings_service(void)
{
	struct stored_settings stored;
	bool save = false;
	k_mutex_lock(&lock, K_FOREVER);
	if (commit_pending) {
		commit_pending = false;
		staged.generation = active.generation + 1U;
		stored.calibration = staged;
		stored.crc = settings_crc(&stored.calibration);
		save = true;
	}
	k_mutex_unlock(&lock);
	if (save) {
		int ret = settings_save_one(SETTINGS_KEY, &stored, sizeof(stored));
		k_mutex_lock(&lock, K_FOREVER);
		storage_error = ret;
		if (ret == 0) { active = stored.calibration; settings_loaded = true; }
		else { last_status = GAMEPAD_STATUS_STORAGE_ERROR; }
		k_mutex_unlock(&lock);
	}
}

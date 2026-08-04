/* SPDX-License-Identifier: Apache-2.0 */
#ifndef GAMEPAD_SETTINGS_H
#define GAMEPAD_SETTINGS_H

#include <stdbool.h>
#include <stdint.h>
#include <zephyr/toolchain.h>

#define GAMEPAD_FEATURE_SIZE 32U
#define GAMEPAD_PROTOCOL_VERSION 1U

enum gamepad_command {
	GAMEPAD_CMD_INFO = 1,
	GAMEPAD_CMD_GET_SETTINGS = 2,
	GAMEPAD_CMD_STAGE_SETTINGS = 3,
	GAMEPAD_CMD_COMMIT = 4,
	GAMEPAD_CMD_DEFAULTS = 5,
	GAMEPAD_CMD_STATUS = 6,
	GAMEPAD_CMD_CAL_START = 7,
	GAMEPAD_CMD_CAL_FINISH = 8,
	GAMEPAD_CMD_CAL_CANCEL = 9,
};

enum gamepad_status {
	GAMEPAD_STATUS_OK = 0,
	GAMEPAD_STATUS_BAD_VERSION = 1,
	GAMEPAD_STATUS_BAD_COMMAND = 2,
	GAMEPAD_STATUS_BAD_LENGTH = 3,
	GAMEPAD_STATUS_BAD_SETTINGS = 4,
	GAMEPAD_STATUS_BUSY = 5,
	GAMEPAD_STATUS_STORAGE_ERROR = 6,
	GAMEPAD_STATUS_NOT_CALIBRATING = 7,
};

struct gamepad_calibration {
	uint16_t hall0_released;
	uint16_t hall0_pulled;
	uint16_t hall1_released;
	uint16_t hall1_pulled;
	uint16_t deadzone_released;
	uint16_t deadzone_pulled;
	uint16_t button_on;
	uint16_t button_off;
	uint8_t processing_mode;
	uint8_t flags;
	uint16_t reserved;
	uint32_t generation;
} __packed;

int gamepad_settings_init(void);
void gamepad_settings_process(uint16_t hall0, uint16_t hall1);
void gamepad_settings_service(void);
uint16_t gamepad_settings_scale(uint16_t raw);
bool gamepad_settings_button(bool previous, uint16_t axis);
int gamepad_feature_get(uint8_t *buf, uint16_t len);
int gamepad_feature_set(const uint8_t *buf, uint16_t len);

#endif

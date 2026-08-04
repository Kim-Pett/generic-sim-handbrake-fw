/* SPDX-License-Identifier: Apache-2.0 */

#include "adc_discovery.h"
#include "app_usbd.h"
#include "gamepad_settings.h"

#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/kernel.h>
#if defined(CONFIG_APP_GAMEPAD_DEBUG_SHELL)
#include <zephyr/shell/shell.h>
#endif
#include <zephyr/usb/class/usbd_hid.h>
#include <zephyr/usb/usbd.h>

#define REPORT_SIZE 3U

static const uint8_t gamepad_report_desc[] = {
	0x05, 0x01,       /* Usage Page (Generic Desktop) */
	0x09, 0x04,       /* Usage (Joystick) */
	0xa1, 0x01,       /* Collection (Application) */
	0x05, 0x09,       /*   Usage Page (Button) */
	0x19, 0x01,       /*   Usage Minimum (1) */
	0x29, 0x01,       /*   Usage Maximum (1) */
	0x15, 0x00,       /*   Logical Minimum (0) */
	0x25, 0x01,       /*   Logical Maximum (1) */
	0x75, 0x01,       /*   Report Size (1) */
	0x95, 0x01,       /*   Report Count (1) */
	0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
	0x75, 0x07,       /*   Report Size (7) */
	0x95, 0x01,       /*   Report Count (1) */
	0x81, 0x03,       /*   Input (Constant) */
	0x05, 0x01,       /*   Usage Page (Generic Desktop) */
	0x09, 0x36,       /*   Usage (Slider) */
	0x15, 0x00,       /*   Logical Minimum (0) */
	0x27, 0xff, 0xff, 0x00, 0x00, /* Logical Maximum (65535) */
	0x75, 0x10,       /*   Report Size (16) */
	0x95, 0x01,       /*   Report Count (1) */
	0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
	0x06, 0x00, 0xff, /*   Usage Page (Vendor Defined 0xff00) */
	0x09, 0x01,       /*   Usage (1) */
	0x15, 0x00,       /*   Logical Minimum (0) */
	0x26, 0xff, 0x00, /*   Logical Maximum (255) */
	0x75, 0x08,       /*   Report Size (8) */
	0x95, GAMEPAD_FEATURE_SIZE, /* Report Count (32) */
	0xb1, 0x02,       /*   Feature (Data, Variable, Absolute) */
	0xc0              /* End Collection */
};

static volatile bool hid_ready;
static volatile uint16_t current_hall0;
static volatile uint16_t current_hall1;
static volatile uint16_t current_axis;
static volatile bool current_button;
static volatile uint32_t submit_errors;

/*
 * Read these with GDB when USB is unavailable:
 *   p gamepad_init_stage
 *   p gamepad_init_error
 *   p app_usbd_init_error
 */
volatile uint32_t gamepad_init_stage;
volatile int gamepad_init_error;

BUILD_ASSERT(CONFIG_APP_GAMEPAD_BUTTON_OFF < CONFIG_APP_GAMEPAD_BUTTON_ON,
	     "button OFF threshold must be below ON threshold");

#if defined(CONFIG_APP_GAMEPAD_DEBUG_SHELL)
static int cmd_gamepad_status(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	shell_print(sh,
		    "hid=%s init_stage=%u init_error=%d usbd_stage=%u usbd_error=%d "
		    "hall0=%u hall1=%u axis=%u button=%u submit_errors=%u",
		    hid_ready ? "ready" : "not-ready", gamepad_init_stage,
		    gamepad_init_error, app_usbd_init_stage, app_usbd_init_error,
		    current_hall0, current_hall1, current_axis, current_button,
		    submit_errors);
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(gamepad_cmds,
	SHELL_CMD(status, NULL, "Show HID and Hall state", cmd_gamepad_status),
	SHELL_SUBCMD_SET_END);
SHELL_CMD_REGISTER(gamepad, &gamepad_cmds, "Handbrake gamepad status", NULL);
#endif

static void iface_ready(const struct device *dev, bool ready)
{
	ARG_UNUSED(dev);
	hid_ready = ready;
}

static int get_report(const struct device *dev, uint8_t type, uint8_t id,
		      uint16_t len, uint8_t *buf)
{
	uint16_t axis;

	ARG_UNUSED(dev);
	if (id != 0U || buf == NULL) {
		return -ENOTSUP;
	}
	if (type == HID_REPORT_TYPE_FEATURE) {
		return gamepad_feature_get(buf, len);
	}
	if (type != HID_REPORT_TYPE_INPUT || len < REPORT_SIZE) {
		return -ENOTSUP;
	}

	axis = current_axis;
	buf[0] = current_button ? 1U : 0U;
	buf[1] = (uint8_t)axis;
	buf[2] = (uint8_t)(axis >> 8);
	return REPORT_SIZE;
}

static int verify_set_report(const struct device *dev, uint8_t type, uint8_t id,
			     uint16_t len)
{
	ARG_UNUSED(dev);
	return type == HID_REPORT_TYPE_FEATURE && id == 0U &&
		len == GAMEPAD_FEATURE_SIZE ? 0 : -ENOTSUP;
}

static int set_report(const struct device *dev, uint8_t type, uint8_t id,
		      uint16_t len, const uint8_t *buf)
{
	ARG_UNUSED(dev);
	if (type != HID_REPORT_TYPE_FEATURE || id != 0U || buf == NULL) {
		return -ENOTSUP;
	}
	return gamepad_feature_set(buf, len);
}

static struct hid_device_ops gamepad_ops = {
	.iface_ready = iface_ready,
	.get_report = get_report,
	.verify_set_report = verify_set_report,
	.set_report = set_report,
};

int main(void)
{
	const struct device *hid = DEVICE_DT_GET_ONE(zephyr_hid_device);
	struct usbd_context *usbd;
	bool button = false;
	bool adc_ready = false;
	int ret;

	gamepad_init_stage = 1U;
	gamepad_init_error = 0;
	if (!device_is_ready(hid)) {
		gamepad_init_error = -ENODEV;
		return -ENODEV;
	}
	gamepad_init_stage = 2U;
	ret = hid_device_register(hid, gamepad_report_desc,
				  sizeof(gamepad_report_desc), &gamepad_ops);
	if (ret) {
		gamepad_init_error = ret;
		return ret;
	}
	/* Initialize the mutex and stored state before USB can receive reports. */
	ret = gamepad_settings_init();
	if (ret != 0) {
		gamepad_init_error = ret;
	}
	gamepad_init_stage = 3U;
	usbd = app_usbd_init();
	if (usbd == NULL) {
		gamepad_init_error = app_usbd_init_error;
		return -ENODEV;
	}
	gamepad_init_stage = 4U;
	ret = usbd_enable(usbd);
	if (ret) {
		gamepad_init_error = ret;
		return ret;
	}
	gamepad_init_stage = 5U;

	/* ADC failure must not prevent the USB diagnostic interfaces enumerating. */
	ret = adc_discovery_init();
	if (ret == 0) {
		adc_ready = true;
	} else {
		gamepad_init_error = ret;
	}
	gamepad_init_stage = 6U;

	for (;;) {
		uint16_t hall0, hall1;
		UDC_STATIC_BUF_DEFINE(report, REPORT_SIZE);

		if (adc_ready && adc_discovery_read_pair(&hall0, &hall1) == 0) {
			uint16_t axis;
			gamepad_settings_process(hall0, hall1);
			axis = gamepad_settings_scale(hall0);
			button = gamepad_settings_button(button, axis);
			report[0] = button ? 1U : 0U;
			report[1] = (uint8_t)axis;
			report[2] = (uint8_t)(axis >> 8);
			current_hall0 = hall0;
			current_hall1 = hall1;
			current_axis = axis;
			current_button = button;
			/*
			 * UDC_STATIC_BUF_DEFINE() rounds the backing array up for the
			 * controller.  Submit the HID report's logical size, not the
			 * padded array size.
			 */
			if (hid_ready && hid_device_submit_report(hid, REPORT_SIZE, report)) {
				submit_errors++;
			}
		}
		gamepad_settings_service();
		k_sleep(K_MSEC(10));
	}

	return 0;
}

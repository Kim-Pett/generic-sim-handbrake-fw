/* SPDX-License-Identifier: Apache-2.0 */

#include "app_usbd.h"

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/usb/usbd.h>

USBD_DEVICE_DEFINE(handbrake_usbd, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)),
		   CONFIG_APP_GAMEPAD_USB_VID, CONFIG_APP_GAMEPAD_USB_PID);
USBD_DESC_LANG_DEFINE(handbrake_lang);
USBD_DESC_MANUFACTURER_DEFINE(handbrake_mfr, "DIY Controls");
USBD_DESC_PRODUCT_DEFINE(handbrake_product, CONFIG_APP_GAMEPAD_USB_PRODUCT);
IF_ENABLED(CONFIG_HWINFO, (USBD_DESC_SERIAL_NUMBER_DEFINE(handbrake_sn)));
USBD_DESC_CONFIG_DEFINE(handbrake_fs_desc, "FS Configuration");
USBD_CONFIGURATION_DEFINE(handbrake_fs_config, 0, 125, &handbrake_fs_desc);

static const char *const class_blocklist[] = { "dfu_dfu", NULL };

volatile int app_usbd_init_error;
volatile uint32_t app_usbd_init_stage;

#if defined(CONFIG_APP_GAMEPAD_DFU_RUNTIME)
#define UPDATE_REQUEST_MAGIC 0x48425550U

struct update_request {
	uint32_t magic;
	uint32_t inverse;
};

__noinit volatile struct update_request handbrake_update_request;

static void usbd_msg_cb(struct usbd_context *ctx, const struct usbd_msg *msg)
{
	ARG_UNUSED(ctx);
	if (msg->type == USBD_MSG_DFU_APP_DETACH) {
		handbrake_update_request.magic = UPDATE_REQUEST_MAGIC;
		handbrake_update_request.inverse = ~UPDATE_REQUEST_MAGIC;
		__DSB();
		sys_reboot(SYS_REBOOT_COLD);
	}
}
#endif

#define USBD_TRY(expr) do {             \
	ret = (expr);                     \
	if (ret != 0) {                   \
		app_usbd_init_error = ret;  \
		return NULL;                \
	}                                  \
} while (false)

struct usbd_context *app_usbd_init(void)
{
	int ret;

	app_usbd_init_error = 0;
	app_usbd_init_stage = 1U;
	USBD_TRY(usbd_add_descriptor(&handbrake_usbd, &handbrake_lang));
	app_usbd_init_stage = 2U;
	USBD_TRY(usbd_add_descriptor(&handbrake_usbd, &handbrake_mfr));
	app_usbd_init_stage = 3U;
	USBD_TRY(usbd_add_descriptor(&handbrake_usbd, &handbrake_product));
	app_usbd_init_stage = 4U;
	IF_ENABLED(CONFIG_HWINFO, (
		ret = usbd_add_descriptor(&handbrake_usbd, &handbrake_sn);
	))
	if (ret) {
		app_usbd_init_error = ret;
		return NULL;
	}
	app_usbd_init_stage = 5U;
	USBD_TRY(usbd_add_configuration(&handbrake_usbd, USBD_SPEED_FS,
					 &handbrake_fs_config));
	app_usbd_init_stage = 6U;
	USBD_TRY(usbd_register_all_classes(&handbrake_usbd, USBD_SPEED_FS, 1,
					   class_blocklist));
	app_usbd_init_stage = 7U;
	if (IS_ENABLED(CONFIG_USBD_CDC_ACM_CLASS)) {
		(void)usbd_device_set_code_triple(&handbrake_usbd, USBD_SPEED_FS,
						  USB_BCC_MISCELLANEOUS, 0x02, 0x01);
	} else {
		(void)usbd_device_set_code_triple(&handbrake_usbd, USBD_SPEED_FS,
						  0, 0, 0);
	}
#if defined(CONFIG_APP_GAMEPAD_DFU_RUNTIME)
	USBD_TRY(usbd_msg_register_cb(&handbrake_usbd, usbd_msg_cb));
#endif
	USBD_TRY(usbd_init(&handbrake_usbd));
	app_usbd_init_stage = 8U;
	return &handbrake_usbd;
}

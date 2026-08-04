/* SPDX-License-Identifier: Apache-2.0 */
#ifndef APP_USBD_H
#define APP_USBD_H

#include <stdint.h>

struct usbd_context;
struct usbd_context *app_usbd_init(void);

/* Debugger-visible: zero on success, otherwise the failing Zephyr errno. */
extern volatile int app_usbd_init_error;
extern volatile uint32_t app_usbd_init_stage;

#endif

/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ADC_DISCOVERY_H
#define ADC_DISCOVERY_H

#include <stdint.h>

int adc_discovery_init(void);
int adc_discovery_read_pair(uint16_t *hall0, uint16_t *hall1);

#endif

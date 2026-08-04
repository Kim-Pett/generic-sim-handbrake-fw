/* SPDX-License-Identifier: Apache-2.0 */

#include <stm32f1xx_ll_rcc.h>
#include <zephyr/init.h>

/*
 * Zephyr 4.4.99's st,stm32f1-adc binding directs the ADC prescaler to an
 * STM32F1-specific RCC binding which is absent from this checkout. Program the
 * documented STM32F1 ADCPRE field explicitly: PCLK2 72 MHz / 6 = 12 MHz.
 */
static int handbrake_adc_clock_init(void)
{
	LL_RCC_SetADCClockSource(LL_RCC_ADC_CLKSRC_PCLK2_DIV_6);
	return 0;
}

SYS_INIT(handbrake_adc_clock_init, PRE_KERNEL_1, 40);

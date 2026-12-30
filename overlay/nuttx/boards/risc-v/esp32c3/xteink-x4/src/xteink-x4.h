#ifndef __BOARDS_RISCV_ESP32C3_XTEINK_X4_SRC_XTEINK_X4_H
#define __BOARDS_RISCV_ESP32C3_XTEINK_X4_SRC_XTEINK_X4_H

#include <nuttx/config.h>

#ifndef __ASSEMBLY__

int esp_bringup(void);
void x4_spi_cs_init(void);
#ifdef CONFIG_DEV_GPIO
int esp_gpio_init(void);
#endif

#endif /* __ASSEMBLY__ */
#endif /* __BOARDS_RISCV_ESP32C3_XTEINK_X4_SRC_XTEINK_X4_H */

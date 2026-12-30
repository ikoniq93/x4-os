#include <nuttx/config.h>

#include <stdbool.h>
#include <stdint.h>
#include <syslog.h>

#include <nuttx/spi/spi.h>
#include <arch/board/board.h>
#include <arch/chip/gpio_sig_map.h>

#include "espressif/esp_gpio.h"
#include "espressif/esp_spi.h"
#include "xteink-x4.h"

void x4_spi_cs_init(void)
{
  esp_gpio_matrix_out(X4_PIN_SD_CS, SIG_GPIO_OUT_IDX, 0, 0);
  esp_configgpio(X4_PIN_SD_CS, OUTPUT);
  esp_gpiowrite(X4_PIN_SD_CS, true);

  esp_gpio_matrix_out(X4_PIN_EPD_CS, SIG_GPIO_OUT_IDX, 0, 0);
  esp_configgpio(X4_PIN_EPD_CS, OUTPUT);
  esp_gpiowrite(X4_PIN_EPD_CS, true);
}

#ifdef CONFIG_ESPRESSIF_SPI2
void esp_spi2_select(struct spi_dev_s *dev, uint32_t devid, bool selected)
{
  if (devid == SPIDEV_MMCSD(0))
    {
      if (selected)
        {
          esp_gpiowrite(X4_PIN_EPD_CS, true);
        }

      esp_gpiowrite(X4_PIN_SD_CS, !selected);
    }
  else if (devid == SPIDEV_DISPLAY(0))
    {
      if (selected)
        {
          esp_gpiowrite(X4_PIN_SD_CS, true);
        }

      esp_gpiowrite(X4_PIN_EPD_CS, !selected);
    }
}
#endif

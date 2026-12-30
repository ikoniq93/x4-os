#include <nuttx/config.h>
#include <nuttx/board.h>

#include "xteink-x4.h"

void esp_board_initialize(void)
{
  /* Deselect both SPI2 devices (SD & EPD) before peripheral init */

  x4_spi_cs_init();
}

#ifdef CONFIG_BOARD_LATE_INITIALIZE
void board_late_initialize(void)
{
  esp_bringup();
}
#endif

#ifndef __BOARDS_RISCV_ESP32C3_XTEINK_X4_INCLUDE_BOARD_H
#define __BOARDS_RISCV_ESP32C3_XTEINK_X4_INCLUDE_BOARD_H

/* Xteink X4 GPIO Pin Map (ESP32-C3) */

/* Shared SPI2 Bus */
#define X4_PIN_SPI_SCK     8
#define X4_PIN_SPI_MISO    7
#define X4_PIN_SPI_MOSI    10
#define X4_PIN_SD_CS       12

/* E-Paper Display (GDEQ0426T82 / SSD1677, 800x480) */
#define X4_PIN_EPD_CS      21
#define X4_PIN_EPD_DC      4
#define X4_PIN_EPD_RST     5
#define X4_PIN_EPD_BUSY    6

#define X4_EPD_WIDTH       800
#define X4_EPD_HEIGHT      480

/* Inputs & Power Sensing */
#define X4_PIN_BAT_ADC     0   /* ADC1 CH0 (1:2 divider) */
#define X4_PIN_BTN_ADC1    1   /* ADC1 CH1 (Back, Confirm, Left, Right) */
#define X4_PIN_BTN_ADC2    2   /* ADC1 CH2 (Up, Down) */
#define X4_PIN_BTN_POWER   3   /* Digital input, active LOW */
#define X4_PIN_USB_DETECT  20  /* Digital input, HIGH on USB power */

/* GPIO driver counts (/dev/gpio0 = Power, /dev/gpio1 = USB detect) */
#define BOARD_NGPIOIN      2
#define BOARD_NGPIOOUT     0
#define BOARD_NGPIOINT     0

/* Board-specific boardctl(BOARDIOC_USER + cmd, ...) power & boot commands */
#define X4_PM_CMD_LIGHT_SLEEP    1  /* Suspend-to-RAM, GPIO3 LOW wake */
#define X4_PM_CMD_DEEP_SLEEP     2  /* Deep hibernate, GPIO3 LOW cold-boot wake */
#define X4_PM_CMD_BOOT_SLOTB     3  /* Chainload firmware staged in Slot B */
#define X4_PM_CMD_INSTALL_SLOTB  4  /* Install Slot-B image to 0x0000 & reboot */

/* Xteink X4 16 MB SPI Flash Partition Layout:
 *   0x000000 .. 0x2FFFFF (3.0 MB) : Primary X4 OS Firmware
 *   0x300000 .. 0x37FFFF (512 KB) : /data persistent SPIFFS (/dev/espflash)
 *   0x380000 .. 0x3FFFFF (512 KB) : Guard band
 *   0x400000 .. 0x7FFFFF (4.0 MB) : Slot-B Firmware Staging & Chainload (/dev/fwslot)
 */
#define X4_FW_PRIMARY_MAXSIZE    0x300000U
#define X4_FW_SLOTB_OFFSET       0x400000U
#define X4_FW_SLOTB_MAXSIZE      0x400000U
#define X4_RTC_CHAINLOAD_MAGIC   0x5834B000U /* Upper 20 bits in RTC_CNTL_STORE6_REG */

#endif /* __BOARDS_RISCV_ESP32C3_XTEINK_X4_INCLUDE_BOARD_H */

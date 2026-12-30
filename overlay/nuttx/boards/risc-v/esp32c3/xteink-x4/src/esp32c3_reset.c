#include <nuttx/config.h>

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <syslog.h>
#include <sys/boardctl.h>
#include <unistd.h>

#include <nuttx/arch.h>
#include <nuttx/board.h>
#include <arch/board/board.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wundef"
#include "driver/gpio.h"
#include "esp_app_format.h"
#include "esp_private/periph_ctrl.h"
#include "esp_rom_spiflash.h"
#include "esp_rom_sys.h"
#include "esp_sleep.h"
#include "esp32c3/rom/cache.h"
#include "hal/rtc_cntl_ll.h"
#include "hal/usb_serial_jtag_ll.h"
#include "soc/ext_mem_defs.h"
#include "soc/extmem_reg.h"
#include "soc/reg_base.h"
#include "soc/rtc_cntl_reg.h"
#include "soc/timer_group_reg.h"
#pragma GCC diagnostic pop

#include <nuttx/irq.h>
#include "espressif/esp_gpio.h"
#include "espressif/esp_systemreset.h"

#ifdef CONFIG_BOARDCTL_RESET

int board_reset(int status)
{
  syslog(LOG_INFO, "X4 reboot status=%d\n", status);

  switch (status)
    {
      case EXIT_SUCCESS:
        up_shutdown_handler();
        break;
      default:
        break;
    }

  up_systemreset();
  return 0;
}

#endif /* CONFIG_BOARDCTL_RESET */

#ifdef CONFIG_BOARDCTL_IOCTL

static void x4_prepare_power_wake_pin(void)
{
  /* Release any deep-sleep pad hold before reconfiguring GPIO3 */

  gpio_hold_dis(X4_PIN_BTN_POWER);

  /* Active IO_MUX configuration: GPIO function, input enabled, pull-up on */

  esp_configgpio(X4_PIN_BTN_POWER, INPUT_PULLUP);
  gpio_input_enable(X4_PIN_BTN_POWER);
  gpio_pullup_en(X4_PIN_BTN_POWER);
  gpio_pulldown_dis(X4_PIN_BTN_POWER);

  /* Sleep IO_MUX configuration: override esp_sleep_config_gpio_isolate()
   * so GPIO3 keeps its input buffer and internal pull-up active in sleep.
   */

  gpio_sleep_set_direction(X4_PIN_BTN_POWER, GPIO_MODE_INPUT);
  gpio_sleep_set_pull_mode(X4_PIN_BTN_POWER, GPIO_PULLUP_ONLY);
  gpio_sleep_sel_dis(X4_PIN_BTN_POWER);

  rtc_cntl_ll_gpio_clear_wakeup_status();
}

static void x4_wait_power_btn_release(uint32_t timeout_ms)
{
  uint32_t elapsed = 0;
  uint32_t high_ms = 0;

  x4_prepare_power_wake_pin();

  while (elapsed < timeout_ms)
    {
      if (esp_gpioread(X4_PIN_BTN_POWER))
        {
          high_ms += 10;
          if (high_ms >= 60)
            {
              break;
            }
        }
      else
        {
          high_ms = 0;
        }

      esp_rom_delay_us(10000);
      elapsed += 10;
    }
}

struct x4_rom_boot_args_s
{
  uint32_t mode;   /* 0 = chainload Slot B, 1 = install Slot B -> 0x0000 */
  uint32_t param;  /* app_flash_offset (mode 0) or image_size (mode 1) */
  uint32_t (*cache_disable_icache)(void);
  void     (*cache_invalidate_icache_all)(void);
  void     (*cache_enable_icache)(uint32_t autoload);
  esp_rom_spiflash_result_t (*flash_read_status)(
    esp_rom_spiflash_chip_t *spi, uint32_t *status);
  esp_rom_spiflash_result_t (*flash_write_status)(
    esp_rom_spiflash_chip_t *spi, uint32_t status_value);
  esp_rom_spiflash_result_t (*flash_read)(
    uint32_t src_addr, uint32_t *dest, int32_t len);
  esp_rom_spiflash_result_t (*flash_erase_sector)(uint32_t sector_num);
  esp_rom_spiflash_result_t (*flash_write)(
    uint32_t dest_addr, const uint32_t *src, int32_t len);
  void     (*software_reset)(void);
  esp_rom_spiflash_chip_t *flashchip;
};

/* Self-contained, position-independent loader copied to high IRAM
 * (0x403dd000 / DRAM 0x3fcdd000) with stack at 0x3fcde6e0 and scratch sector
 * buffer at 0x3fcdb000. Calls only mask-ROM function pointers via `a` so
 * flash cache can be disabled and 0x000000 or SRAM/RTC RAM overwritten safely.
 */

static void __attribute__((section(".iram1"), noinline,
                           optimize("Os", "no-tree-loop-distribute-patterns",
                                    "no-jump-tables")))
x4_high_iram_exec(const struct x4_rom_boot_args_s *a)
{
  uint32_t *sec_buf = (uint32_t *)0x3fcdb000U;
  volatile uint32_t *mmu_tbl = (volatile uint32_t *)DR_REG_MMU_TABLE;
  volatile uint32_t *jump_tok = (volatile uint32_t *)0x3fcde6f0U;
  uint32_t autoload;
  uint32_t fl_stat = 0;

  /* Mask all CPU interrupts and disarm hardware watchdogs */

  asm volatile ("csrci mstatus, 0x8\n\t"
                "csrw  mie, zero\n\t"
                ::: "memory");

  *(volatile uint32_t *)RTC_CNTL_WDTWPROTECT_REG = 0x50d83aa1U;
  *(volatile uint32_t *)RTC_CNTL_WDTCONFIG0_REG  = 0U;
  *(volatile uint32_t *)RTC_CNTL_WDTWPROTECT_REG = 0U;

  *(volatile uint32_t *)RTC_CNTL_SWD_WPROTECT_REG = 0x8f1d312aU;
  *(volatile uint32_t *)RTC_CNTL_SWD_CONF_REG |= RTC_CNTL_SWD_DISABLE;
  *(volatile uint32_t *)RTC_CNTL_SWD_WPROTECT_REG = 0U;

  *(volatile uint32_t *)TIMG_WDTWPROTECT_REG(0) = 0x50d83aa1U;
  *(volatile uint32_t *)TIMG_WDTCONFIG0_REG(0)  = 0U;
  *(volatile uint32_t *)TIMG_WDTWPROTECT_REG(0) = 0U;

  *(volatile uint32_t *)TIMG_WDTWPROTECT_REG(1) = 0x50d83aa1U;
  *(volatile uint32_t *)TIMG_WDTCONFIG0_REG(1)  = 0U;
  *(volatile uint32_t *)TIMG_WDTWPROTECT_REG(1) = 0U;

  /* Disable flash ICache before touching SPI1 / MMU */

  autoload = a->cache_disable_icache();

  if (a->flashchip->chip_size < 0x1000000U)
    {
      a->flashchip->chip_size = 0x1000000U;
    }

  if (a->flash_read_status(a->flashchip, &fl_stat) ==
      ESP_ROM_SPIFLASH_RESULT_OK && (fl_stat & 0x3cU) != 0U)
    {
      a->flash_write_status(a->flashchip, fl_stat & ~0x3cU);
    }

  if (a->mode == 1U)
    {
      /* Mode 1: Copy verified Slot-B image (0x400000) -> Primary (0x000000) */

      uint32_t total = (a->param + 4095U) & ~4095U;
      uint32_t off;

      if (a->param < 64U || total > X4_FW_PRIMARY_MAXSIZE)
        {
          *jump_tok = 0U;
          *(volatile uint32_t *)RTC_CNTL_STORE6_REG = 0U;
          a->software_reset();
        }

      for (off = 0U; off < total; off += 4096U)
        {
          int tries;
          esp_rom_spiflash_result_t rc = ESP_ROM_SPIFLASH_RESULT_ERR;

          for (tries = 0; tries < 3; tries++)
            {
              rc = a->flash_read(X4_FW_SLOTB_OFFSET + off, sec_buf, 4096);
              if (rc == ESP_ROM_SPIFLASH_RESULT_OK)
                {
                  break;
                }
            }

          if (rc != ESP_ROM_SPIFLASH_RESULT_OK)
            {
              if (off == 0U)
                {
                  break;
                }
            }

          for (tries = 0; tries < 3; tries++)
            {
              if (a->flash_erase_sector(off >> 12) ==
                  ESP_ROM_SPIFLASH_RESULT_OK &&
                  a->flash_write(off, sec_buf, 4096) ==
                  ESP_ROM_SPIFLASH_RESULT_OK)
                {
                  break;
                }
            }
        }

      *jump_tok = 0U;
      *(volatile uint32_t *)RTC_CNTL_STORE6_REG = 0U;
      a->software_reset();
    }
  else
    {
      /* Mode 0: Chainload standalone or merged app directly from Slot B */

      uint32_t app_off = a->param;
      const volatile uint8_t *hdr_b = (const volatile uint8_t *)sec_buf;
      uint32_t entry_addr;
      uint32_t seg_cnt;
      uint32_t cur;
      uint32_t idx;
      uint32_t drom_lma = 0U;
      uint32_t drom_vma = 0U;
      uint32_t drom_len = 0U;
      uint32_t irom_lma = 0U;
      uint32_t irom_vma = 0U;
      uint32_t irom_len = 0U;
      uint32_t has_rom_in_hdr = 0U;
      uint32_t total_iters;

      if (a->flash_read(app_off, sec_buf, 32) != ESP_ROM_SPIFLASH_RESULT_OK ||
          hdr_b[0] != ESP_IMAGE_HEADER_MAGIC)
        {
          *jump_tok = 0U;
          *(volatile uint32_t *)RTC_CNTL_STORE6_REG = 0U;
          a->software_reset();
        }

      seg_cnt = hdr_b[1];
      entry_addr = ((uint32_t)hdr_b[4]) |
                   ((uint32_t)hdr_b[5] << 8) |
                   ((uint32_t)hdr_b[6] << 16) |
                   ((uint32_t)hdr_b[7] << 24);

      if (seg_cnt == 0U || seg_cnt > 16U || entry_addr == 0U)
        {
          *jump_tok = 0U;
          *(volatile uint32_t *)RTC_CNTL_STORE6_REG = 0U;
          a->software_reset();
        }

      cur = app_off + 24U;
      total_iters = seg_cnt + 6U;

      for (idx = 0U; idx < total_iters; idx++)
        {
          uint32_t al_off;
          uint32_t sh;
          uint32_t seg_load;
          uint32_t seg_len;

          if (idx == seg_cnt)
            {
              if (has_rom_in_hdr != 0U)
                {
                  break;
                }

              /* NuttX SIMPLE_BOOT (--ram-only-header): skip 16B checksum pad */

              cur += 16U - (cur & 15U);
            }
          else if (idx > seg_cnt && drom_len > 0U && irom_len > 0U)
            {
              break;
            }

          al_off = cur & ~3U;
          sh = cur & 3U;
          if (a->flash_read(al_off, sec_buf, 16) != ESP_ROM_SPIFLASH_RESULT_OK)
            {
              break;
            }

          seg_load = ((uint32_t)hdr_b[sh + 0U]) |
                     ((uint32_t)hdr_b[sh + 1U] << 8) |
                     ((uint32_t)hdr_b[sh + 2U] << 16) |
                     ((uint32_t)hdr_b[sh + 3U] << 24);
          seg_len  = ((uint32_t)hdr_b[sh + 4U]) |
                     ((uint32_t)hdr_b[sh + 5U] << 8) |
                     ((uint32_t)hdr_b[sh + 6U] << 16) |
                     ((uint32_t)hdr_b[sh + 7U] << 24);

          if (seg_len > X4_FW_SLOTB_MAXSIZE)
            {
              break;
            }

          if (seg_load >= SOC_DROM_LOW && seg_load < SOC_DROM_HIGH)
            {
              if (drom_len == 0U && seg_len > 0U)
                {
                  drom_lma = cur + 8U;
                  drom_vma = seg_load;
                  drom_len = seg_len;
                }

              if (idx < seg_cnt)
                {
                  has_rom_in_hdr = 1U;
                }
            }
          else if (seg_load >= SOC_IROM_LOW && seg_load < SOC_IROM_HIGH)
            {
              if (irom_len == 0U && seg_len > 0U)
                {
                  irom_lma = cur + 8U;
                  irom_vma = seg_load;
                  irom_len = seg_len;
                }

              if (idx < seg_cnt)
                {
                  has_rom_in_hdr = 1U;
                }
            }
          else if (idx < seg_cnt && seg_len > 0U)
            {
              uint32_t dst = 0U;

              if (seg_load >= 0x3fc80000U &&
                  (seg_load + seg_len) <= 0x3fcdb000U)
                {
                  dst = seg_load;
                }
              else if (seg_load >= 0x40380000U &&
                       (seg_load + seg_len) <= 0x403db000U)
                {
                  dst = seg_load - 0x700000U;
                }
              else if (seg_load >= 0x50000000U &&
                       (seg_load + seg_len) <= 0x50002000U)
                {
                  dst = seg_load;
                }

              if (dst != 0U)
                {
                  uint32_t rem = seg_len;
                  uint32_t src_pos = cur + 8U;
                  volatile uint8_t *dst_p = (volatile uint8_t *)(uintptr_t)dst;

                  while (rem > 0U)
                    {
                      uint32_t s_al = src_pos & ~3U;
                      uint32_t s_pad = src_pos & 3U;
                      uint32_t chunk = (rem > (4096U - 8U)) ?
                                       (4096U - 8U) : rem;
                      uint32_t rd_len = (s_pad + chunk + 3U) & ~3U;
                      uint32_t b;

                      if (a->flash_read(s_al, sec_buf, (int32_t)rd_len) !=
                          ESP_ROM_SPIFLASH_RESULT_OK)
                        {
                          *jump_tok = 0U;
                          *(volatile uint32_t *)RTC_CNTL_STORE6_REG = 0U;
                          a->software_reset();
                        }

                      for (b = 0U; b < chunk; b++)
                        {
                          *dst_p++ = hdr_b[s_pad + b];
                        }

                      src_pos += chunk;
                      rem -= chunk;
                    }
                }
            }
          else if (idx >= seg_cnt && seg_load != 0U)
            {
              break;
            }

          cur += 8U + seg_len;
        }

      /* Program ESP32-C3 Cache MMU table (128 x 64 KB entries) */

      for (idx = 0U; idx < SOC_MMU_ENTRY_NUM; idx++)
        {
          mmu_tbl[idx] = SOC_MMU_INVALID;
        }

      if (drom_len > 0U)
        {
          uint32_t va = drom_vma & ~0xffffU;
          uint32_t pa = drom_lma & ~0xffffU;
          uint32_t np = (drom_len + (drom_vma - va) + 0xffffU) >> 16;
          uint32_t eid = (va & SOC_MMU_VADDR_MASK) >> 16;
          uint32_t mval = pa >> 16;
          uint32_t p;

          for (p = 0U; p < np && (eid + p) < SOC_MMU_ENTRY_NUM; p++)
            {
              mmu_tbl[eid + p] = mval + p;
            }
        }

      if (irom_len > 0U)
        {
          uint32_t va = irom_vma & ~0xffffU;
          uint32_t pa = irom_lma & ~0xffffU;
          uint32_t np = (irom_len + (irom_vma - va) + 0xffffU) >> 16;
          uint32_t eid = (va & SOC_MMU_VADDR_MASK) >> 16;
          uint32_t mval = pa >> 16;
          uint32_t p;

          for (p = 0U; p < np && (eid + p) < SOC_MMU_ENTRY_NUM; p++)
            {
              mmu_tbl[eid + p] = mval + p;
            }
        }

      *(volatile uint32_t *)EXTMEM_ICACHE_CTRL1_REG &=
        ~(uint32_t)(EXTMEM_ICACHE_SHUT_IBUS | EXTMEM_ICACHE_SHUT_DBUS);

      a->cache_invalidate_icache_all();
      a->cache_enable_icache(autoload);

      if (has_rom_in_hdr == 0U)
        {
          *jump_tok = 0x5834434cU;
          *(volatile uint32_t *)RTC_CNTL_STORE6_REG =
            X4_RTC_CHAINLOAD_MAGIC | ((app_off >> 16) & 0xfffU);
        }
      else
        {
          *jump_tok = 0U;
          *(volatile uint32_t *)RTC_CNTL_STORE6_REG = 0U;
        }

      asm volatile ("fence.i" ::: "memory");
      ((void (*)(void))(uintptr_t)entry_addr)();
    }

  for (; ; );
}

static void __attribute__((noinline, noreturn))
x4_launch_high_iram(uint32_t mode, uint32_t param)
{
  struct x4_rom_boot_args_s *args =
    (struct x4_rom_boot_args_s *)0x3fcdc000U;
  const uint32_t *src_ir =
    (const uint32_t *)((uintptr_t)x4_high_iram_exec & ~3UL);
  volatile uint32_t *dst_dr = (volatile uint32_t *)0x3fcdd000U;
  uintptr_t fn_off = (uintptr_t)x4_high_iram_exec & 3UL;
  uintptr_t target_iram = 0x403dd000UL + fn_off;
  size_t i;

  up_irq_save();
  asm volatile ("csrci mstatus, 0x8\n\t"
                "csrw  mie, zero\n\t"
                ::: "memory");

  args->mode                        = mode;
  args->param                       = param;
  args->cache_disable_icache        = Cache_Disable_ICache;
  args->cache_invalidate_icache_all = Cache_Invalidate_ICache_All;
  args->cache_enable_icache         = Cache_Enable_ICache;
  args->flash_read_status           = esp_rom_spiflash_read_status;
  args->flash_write_status          = esp_rom_spiflash_write_status;
  args->flash_read                  = esp_rom_spiflash_read;
  args->flash_erase_sector          = esp_rom_spiflash_erase_sector;
  args->flash_write                 = esp_rom_spiflash_write;
  args->software_reset              = esp_rom_software_reset_system;
  args->flashchip                   = &g_rom_flashchip;

  /* Copy 3 KB (768 words) from IRAM (32-bit word readable) to high DRAM */

  for (i = 0; i < 768U; i++)
    {
      dst_dr[i] = src_ir[i];
    }

  asm volatile (
    "fence.i\n\t"
    "mv   sp, %0\n\t"
    "mv   a0, %1\n\t"
    "jr   %2\n\t"
    :
    : "r" (0x3fcde6e0UL), "r" ((uintptr_t)args), "r" (target_iram)
    : "a0", "memory");

  __builtin_unreachable();
}

int board_ioctl(unsigned int cmd, uintptr_t arg)
{
  (void)arg;

  switch (cmd)
    {
      case (BOARDIOC_USER + X4_PM_CMD_LIGHT_SLEEP):
        {
          x4_wait_power_btn_release(5000);

          esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);

          /* On ESP32-C3, powering down both XTAL and RC_FAST (INT_8M) in
           * light sleep drops rtc_dbias_slp & dig_dbias_slp to 0.60 V, which
           * is below the 0.70 V minimum required for GPIO0..5 (VDD3P3_RTC)
           * input buffers. Keeping RC_FAST active maintains valid ~0.83 V
           * RTC input bias (NODROP) so GPIO3 LOW reliably wakes.
           */

          esp_sleep_pd_config(ESP_PD_DOMAIN_RC_FAST, ESP_PD_OPTION_ON);

          /* Arm both HP GPIO wakeup and LP RTC_CNTL GPIO3 wakeup, plus a
           * 250 ms periodic RTC timer safety poll so wake can never wedge.
           */

          gpio_wakeup_enable(X4_PIN_BTN_POWER, GPIO_INTR_LOW_LEVEL);
          esp_sleep_enable_gpio_wakeup();
          esp_sleep_enable_gpio_wakeup_on_hp_periph_powerdown(
            1ULL << X4_PIN_BTN_POWER, ESP_GPIO_WAKEUP_GPIO_LOW);
          esp_sleep_enable_timer_wakeup(250000ULL);
          rtc_cntl_ll_gpio_clear_wakeup_status();

          for (; ; )
            {
              esp_err_t err = esp_light_sleep_start();
              uint32_t causes = esp_sleep_get_wakeup_causes();
              uint32_t rtc_gpio_stat = rtc_cntl_ll_gpio_get_wakeup_status();

              if (!esp_gpioread(X4_PIN_BTN_POWER) ||
                  (rtc_gpio_stat & (1U << X4_PIN_BTN_POWER)) != 0 ||
                  (err == ESP_OK &&
                   (causes & (1U << ESP_SLEEP_WAKEUP_GPIO)) != 0))
                {
                  break;
                }

              rtc_cntl_ll_gpio_clear_wakeup_status();

              if (err != ESP_OK)
                {
                  /* Fallback low-power poll if light sleep is rejected */

                  esp_rom_delay_us(25000);
                  if (!esp_gpioread(X4_PIN_BTN_POWER))
                    {
                      break;
                    }
                }
            }

          gpio_wakeup_disable_on_hp_periph_powerdown_sleep(X4_PIN_BTN_POWER);
          gpio_wakeup_disable(X4_PIN_BTN_POWER);
          rtc_cntl_ll_gpio_clear_wakeup_status();
          esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);

          esp_sleep_pd_config(ESP_PD_DOMAIN_RC_FAST, ESP_PD_OPTION_AUTO);

          /* Ensure USB-Serial-JTAG bus clock, PHY pads, and RX interrupt
           * are fully active after sleep_console_usj_pad_restore().
           */

          PERIPH_RCC_ATOMIC()
            {
              usb_serial_jtag_ll_enable_bus_clock(true);
            }

          usb_serial_jtag_ll_phy_set_defaults();
          usb_serial_jtag_ll_ena_intr_mask(
            USB_SERIAL_JTAG_INTR_SERIAL_OUT_RECV_PKT);

          /* Restore active + sleep pad settings cleared by wakeup_disable */

          x4_wait_power_btn_release(3000);
          return OK;
        }

      case (BOARDIOC_USER + X4_PM_CMD_DEEP_SLEEP):
        {
          x4_wait_power_btn_release(5000);

          esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
          x4_prepare_power_wake_pin();
          esp_sleep_enable_gpio_wakeup_on_hp_periph_powerdown(
            1ULL << X4_PIN_BTN_POWER, ESP_GPIO_WAKEUP_GPIO_LOW);
          rtc_cntl_ll_gpio_clear_wakeup_status();

          esp_deep_sleep_start();
          return OK;
        }

      case (BOARDIOC_USER + X4_PM_CMD_BOOT_SLOTB):
        {
          uint32_t app_off = (uint32_t)arg;

          if (app_off < X4_FW_SLOTB_OFFSET ||
              app_off >= (X4_FW_SLOTB_OFFSET + X4_FW_SLOTB_MAXSIZE) ||
              (app_off & 0xffffU) != 0)
            {
              return -EINVAL;
            }

          x4_launch_high_iram(0U, app_off);
          return OK;
        }

      case (BOARDIOC_USER + X4_PM_CMD_INSTALL_SLOTB):
        {
          uint32_t img_size = (uint32_t)arg;

          if (img_size < 64U || img_size > X4_FW_PRIMARY_MAXSIZE)
            {
              return -EINVAL;
            }

          x4_launch_high_iram(1U, img_size);
          return OK;
        }

      default:
        return -ENOTTY;
    }
}

#endif /* CONFIG_BOARDCTL_IOCTL */

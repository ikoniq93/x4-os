#include <nuttx/config.h>

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>

#include <nuttx/board.h>
#include <nuttx/spi/spi.h>
#include <nuttx/video/fb.h>
#include <arch/board/board.h>
#include <arch/chip/gpio_sig_map.h>

#include "espressif/esp_gpio.h"
#include "espressif/esp_spi.h"

#ifdef CONFIG_VIDEO_FB

#define X4_EPD_STRIDE      (X4_EPD_WIDTH / 8)
#define X4_EPD_FBSIZE      (X4_EPD_STRIDE * X4_EPD_HEIGHT)
#define X4_EPD_SPI_FREQ    20000000
#define X4_EPD_FULL_EVERY  24

#define X4_TILE_W_WORDS    1                         /* 32 px = 4 B per tile */
#define X4_TILE_H_ROWS     16                        /* 16 rows per tile */
#define X4_TILES_X         (X4_EPD_STRIDE / 4)       /* 25 */
#define X4_TILES_Y         (X4_EPD_HEIGHT / 16)      /* 30 */

extern int64_t esp_timer_get_time(void);

enum epd_refresh_mode_e
{
  EPD_REFRESH_PARTIAL = 0,
  EPD_REFRESH_FAST_FULL,
  EPD_REFRESH_DEEP_FULL
};

static uint8_t g_x4_fbmem[X4_EPD_FBSIZE] __attribute__((aligned(4)));
static uint32_t g_x4_tile_hash[X4_TILES_Y][X4_TILES_X];
static struct spi_dev_s *g_epd_spi = NULL;
static bool g_epd_hw_inited = false;
static bool g_epd_power_on = false;
static bool g_epd_first_refresh = true;
static uint8_t g_epd_border = 0x01;
static uint32_t g_epd_partial_count = 0;

static void epd_lock_bus(struct spi_dev_s *spi)
{
  SPI_LOCK(spi, true);
  SPI_SETMODE(spi, SPIDEV_MODE0);
  SPI_SETBITS(spi, 8);
  SPI_SETFREQUENCY(spi, X4_EPD_SPI_FREQ);
}

static void epd_unlock_bus(struct spi_dev_s *spi)
{
  SPI_LOCK(spi, false);
}

static void epd_cmd(struct spi_dev_s *spi, uint8_t cmd)
{
  esp_gpiowrite(X4_PIN_EPD_DC, false);
  SPI_SELECT(spi, SPIDEV_DISPLAY(0), true);
  SPI_SEND(spi, cmd);
  SPI_SELECT(spi, SPIDEV_DISPLAY(0), false);
}

static void epd_cmd_data(struct spi_dev_s *spi, uint8_t cmd,
                         const uint8_t *data, size_t len)
{
  epd_cmd(spi, cmd);
  if (data != NULL && len > 0)
    {
      esp_gpiowrite(X4_PIN_EPD_DC, true);
      SPI_SELECT(spi, SPIDEV_DISPLAY(0), true);
      SPI_SNDBLOCK(spi, data, len);
      SPI_SELECT(spi, SPIDEV_DISPLAY(0), false);
    }
}

static void epd_wait_busy(uint32_t timeout_ms)
{
  int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000LL;

  while (esp_gpioread(X4_PIN_EPD_BUSY) && esp_timer_get_time() < deadline)
    {
      usleep(5000);
    }
}

static void epd_hw_reset(void)
{
  esp_gpiowrite(X4_PIN_EPD_RST, true);
  usleep(10000);
  esp_gpiowrite(X4_PIN_EPD_RST, false);
  usleep(10000);
  esp_gpiowrite(X4_PIN_EPD_RST, true);
  usleep(10000);
}

static void epd_set_border(struct spi_dev_s *spi, uint8_t border)
{
  if (g_epd_border != border)
    {
      epd_cmd_data(spi, 0x3c, &border, 1);
      g_epd_border = border;
    }
}

static void epd_set_window(struct spi_dev_s *spi, uint16_t x, uint16_t y,
                           uint16_t w, uint16_t h)
{
  /* Gates are reversed on GDEQ0426T82; entry mode 0x01 increments X and
   * decrements Y so buffer rows y..(y + h - 1) map directly top-to-bottom.
   */

  const uint16_t y_rev = X4_EPD_HEIGHT - y - h;
  const uint8_t entry_mode = 0x01;
  const uint8_t x_win[4] =
    {
      (uint8_t)(x & 0xff),
      (uint8_t)(x >> 8),
      (uint8_t)((x + w - 1) & 0xff),
      (uint8_t)((x + w - 1) >> 8)
    };
  const uint8_t y_win[4] =
    {
      (uint8_t)((y_rev + h - 1) & 0xff),
      (uint8_t)((y_rev + h - 1) >> 8),
      (uint8_t)(y_rev & 0xff),
      (uint8_t)(y_rev >> 8)
    };
  const uint8_t x_cnt[2] =
    {
      (uint8_t)(x & 0xff),
      (uint8_t)(x >> 8)
    };
  const uint8_t y_cnt[2] =
    {
      (uint8_t)((y_rev + h - 1) & 0xff),
      (uint8_t)((y_rev + h - 1) >> 8)
    };

  epd_cmd_data(spi, 0x11, &entry_mode, 1);
  epd_cmd_data(spi, 0x44, x_win, sizeof(x_win));
  epd_cmd_data(spi, 0x45, y_win, sizeof(y_win));
  epd_cmd_data(spi, 0x4e, x_cnt, sizeof(x_cnt));
  epd_cmd_data(spi, 0x4f, y_cnt, sizeof(y_cnt));
}

static void epd_set_full_window(struct spi_dev_s *spi)
{
  epd_set_window(spi, 0, 0, X4_EPD_WIDTH, X4_EPD_HEIGHT);
}

static void epd_write_window_ram(struct spi_dev_s *spi, uint8_t cmd,
                                 const uint8_t *fb, uint16_t x, uint16_t y,
                                 uint16_t w, uint16_t h)
{
  const uint16_t bx = x >> 3;
  const uint16_t bw = w >> 3;

  epd_set_window(spi, x, y, w, h);

  if (bx == 0 && bw == X4_EPD_STRIDE)
    {
      epd_cmd_data(spi, cmd, &fb[(uint32_t)y * X4_EPD_STRIDE],
                   (size_t)h * X4_EPD_STRIDE);
      return;
    }

  epd_cmd(spi, cmd);
  esp_gpiowrite(X4_PIN_EPD_DC, true);
  SPI_SELECT(spi, SPIDEV_DISPLAY(0), true);

  /* Protected by epd_lock_bus() on all paths; keep off task stack */

  static uint8_t chunk[1024];
  size_t fill = 0;

  for (uint16_t r = 0; r < h; r++)
    {
      const uint8_t *src = &fb[(uint32_t)(y + r) * X4_EPD_STRIDE + bx];
      if (fill + bw > sizeof(chunk))
        {
          SPI_SNDBLOCK(spi, chunk, fill);
          fill = 0;
        }

      memcpy(&chunk[fill], src, bw);
      fill += bw;
    }

  if (fill > 0)
    {
      SPI_SNDBLOCK(spi, chunk, fill);
    }

  SPI_SELECT(spi, SPIDEV_DISPLAY(0), false);
}

static uint32_t epd_calc_tile_hash(int ty, int tx)
{
  const uint32_t *wp =
    ((const uint32_t *)g_x4_fbmem) + (ty * X4_TILE_H_ROWS * X4_TILES_X) + tx;
  uint32_t h = 0x811c9dc5U;

  for (int r = 0; r < X4_TILE_H_ROWS; r++)
    {
      h ^= *wp;
      h *= 0x01000193U;
      wp += X4_TILES_X;
    }

  h ^= h >> 16;
  return h;
}

static void epd_sync_all_tile_hashes(void)
{
  for (int ty = 0; ty < X4_TILES_Y; ty++)
    {
      for (int tx = 0; tx < X4_TILES_X; tx++)
        {
          g_x4_tile_hash[ty][tx] = epd_calc_tile_hash(ty, tx);
        }
    }
}

static bool epd_find_dirty_window(FAR const struct fb_area_s *hint,
                                  uint16_t *out_x, uint16_t *out_y,
                                  uint16_t *out_w, uint16_t *out_h)
{
  int tx0 = 0;
  int tx1 = X4_TILES_X;
  int ty0 = 0;
  int ty1 = X4_TILES_Y;

  if (hint != NULL && hint->w > 0 && hint->h > 0)
    {
      if (hint->x < X4_EPD_WIDTH)
        {
          tx0 = (int)(hint->x >> 5);
          int end_tx = (int)(((uint32_t)hint->x + hint->w + 31U) >> 5);
          tx1 = (end_tx < X4_TILES_X) ? end_tx : X4_TILES_X;
        }

      if (hint->y < X4_EPD_HEIGHT)
        {
          ty0 = (int)(hint->y >> 4);
          int end_ty = (int)(((uint32_t)hint->y + hint->h + 15U) >> 4);
          ty1 = (end_ty < X4_TILES_Y) ? end_ty : X4_TILES_Y;
        }
    }

  int min_tx = tx1;
  int max_tx = -1;
  int min_ty = ty1;
  int max_ty = -1;

  for (int ty = ty0; ty < ty1; ty++)
    {
      for (int tx = tx0; tx < tx1; tx++)
        {
          uint32_t h = epd_calc_tile_hash(ty, tx);
          if (h != g_x4_tile_hash[ty][tx])
            {
              g_x4_tile_hash[ty][tx] = h;
              if (tx < min_tx)
                {
                  min_tx = tx;
                }

              if (tx > max_tx)
                {
                  max_tx = tx;
                }

              if (ty < min_ty)
                {
                  min_ty = ty;
                }

              if (ty > max_ty)
                {
                  max_ty = ty;
                }
            }
        }
    }

  if (max_tx < min_tx || max_ty < min_ty)
    {
      return false;
    }

  *out_x = (uint16_t)(min_tx << 5);
  *out_y = (uint16_t)(min_ty << 4);
  *out_w = (uint16_t)((max_tx - min_tx + 1) << 5);
  *out_h = (uint16_t)((max_ty - min_ty + 1) << 4);
  return true;
}

static void epd_power_off_analog(void)
{
  if (g_epd_spi != NULL && g_epd_hw_inited && g_epd_power_on)
    {
      const uint8_t ctrl2 = 0x83;
      epd_lock_bus(g_epd_spi);
      epd_cmd_data(g_epd_spi, 0x22, &ctrl2, 1);
      epd_cmd(g_epd_spi, 0x20);
      epd_unlock_bus(g_epd_spi);
      epd_wait_busy(300);
      g_epd_power_on = false;
    }
}

static void epd_init_hw(struct spi_dev_s *spi)
{
  const uint8_t temp_src = 0x80;
  const uint8_t booster[5] = { 0xae, 0xc7, 0xc3, 0xc0, 0x80 };
  const uint8_t drv_out[3] =
    {
      (uint8_t)((X4_EPD_HEIGHT - 1) & 0xff),
      (uint8_t)((X4_EPD_HEIGHT - 1) >> 8),
      0x02
    };
  const uint8_t border = 0x01;

  epd_hw_reset();

  epd_lock_bus(spi);
  epd_cmd(spi, 0x12);
  epd_unlock_bus(spi);
  usleep(10000);

  epd_lock_bus(spi);
  epd_cmd_data(spi, 0x18, &temp_src, 1);
  epd_cmd_data(spi, 0x0c, booster, sizeof(booster));
  epd_cmd_data(spi, 0x01, drv_out, sizeof(drv_out));
  epd_cmd_data(spi, 0x3c, &border, 1);
  g_epd_border = border;
  epd_set_full_window(spi);
  epd_unlock_bus(spi);

  g_epd_hw_inited = true;
  g_epd_power_on  = false;
}

static void epd_refresh(enum epd_refresh_mode_e mode,
                        FAR const struct fb_area_s *area)
{
  if (g_epd_spi == NULL)
    {
      return;
    }

  if (!g_epd_hw_inited)
    {
      epd_init_hw(g_epd_spi);
    }

  if (mode == EPD_REFRESH_PARTIAL &&
      (g_epd_first_refresh || g_epd_partial_count >= X4_EPD_FULL_EVERY))
    {
      mode = EPD_REFRESH_FAST_FULL;
    }

  if (mode != EPD_REFRESH_PARTIAL)
    {
      const uint8_t ctrl1[2] = { 0x40, 0x00 };
      const uint8_t fast_temp = 0x5a;
      const uint8_t ctrl2 =
        (mode == EPD_REFRESH_DEEP_FULL) ? 0xf7 : 0xd7;
      const uint32_t wait_ms =
        (mode == EPD_REFRESH_DEEP_FULL) ? 5000 : 2800;

      epd_lock_bus(g_epd_spi);
      epd_set_border(g_epd_spi, 0x01);
      epd_set_full_window(g_epd_spi);
      epd_cmd_data(g_epd_spi, 0x24, g_x4_fbmem, X4_EPD_FBSIZE);
      epd_cmd_data(g_epd_spi, 0x21, ctrl1, sizeof(ctrl1));
      if (mode == EPD_REFRESH_FAST_FULL)
        {
          epd_cmd_data(g_epd_spi, 0x1a, &fast_temp, 1);
        }

      epd_cmd_data(g_epd_spi, 0x22, &ctrl2, 1);
      epd_cmd(g_epd_spi, 0x20);
      epd_unlock_bus(g_epd_spi);

      epd_sync_all_tile_hashes();
      epd_wait_busy(wait_ms);

      /* ctrl1 = {0x40, 0x00} bypassed 0x26; sync 0x26 once after full
       * refresh so both controller banks match for subsequent Mode 2 partials.
       */

      epd_lock_bus(g_epd_spi);
      epd_set_full_window(g_epd_spi);
      epd_cmd_data(g_epd_spi, 0x26, g_x4_fbmem, X4_EPD_FBSIZE);
      epd_unlock_bus(g_epd_spi);

      g_epd_power_on      = false;
      g_epd_first_refresh = false;
      g_epd_partial_count = 0;
    }
  else
    {
      uint16_t wx = 0;
      uint16_t wy = 0;
      uint16_t ww = 0;
      uint16_t wh = 0;

      if (!epd_find_dirty_window(area, &wx, &wy, &ww, &wh))
        {
          return;
        }

      const uint8_t ctrl1[2] = { 0x00, 0x00 };
      const uint8_t ctrl2 = 0xfc;

      epd_lock_bus(g_epd_spi);
      epd_set_border(g_epd_spi, 0x80);
      epd_write_window_ram(g_epd_spi, 0x24, g_x4_fbmem, wx, wy, ww, wh);
      epd_set_window(g_epd_spi, wx, wy, ww, wh);
      epd_cmd_data(g_epd_spi, 0x21, ctrl1, sizeof(ctrl1));
      epd_cmd_data(g_epd_spi, 0x22, &ctrl2, 1);
      epd_cmd(g_epd_spi, 0x20);
      epd_unlock_bus(g_epd_spi);

      epd_wait_busy(2000);

      /* SSD1677 Mode 2 (0x22 = 0xfc) ping-pongs internal 0x24 and 0x26 RAM
       * banks at the end of 0x20, and scans all 800x480 gates on every
       * refresh. We MUST write the dirty sub-window to BOTH 0x24 and 0x26
       * (matching GxEPD2 writeImagePartAgain) so neither bank retains stale
       * pre-swap pixels for future sub-window updates.
       */

      epd_lock_bus(g_epd_spi);
      epd_write_window_ram(g_epd_spi, 0x24, g_x4_fbmem, wx, wy, ww, wh);
      epd_write_window_ram(g_epd_spi, 0x26, g_x4_fbmem, wx, wy, ww, wh);
      epd_unlock_bus(g_epd_spi);

      g_epd_power_on = true;
      g_epd_partial_count++;
    }
}

static int x4_fb_getvideoinfo(FAR struct fb_vtable_s *vtable,
                              FAR struct fb_videoinfo_s *vinfo)
{
  if (vtable == NULL || vinfo == NULL)
    {
      return -EINVAL;
    }

  vinfo->fmt     = FB_FMT_Y1;
  vinfo->xres    = X4_EPD_WIDTH;
  vinfo->yres    = X4_EPD_HEIGHT;
  vinfo->nplanes = 1;
  return OK;
}

static int x4_fb_getplaneinfo(FAR struct fb_vtable_s *vtable, int planeno,
                              FAR struct fb_planeinfo_s *pinfo)
{
  if (vtable == NULL || pinfo == NULL || planeno != 0)
    {
      return -EINVAL;
    }

  pinfo->fbmem        = g_x4_fbmem;
  pinfo->fblen        = X4_EPD_FBSIZE;
  pinfo->stride       = X4_EPD_STRIDE;
  pinfo->display      = 0;
  pinfo->bpp          = 1;
  pinfo->xres_virtual = X4_EPD_WIDTH;
  pinfo->yres_virtual = X4_EPD_HEIGHT;
  pinfo->xoffset      = 0;
  pinfo->yoffset      = 0;
  return OK;
}

static int x4_fb_updatearea(FAR struct fb_vtable_s *vtable,
                            FAR const struct fb_area_s *area)
{
  enum epd_refresh_mode_e mode = EPD_REFRESH_PARTIAL;

  (void)vtable;
  if (area == NULL || (area->w == 0 && area->h == 0))
    {
      mode = (area != NULL && area->x != 0) ?
             EPD_REFRESH_DEEP_FULL : EPD_REFRESH_FAST_FULL;
    }

  epd_refresh(mode, area);
  return OK;
}

static int x4_fb_getpower(FAR struct fb_vtable_s *vtable)
{
  (void)vtable;
  return g_epd_hw_inited ? 1 : 0;
}

static int x4_fb_setpower(FAR struct fb_vtable_s *vtable, int power)
{
  (void)vtable;
  if (g_epd_spi == NULL)
    {
      return -ENODEV;
    }

  if (power == 0 && g_epd_hw_inited)
    {
      const uint8_t sleep_mode = 0x01;

      /* Power off panel analog driving voltages first so image stays crisp */

      epd_power_off_analog();

      epd_lock_bus(g_epd_spi);
      epd_cmd_data(g_epd_spi, 0x10, &sleep_mode, 1);
      epd_unlock_bus(g_epd_spi);

      g_epd_hw_inited     = false;
      g_epd_power_on      = false;
      g_epd_first_refresh = true;
    }
  else if (power > 0 && !g_epd_hw_inited)
    {
      epd_init_hw(g_epd_spi);
      g_epd_first_refresh = true;
    }

  return OK;
}

static struct fb_vtable_s g_x4_fb_vtable =
{
  .getvideoinfo = x4_fb_getvideoinfo,
  .getplaneinfo = x4_fb_getplaneinfo,
  .updatearea   = x4_fb_updatearea,
  .getpower     = x4_fb_getpower,
  .setpower     = x4_fb_setpower,
};

int up_fbinitialize(int display)
{
  if (display != 0)
    {
      return -ENODEV;
    }

  memset(g_x4_fbmem, 0xff, sizeof(g_x4_fbmem));
  epd_sync_all_tile_hashes();

  esp_gpio_matrix_out(X4_PIN_EPD_DC, SIG_GPIO_OUT_IDX, 0, 0);
  esp_configgpio(X4_PIN_EPD_DC, OUTPUT);
  esp_gpiowrite(X4_PIN_EPD_DC, true);

  esp_gpio_matrix_out(X4_PIN_EPD_RST, SIG_GPIO_OUT_IDX, 0, 0);
  esp_configgpio(X4_PIN_EPD_RST, OUTPUT);
  esp_gpiowrite(X4_PIN_EPD_RST, true);

  esp_configgpio(X4_PIN_EPD_BUSY, INPUT);

  g_epd_spi = esp_spibus_initialize(ESPRESSIF_SPI2);
  if (g_epd_spi == NULL)
    {
      syslog(LOG_ERR, "ERROR: Failed to get SPI2 for SSD1677 EPD\n");
      return -ENODEV;
    }

  syslog(LOG_INFO, "X4 SSD1677 800x480 e-paper framebuffer ready\n");
  return OK;
}

FAR struct fb_vtable_s *up_fbgetvplane(int display, int plane)
{
  if (display == 0 && plane == 0)
    {
      return &g_x4_fb_vtable;
    }

  return NULL;
}

void up_fbuninitialize(int display)
{
  if (display == 0)
    {
      x4_fb_setpower(&g_x4_fb_vtable, 0);
    }
}

#endif /* CONFIG_VIDEO_FB */

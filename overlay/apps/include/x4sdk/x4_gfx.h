#ifndef __APPS_INCLUDE_X4SDK_X4_GFX_H
#define __APPS_INCLUDE_X4SDK_X4_GFX_H

#include <stdbool.h>
#include <stdint.h>

/* Portrait UI canvas (rotated 270 deg onto 800x480 SSD1677 panel) */

#define X4_UI_WIDTH    480
#define X4_UI_HEIGHT   800

#define X4_COLOR_BLACK 0
#define X4_COLOR_WHITE 1

enum x4_font_id_e
{
  X4_FONT_MONO = 0, /* 14px bold monospace (numbers, hex, code, files) */
  X4_FONT_SM,       /* 14px semibold proportional (subtitles, badges, hints) */
  X4_FONT_MD,       /* 18px bold proportional (card titles, rows, keys) */
  X4_FONT_LG        /* 23px bold proportional (headers, hero callouts) */
};

enum x4_icon24_e
{
  X4_ICON_CHIP = 0,
  X4_ICON_PULSE,
  X4_ICON_SD,
  X4_ICON_WIFI,
  X4_ICON_DISPLAY,
  X4_ICON_REBOOT
};

enum x4_icon16_e
{
  X4_MINI_FOLDER = 0,
  X4_MINI_FILE   = 1
};

struct x4_gfx_s
{
  int      fb_fd;
  uint8_t *fbmem;
  uint32_t fblen;
  uint16_t nat_w;
  uint16_t nat_h;
  uint16_t stride;
};

/* Lifecycle */

int  x4_gfx_open(struct x4_gfx_s *ctx);
void x4_gfx_close(struct x4_gfx_s *ctx);

/* Vectorized 1-bit primitives */

void x4_gfx_clear(struct x4_gfx_s *ctx, uint8_t color);
void x4_gfx_pixel(struct x4_gfx_s *ctx, int x, int y, uint8_t color);
void x4_gfx_hline(struct x4_gfx_s *ctx, int x, int y, int w, uint8_t color);
void x4_gfx_vline(struct x4_gfx_s *ctx, int x, int y, int h, uint8_t color);
void x4_gfx_hline_dotted(struct x4_gfx_s *ctx, int x, int y, int w,
                         uint8_t color);
void x4_gfx_fill_rect(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                      uint8_t color);
void x4_gfx_draw_rect(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                      uint8_t color);
void x4_gfx_fill_gray(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                      uint8_t density);
void x4_gfx_fill_rrect(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                       int r, uint8_t color);
void x4_gfx_draw_rrect(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                       int r, int thickness, uint8_t color);

/* Typography & word-wrapped text */

int  x4_gfx_font_height(enum x4_font_id_e font_id);
int  x4_gfx_text_width(enum x4_font_id_e font_id, const char *str);
int  x4_gfx_font_text(struct x4_gfx_s *ctx, int x, int y,
                      enum x4_font_id_e font_id, const char *str, uint8_t fg);
int  x4_gfx_font_text_max(struct x4_gfx_s *ctx, int x, int y, int max_w,
                          enum x4_font_id_e font_id, const char *str,
                          uint8_t fg);
void x4_gfx_font_right(struct x4_gfx_s *ctx, int right_x, int y,
                       enum x4_font_id_e font_id, const char *str, uint8_t fg);
void x4_gfx_font_center(struct x4_gfx_s *ctx, int center_x, int y,
                        enum x4_font_id_e font_id, const char *str,
                        uint8_t fg);
int  x4_gfx_text_wrap(struct x4_gfx_s *ctx, int x, int y, int max_w, int max_h,
                      enum x4_font_id_e font_id, const char *text,
                      int skip_lines, int *out_total_lines, uint8_t fg);

/* Icons, bitmaps & status widgets */

void x4_gfx_bitmap(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                   const uint8_t *bmp, uint8_t fg);
void x4_gfx_icon24(struct x4_gfx_s *ctx, int x, int y, int icon_idx,
                   uint8_t fg);
void x4_gfx_icon16(struct x4_gfx_s *ctx, int x, int y, int icon_idx,
                   uint8_t fg);
int  x4_gfx_pill(struct x4_gfx_s *ctx, int x, int y,
                 enum x4_font_id_e font_id, const char *str,
                 bool filled, uint8_t fg);
void x4_gfx_progress_bar(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                         int pct, uint8_t fg);
void x4_gfx_battery(struct x4_gfx_s *ctx, int x, int y, uint8_t pct,
                    bool charging, uint8_t fg, uint8_t bg);
void x4_gfx_signal_bars(struct x4_gfx_s *ctx, int x, int y, int32_t rssi,
                        uint8_t fg, uint8_t bg);

/* E-Paper refresh & power controls */

int  x4_gfx_flush(struct x4_gfx_s *ctx, bool full_refresh);
int  x4_gfx_flush_rect(struct x4_gfx_s *ctx, int x, int y, int w, int h);
int  x4_gfx_flush_deep(struct x4_gfx_s *ctx);
int  x4_gfx_set_power(struct x4_gfx_s *ctx, bool power_on);

#endif /* __APPS_INCLUDE_X4SDK_X4_GFX_H */

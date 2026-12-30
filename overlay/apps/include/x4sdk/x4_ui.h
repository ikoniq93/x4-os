#ifndef __APPS_INCLUDE_X4SDK_X4_UI_H
#define __APPS_INCLUDE_X4SDK_X4_UI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <x4sdk/x4_gfx.h>
#include <x4sdk/x4_input.h>

struct x4_ui_hint_s
{
  const char *key;
  const char *label;
};

struct x4_ui_status_s
{
  uint8_t bat_pct;
  bool    usb_conn;
  bool    sd_mounted;
  bool    wifi_ok;
  bool    wifi_conn;
};

/* Standard X4 OS top status bar + bottom keycap hint bar */

void x4_ui_draw_chrome(struct x4_gfx_s *gfx, const char *title,
                       const struct x4_ui_status_s *status,
                       const struct x4_ui_hint_s *hints, int hint_count);

/* Titled or plain rounded card container */

void x4_ui_draw_card(struct x4_gfx_s *gfx, int x, int y, int w, int h,
                     const char *header_title, const char *header_right);

/* Key-value row (proportional key on left, monospace value on right) */

void x4_ui_draw_kv_row(struct x4_gfx_s *gfx, int y,
                       const char *key, const char *val, bool divider);

/* Proportional halftone E-Paper scrollbar */

void x4_ui_draw_scrollbar(struct x4_gfx_s *gfx, int x, int y, int h,
                          int total, int vis, int scroll);

/* Selectable menu/list item row (supports optional 24px icon & right badge) */

void x4_ui_draw_list_card(struct x4_gfx_s *gfx, int x, int y, int w, int h,
                          int icon24_id, const char *title,
                          const char *subtitle, const char *right_badge,
                          bool selected);

/* Centered modal toast overlay with immediate sub-window partial flush */

void x4_ui_show_toast(struct x4_gfx_s *gfx, const char *title,
                      const char *message);

/* Reusable E-Paper On-Screen Keyboard (OSK) widget */

#define X4_OSK_MAX_TEXT          127
#define X4_OSK_FLAG_PASSWORD     (1U << 0) /* Mask text + SHOW/HIDE key */
#define X4_OSK_FLAG_START_SUBMIT (1U << 1) /* Focus submit key initially */

enum x4_osk_result_e
{
  X4_OSK_ACTIVE    = 0,
  X4_OSK_SUBMITTED = 1,
  X4_OSK_CANCELLED = -1
};

struct x4_ui_osk_s
{
  char                 title[36];
  char                 prompt[64];
  char                 submit_label[12];
  char                 notice[64];
  char                 text[X4_OSK_MAX_TEXT + 1];
  size_t               len;
  size_t               max_len;
  size_t               min_len;
  uint32_t             flags;
  uint8_t              layer;      /* 0: abc, 1: ABC, 2: #+= */
  uint8_t              row;        /* 0..4 char grid, 5 action bar */
  uint8_t              col;        /* 0..9 on char grid, 0..4 on action bar */
  uint8_t              saved_col;  /* Remembers 0..9 col across action bar */
  bool                 show_plain; /* Unmask password text when true */
  enum x4_osk_result_e result;
};

void x4_ui_osk_init(struct x4_ui_osk_s *osk, const char *title,
                    const char *prompt, const char *submit_label,
                    const char *initial_text, size_t max_len,
                    size_t min_len, uint32_t flags);

void x4_ui_osk_render(struct x4_gfx_s *gfx,
                      const struct x4_ui_status_s *status,
                      const struct x4_ui_osk_s *osk);

bool x4_ui_osk_event(struct x4_ui_osk_s *osk,
                     const struct x4_input_event_s *evt);

#endif /* __APPS_INCLUDE_X4SDK_X4_UI_H */

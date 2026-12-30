#ifndef __X4APP_SDK_H
#define __X4APP_SDK_H

/* Standalone XTEINK X4 MicroSD App SDK Header (ABI v1)
 * Zero NuttX source tree required — compile with riscv32-esp-elf-gcc + x4app.ld
 */

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define X4_EXTAPP_MAGIC   0x50504158U
#define X4_EXTAPP_ABI_VER 1U

#define X4_UI_WIDTH       480
#define X4_UI_HEIGHT      800
#define X4_COLOR_BLACK    0
#define X4_COLOR_WHITE    1

#define X4_OSK_FLAG_PASSWORD     (1U << 0)
#define X4_OSK_FLAG_START_SUBMIT (1U << 1)

enum x4_font_id_e
{
  X4_FONT_MONO = 0,
  X4_FONT_SM,
  X4_FONT_MD,
  X4_FONT_LG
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

enum x4_btn_e
{
  X4_BTN_NONE = 0,
  X4_BTN_UP,
  X4_BTN_DOWN,
  X4_BTN_LEFT,
  X4_BTN_RIGHT,
  X4_BTN_CONFIRM,
  X4_BTN_BACK,
  X4_BTN_POWER
};

enum x4_evt_type_e
{
  X4_EVT_NONE = 0,
  X4_EVT_PRESS,
  X4_EVT_REPEAT,
  X4_EVT_LONG_PRESS,
  X4_EVT_SHORT_TAP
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

struct x4_input_event_s
{
  enum x4_btn_e      button;
  enum x4_evt_type_e type;
  uint32_t           held_ms;
};

struct x4_telemetry_s
{
  int32_t bat_mv;
  int32_t adc1_mv;
  int32_t adc2_mv;
  uint8_t bat_pct;
  bool    adc1_ok;
  bool    adc2_ok;
  bool    pwr_down;
  bool    usb_conn;
};

struct x4_input_s
{
  int                   adc_fd;
  int                   gpio_pwr_fd;
  int                   gpio_usb_fd;
  int32_t               adc1_idle_mv;
  int32_t               adc2_idle_mv;
  int32_t               bat_ema_mv;
  enum x4_btn_e         held_btn;
  uint32_t              held_ms;
  uint32_t              next_repeat_ms;
  bool                  long_fired;
  uint32_t              housekeep_ms;
  uint32_t              idle_ms;
  struct x4_telemetry_s tel;
};

struct x4_hw_status_s;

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

struct x4_app_ctx_s
{
  struct x4_gfx_s       *gfx;
  struct x4_input_s     *input;
  struct x4_hw_status_s *hw;
  uint32_t               idle_sleep_ms;
  bool                   dirty;
  bool                   full_refresh;
  bool                   exit_requested;
};

struct x4_applet_s
{
  const char *name;
  const char *subtitle;
  int         icon_id;
  int       (*on_enter)(struct x4_app_ctx_s *ctx, void *priv);
  void      (*on_render)(struct x4_app_ctx_s *ctx, void *priv);
  bool      (*on_event)(struct x4_app_ctx_s *ctx,
                        const struct x4_input_event_s *evt, void *priv);
  void      (*on_leave)(struct x4_app_ctx_s *ctx, void *priv);
  void       *priv;
};

static inline void x4_app_invalidate(struct x4_app_ctx_s *ctx, bool full)
{
  ctx->dirty = true;
  if (full)
    {
      ctx->full_refresh = true;
    }
}

static inline void x4_app_exit(struct x4_app_ctx_s *ctx)
{
  ctx->exit_requested = true;
}

struct x4_gc_stats_s
{
  uint32_t live_blocks;
  uint32_t live_bytes;
  uint32_t peak_bytes;
  uint32_t total_allocs;
  uint32_t explicit_frees;
  uint32_t gc_runs;
  uint32_t gc_freed_blocks;
  uint32_t gc_freed_bytes;
  uint32_t exit_freed_blocks;
  uint32_t exit_freed_bytes;
  uint32_t rejected_frees;
};

struct x4_sdk_api_s
{
  uint32_t abi_version;

  int  (*applet_run_hosted)(struct x4_app_ctx_s *ctx,
                            const struct x4_applet_s *applet);
  void (*get_ui_status)(const struct x4_app_ctx_s *ctx,
                        struct x4_ui_status_s *out_status);
  void (*refresh_hw)(struct x4_app_ctx_s *ctx);
  bool (*prompt_text)(struct x4_app_ctx_s *ctx, const char *title,
                      const char *prompt, const char *submit_label,
                      char *buf, size_t buf_size, size_t min_len,
                      uint32_t flags);

  void (*gfx_clear)(struct x4_gfx_s *ctx, uint8_t color);
  void (*gfx_pixel)(struct x4_gfx_s *ctx, int x, int y, uint8_t color);
  void (*gfx_hline)(struct x4_gfx_s *ctx, int x, int y, int w, uint8_t color);
  void (*gfx_vline)(struct x4_gfx_s *ctx, int x, int y, int h, uint8_t color);
  void (*gfx_hline_dotted)(struct x4_gfx_s *ctx, int x, int y, int w,
                           uint8_t color);
  void (*gfx_fill_rect)(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                        uint8_t color);
  void (*gfx_draw_rect)(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                        uint8_t color);
  void (*gfx_fill_gray)(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                        uint8_t density);
  void (*gfx_fill_rrect)(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                         int r, uint8_t color);
  void (*gfx_draw_rrect)(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                         int r, int thickness, uint8_t color);
  int  (*gfx_font_height)(enum x4_font_id_e font_id);
  int  (*gfx_text_width)(enum x4_font_id_e font_id, const char *str);
  int  (*gfx_font_text)(struct x4_gfx_s *ctx, int x, int y,
                        enum x4_font_id_e font_id, const char *str,
                        uint8_t fg);
  int  (*gfx_font_text_max)(struct x4_gfx_s *ctx, int x, int y, int max_w,
                            enum x4_font_id_e font_id, const char *str,
                            uint8_t fg);
  void (*gfx_font_right)(struct x4_gfx_s *ctx, int right_x, int y,
                         enum x4_font_id_e font_id, const char *str,
                         uint8_t fg);
  void (*gfx_font_center)(struct x4_gfx_s *ctx, int center_x, int y,
                          enum x4_font_id_e font_id, const char *str,
                          uint8_t fg);
  int  (*gfx_text_wrap)(struct x4_gfx_s *ctx, int x, int y, int max_w,
                        int max_h, enum x4_font_id_e font_id,
                        const char *text, int skip_lines,
                        int *out_total_lines, uint8_t fg);
  void (*gfx_bitmap)(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                     const uint8_t *bmp, uint8_t fg);
  void (*gfx_icon24)(struct x4_gfx_s *ctx, int x, int y, int icon_idx,
                     uint8_t fg);
  void (*gfx_icon16)(struct x4_gfx_s *ctx, int x, int y, int icon_idx,
                     uint8_t fg);
  int  (*gfx_pill)(struct x4_gfx_s *ctx, int x, int y,
                   enum x4_font_id_e font_id, const char *str,
                   bool filled, uint8_t fg);
  void (*gfx_progress_bar)(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                           int pct, uint8_t fg);
  int  (*gfx_flush)(struct x4_gfx_s *ctx, bool full_refresh);
  int  (*gfx_flush_rect)(struct x4_gfx_s *ctx, int x, int y, int w, int h);
  int  (*gfx_flush_deep)(struct x4_gfx_s *ctx);

  void (*ui_draw_chrome)(struct x4_gfx_s *gfx, const char *title,
                         const struct x4_ui_status_s *status,
                         const struct x4_ui_hint_s *hints, int hint_count);
  void (*ui_draw_card)(struct x4_gfx_s *gfx, int x, int y, int w, int h,
                       const char *header_title, const char *header_right);
  void (*ui_draw_kv_row)(struct x4_gfx_s *gfx, int y,
                         const char *key, const char *val, bool divider);
  void (*ui_draw_scrollbar)(struct x4_gfx_s *gfx, int x, int y, int h,
                            int total, int vis, int scroll);
  void (*ui_draw_list_card)(struct x4_gfx_s *gfx, int x, int y, int w, int h,
                            int icon24_id, const char *title,
                            const char *subtitle, const char *right_badge,
                            bool selected);
  void (*ui_show_toast)(struct x4_gfx_s *gfx, const char *title,
                        const char *message);

  bool    (*input_poll)(struct x4_input_s *in, uint32_t tick_ms,
                        struct x4_input_event_s *out_evt);
  void    (*input_reset_state)(struct x4_input_s *in);
  void    (*power_enter_sleep)(struct x4_gfx_s *gfx,
                               struct x4_input_s *input,
                               struct x4_hw_status_s *hw,
                               bool deep_hibernate);
  bool    (*settings_get)(const char *key, char *val_buf, size_t val_len);
  bool    (*settings_set)(const char *key, const char *val);
  int32_t (*settings_get_int)(const char *key, int32_t def_val);
  bool    (*settings_set_int)(const char *key, int32_t val);

  void    *(*mem_alloc)(size_t size);
  void    *(*mem_calloc)(size_t nmemb, size_t size);
  void     (*mem_free)(void *ptr);
  int      (*fmt_vsnprintf)(char *buf, size_t size, const char *fmt,
                            va_list ap);
  int      (*fmt_snprintf)(char *buf, size_t size, const char *fmt, ...);
  uint32_t (*get_ticks_ms)(void);
  void     (*sleep_ms)(uint32_t ms);
  int      (*fs_read_file)(const char *path, void *buf, size_t max_len);
  int      (*fs_write_file)(const char *path, const void *buf, size_t len);
  void     (*log_printf)(const char *fmt, ...);

  void    *(*mem_realloc)(void *ptr, size_t new_size);
  void    *(*gc_alloc_atomic)(size_t size);
  char    *(*gc_strdup)(const char *str);
  size_t   (*gc_collect)(void);
  void     (*gc_pin)(const void *ptr);
  void     (*gc_unpin)(const void *ptr);
  void     (*gc_get_stats)(struct x4_gc_stats_s *out_stats);
};

/* Metadata section read by pack_x4app.py when packaging .elf -> .x4app */

struct x4app_build_meta_s
{
  uint16_t icon_id;
  uint16_t pad;
  char     name[32];
  char     subtitle[64];
};

#define X4APP_METADATA(app_name, app_subtitle, app_icon) \
  const struct x4app_build_meta_s __attribute__((section(".x4app.meta"), used)) \
  g_x4app_meta = { (uint16_t)(app_icon), 0U, (app_name), (app_subtitle) }

#define X4APP_ENTRY __attribute__((section(".text.entry"), used))

int X4APP_ENTRY x4app_main(struct x4_app_ctx_s *ctx,
                           const struct x4_sdk_api_s *sdk);

#endif /* __X4APP_SDK_H */

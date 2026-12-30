#ifndef __APPS_INCLUDE_X4SDK_X4_LOADER_H
#define __APPS_INCLUDE_X4SDK_X4_LOADER_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <x4sdk/x4_app.h>
#include <x4sdk/x4_gc.h>
#include <x4sdk/x4_gfx.h>
#include <x4sdk/x4_hw.h>
#include <x4sdk/x4_input.h>
#include <x4sdk/x4_power.h>
#include <x4sdk/x4_ui.h>

/* =========================================================================
 * Part 1: Loadable MicroSD / Flash App Format (.x4app)
 * ========================================================================= */

#define X4_EXTAPP_MAGIC       0x50504158U /* "XAPP" little-endian */
#define X4_EXTAPP_ABI_VER     1U
#define X4_EXTAPP_MAX_CODE    (128U * 1024U)
#define X4_EXTAPP_MAX_BSS     (64U * 1024U)
#define X4_EXTAPP_MAX_RELOCS  4096U

/* Fixed 128-byte binary header at offset 0 of every .x4app file */

struct x4_extapp_hdr_s
{
  uint32_t magic;        /* X4_EXTAPP_MAGIC ("XAPP") */
  uint16_t abi_version;  /* X4_EXTAPP_ABI_VER (1) */
  uint16_t icon_id;      /* enum x4_icon24_e */
  uint32_t code_size;    /* .text + .rodata + .data payload size in bytes */
  uint32_t bss_size;     /* Zero-initialized .bss size in bytes */
  uint32_t entry_offset; /* Byte offset in .text to x4app_main() */
  uint32_t reloc_count;  /* Count of uint32_t DRAM relocation offsets */
  uint32_t flags;        /* Reserved (0) */
  uint32_t reserved;     /* Reserved (0) */
  char     name[32];     /* Display title in Applets drawer */
  char     subtitle[64]; /* Display subtitle in Applets drawer */
};

struct x4_extapp_meta_s
{
  char     path[160];
  char     name[32];
  char     subtitle[64];
  uint16_t icon_id;
  uint32_t code_size;
  uint32_t bss_size;
  bool     on_internal_flash; /* true if /data/apps, false if /mnt/sd/apps */
};

/* Host SDK function-pointer table passed to x4app_main(ctx, sdk) */

struct x4_sdk_api_s
{
  uint32_t abi_version;

  /* App lifecycle & modal prompts */

  int  (*applet_run_hosted)(struct x4_app_ctx_s *ctx,
                            const struct x4_applet_s *applet);
  void (*get_ui_status)(const struct x4_app_ctx_s *ctx,
                        struct x4_ui_status_s *out_status);
  void (*refresh_hw)(struct x4_app_ctx_s *ctx);
  bool (*prompt_text)(struct x4_app_ctx_s *ctx, const char *title,
                      const char *prompt, const char *submit_label,
                      char *buf, size_t buf_size, size_t min_len,
                      uint32_t flags);

  /* 1-bit E-Paper graphics primitives & typography */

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

  /* High-level UI chrome & card widgets */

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

  /* Input, sleep, and persistent /data settings */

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

  /* GC-managed memory, formatting, timing & simple file I/O */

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

  /* Extended GC controls (mark-and-sweep, atomic leaf allocs, stats) */

  void    *(*mem_realloc)(void *ptr, size_t new_size);
  void    *(*gc_alloc_atomic)(size_t size);
  char    *(*gc_strdup)(const char *str);
  size_t   (*gc_collect)(void);
  void     (*gc_pin)(const void *ptr);
  void     (*gc_unpin)(const void *ptr);
  void     (*gc_get_stats)(struct x4_gc_stats_s *out_stats);
};

typedef int (*x4_extapp_entry_t)(struct x4_app_ctx_s *ctx,
                                 const struct x4_sdk_api_s *sdk);

const struct x4_sdk_api_s *x4_loader_get_sdk_api(void);

int x4_loader_inspect_app(const char *path,
                          struct x4_extapp_meta_s *out_meta);

int x4_loader_discover_apps(struct x4_extapp_meta_s *out_list, int max_apps);

int x4_loader_run_app(struct x4_app_ctx_s *ctx, const char *path,
                      char *err_buf, size_t err_len);

/* =========================================================================
 * Part 2: ESP32-C3 Firmware (.bin) Validator, Slot-B Stager & Boot/Installer
 * ========================================================================= */

struct x4_fw_info_s
{
  bool     valid;
  bool     is_merged_flash;
  bool     can_chainload;
  bool     can_install_inplace;
  uint16_t chip_id;
  uint8_t  segment_count;
  uint32_t file_size;
  uint32_t install_size;
  uint32_t entry_addr;
  uint32_t app_offset_in_file;
  char     type_label[40];
  char     note[96];
};

int x4_loader_inspect_firmware(const char *path,
                               struct x4_fw_info_s *out_info);

int x4_loader_stage_and_exec_firmware(struct x4_app_ctx_s *ctx,
                                      const char *path,
                                      const struct x4_fw_info_s *info,
                                      bool install_inplace,
                                      char *err_buf, size_t err_len);

#endif /* __APPS_INCLUDE_X4SDK_X4_LOADER_H */

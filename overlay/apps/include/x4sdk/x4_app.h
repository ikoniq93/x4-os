#ifndef __APPS_INCLUDE_X4SDK_X4_APP_H
#define __APPS_INCLUDE_X4SDK_X4_APP_H

#include <stdbool.h>
#include <stdint.h>

#include <x4sdk/x4_gfx.h>
#include <x4sdk/x4_hw.h>
#include <x4sdk/x4_input.h>
#include <x4sdk/x4_ui.h>

struct x4_app_ctx_s
{
  struct x4_gfx_s       *gfx;
  struct x4_input_s     *input;
  struct x4_hw_status_s *hw;
  uint32_t               idle_sleep_ms; /* 0 = disabled */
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

/* Populate standard UI chrome status pill info from shared app context */

void x4_app_get_ui_status(const struct x4_app_ctx_s *ctx,
                          struct x4_ui_status_s *out_status);

/* Refresh hardware diagnostics snapshot into ctx->hw */

void x4_app_refresh_hw(struct x4_app_ctx_s *ctx);

/* Request partial/full redraw or exit from inside an applet callback */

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

/* Run an applet inside an already-open host context (e.g. X4 Launcher).
 * Automatically handles Power tap (screen clean), Power hold (graceful sleep
 * & instant wake back into the applet), and idle auto-sleep.
 */

int x4_applet_run_hosted(struct x4_app_ctx_s *ctx,
                         const struct x4_applet_s *applet);

/* Run an applet as a standalone NuttX program (opens/closes fb0 & adc0) */

int x4_applet_run_standalone(const struct x4_applet_s *applet,
                             uint32_t idle_sleep_ms);

/* Modal On-Screen Keyboard text/password prompt (returns true if submitted) */

bool x4_app_prompt_text(struct x4_app_ctx_s *ctx,
                        const char *title,
                        const char *prompt,
                        const char *submit_label,
                        char *buf,
                        size_t buf_size,
                        size_t min_len,
                        uint32_t flags);

#endif /* __APPS_INCLUDE_X4SDK_X4_APP_H */

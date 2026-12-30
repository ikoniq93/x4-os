#include <nuttx/config.h>

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <x4sdk/x4_app.h>
#include <x4sdk/x4_gc.h>
#include <x4sdk/x4_power.h>

#define X4_APP_TICK_MS 25

void x4_app_get_ui_status(const struct x4_app_ctx_s *ctx,
                          struct x4_ui_status_s *out_status)
{
  if (out_status == NULL)
    {
      return;
    }

  memset(out_status, 0, sizeof(*out_status));
  if (ctx == NULL)
    {
      return;
    }

  if (ctx->input != NULL)
    {
      out_status->bat_pct  = ctx->input->tel.bat_pct;
      out_status->usb_conn = ctx->input->tel.usb_conn;
    }

  if (ctx->hw != NULL)
    {
      out_status->sd_mounted = ctx->hw->sd_mounted;
      out_status->wifi_ok    = ctx->hw->wifi_ok;
      out_status->wifi_conn  = ctx->hw->wifi_conn;
    }
}

void x4_app_refresh_hw(struct x4_app_ctx_s *ctx)
{
  struct x4_hw_status_s *hw;

  if (ctx == NULL || ctx->hw == NULL)
    {
      return;
    }

  hw = ctx->hw;
  if (ctx->input != NULL)
    {
      x4_input_sample_all(ctx->input);
      hw->adc1_ok      = ctx->input->tel.adc1_ok;
      hw->adc2_ok      = ctx->input->tel.adc2_ok;
      hw->bat_ok       = (ctx->input->tel.bat_mv > 0);
      hw->pwr_ok       = (ctx->input->gpio_pwr_fd >= 0);
      hw->usb_ok       = (ctx->input->gpio_usb_fd >= 0);
      hw->bat_mv       = ctx->input->tel.bat_mv;
      hw->bat_pct      = ctx->input->tel.bat_pct;
      hw->adc1_mv      = ctx->input->tel.adc1_mv;
      hw->adc2_mv      = ctx->input->tel.adc2_mv;
      hw->adc1_idle_mv = ctx->input->adc1_idle_mv;
      hw->adc2_idle_mv = ctx->input->adc2_idle_mv;
      hw->pwr_down     = ctx->input->tel.pwr_down;
      hw->usb_conn     = ctx->input->tel.usb_conn;
    }

  x4_hw_probe_sd(&hw->mmcsd_node_ok, &hw->sd_mounted, &hw->sd_errno,
                 &hw->sd_total_mb, &hw->sd_free_mb);
  x4_hw_probe_data(&hw->data_mounted, &hw->data_total_kb, &hw->data_free_kb);
  hw->temp_ok = x4_hw_read_temp_dc(&hw->temp_dc);
  if (ctx->gfx != NULL && ctx->gfx->fb_fd >= 0)
    {
      hw->fb_ok   = true;
      hw->fb_xres = ctx->gfx->nat_w;
      hw->fb_yres = ctx->gfx->nat_h;
      hw->fb_bpp  = 1;
      hw->fb_size = ctx->gfx->fblen;
    }
  else
    {
      hw->fb_ok = x4_hw_probe_fb(&hw->fb_xres, &hw->fb_yres,
                                 &hw->fb_bpp, &hw->fb_size);
    }
  hw->wifi_ok = x4_hw_probe_wifi(false, &hw->wifi_up, hw->wifi_mac,
                                 hw->wifi_ip, sizeof(hw->wifi_ip));
  x4_hw_wifi_get_link(&hw->wifi_conn, hw->wifi_ssid, sizeof(hw->wifi_ssid),
                      hw->wifi_ip, sizeof(hw->wifi_ip));
  x4_hw_read_sysinfo(&hw->mem_total_kb, &hw->mem_free_kb,
                     hw->uptime_str, sizeof(hw->uptime_str));
  x4_hw_write_tmp_state(hw);
}

int x4_applet_run_hosted(struct x4_app_ctx_s *ctx,
                         const struct x4_applet_s *applet)
{
  struct x4_gc_scope_s gc_scope;
  bool own_gc;
  int ret;

  if (ctx == NULL || ctx->gfx == NULL || ctx->input == NULL || applet == NULL)
    {
      return -EINVAL;
    }

  own_gc = !x4_gc_is_active();
  if (own_gc)
    {
      x4_gc_scope_begin(&gc_scope, &gc_scope, NULL, 0);
    }

  ctx->exit_requested = false;
  ctx->dirty          = true;
  ctx->full_refresh   = true;

  if (applet->on_enter != NULL)
    {
      ret = applet->on_enter(ctx, applet->priv);
      if (ret < 0)
        {
          if (own_gc)
            {
              x4_gc_scope_end(&gc_scope, applet->name, NULL);
            }

          return ret;
        }
    }

  while (!ctx->exit_requested)
    {
      struct x4_input_event_s evt;
      uint32_t tick_ms;

      if (ctx->dirty)
        {
          if (applet->on_render != NULL)
            {
              applet->on_render(ctx, applet->priv);
            }

          x4_gfx_flush(ctx->gfx, ctx->full_refresh);
          ctx->dirty        = false;
          ctx->full_refresh = false;
        }

      tick_ms = (ctx->input->held_btn == X4_BTN_NONE &&
                 ctx->input->idle_ms >= 1500U) ? 75U : X4_APP_TICK_MS;

      if (!x4_input_poll(ctx->input, tick_ms, &evt))
        {
          if (ctx->input->idle_ms >= 500U)
            {
              x4_gc_collect_if_needed(4096U);
            }

          if (ctx->idle_sleep_ms > 0 &&
              !ctx->input->tel.usb_conn &&
              ctx->input->idle_ms >= ctx->idle_sleep_ms)
            {
              x4_power_enter_sleep(ctx->gfx, ctx->input, ctx->hw, false);
              x4_app_refresh_hw(ctx);
              ctx->dirty        = true;
              ctx->full_refresh = true;
              continue;
            }

          usleep(tick_ms * 1000U);
          continue;
        }

      /* Global Power Button handling across all applets */

      if (evt.button == X4_BTN_POWER)
        {
          if (evt.type == X4_EVT_SHORT_TAP)
            {
              ctx->dirty        = true;
              ctx->full_refresh = true;
              continue;
            }
          else if (evt.type == X4_EVT_LONG_PRESS)
            {
              x4_power_enter_sleep(ctx->gfx, ctx->input, ctx->hw, false);
              x4_app_refresh_hw(ctx);
              ctx->dirty        = true;
              ctx->full_refresh = true;
              continue;
            }
        }

      if (applet->on_event != NULL)
        {
          if (applet->on_event(ctx, &evt, applet->priv))
            {
              ctx->dirty = true;
            }
        }
      else if (evt.button == X4_BTN_BACK && evt.type == X4_EVT_PRESS)
        {
          ctx->exit_requested = true;
        }
    }

  if (applet->on_leave != NULL)
    {
      applet->on_leave(ctx, applet->priv);
    }

  if (own_gc)
    {
      x4_gc_scope_end(&gc_scope, applet->name, NULL);
    }

  return 0;
}

int x4_applet_run_standalone(const struct x4_applet_s *applet,
                             uint32_t idle_sleep_ms)
{
  struct x4_gfx_s gfx;
  struct x4_input_s input;
  struct x4_hw_status_s hw;
  struct x4_app_ctx_s ctx;
  int ret;

  if (applet == NULL)
    {
      return -EINVAL;
    }

  ret = x4_gfx_open(&gfx);
  if (ret < 0)
    {
      return ret;
    }

  x4_input_open(&input);
  memset(&hw, 0, sizeof(hw));

  memset(&ctx, 0, sizeof(ctx));
  ctx.gfx           = &gfx;
  ctx.input         = &input;
  ctx.hw            = &hw;
  ctx.idle_sleep_ms = idle_sleep_ms;

  x4_app_refresh_hw(&ctx);
  ctx.full_refresh = true;

  ret = x4_applet_run_hosted(&ctx, applet);

  x4_input_close(&input);
  x4_gfx_close(&gfx);
  return ret;
}

static void x4_osk_applet_render(struct x4_app_ctx_s *ctx, void *priv)
{
  struct x4_ui_osk_s *osk = (struct x4_ui_osk_s *)priv;
  struct x4_ui_status_s st;

  x4_app_get_ui_status(ctx, &st);
  x4_ui_osk_render(ctx->gfx, &st, osk);
}

static bool x4_osk_applet_event(struct x4_app_ctx_s *ctx,
                                const struct x4_input_event_s *evt,
                                void *priv)
{
  struct x4_ui_osk_s *osk = (struct x4_ui_osk_s *)priv;
  bool changed = x4_ui_osk_event(osk, evt);

  if (osk->result != X4_OSK_ACTIVE)
    {
      x4_app_exit(ctx);
      return false;
    }

  return changed;
}

bool x4_app_prompt_text(struct x4_app_ctx_s *ctx,
                        const char *title,
                        const char *prompt,
                        const char *submit_label,
                        char *buf,
                        size_t buf_size,
                        size_t min_len,
                        uint32_t flags)
{
  struct x4_ui_osk_s *osk;
  struct x4_applet_s applet;
  size_t max_len;
  bool submitted = false;

  if (ctx == NULL || ctx->gfx == NULL || ctx->input == NULL ||
      buf == NULL || buf_size < 2)
    {
      return false;
    }

  osk = (struct x4_ui_osk_s *)calloc(1, sizeof(*osk));
  if (osk == NULL)
    {
      return false;
    }

  max_len = buf_size - 1;
  if (max_len > X4_OSK_MAX_TEXT)
    {
      max_len = X4_OSK_MAX_TEXT;
    }

  x4_ui_osk_init(osk, title, prompt, submit_label, buf,
                 max_len, min_len, flags);

  memset(&applet, 0, sizeof(applet));
  applet.name      = osk->title;
  applet.on_render = x4_osk_applet_render;
  applet.on_event  = x4_osk_applet_event;
  applet.priv      = osk;

  if (x4_applet_run_hosted(ctx, &applet) == 0 &&
      osk->result == X4_OSK_SUBMITTED)
    {
      strncpy(buf, osk->text, buf_size - 1);
      buf[buf_size - 1] = '\0';
      submitted = true;
    }

  free(osk);
  return submitted;
}

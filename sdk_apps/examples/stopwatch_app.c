/* Stopwatch & Lap Timer (.x4app MicroSD Sample App for XTEINK X4)
 * Demonstrates fast localized digital timer updates and lap recording.
 */

#include "../x4app_sdk.h"

X4APP_METADATA("Stopwatch & Laps",
               "Precision millisecond timer & 8-lap recorder",
               X4_ICON_PULSE);

#define MAX_LAPS 8

struct sw_lap_node_s
{
  struct sw_lap_node_s *next;
  int                   lap_no;
  uint32_t              total_ms;
  uint32_t              split_ms;
  char                 *tag; /* GC atomic string */
};

struct sw_state_s
{
  bool                  running;
  uint32_t              base_ticks_ms;
  uint32_t              accum_ms;
  uint32_t              last_lap_ms;
  int                   total_laps;
  struct sw_lap_node_s *lap_head; /* Linked list managed by X4 GC */
};

static void sw_format_time(const struct x4_sdk_api_s *sdk,
                           uint32_t total_ms, char *buf, size_t len)
{
  uint32_t tenths = (total_ms / 100U) % 10U;
  uint32_t secs   = (total_ms / 1000U) % 60U;
  uint32_t mins   = (total_ms / 60000U) % 60U;
  uint32_t hrs    = total_ms / 3600000U;

  if (hrs > 0U)
    {
      sdk->fmt_snprintf(buf, len, "%02lu:%02lu:%02lu.%lu",
                        (unsigned long)hrs, (unsigned long)mins,
                        (unsigned long)secs, (unsigned long)tenths);
    }
  else
    {
      sdk->fmt_snprintf(buf, len, "%02lu:%02lu.%lu",
                        (unsigned long)mins, (unsigned long)secs,
                        (unsigned long)tenths);
    }
}

static uint32_t sw_elapsed_ms(const struct x4_sdk_api_s *sdk,
                              const struct sw_state_s *st)
{
  if (!st->running)
    {
      return st->accum_ms;
    }

  return st->accum_ms + (sdk->get_ticks_ms() - st->base_ticks_ms);
}

static void sw_draw_timer_box(struct x4_app_ctx_s *ctx,
                              const struct x4_sdk_api_s *sdk,
                              const struct sw_state_s *st)
{
  char tbuf[32];
  uint32_t cur = sw_elapsed_ms(sdk, st);

  sw_format_time(sdk, cur, tbuf, sizeof(tbuf));
  sdk->gfx_fill_rect(ctx->gfx, 18, 66, X4_UI_WIDTH - 36, 156, X4_COLOR_WHITE);
  sdk->ui_draw_card(ctx->gfx, 16, 64, X4_UI_WIDTH - 32, 160,
                    "ELAPSED TIME",
                    st->running ? "RUNNING" : "STOPPED");
  sdk->gfx_font_center(ctx->gfx, 240, 128, X4_FONT_LG, tbuf, X4_COLOR_BLACK);
  sdk->gfx_font_center(ctx->gfx, 240, 178, X4_FONT_SM,
                       "OK: Start/Pause   RIGHT: Lap   LEFT: Reset",
                       X4_COLOR_BLACK);
}

static void sw_draw_laps_box(struct x4_app_ctx_s *ctx,
                             const struct x4_sdk_api_s *sdk,
                             const struct sw_state_s *st)
{
  struct x4_gc_stats_s gcst;
  const struct sw_lap_node_s *node;
  char badge[36];
  int row = 0;

  sdk->gc_get_stats(&gcst);
  sdk->gfx_fill_rect(ctx->gfx, 18, 242, X4_UI_WIDTH - 36, 484,
                     X4_COLOR_WHITE);
  sdk->fmt_snprintf(badge, sizeof(badge), "%d LAPS | GC %luB",
                    st->total_laps, (unsigned long)gcst.live_bytes);
  sdk->ui_draw_card(ctx->gfx, 16, 240, X4_UI_WIDTH - 32, 488,
                    "RECORDED LAPS", badge);

  if (st->lap_head == NULL)
    {
      sdk->gfx_font_center(ctx->gfx, 240, 440, X4_FONT_MD,
                           "Press RIGHT while running to record a lap",
                           X4_COLOR_BLACK);
      return;
    }

  for (node = st->lap_head; node != NULL && row < MAX_LAPS;
       node = node->next, row++)
    {
      char val[32];
      char split_s[20];

      sw_format_time(sdk, node->total_ms, val, sizeof(val));
      sw_format_time(sdk, node->split_ms, split_s, sizeof(split_s));

      sdk->gfx_font_text(ctx->gfx, 32, 294 + row * 50, X4_FONT_MD,
                         (node->tag != NULL) ? node->tag : "Lap",
                         X4_COLOR_BLACK);
      sdk->gfx_font_text(ctx->gfx, 150, 296 + row * 50, X4_FONT_SM,
                         split_s, X4_COLOR_BLACK);
      sdk->gfx_font_right(ctx->gfx, X4_UI_WIDTH - 32, 296 + row * 50,
                          X4_FONT_MONO, val, X4_COLOR_BLACK);
      if (row + 1 < MAX_LAPS)
        {
          sdk->gfx_hline_dotted(ctx->gfx, 28, 330 + row * 50,
                                X4_UI_WIDTH - 56, X4_COLOR_BLACK);
        }
    }
}

int X4APP_ENTRY x4app_main(struct x4_app_ctx_s *ctx,
                           const struct x4_sdk_api_s *sdk)
{
  static const struct x4_ui_hint_s hints[] =
    {
      { "OK",    "Start/Stop" },
      { "RIGHT", "Lap" },
      { "LEFT",  "Reset" },
      { "BACK",  "Exit" }
    };
  struct sw_state_s st;
  struct x4_ui_status_s uist;
  uint32_t last_draw_ms = 0;
  bool full_redraw = true;

  if (ctx == NULL || sdk == NULL || sdk->abi_version != X4_EXTAPP_ABI_VER)
    {
      return -1;
    }

  st.running       = false;
  st.base_ticks_ms = 0U;
  st.accum_ms      = 0U;
  st.last_lap_ms   = 0U;
  st.total_laps    = 0;
  st.lap_head      = NULL;

  for (; ; )
    {
      struct x4_input_event_s evt;
      uint32_t now;

      if (full_redraw)
        {
          sdk->get_ui_status(ctx, &uist);
          sdk->gfx_clear(ctx->gfx, X4_COLOR_WHITE);
          sdk->ui_draw_chrome(ctx->gfx, "Stopwatch & Laps", &uist, hints, 4);
          sw_draw_timer_box(ctx, sdk, &st);
          sw_draw_laps_box(ctx, sdk, &st);
          sdk->gfx_flush(ctx->gfx, true);
          full_redraw  = false;
          last_draw_ms = sdk->get_ticks_ms();
        }

      while (sdk->input_poll(ctx->input, 25U, &evt))
        {
          if (evt.button == X4_BTN_POWER)
            {
              if (evt.type == X4_EVT_SHORT_TAP)
                {
                  full_redraw = true;
                }
              else if (evt.type == X4_EVT_LONG_PRESS)
                {
                  if (st.running)
                    {
                      st.accum_ms = sw_elapsed_ms(sdk, &st);
                      st.running  = false;
                    }

                  sdk->power_enter_sleep(ctx->gfx, ctx->input, ctx->hw,
                                         false);
                  sdk->refresh_hw(ctx);
                  full_redraw = true;
                }

              continue;
            }

          if (evt.type != X4_EVT_PRESS)
            {
              continue;
            }

          if (evt.button == X4_BTN_BACK)
            {
              return 0;
            }
          else if (evt.button == X4_BTN_CONFIRM)
            {
              if (st.running)
                {
                  st.accum_ms = sw_elapsed_ms(sdk, &st);
                  st.running  = false;
                }
              else
                {
                  st.base_ticks_ms = sdk->get_ticks_ms();
                  st.running       = true;
                }

              sw_draw_timer_box(ctx, sdk, &st);
              sdk->gfx_flush_rect(ctx->gfx, 16, 64, 448, 164);
              last_draw_ms = sdk->get_ticks_ms();
            }
          else if (evt.button == X4_BTN_RIGHT)
            {
              uint32_t cur = sw_elapsed_ms(sdk, &st);
              if (cur > 0U)
                {
                  struct sw_lap_node_s *node =
                    (struct sw_lap_node_s *)sdk->mem_calloc(1, sizeof(*node));

                  if (node != NULL)
                    {
                      char lbl[24];
                      struct sw_lap_node_s *it;
                      int depth = 1;

                      st.total_laps++;
                      sdk->fmt_snprintf(lbl, sizeof(lbl), "Lap #%d",
                                        st.total_laps);
                      node->lap_no   = st.total_laps;
                      node->total_ms = cur;
                      node->split_ms = cur - st.last_lap_ms;
                      node->tag      = sdk->gc_strdup(lbl);
                      node->next     = st.lap_head;
                      st.lap_head    = node;
                      st.last_lap_ms = cur;

                      /* Trim list tail past MAX_LAPS; GC sweeps dropped nodes */

                      for (it = st.lap_head; it != NULL && it->next != NULL;
                           it = it->next, depth++)
                        {
                          if (depth >= MAX_LAPS)
                            {
                              it->next = NULL;
                              sdk->gc_collect();
                              break;
                            }
                        }
                    }

                  sw_draw_laps_box(ctx, sdk, &st);
                  sdk->gfx_flush_rect(ctx->gfx, 16, 240, 448, 492);
                }
            }
          else if (evt.button == X4_BTN_LEFT)
            {
              st.running     = false;
              st.accum_ms    = 0U;
              st.last_lap_ms = 0U;
              st.total_laps  = 0;
              st.lap_head    = NULL; /* Drop root reference & sweep via GC */
              sdk->gc_collect();
              sw_draw_timer_box(ctx, sdk, &st);
              sw_draw_laps_box(ctx, sdk, &st);
              sdk->gfx_flush_rect(ctx->gfx, 16, 64, 448, 668);
            }
        }

      now = sdk->get_ticks_ms();
      if (st.running && (now - last_draw_ms) >= 350U)
        {
          sw_draw_timer_box(ctx, sdk, &st);
          sdk->gfx_flush_rect(ctx->gfx, 24, 112, 432, 60);
          last_draw_ms = now;
        }

      sdk->sleep_ms(25U);
    }
}

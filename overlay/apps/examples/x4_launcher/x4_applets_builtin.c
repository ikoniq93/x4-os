#include <nuttx/config.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <x4sdk/x4_sdk.h>
#include "x4_applets_builtin.h"

/* ==========================================================================
 * Applet 1: Quick Notes & SD Scratchpad
 * Demonstrates dynamic on_enter/on_leave memory management (0 B RAM when
 * closed), word-wrapped proportional typography, key-repeat scrolling, and
 * modal toast notifications.
 * ==========================================================================
 */

#define NOTES_BUF_SIZE 1536

struct notes_state_s
{
  char             *buf;
  char              path[64];
  int               scroll;
  int               total_lines;
  int               note_seq;
  enum x4_font_id_e font;
};

static struct notes_state_s *g_notes = NULL;

static void notes_reload(struct x4_app_ctx_s *ctx, struct notes_state_s *st)
{
  int fd;
  ssize_t n;

  snprintf(st->path, sizeof(st->path), "%s",
           (ctx->hw != NULL && ctx->hw->sd_mounted) ?
           "/mnt/sd/x4_notes.txt" : "/tmp/x4_notes.txt");

  fd = open(st->path, O_RDONLY);
  if (fd < 0)
    {
      snprintf(st->buf, NOTES_BUF_SIZE,
               "Welcome to X4 Quick Notes!\n\n"
               "This applet is built with libx4sdk (<x4sdk/x4_sdk.h>) "
               "using zero static RAM when closed.\n\n"
               "- Press OK to log a live telemetry & uptime checkpoint.\n"
               "- Press LEFT to toggle 18px / 14px reading font.\n"
               "- Hold UP/DOWN to scroll with automatic key-repeat.\n"
               "- Hold Power (0.6s) to test sleep/wake inside an applet.");
      return;
    }

  n = read(fd, st->buf, NOTES_BUF_SIZE - 1);
  close(fd);
  if (n <= 0)
    {
      snprintf(st->buf, NOTES_BUF_SIZE, "(Empty notes file: %s)", st->path);
    }
  else
    {
      st->buf[n] = '\0';
    }
}

static int notes_on_enter(struct x4_app_ctx_s *ctx, void *priv)
{
  (void)priv;
  g_notes = (struct notes_state_s *)calloc(1, sizeof(*g_notes));
  if (g_notes == NULL)
    {
      return -ENOMEM;
    }

  g_notes->buf = (char *)malloc(NOTES_BUF_SIZE);
  if (g_notes->buf == NULL)
    {
      free(g_notes);
      g_notes = NULL;
      return -ENOMEM;
    }

  g_notes->font = X4_FONT_MD;
  notes_reload(ctx, g_notes);
  return 0;
}

static void notes_on_leave(struct x4_app_ctx_s *ctx, void *priv)
{
  (void)ctx;
  (void)priv;
  if (g_notes != NULL)
    {
      free(g_notes->buf);
      free(g_notes);
      g_notes = NULL;
    }
}

static void notes_on_render(struct x4_app_ctx_s *ctx, void *priv)
{
  static const struct x4_ui_hint_s hints[] =
    {
      { "UP/DN", "Scroll" },
      { "OK",    "Add Entry" },
      { "LEFT",  "Font" },
      { "BACK",  "Close" }
    };
  struct x4_ui_status_s status;
  char right_hdr[32];
  int vis_lines;

  (void)priv;
  if (g_notes == NULL)
    {
      return;
    }

  x4_app_get_ui_status(ctx, &status);
  x4_ui_draw_chrome(ctx->gfx, "Quick Notes", &status, hints, 4);

  /* Calculate total wrapped lines first, clamp scroll, then draw */

  vis_lines = (g_notes->font == X4_FONT_MD) ? 23 : 28;
  x4_gfx_text_wrap(NULL, 28, 104, X4_UI_WIDTH - 68, 620,
                   g_notes->font, g_notes->buf, 0,
                   &g_notes->total_lines, X4_COLOR_BLACK);

  if (g_notes->scroll > g_notes->total_lines - vis_lines)
    {
      g_notes->scroll = g_notes->total_lines - vis_lines;
    }

  if (g_notes->scroll < 0)
    {
      g_notes->scroll = 0;
    }

  snprintf(right_hdr, sizeof(right_hdr), "L%d/%d",
           g_notes->scroll + 1,
           g_notes->total_lines > 0 ? g_notes->total_lines : 1);
  x4_ui_draw_card(ctx->gfx, 16, 64, X4_UI_WIDTH - 32, 672,
                  g_notes->path, right_hdr);

  x4_gfx_text_wrap(ctx->gfx, 28, 104, X4_UI_WIDTH - 68, 620,
                   g_notes->font, g_notes->buf,
                   g_notes->scroll, NULL, X4_COLOR_BLACK);

  x4_ui_draw_scrollbar(ctx->gfx, X4_UI_WIDTH - 30, 102, 620,
                       g_notes->total_lines, vis_lines, g_notes->scroll);
}

static bool notes_on_event(struct x4_app_ctx_s *ctx,
                           const struct x4_input_event_s *evt, void *priv)
{
  (void)priv;
  if (g_notes == NULL)
    {
      return false;
    }

  if (evt->button == X4_BTN_BACK && evt->type == X4_EVT_PRESS)
    {
      x4_app_exit(ctx);
      return false;
    }

  if (evt->button == X4_BTN_UP &&
      (evt->type == X4_EVT_PRESS || evt->type == X4_EVT_REPEAT))
    {
      if (g_notes->scroll > 0)
        {
          g_notes->scroll -= 3;
          if (g_notes->scroll < 0)
            {
              g_notes->scroll = 0;
            }

          return true;
        }
    }
  else if (evt->button == X4_BTN_DOWN &&
           (evt->type == X4_EVT_PRESS || evt->type == X4_EVT_REPEAT))
    {
      g_notes->scroll += 3;
      return true;
    }
  else if (evt->button == X4_BTN_LEFT && evt->type == X4_EVT_PRESS)
    {
      g_notes->font = (g_notes->font == X4_FONT_MD) ? X4_FONT_SM : X4_FONT_MD;
      return true;
    }
  else if (evt->button == X4_BTN_CONFIRM && evt->type == X4_EVT_PRESS)
    {
      FILE *fp;

      x4_app_refresh_hw(ctx);
      fp = fopen(g_notes->path, "a");
      if (fp != NULL)
        {
          g_notes->note_seq++;
          fprintf(fp,
                  "[#%d @ %s] Bat %u%% (%ld mV) | Free %lu KB | IP %s\n",
                  g_notes->note_seq,
                  ctx->hw->uptime_str,
                  ctx->input->tel.bat_pct,
                  (long)ctx->input->tel.bat_mv,
                  (unsigned long)ctx->hw->mem_free_kb,
                  ctx->hw->wifi_conn ? ctx->hw->wifi_ip : "offline");
          fclose(fp);
          notes_reload(ctx, g_notes);
          g_notes->scroll = 9999;
          x4_ui_show_toast(ctx->gfx, "Checkpoint Saved", g_notes->path);
          usleep(450000);
        }
      else
        {
          x4_ui_show_toast(ctx->gfx, "Write Failed", "Check MicroSD mount");
          usleep(450000);
        }

      return true;
    }

  return false;
}

static const struct x4_applet_s g_x4_notes_applet =
{
  .name      = "Quick Notes & Logbook",
  .subtitle  = "Word-wrapped scratchpad on /mnt/sd or /tmp",
  .icon_id   = X4_ICON_SD,
  .on_enter  = notes_on_enter,
  .on_render = notes_on_render,
  .on_event  = notes_on_event,
  .on_leave  = notes_on_leave,
  .priv      = NULL
};

/* ==========================================================================
 * Applet 2: Tally & Focus Counter
 * Demonstrates ultra-fast localized sub-window partial refreshes using
 * x4_gfx_flush_rect() and x4sdk progress/card widgets.
 * ==========================================================================
 */

struct tally_state_s
{
  int count;
  int goal;
  int step;
};

static struct tally_state_s *g_tally = NULL;

static int tally_on_enter(struct x4_app_ctx_s *ctx, void *priv)
{
  (void)ctx;
  (void)priv;
  g_tally = (struct tally_state_s *)calloc(1, sizeof(*g_tally));
  if (g_tally == NULL)
    {
      return -ENOMEM;
    }

  g_tally->count = 0;
  g_tally->goal  = 25;
  g_tally->step  = 1;
  return 0;
}

static void tally_on_leave(struct x4_app_ctx_s *ctx, void *priv)
{
  (void)ctx;
  (void)priv;
  free(g_tally);
  g_tally = NULL;
}

static void tally_draw_counter_card(struct x4_gfx_s *gfx,
                                    const struct tally_state_s *st)
{
  char num_buf[32];
  char goal_buf[48];
  int pct = (st->goal > 0) ? ((st->count * 100) / st->goal) : 0;

  x4_gfx_fill_rect(gfx, 24, 180, X4_UI_WIDTH - 48, 280, X4_COLOR_WHITE);
  x4_ui_draw_card(gfx, 24, 180, X4_UI_WIDTH - 48, 280,
                  "ACTIVE TALLY", "SUB-WINDOW EPD");

  snprintf(num_buf, sizeof(num_buf), "COUNT:  %d", st->count);
  x4_gfx_font_center(gfx, X4_UI_WIDTH / 2, 248, X4_FONT_LG,
                     num_buf, X4_COLOR_BLACK);

  snprintf(goal_buf, sizeof(goal_buf),
           "Target Goal: %d   |   Step: +/- %d", st->goal, st->step);
  x4_gfx_font_center(gfx, X4_UI_WIDTH / 2, 304, X4_FONT_MD,
                     goal_buf, X4_COLOR_BLACK);

  x4_gfx_progress_bar(gfx, 48, 356, X4_UI_WIDTH - 96, 22, pct,
                      X4_COLOR_BLACK);

  snprintf(num_buf, sizeof(num_buf), "%d%% of target", pct > 100 ? 100 : pct);
  x4_gfx_font_center(gfx, X4_UI_WIDTH / 2, 398, X4_FONT_SM,
                     num_buf, X4_COLOR_BLACK);
}

static void tally_on_render(struct x4_app_ctx_s *ctx, void *priv)
{
  static const struct x4_ui_hint_s hints[] =
    {
      { "UP/DN", "+/- Count" },
      { "L/R",   "Step/Goal" },
      { "OK",    "Reset" },
      { "BACK",  "Close" }
    };
  struct x4_ui_status_s status;

  (void)priv;
  if (g_tally == NULL)
    {
      return;
    }

  x4_app_get_ui_status(ctx, &status);
  x4_ui_draw_chrome(ctx->gfx, "Tally & Focus Counter", &status, hints, 4);

  x4_ui_draw_card(ctx->gfx, 24, 72, X4_UI_WIDTH - 48, 88,
                  "X4SDK REGIONAL REFRESH DEMO", NULL);
  x4_gfx_font_center(ctx->gfx, X4_UI_WIDTH / 2, 114, X4_FONT_SM,
                     "Updates only the 432x280 card region via x4_gfx_flush_rect()",
                     X4_COLOR_BLACK);

  tally_draw_counter_card(ctx->gfx, g_tally);
}

static bool tally_on_event(struct x4_app_ctx_s *ctx,
                           const struct x4_input_event_s *evt, void *priv)
{
  bool card_only = false;

  (void)priv;
  if (g_tally == NULL)
    {
      return false;
    }

  if (evt->button == X4_BTN_BACK && evt->type == X4_EVT_PRESS)
    {
      x4_app_exit(ctx);
      return false;
    }

  if (evt->button == X4_BTN_UP &&
      (evt->type == X4_EVT_PRESS || evt->type == X4_EVT_REPEAT))
    {
      g_tally->count += g_tally->step;
      card_only = true;
    }
  else if (evt->button == X4_BTN_DOWN &&
           (evt->type == X4_EVT_PRESS || evt->type == X4_EVT_REPEAT))
    {
      g_tally->count -= g_tally->step;
      if (g_tally->count < 0)
        {
          g_tally->count = 0;
        }

      card_only = true;
    }
  else if (evt->button == X4_BTN_LEFT && evt->type == X4_EVT_PRESS)
    {
      g_tally->step = (g_tally->step == 1) ? 5 :
                      ((g_tally->step == 5) ? 10 : 1);
      card_only = true;
    }
  else if (evt->button == X4_BTN_RIGHT && evt->type == X4_EVT_PRESS)
    {
      g_tally->goal = (g_tally->goal == 25) ? 50 :
                      ((g_tally->goal == 50) ? 100 : 25);
      card_only = true;
    }
  else if (evt->button == X4_BTN_CONFIRM && evt->type == X4_EVT_PRESS)
    {
      g_tally->count = 0;
      card_only = true;
    }

  if (card_only)
    {
      /* Fast localized widget flush without re-rendering full chrome */

      tally_draw_counter_card(ctx->gfx, g_tally);
      x4_gfx_flush_rect(ctx->gfx, 24, 180, X4_UI_WIDTH - 48, 280);
      return false;
    }

  return false;
}

static const struct x4_applet_s g_x4_tally_applet =
{
  .name      = "Tally & Focus Counter",
  .subtitle  = "Fast regional sub-window refresh applet",
  .icon_id   = X4_ICON_PULSE,
  .on_enter  = tally_on_enter,
  .on_render = tally_on_render,
  .on_event  = tally_on_event,
  .on_leave  = tally_on_leave,
  .priv      = NULL
};

const struct x4_applet_s * const g_x4_builtin_applets[] =
{
  &g_x4_notes_applet,
  &g_x4_tally_applet
};

const int g_x4_builtin_applet_count =
  (int)(sizeof(g_x4_builtin_applets) / sizeof(g_x4_builtin_applets[0]));

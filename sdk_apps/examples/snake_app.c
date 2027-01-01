/* E-Paper Snake (.x4app MicroSD Sample App for XTEINK X4)
 * Demonstrates real-time frame loop, sub-window partial E-Paper updates,
 * and persistent high-score storage in /data/settings.cfg.
 */

#include "../x4app_sdk.h"

X4APP_METADATA("E-Paper Snake",
               "Arcade Snake game with /data high-score save",
               X4_ICON_DISPLAY);

#define GRID_W   20
#define GRID_H   26
#define CELL_PX  20
#define BOARD_X  40
#define BOARD_Y  164
#define MAX_LEN  256

struct snake_state_s
{
  int16_t  sx[MAX_LEN];
  int16_t  sy[MAX_LEN];
  int      len;
  int      dx;
  int      dy;
  int      food_x;
  int      food_y;
  int      score;
  int      hi_score;
  uint32_t rng;
  bool     paused;
  bool     game_over;
};

static uint32_t snake_rand(struct snake_state_s *s)
{
  s->rng = s->rng * 1664525U + 1013904223U;
  return s->rng;
}

static void snake_place_food(struct snake_state_s *s)
{
  for (int tries = 0; tries < 200; tries++)
    {
      int fx = (int)(snake_rand(s) % GRID_W);
      int fy = (int)(snake_rand(s) % GRID_H);
      bool hit = false;

      for (int i = 0; i < s->len; i++)
        {
          if (s->sx[i] == fx && s->sy[i] == fy)
            {
              hit = true;
              break;
            }
        }

      if (!hit)
        {
          s->food_x = fx;
          s->food_y = fy;
          return;
        }
    }

  s->food_x = 0;
  s->food_y = 0;
}

static void snake_reset(struct snake_state_s *s, uint32_t seed)
{
  s->rng       = seed ^ 0x5834a9e3U;
  s->len       = 4;
  s->dx        = 1;
  s->dy        = 0;
  s->score     = 0;
  s->paused    = false;
  s->game_over = false;

  for (int i = 0; i < s->len; i++)
    {
      s->sx[i] = (int16_t)(GRID_W / 2 - i);
      s->sy[i] = (int16_t)(GRID_H / 2);
    }

  snake_place_food(s);
}

static void snake_draw_hud(struct x4_app_ctx_s *ctx,
                           const struct x4_sdk_api_s *sdk,
                           const struct snake_state_s *s)
{
  char score_buf[32];
  char hi_buf[32];
  const char *state_lbl = s->game_over ? "GAME OVER (OK=NEW)" :
                          (s->paused ? "PAUSED" : "PLAYING");

  sdk->gfx_fill_rect(ctx->gfx, 18, 66, X4_UI_WIDTH - 36, 84, X4_COLOR_WHITE);
  sdk->ui_draw_card(ctx->gfx, 16, 64, X4_UI_WIDTH - 32, 86,
                    "MICROSD .X4APP ARCADE", state_lbl);

  sdk->fmt_snprintf(score_buf, sizeof(score_buf), "SCORE: %d", s->score);
  sdk->fmt_snprintf(hi_buf, sizeof(hi_buf), "BEST: %d", s->hi_score);
  sdk->gfx_font_text(ctx->gfx, 28, 110, X4_FONT_LG, score_buf,
                     X4_COLOR_BLACK);
  sdk->gfx_font_right(ctx->gfx, X4_UI_WIDTH - 28, 114, X4_FONT_MONO, hi_buf,
                      X4_COLOR_BLACK);
}

static void snake_draw_board(struct x4_app_ctx_s *ctx,
                             const struct x4_sdk_api_s *sdk,
                             const struct snake_state_s *s)
{
  const int bw = GRID_W * CELL_PX;
  const int bh = GRID_H * CELL_PX;

  sdk->gfx_fill_rect(ctx->gfx, BOARD_X - 4, BOARD_Y - 4, bw + 8, bh + 8,
                     X4_COLOR_WHITE);
  sdk->gfx_draw_rect(ctx->gfx, BOARD_X - 3, BOARD_Y - 3, bw + 6, bh + 6,
                     X4_COLOR_BLACK);
  sdk->gfx_draw_rect(ctx->gfx, BOARD_X - 2, BOARD_Y - 2, bw + 4, bh + 4,
                     X4_COLOR_BLACK);

  /* Draw food target */

  sdk->gfx_draw_rrect(ctx->gfx,
                      BOARD_X + s->food_x * CELL_PX + 2,
                      BOARD_Y + s->food_y * CELL_PX + 2,
                      CELL_PX - 4, CELL_PX - 4, 4, 2, X4_COLOR_BLACK);
  sdk->gfx_fill_rect(ctx->gfx,
                     BOARD_X + s->food_x * CELL_PX + 7,
                     BOARD_Y + s->food_y * CELL_PX + 7,
                     CELL_PX - 14, CELL_PX - 14, X4_COLOR_BLACK);

  /* Draw snake body & head */

  for (int i = s->len - 1; i >= 0; i--)
    {
      int px = BOARD_X + s->sx[i] * CELL_PX;
      int py = BOARD_Y + s->sy[i] * CELL_PX;

      if (i == 0)
        {
          sdk->gfx_fill_rrect(ctx->gfx, px + 1, py + 1,
                              CELL_PX - 2, CELL_PX - 2, 4, X4_COLOR_BLACK);
        }
      else
        {
          sdk->gfx_fill_rect(ctx->gfx, px + 2, py + 2,
                             CELL_PX - 4, CELL_PX - 4, X4_COLOR_BLACK);
          sdk->gfx_fill_rect(ctx->gfx, px + 6, py + 6,
                             CELL_PX - 12, CELL_PX - 12, X4_COLOR_WHITE);
        }
    }

  if (s->game_over)
    {
      sdk->gfx_fill_rrect(ctx->gfx, 84, 360, 312, 118, 12, X4_COLOR_WHITE);
      sdk->gfx_draw_rrect(ctx->gfx, 84, 360, 312, 118, 12, 3, X4_COLOR_BLACK);
      sdk->gfx_font_center(ctx->gfx, 240, 384, X4_FONT_LG,
                           "GAME OVER", X4_COLOR_BLACK);
      sdk->gfx_font_center(ctx->gfx, 240, 428, X4_FONT_MD,
                           "Press OK to play again", X4_COLOR_BLACK);
    }
}

int X4APP_ENTRY x4app_main(struct x4_app_ctx_s *ctx,
                           const struct x4_sdk_api_s *sdk)
{
  static const struct x4_ui_hint_s hints[] =
    {
      { "D-PAD", "Steer" },
      { "OK",    "Pause/New" },
      { "BACK",  "Exit" }
    };
  struct snake_state_s *st;
  struct x4_ui_status_s uist;
  uint32_t last_step_ms;
  bool full_redraw = true;

  if (ctx == NULL || sdk == NULL || sdk->abi_version != X4_EXTAPP_ABI_VER)
    {
      return -1;
    }

  st = (struct snake_state_s *)sdk->mem_calloc(1, sizeof(*st));
  if (st == NULL)
    {
      return -12;
    }

  st->hi_score = (int)sdk->settings_get_int("snake_hi", 0);
  snake_reset(st, sdk->get_ticks_ms() + 17U);
  last_step_ms = sdk->get_ticks_ms();

  for (; ; )
    {
      struct x4_input_event_s evt;
      uint32_t now;
      uint32_t step_period;

      if (full_redraw)
        {
          sdk->get_ui_status(ctx, &uist);
          sdk->gfx_clear(ctx->gfx, X4_COLOR_WHITE);
          sdk->ui_draw_chrome(ctx->gfx, "E-Paper Snake", &uist, hints, 3);
          snake_draw_hud(ctx, sdk, st);
          snake_draw_board(ctx, sdk, st);
          sdk->gfx_flush(ctx->gfx, true);
          full_redraw = false;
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
                  st->paused = true;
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
              sdk->mem_free(st);
              return 0;
            }
          else if (evt.button == X4_BTN_CONFIRM)
            {
              if (st->game_over)
                {
                  snake_reset(st, sdk->get_ticks_ms());
                }
              else
                {
                  st->paused = !st->paused;
                }

              snake_draw_hud(ctx, sdk, st);
              snake_draw_board(ctx, sdk, st);
              sdk->gfx_flush_rect(ctx->gfx, 16, 64, 448, 632);
              last_step_ms = sdk->get_ticks_ms();
            }
          else if (evt.button == X4_BTN_UP && st->dy == 0)
            {
              st->dx = 0;
              st->dy = -1;
            }
          else if (evt.button == X4_BTN_DOWN && st->dy == 0)
            {
              st->dx = 0;
              st->dy = 1;
            }
          else if (evt.button == X4_BTN_LEFT && st->dx == 0)
            {
              st->dx = -1;
              st->dy = 0;
            }
          else if (evt.button == X4_BTN_RIGHT && st->dx == 0)
            {
              st->dx = 1;
              st->dy = 0;
            }
        }

      now = sdk->get_ticks_ms();
      step_period = (st->score >= 12) ? 260U :
                    (st->score >= 6)  ? 310U : 360U;

      if (!st->paused && !st->game_over &&
          (now - last_step_ms) >= step_period)
        {
          int nx = st->sx[0] + st->dx;
          int ny = st->sy[0] + st->dy;
          bool hit = (nx < 0 || nx >= GRID_W || ny < 0 || ny >= GRID_H);
          bool hud_changed = false;

          last_step_ms = now;

          for (int i = 0; !hit && i < st->len - 1; i++)
            {
              if (st->sx[i] == nx && st->sy[i] == ny)
                {
                  hit = true;
                }
            }

          if (hit)
            {
              st->game_over = true;
              hud_changed   = true;
            }
          else
            {
              bool ate = (nx == st->food_x && ny == st->food_y);
              if (ate && st->len < MAX_LEN)
                {
                  st->len++;
                  st->score++;
                  if (st->score > st->hi_score)
                    {
                      st->hi_score = st->score;
                      sdk->settings_set_int("snake_hi", st->hi_score);
                    }

                  hud_changed = true;
                }

              for (int i = st->len - 1; i > 0; i--)
                {
                  st->sx[i] = st->sx[i - 1];
                  st->sy[i] = st->sy[i - 1];
                }

              st->sx[0] = (int16_t)nx;
              st->sy[0] = (int16_t)ny;

              if (ate)
                {
                  snake_place_food(st);
                }
            }

          if (hud_changed)
            {
              snake_draw_hud(ctx, sdk, st);
            }

          snake_draw_board(ctx, sdk, st);
          sdk->gfx_flush_rect(ctx->gfx, 16, hud_changed ? 64 : 156,
                              448, hud_changed ? 632 : 540);
        }

      sdk->sleep_ms(25U);
    }
}

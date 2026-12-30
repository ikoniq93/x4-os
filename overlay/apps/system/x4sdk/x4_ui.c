#include <nuttx/config.h>

#include <stdio.h>
#include <string.h>

#include <x4sdk/x4_ui.h>

void x4_ui_draw_chrome(struct x4_gfx_s *gfx, const char *title,
                       const struct x4_ui_status_s *status,
                       const struct x4_ui_hint_s *hints, int hint_count)
{
  char pct_str[16];
  int rx;

  x4_gfx_clear(gfx, X4_COLOR_WHITE);

  /* Top status bar (50px black bar + crisp accent rule) */

  x4_gfx_fill_rect(gfx, 0, 0, X4_UI_WIDTH, 50, X4_COLOR_BLACK);
  x4_gfx_hline(gfx, 0, 52, X4_UI_WIDTH, X4_COLOR_BLACK);
  x4_gfx_font_text_max(gfx, 16, 13, 224, X4_FONT_LG, title, X4_COLOR_WHITE);

  if (status != NULL)
    {
      rx = X4_UI_WIDTH - 16;
      x4_gfx_battery(gfx, rx - 31, 17, status->bat_pct,
                     status->usb_conn, X4_COLOR_WHITE, X4_COLOR_BLACK);
      rx -= 39;

      snprintf(pct_str, sizeof(pct_str), "%u%%", status->bat_pct);
      x4_gfx_font_right(gfx, rx, 17, X4_FONT_SM, pct_str, X4_COLOR_WHITE);
      rx -= x4_gfx_text_width(X4_FONT_SM, pct_str) + 10;

      if (status->wifi_conn)
        {
          int pw = x4_gfx_text_width(X4_FONT_SM, "WIFI") + 16;
          x4_gfx_pill(gfx, rx - pw, 14, X4_FONT_SM, "WIFI",
                      true, X4_COLOR_WHITE);
          rx -= pw + 8;
        }
      else if (status->wifi_ok)
        {
          int pw = x4_gfx_text_width(X4_FONT_SM, "WIFI") + 16;
          x4_gfx_pill(gfx, rx - pw, 14, X4_FONT_SM, "WIFI",
                      false, X4_COLOR_WHITE);
          rx -= pw + 8;
        }

      {
        const char *sd_tag = status->sd_mounted ? "SD" : "NO SD";
        int pw = x4_gfx_text_width(X4_FONT_SM, sd_tag) + 16;
        x4_gfx_pill(gfx, rx - pw, 14, X4_FONT_SM, sd_tag,
                    status->sd_mounted, X4_COLOR_WHITE);
      }
    }

  /* Bottom keycap hint bar (y = 750..799) */

  x4_gfx_fill_rect(gfx, 0, 750, X4_UI_WIDTH, 2, X4_COLOR_BLACK);
  if (hints != NULL && hint_count > 0)
    {
      int total_w = 0;
      for (int i = 0; i < hint_count; i++)
        {
          total_w += x4_gfx_text_width(X4_FONT_SM, hints[i].key) + 16;
          total_w += 6 + x4_gfx_text_width(X4_FONT_SM, hints[i].label);
          if (i + 1 < hint_count)
            {
              total_w += 16;
            }
        }

      int hx = (X4_UI_WIDTH - total_w) / 2;
      if (hx < 10)
        {
          hx = 10;
        }

      for (int i = 0; i < hint_count; i++)
        {
          int pw = x4_gfx_pill(gfx, hx, 764, X4_FONT_SM,
                               hints[i].key, true, X4_COLOR_BLACK);
          hx += pw + 6;
          hx = x4_gfx_font_text(gfx, hx, 768, X4_FONT_SM,
                                hints[i].label, X4_COLOR_BLACK);
          hx += 16;
        }
    }
}

void x4_ui_draw_card(struct x4_gfx_s *gfx, int x, int y, int w, int h,
                     const char *header_title, const char *header_right)
{
  x4_gfx_draw_rrect(gfx, x, y, w, h, 10, 2, X4_COLOR_BLACK);

  if (header_title != NULL && header_title[0] != '\0')
    {
      int tw = x4_gfx_text_width(X4_FONT_SM, header_title) + 12;
      x4_gfx_fill_gray(gfx, x + 2, y + 2, w - 4, 26, 1);
      x4_gfx_hline(gfx, x + 2, y + 28, w - 4, X4_COLOR_BLACK);
      x4_gfx_fill_rect(gfx, x + 8, y + 5, tw, 20, X4_COLOR_WHITE);
      x4_gfx_font_text(gfx, x + 12, y + 8, X4_FONT_SM, header_title,
                       X4_COLOR_BLACK);

      if (header_right != NULL && header_right[0] != '\0')
        {
          int rw = x4_gfx_text_width(X4_FONT_MONO, header_right) + 12;
          x4_gfx_fill_rect(gfx, x + w - 8 - rw, y + 5, rw, 20,
                           X4_COLOR_WHITE);
          x4_gfx_font_right(gfx, x + w - 12, y + 8, X4_FONT_MONO,
                            header_right, X4_COLOR_BLACK);
        }
    }
}

void x4_ui_draw_kv_row(struct x4_gfx_s *gfx, int y,
                       const char *key, const char *val, bool divider)
{
  x4_gfx_font_text(gfx, 28, y, X4_FONT_MD, key, X4_COLOR_BLACK);
  x4_gfx_font_right(gfx, X4_UI_WIDTH - 28, y + 2, X4_FONT_MONO, val,
                    X4_COLOR_BLACK);
  if (divider)
    {
      x4_gfx_hline_dotted(gfx, 28, y + 29, X4_UI_WIDTH - 56, X4_COLOR_BLACK);
    }
}

void x4_ui_draw_scrollbar(struct x4_gfx_s *gfx, int x, int y, int h,
                          int total, int vis, int scroll)
{
  int thumb_h;
  int thumb_y;

  if (total <= vis || total <= 0)
    {
      return;
    }

  x4_gfx_fill_gray(gfx, x, y, 6, h, 1);
  x4_gfx_draw_rect(gfx, x, y, 6, h, X4_COLOR_BLACK);

  thumb_h = (h * vis) / total;
  if (thumb_h < 20)
    {
      thumb_h = 20;
    }

  if (thumb_h > h)
    {
      thumb_h = h;
    }

  thumb_y = y;
  if (total > vis)
    {
      thumb_y = y + ((h - thumb_h) * scroll) / (total - vis);
    }

  x4_gfx_fill_rect(gfx, x + 1, thumb_y, 4, thumb_h, X4_COLOR_BLACK);
}

void x4_ui_draw_list_card(struct x4_gfx_s *gfx, int x, int y, int w, int h,
                          int icon24_id, const char *title,
                          const char *subtitle, const char *right_badge,
                          bool selected)
{
  const uint8_t fg = selected ? X4_COLOR_WHITE : X4_COLOR_BLACK;
  int text_x = x + 16;
  int max_w  = w - 56;

  if (selected)
    {
      x4_gfx_fill_rrect(gfx, x, y, w, h, 10, X4_COLOR_BLACK);
    }
  else
    {
      x4_gfx_draw_rrect(gfx, x, y, w, h, 10, 2, X4_COLOR_BLACK);
    }

  if (icon24_id >= 0)
    {
      const int box_y = y + (h - 44) / 2;
      if (selected)
        {
          x4_gfx_fill_rrect(gfx, x + 14, box_y, 44, 44, 8, X4_COLOR_WHITE);
        }
      else
        {
          x4_gfx_draw_rrect(gfx, x + 14, box_y, 44, 44, 8, 2, X4_COLOR_BLACK);
        }

      x4_gfx_icon24(gfx, x + 24, box_y + 10, icon24_id, X4_COLOR_BLACK);
      text_x = x + 72;
      max_w  = w - 110;
    }

  if (right_badge != NULL && right_badge[0] != '\0')
    {
      int bw = x4_gfx_text_width(X4_FONT_SM, right_badge) + 16;
      x4_gfx_pill(gfx, x + w - 14 - bw, y + (h - 24) / 2, X4_FONT_SM,
                  right_badge, false, fg);
      max_w -= bw;
    }
  else
    {
      x4_gfx_font_right(gfx, x + w - 14, y + (h - 24) / 2, X4_FONT_LG,
                        ">", fg);
    }

  if (subtitle != NULL && subtitle[0] != '\0')
    {
      x4_gfx_font_text_max(gfx, text_x, y + (h / 2) - 22, max_w,
                           X4_FONT_MD, title, fg);
      x4_gfx_font_text_max(gfx, text_x, y + (h / 2) + 4, max_w + 16,
                           X4_FONT_SM, subtitle, fg);
    }
  else
    {
      x4_gfx_font_text_max(gfx, text_x, y + (h - 20) / 2, max_w,
                           X4_FONT_MD, title, fg);
    }
}

void x4_ui_show_toast(struct x4_gfx_s *gfx, const char *title,
                      const char *message)
{
  const int bx = 48;
  const int by = 320;
  const int bw = X4_UI_WIDTH - 96;
  const int bh = 124;

  x4_gfx_fill_rrect(gfx, bx + 4, by + 4, bw, bh, 12, X4_COLOR_BLACK);
  x4_gfx_fill_rrect(gfx, bx, by, bw, bh, 12, X4_COLOR_WHITE);
  x4_gfx_draw_rrect(gfx, bx, by, bw, bh, 12, 2, X4_COLOR_BLACK);

  if (title != NULL && title[0] != '\0')
    {
      x4_gfx_font_center(gfx, X4_UI_WIDTH / 2, by + 26, X4_FONT_LG,
                         title, X4_COLOR_BLACK);
    }

  if (message != NULL && message[0] != '\0')
    {
      x4_gfx_font_center(gfx, X4_UI_WIDTH / 2, by + 72, X4_FONT_MD,
                         message, X4_COLOR_BLACK);
    }

  x4_gfx_flush_rect(gfx, bx, by, bw + 6, bh + 6);
}

/* ==========================================================================
 * On-Screen Keyboard (OSK) Widget
 * ==========================================================================
 */

#define X4_OSK_CHAR_ROWS   5
#define X4_OSK_CHAR_COLS   10
#define X4_OSK_ACTION_ROW  5
#define X4_OSK_ACTION_COLS 5

static const char g_osk_layers[3][X4_OSK_CHAR_ROWS][X4_OSK_CHAR_COLS + 1] =
{
  /* Layer 0: Lowercase + digits + common Wi-Fi symbols */
  {
    "1234567890",
    "qwertyuiop",
    "asdfghjkl-",
    "zxcvbnm_.!",
    "@#$%&*+?/:"
  },

  /* Layer 1: Uppercase + digits + common Wi-Fi symbols */
  {
    "1234567890",
    "QWERTYUIOP",
    "ASDFGHJKL-",
    "ZXCVBNM_.!",
    "@#$%&*+?/:"
  },

  /* Layer 2: Complete printable ASCII punctuation & symbols */
  {
    "!@#$%^&*()",
    "-_=+[]{}\\|",
    ";:'\",.<>/?",
    "`~@#$%&*_!",
    "1234567890"
  }
};

static uint8_t x4_osk_char_to_action_col(uint8_t char_col)
{
  if (char_col <= 1)
    {
      return 0; /* SHIFT / LAYER */
    }
  else if (char_col <= 4)
    {
      return 1; /* SPACE */
    }
  else if (char_col <= 6)
    {
      return 2; /* BKSP */
    }
  else if (char_col == 7)
    {
      return 3; /* SHOW/HIDE or CLEAR */
    }

  return 4;     /* SUBMIT (JOIN / DONE) */
}

static uint8_t x4_osk_action_to_char_col(uint8_t action_col)
{
  static const uint8_t map[X4_OSK_ACTION_COLS] =
    {
      0, 3, 5, 7, 9
    };

  return (action_col < X4_OSK_ACTION_COLS) ? map[action_col] : 9;
}

static void x4_osk_append_char(struct x4_ui_osk_s *osk, char ch)
{
  if (osk->len < osk->max_len)
    {
      osk->text[osk->len++] = ch;
      osk->text[osk->len]   = '\0';
      osk->notice[0]        = '\0';
    }
  else
    {
      snprintf(osk->notice, sizeof(osk->notice),
               "Maximum length (%u chars) reached",
               (unsigned int)osk->max_len);
    }
}

void x4_ui_osk_init(struct x4_ui_osk_s *osk, const char *title,
                    const char *prompt, const char *submit_label,
                    const char *initial_text, size_t max_len,
                    size_t min_len, uint32_t flags)
{
  if (osk == NULL)
    {
      return;
    }

  memset(osk, 0, sizeof(*osk));

  if (max_len == 0 || max_len > X4_OSK_MAX_TEXT)
    {
      max_len = X4_OSK_MAX_TEXT;
    }

  if (min_len > max_len)
    {
      min_len = max_len;
    }

  osk->max_len = max_len;
  osk->min_len = min_len;
  osk->flags   = flags;
  osk->result  = X4_OSK_ACTIVE;

  snprintf(osk->title, sizeof(osk->title), "%s",
           (title != NULL && title[0] != '\0') ? title : "Text Input");
  snprintf(osk->prompt, sizeof(osk->prompt), "%s",
           (prompt != NULL) ? prompt : "");
  snprintf(osk->submit_label, sizeof(osk->submit_label), "%s",
           (submit_label != NULL && submit_label[0] != '\0') ?
           submit_label : "DONE");

  if (initial_text != NULL && initial_text[0] != '\0')
    {
      strncpy(osk->text, initial_text, osk->max_len);
      osk->text[osk->max_len] = '\0';
      osk->len = strlen(osk->text);
    }

  if ((flags & X4_OSK_FLAG_START_SUBMIT) != 0)
    {
      osk->row       = X4_OSK_ACTION_ROW;
      osk->col       = 4;
      osk->saved_col = 9;
    }
  else
    {
      osk->row       = 1; /* Start on 'q' */
      osk->col       = 0;
      osk->saved_col = 0;
    }
}

void x4_ui_osk_render(struct x4_gfx_s *gfx,
                      const struct x4_ui_status_s *status,
                      const struct x4_ui_osk_s *osk)
{
  static const struct x4_ui_hint_s hints[] =
    {
      { "D-PAD", "Move" },
      { "OK",    "Key" },
      { "BACK",  "Del" },
      { "HOLD",  "Exit" }
    };
  static const char * const layer_names[3] =
    {
      "abc (Lower)",
      "ABC (Upper)",
      "#+= (Symbols)"
    };
  static const char * const next_layer_keys[3] =
    {
      "ABC",
      "#+=",
      "abc"
    };
  static const int action_x[X4_OSK_ACTION_COLS] =
    {
      17, 105, 221, 301, 381
    };
  static const int action_w[X4_OSK_ACTION_COLS] =
    {
      82, 110, 74, 74, 82
    };
  const bool is_pw = (osk->flags & X4_OSK_FLAG_PASSWORD) != 0;
  char count_hdr[24];
  char disp_buf[40];
  char info_line[72];

  if (gfx == NULL || osk == NULL)
    {
      return;
    }

  x4_ui_draw_chrome(gfx, osk->title, status, hints, 4);

  /* Top input card (y = 64..226) */

  snprintf(count_hdr, sizeof(count_hdr), "%u/%u",
           (unsigned int)osk->len, (unsigned int)osk->max_len);
  x4_ui_draw_card(gfx, 16, 64, X4_UI_WIDTH - 32, 162,
                  is_pw ? "PASSKEY" : "INPUT", count_hdr);

  if (osk->prompt[0] != '\0')
    {
      x4_gfx_font_text_max(gfx, 28, 100, X4_UI_WIDTH - 56, X4_FONT_MD,
                           osk->prompt, X4_COLOR_BLACK);
    }

  /* Framed text entry field (x = 28, y = 128, w = 424, h = 52) */

  x4_gfx_fill_rrect(gfx, 28, 128, X4_UI_WIDTH - 56, 52, 8, X4_COLOR_WHITE);
  x4_gfx_draw_rrect(gfx, 28, 128, X4_UI_WIDTH - 56, 52, 8, 2, X4_COLOR_BLACK);

  if (osk->len == 0)
    {
      const char *ph = (osk->min_len > 0) ?
                       "Enter characters below..." :
                       "Empty (select keys below)...";
      x4_gfx_fill_rect(gfx, 40, 143, 3, 22, X4_COLOR_BLACK);
      x4_gfx_font_text(gfx, 48, 147, X4_FONT_SM, ph, X4_COLOR_BLACK);
    }
  else
    {
      /* Keep up to 34 trailing chars visible in the 400px inner box */

      const size_t max_vis = 34;
      const size_t start = (osk->len > max_vis) ? (osk->len - max_vis) : 0;
      size_t out_idx = 0;

      if (start > 0)
        {
          disp_buf[out_idx++] = '<';
        }

      for (size_t i = start; i < osk->len && out_idx + 1 < sizeof(disp_buf);
           i++)
        {
          if (is_pw && !osk->show_plain && (i + 1 < osk->len))
            {
              disp_buf[out_idx++] = '*';
            }
          else
            {
              disp_buf[out_idx++] = osk->text[i];
            }
        }

      disp_buf[out_idx] = '\0';

      int cur_x = x4_gfx_font_text(gfx, 40, 147, X4_FONT_MONO,
                                   disp_buf, X4_COLOR_BLACK);
      if (cur_x > X4_UI_WIDTH - 42)
        {
          cur_x = X4_UI_WIDTH - 42;
        }

      x4_gfx_fill_rect(gfx, cur_x + 2, 143, 8, 22, X4_COLOR_BLACK);
    }

  if (osk->notice[0] != '\0')
    {
      x4_gfx_font_text_max(gfx, 28, 192, X4_UI_WIDTH - 56, X4_FONT_SM,
                           osk->notice, X4_COLOR_BLACK);
    }
  else
    {
      if (is_pw)
        {
          snprintf(info_line, sizeof(info_line),
                   "Keys: %s  |  %s  |  Min %u chars",
                   layer_names[osk->layer % 3],
                   osk->show_plain ? "Plaintext" : "Masked",
                   (unsigned int)osk->min_len);
        }
      else
        {
          snprintf(info_line, sizeof(info_line), "Keys: %s",
                   layer_names[osk->layer % 3]);
        }

      x4_gfx_font_text_max(gfx, 28, 192, X4_UI_WIDTH - 56, X4_FONT_SM,
                           info_line, X4_COLOR_BLACK);
    }

  /* 5x10 character grid (y = 242..614) */

  for (uint8_t r = 0; r < X4_OSK_CHAR_ROWS; r++)
    {
      const int ky = 242 + r * 76;
      const int kh = 68;

      for (uint8_t c = 0; c < X4_OSK_CHAR_COLS; c++)
        {
          const int kx = 17 + c * 45;
          const int kw = 41;
          const bool sel = (osk->row == r && osk->col == c);
          char key_str[2];

          key_str[0] = g_osk_layers[osk->layer % 3][r][c];
          key_str[1] = '\0';

          if (sel)
            {
              x4_gfx_fill_rrect(gfx, kx, ky, kw, kh, 8, X4_COLOR_BLACK);
              x4_gfx_font_center(gfx, kx + kw / 2, ky + 22, X4_FONT_LG,
                                 key_str, X4_COLOR_WHITE);
            }
          else
            {
              x4_gfx_draw_rrect(gfx, kx, ky, kw, kh, 8, 2, X4_COLOR_BLACK);
              x4_gfx_font_center(gfx, kx + kw / 2, ky + 24, X4_FONT_MD,
                                 key_str, X4_COLOR_BLACK);
            }
        }
    }

  /* Bottom 5-button action bar (y = 636..712) */

  for (uint8_t c = 0; c < X4_OSK_ACTION_COLS; c++)
    {
      const int kx = action_x[c];
      const int ky = 636;
      const int kw = action_w[c];
      const int kh = 72;
      const bool sel = (osk->row == X4_OSK_ACTION_ROW && osk->col == c);
      const char *label;

      if (c == 0)
        {
          label = next_layer_keys[osk->layer % 3];
        }
      else if (c == 1)
        {
          label = "SPACE";
        }
      else if (c == 2)
        {
          label = "BKSP";
        }
      else if (c == 3)
        {
          label = is_pw ? (osk->show_plain ? "HIDE" : "SHOW") : "CLEAR";
        }
      else
        {
          label = osk->submit_label;
        }

      if (sel)
        {
          x4_gfx_fill_rrect(gfx, kx, ky, kw, kh, 10, X4_COLOR_BLACK);
          x4_gfx_font_center(gfx, kx + kw / 2, ky + 26, X4_FONT_MD,
                             label, X4_COLOR_WHITE);
        }
      else
        {
          if (c == 4)
            {
              /* Subtle halftone fill on primary submit key */

              x4_gfx_fill_gray(gfx, kx + 2, ky + 2, kw - 4, kh - 4, 1);
              x4_gfx_fill_rect(gfx, kx + 10, ky + 21, kw - 20, 30,
                               X4_COLOR_WHITE);
              x4_gfx_draw_rrect(gfx, kx, ky, kw, kh, 10, 3, X4_COLOR_BLACK);
            }
          else
            {
              x4_gfx_draw_rrect(gfx, kx, ky, kw, kh, 10, 2, X4_COLOR_BLACK);
            }

          x4_gfx_font_center(gfx, kx + kw / 2, ky + 26, X4_FONT_SM,
                             label, X4_COLOR_BLACK);
        }
    }
}

bool x4_ui_osk_event(struct x4_ui_osk_s *osk,
                     const struct x4_input_event_s *evt)
{
  const bool is_step = (evt != NULL) &&
                       (evt->type == X4_EVT_PRESS ||
                        evt->type == X4_EVT_REPEAT);

  if (osk == NULL || evt == NULL || osk->result != X4_OSK_ACTIVE)
    {
      return false;
    }

  if (evt->button == X4_BTN_BACK)
    {
      if (evt->type == X4_EVT_LONG_PRESS)
        {
          osk->result = X4_OSK_CANCELLED;
          return true;
        }

      if (evt->type == X4_EVT_PRESS)
        {
          if (osk->len > 0)
            {
              osk->text[--osk->len] = '\0';
              osk->notice[0]        = '\0';
            }
          else
            {
              osk->result = X4_OSK_CANCELLED;
            }

          return true;
        }

      return false;
    }

  if (evt->button == X4_BTN_LEFT && is_step)
    {
      if (osk->row == X4_OSK_ACTION_ROW)
        {
          osk->col = (osk->col + X4_OSK_ACTION_COLS - 1) %
                     X4_OSK_ACTION_COLS;
          osk->saved_col = x4_osk_action_to_char_col(osk->col);
        }
      else
        {
          osk->col = (osk->col + X4_OSK_CHAR_COLS - 1) % X4_OSK_CHAR_COLS;
          osk->saved_col = osk->col;
        }

      return true;
    }

  if (evt->button == X4_BTN_RIGHT && is_step)
    {
      if (osk->row == X4_OSK_ACTION_ROW)
        {
          osk->col = (osk->col + 1) % X4_OSK_ACTION_COLS;
          osk->saved_col = x4_osk_action_to_char_col(osk->col);
        }
      else
        {
          osk->col = (osk->col + 1) % X4_OSK_CHAR_COLS;
          osk->saved_col = osk->col;
        }

      return true;
    }

  if (evt->button == X4_BTN_UP && is_step)
    {
      if (osk->row == X4_OSK_ACTION_ROW)
        {
          osk->row = X4_OSK_CHAR_ROWS - 1;
          osk->col = (osk->saved_col < X4_OSK_CHAR_COLS) ?
                     osk->saved_col : 0;
        }
      else if (osk->row == 0)
        {
          osk->saved_col = osk->col;
          osk->row       = X4_OSK_ACTION_ROW;
          osk->col       = x4_osk_char_to_action_col(osk->saved_col);
        }
      else
        {
          osk->row--;
        }

      return true;
    }

  if (evt->button == X4_BTN_DOWN && is_step)
    {
      if (osk->row == X4_OSK_ACTION_ROW)
        {
          osk->row = 0;
          osk->col = (osk->saved_col < X4_OSK_CHAR_COLS) ?
                     osk->saved_col : 0;
        }
      else if (osk->row + 1 == X4_OSK_CHAR_ROWS)
        {
          osk->saved_col = osk->col;
          osk->row       = X4_OSK_ACTION_ROW;
          osk->col       = x4_osk_char_to_action_col(osk->saved_col);
        }
      else
        {
          osk->row++;
        }

      return true;
    }

  if (evt->button == X4_BTN_CONFIRM && evt->type == X4_EVT_PRESS)
    {
      if (osk->row < X4_OSK_CHAR_ROWS)
        {
          char ch = g_osk_layers[osk->layer % 3][osk->row][osk->col];
          x4_osk_append_char(osk, ch);
          return true;
        }

      /* Action row */

      if (osk->col == 0)
        {
          osk->layer = (osk->layer + 1) % 3;
          return true;
        }
      else if (osk->col == 1)
        {
          x4_osk_append_char(osk, ' ');
          return true;
        }
      else if (osk->col == 2)
        {
          if (osk->len > 0)
            {
              osk->text[--osk->len] = '\0';
              osk->notice[0]        = '\0';
            }

          return true;
        }
      else if (osk->col == 3)
        {
          if ((osk->flags & X4_OSK_FLAG_PASSWORD) != 0)
            {
              osk->show_plain = !osk->show_plain;
            }
          else
            {
              osk->len       = 0;
              osk->text[0]   = '\0';
              osk->notice[0] = '\0';
            }

          return true;
        }
      else if (osk->col == 4)
        {
          if (osk->len < osk->min_len)
            {
              snprintf(osk->notice, sizeof(osk->notice),
                       "Need at least %u characters",
                       (unsigned int)osk->min_len);
              return true;
            }

          osk->result = X4_OSK_SUBMITTED;
          return true;
        }
    }

  return false;
}

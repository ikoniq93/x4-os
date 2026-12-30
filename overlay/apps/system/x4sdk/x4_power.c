#include <nuttx/config.h>

#include <stdio.h>
#include <sys/boardctl.h>
#include <unistd.h>

#include <arch/board/board.h>

#include <x4sdk/x4_power.h>
#include <x4sdk/x4_ui.h>

void x4_power_draw_lockscreen(struct x4_gfx_s *gfx,
                              const struct x4_telemetry_s *tel,
                              bool sd_mounted, uint32_t sd_free_mb,
                              bool deep_hibernate)
{
  char bat_line[64];
  char sd_line[64];
  const char *mode_tag = deep_hibernate ? "DEEP HIBERNATE" : "SLEEP MODE";
  const char *wake_msg = "Press Power Button to Wake";
  int tag_w;
  int wake_w;
  uint8_t bat_pct = (tel != NULL) ? tel->bat_pct : 0;
  int32_t bat_mv  = (tel != NULL) ? tel->bat_mv : 0;
  bool usb_conn   = (tel != NULL) ? tel->usb_conn : false;

  x4_gfx_clear(gfx, X4_COLOR_WHITE);

  x4_gfx_draw_rrect(gfx, 20, 24, X4_UI_WIDTH - 40, X4_UI_HEIGHT - 48,
                    14, 2, X4_COLOR_BLACK);
  x4_gfx_fill_gray(gfx, 26, 30, X4_UI_WIDTH - 52, X4_UI_HEIGHT - 60, 1);

  x4_gfx_fill_rrect(gfx, 52, 196, X4_UI_WIDTH - 104, 388, 14, X4_COLOR_WHITE);
  x4_gfx_draw_rrect(gfx, 52, 196, X4_UI_WIDTH - 104, 388, 14, 2,
                    X4_COLOR_BLACK);

  x4_gfx_fill_rrect(gfx, (X4_UI_WIDTH - 64) / 2, 228, 64, 64, 14,
                    X4_COLOR_BLACK);
  x4_gfx_icon24(gfx, (X4_UI_WIDTH - 24) / 2, 248, X4_ICON_DISPLAY,
                X4_COLOR_WHITE);

  x4_gfx_font_center(gfx, X4_UI_WIDTH / 2, 314, X4_FONT_LG,
                     "XTEINK  X4  OS", X4_COLOR_BLACK);

  tag_w = x4_gfx_text_width(X4_FONT_SM, mode_tag) + 16;
  x4_gfx_pill(gfx, (X4_UI_WIDTH - tag_w) / 2, 352, X4_FONT_SM,
              mode_tag, true, X4_COLOR_BLACK);

  x4_gfx_hline_dotted(gfx, 84, 396, X4_UI_WIDTH - 168, X4_COLOR_BLACK);

  snprintf(bat_line, sizeof(bat_line), "Battery %u%% (%ld mV)%s",
           bat_pct, (long)bat_mv, usb_conn ? "  [USB]" : "");
  x4_gfx_font_center(gfx, X4_UI_WIDTH / 2, 418, X4_FONT_MD,
                     bat_line, X4_COLOR_BLACK);

  if (sd_mounted)
    {
      snprintf(sd_line, sizeof(sd_line),
               "MicroSD Ready (%lu MB Free)  |  Radio Off",
               (unsigned long)sd_free_mb);
    }
  else
    {
      snprintf(sd_line, sizeof(sd_line),
               "E-Ink Panel Hibernated  |  Radio Off");
    }

  x4_gfx_font_center(gfx, X4_UI_WIDTH / 2, 454, X4_FONT_SM,
                     sd_line, X4_COLOR_BLACK);

  wake_w = x4_gfx_text_width(X4_FONT_MD, wake_msg) + 20;
  x4_gfx_pill(gfx, (X4_UI_WIDTH - wake_w) / 2, 508, X4_FONT_MD,
              wake_msg, false, X4_COLOR_BLACK);
}

void x4_power_enter_sleep(struct x4_gfx_s *gfx,
                          struct x4_input_s *input,
                          struct x4_hw_status_s *hw,
                          bool deep_hibernate)
{
  const bool was_wifi_up   = (hw != NULL) ? hw->wifi_up : false;
  const bool was_wifi_conn = (hw != NULL) ? hw->wifi_conn : false;
  const bool sd_mounted    = (hw != NULL) ? hw->sd_mounted : false;
  const uint32_t sd_free   = (hw != NULL) ? hw->sd_free_mb : 0;

  if (input != NULL)
    {
      x4_input_sample_all(input);
    }

  sync();

  if (was_wifi_up || was_wifi_conn)
    {
      printf("[PM] Stopping wlan0 radio before sleep...\n");
      x4_hw_wifi_set_power(false);
    }

  if (gfx != NULL)
    {
      x4_power_draw_lockscreen(gfx, (input != NULL) ? &input->tel : NULL,
                               sd_mounted, sd_free, deep_hibernate);
      x4_gfx_flush(gfx, true);
      x4_gfx_set_power(gfx, false);
    }

  printf("[PM] Entering %s (press Power on GPIO3 to wake)...\n",
         deep_hibernate ? "deep hibernate" : "light sleep");
  fflush(stdout);

#ifdef CONFIG_BOARDCTL_IOCTL
  boardctl(BOARDIOC_USER + (deep_hibernate ?
                            X4_PM_CMD_DEEP_SLEEP : X4_PM_CMD_LIGHT_SLEEP),
           0);
#endif

  printf("[PM] Woke from sleep, restoring display...\n");
  fflush(stdout);
  if (gfx != NULL)
    {
      x4_gfx_set_power(gfx, true);
      x4_ui_show_toast(gfx, "Waking X4 OS",
                       was_wifi_conn ? "Restoring display & Wi-Fi..."
                                     : "Restoring workspace...");
    }

  if (input != NULL)
    {
      x4_input_reset_state(input);
      x4_input_sample_all(input);
    }

  if (was_wifi_conn)
    {
      char ssid[36];
      char pass[68];
      char status[64];
      if (x4_hw_wifi_load_creds(ssid, sizeof(ssid), pass, sizeof(pass)))
        {
          printf("[PM] Reconnecting Wi-Fi STA...\n");
          x4_hw_wifi_auto_connect(status, sizeof(status));
        }
      else if (was_wifi_up)
        {
          x4_hw_wifi_set_power(true);
        }
    }
  else if (was_wifi_up)
    {
      x4_hw_wifi_set_power(true);
    }
}

void x4_power_reboot(void)
{
#ifdef CONFIG_BOARDCTL_RESET
  sync();
  boardctl(BOARDIOC_RESET, 0);
#endif
}

#include <nuttx/config.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <sched.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

#ifdef CONFIG_EXAMPLES_X4_LAUNCHER_SPAWN_NSH
#  include "nshlib/nshlib.h"
#endif

#include <x4sdk/x4_sdk.h>
#include "x4_applets_builtin.h"

#define X4_MAX_SD_ENTRIES  32
#define X4_MAX_EXT_APPS    16
#define X4_VIEW_BUF_SIZE   2048
#define X4_NXDIAG_BUF_SIZE 640
#define X4_LOOP_TICK_MS    25

enum x4_screen_e
{
  SCR_HOME = 0,
  SCR_APPLETS,
  SCR_HWID,
  SCR_DIAG,
  SCR_FILES,
  SCR_FILE_VIEW,
  SCR_FW_LOADER,
  SCR_WIFI,
  SCR_DISPLAY_TEST,
  SCR_POWER
};

struct x4_sd_entry_s
{
  char     name[64];
  bool     is_dir;
  uint32_t size;
};

struct x4_launcher_s
{
  struct x4_gfx_s        gfx;
  struct x4_input_s      input;
  struct x4_hw_status_s  hw;
  struct x4_app_ctx_s    ctx;

  enum x4_screen_e       screen;
  int                    menu_sel;
  int                    applet_sel;
  int                    power_sel;
  int                    autosleep_idx; /* 0=Off, 1=3m, 2=5m, 3=10m */

  /* On-demand allocated screen buffers (0 B RAM when on SCR_HOME) */

  struct x4_sd_entry_s  *sd_entries;
  int                    sd_count;
  int                    sd_sel;
  int                    sd_dir_errno;
  char                   sd_status[64];
  char                   sd_path[128];

  char                  *view_buf;
  char                   view_title[64];
  int                    view_scroll;
  bool                   view_wrap_mode;

  struct x4_wifi_ap_s   *wifi_aps;
  int                    wifi_count;
  int                    wifi_sel;
  char                   wifi_status[64];

  char                  *nxdiag_buf;

  struct x4_extapp_meta_s *ext_apps;
  int                      ext_app_count;

  struct x4_fw_info_s      fw_info;
  char                     fw_path[192];
  char                     fw_name[64];
  char                     fw_err[96];
  int                      fw_sel;
  bool                     fw_confirm_install;
};

static const uint32_t g_autosleep_presets_ms[4] =
{
  0,
  3UL * 60UL * 1000UL,
  5UL * 60UL * 1000UL,
  10UL * 60UL * 1000UL
};

static const char * const g_autosleep_labels[4] =
{
  "Off",
  "3 min",
  "5 min",
  "10 min"
};

#ifdef CONFIG_EXAMPLES_X4_LAUNCHER_SPAWN_NSH
static int x4_nsh_task(int argc, FAR char *argv[])
{
  (void)argc;
  (void)argv;
  nsh_initialize();
#  ifdef CONFIG_NSH_CONSOLE
  return nsh_consolemain(0, NULL);
#  else
  return 0;
#  endif
}
#endif

static void x4_free_screen_buffers(struct x4_launcher_s *app)
{
  free(app->sd_entries);
  app->sd_entries = NULL;

  free(app->view_buf);
  app->view_buf = NULL;

  free(app->wifi_aps);
  app->wifi_aps = NULL;

  free(app->nxdiag_buf);
  app->nxdiag_buf = NULL;

  free(app->ext_apps);
  app->ext_apps = NULL;
  app->ext_app_count = 0;
}

static bool x4_name_has_ext(const char *name, const char *ext)
{
  size_t nlen = strlen(name);
  size_t elen = strlen(ext);

  return (nlen > elen) && (strcasecmp(name + nlen - elen, ext) == 0);
}

static void x4_refresh_applets(struct x4_launcher_s *app)
{
  x4_hw_probe_sd(&app->hw.mmcsd_node_ok, &app->hw.sd_mounted,
                 &app->hw.sd_errno, &app->hw.sd_total_mb,
                 &app->hw.sd_free_mb);

  if (app->ext_apps == NULL)
    {
      app->ext_apps = (struct x4_extapp_meta_s *)
        calloc(X4_MAX_EXT_APPS, sizeof(struct x4_extapp_meta_s));
    }

  if (app->ext_apps != NULL)
    {
      app->ext_app_count =
        x4_loader_discover_apps(app->ext_apps, X4_MAX_EXT_APPS);
    }
  else
    {
      app->ext_app_count = 0;
    }

  {
    int total = g_x4_builtin_applet_count + app->ext_app_count;
    if (total > 0 && app->applet_sel >= total)
      {
        app->applet_sel = total - 1;
      }
    else if (total == 0)
      {
        app->applet_sel = 0;
      }
  }
}

static void x4_read_nxdiag(struct x4_launcher_s *app)
{
  int fd;
  ssize_t n;

  if (app->nxdiag_buf == NULL)
    {
      app->nxdiag_buf = (char *)malloc(X4_NXDIAG_BUF_SIZE);
      if (app->nxdiag_buf == NULL)
        {
          return;
        }
    }

  fd = open("/dev/nxdiag", O_RDONLY);
  if (fd < 0)
    {
      snprintf(app->nxdiag_buf, X4_NXDIAG_BUF_SIZE,
               "/dev/nxdiag unavailable (%d)", errno);
      return;
    }

  n = read(fd, app->nxdiag_buf, X4_NXDIAG_BUF_SIZE - 1);
  close(fd);
  if (n > 0)
    {
      app->nxdiag_buf[n] = '\0';
    }
  else
    {
      strcpy(app->nxdiag_buf, "No nxdiag data");
    }
}

static void x4_load_sd_dir(struct x4_launcher_s *app, const char *path)
{
  DIR *dir;
  struct dirent *ent;

  if (app->sd_entries == NULL)
    {
      app->sd_entries = (struct x4_sd_entry_s *)
        calloc(X4_MAX_SD_ENTRIES, sizeof(struct x4_sd_entry_s));
      if (app->sd_entries == NULL)
        {
          snprintf(app->sd_status, sizeof(app->sd_status), "Out of memory");
          return;
        }
    }

  strncpy(app->sd_path, path, sizeof(app->sd_path) - 1);
  app->sd_path[sizeof(app->sd_path) - 1] = '\0';
  app->sd_count     = 0;
  app->sd_sel       = 0;
  app->sd_dir_errno = 0;
  app->sd_status[0] = '\0';

  x4_hw_reset_sd_probe();
  x4_hw_probe_sd(&app->hw.mmcsd_node_ok, &app->hw.sd_mounted,
                 &app->hw.sd_errno, &app->hw.sd_total_mb,
                 &app->hw.sd_free_mb);
  if (!app->hw.sd_mounted)
    {
      printf("[SD] load_dir(%s): not mounted (node=%d errno=%d)\n",
             app->sd_path, app->hw.mmcsd_node_ok ? 1 : 0, app->hw.sd_errno);
      return;
    }

  dir = opendir(app->sd_path);
  if (dir == NULL)
    {
      app->sd_dir_errno = errno;
      snprintf(app->sd_status, sizeof(app->sd_status),
               "opendir failed: errno=%d (%s)",
               app->sd_dir_errno, strerror(app->sd_dir_errno));
      return;
    }

  while ((ent = readdir(dir)) != NULL && app->sd_count < X4_MAX_SD_ENTRIES)
    {
      struct stat st;
      char full[192];
      struct x4_sd_entry_s *dst;

      if (ent->d_name[0] == '.')
        {
          continue;
        }

      dst = &app->sd_entries[app->sd_count];
      strncpy(dst->name, ent->d_name, sizeof(dst->name) - 1);
      dst->name[sizeof(dst->name) - 1] = '\0';
      dst->is_dir = DIRENT_ISDIRECTORY(ent->d_type);
      dst->size   = 0;

      snprintf(full, sizeof(full), "%s/%s", app->sd_path, ent->d_name);
      if (stat(full, &st) == 0)
        {
          dst->is_dir = S_ISDIR(st.st_mode);
          dst->size   = dst->is_dir ? 0 : (uint32_t)st.st_size;
        }

      app->sd_count++;
    }

  closedir(dir);
}

static bool x4_open_sd_file(struct x4_launcher_s *app,
                            const struct x4_sd_entry_s *ent)
{
  char full[192];
  int fd;
  ssize_t n;

  snprintf(full, sizeof(full), "%s/%s", app->sd_path, ent->name);

  /* Direct launch of MicroSD .x4app packages from File Browser */

  if (x4_name_has_ext(ent->name, ".x4app"))
    {
      char err_msg[80];
      char cur_dir[128];

      snprintf(cur_dir, sizeof(cur_dir), "%s", app->sd_path);
      x4_ui_show_toast(&app->gfx, "Launching App", ent->name);

      free(app->view_buf);
      app->view_buf = NULL;

      if (x4_loader_run_app(&app->ctx, full, err_msg, sizeof(err_msg)) < 0 &&
          err_msg[0] != '\0')
        {
          x4_ui_show_toast(&app->gfx, "App Launch Error", err_msg);
          usleep(1100000);
        }

      x4_app_refresh_hw(&app->ctx);
      x4_load_sd_dir(app, cur_dir);
      return true;
    }

  /* Open ESP32-C3 .bin files in the Dual-Mode Firmware Loader */

  if (x4_name_has_ext(ent->name, ".bin"))
    {
      snprintf(app->fw_path, sizeof(app->fw_path), "%s", full);
      snprintf(app->fw_name, sizeof(app->fw_name), "%s", ent->name);
      app->fw_err[0]          = '\0';
      app->fw_confirm_install = false;

      x4_ui_show_toast(&app->gfx, "Firmware Inspector",
                       "Verifying ESP32-C3 image & checksum...");
      x4_loader_inspect_firmware(full, &app->fw_info);
      app->fw_sel = app->fw_info.can_chainload ? 0 :
                    (app->fw_info.can_install_inplace ? 1 : 2);
      app->screen = SCR_FW_LOADER;
      return false;
    }

  if (app->view_buf == NULL)
    {
      app->view_buf = (char *)malloc(X4_VIEW_BUF_SIZE);
      if (app->view_buf == NULL)
        {
          return false;
        }
    }

  strncpy(app->view_title, ent->name, sizeof(app->view_title) - 1);
  app->view_title[sizeof(app->view_title) - 1] = '\0';

  snprintf(full, sizeof(full), "%s/%s", app->sd_path, ent->name);
  fd = open(full, O_RDONLY);
  if (fd < 0)
    {
      snprintf(app->view_buf, X4_VIEW_BUF_SIZE,
               "Failed to open file: %d", errno);
    }
  else
    {
      n = read(fd, app->view_buf, X4_VIEW_BUF_SIZE - 1);
      close(fd);
      if (n < 0)
        {
          snprintf(app->view_buf, X4_VIEW_BUF_SIZE, "Read error: %d", errno);
        }
      else
        {
          app->view_buf[n] = '\0';
          if (n == 0)
            {
              strcpy(app->view_buf, "(Empty file)");
            }
        }
    }

  app->view_scroll = 0;
  app->screen      = SCR_FILE_VIEW;
  return false;
}

static void x4_draw_header(struct x4_launcher_s *app, const char *title,
                           const struct x4_ui_hint_s *hints, int hint_count)
{
  struct x4_ui_status_s st;

  x4_app_get_ui_status(&app->ctx, &st);
  x4_ui_draw_chrome(&app->gfx, title, &st, hints, hint_count);
}

static void x4_render_home(struct x4_launcher_s *app)
{
  static const struct x4_ui_hint_s hints[] =
    {
      { "UP/DN", "Select" },
      { "OK",    "Open" },
      { "RIGHT", "Applets" },
      { "PWR",   "Sleep" }
    };
  static const char *labels[6] =
    {
      "Hardware Identification",
      "Live Diagnostics & Self-Test",
      "MicroSD File Browser",
      "Wi-Fi Network & DHCP",
      "E-Paper Display Calibration",
      "Power & Sleep"
    };
  char sub_sd[56];
  char sub_wifi[56];
  const char *subs[6];
  char m_wifi[24];
  char m_sd[24];
  char m_pwr[24];
  char m_sys[24];

  if (app->hw.sd_mounted)
    {
      snprintf(sub_sd, sizeof(sub_sd), "/mnt/sd  |  %lu / %lu MB free",
               (unsigned long)app->hw.sd_free_mb,
               (unsigned long)app->hw.sd_total_mb);
    }
  else
    {
      snprintf(sub_sd, sizeof(sub_sd), "/mnt/sd  |  %s",
               app->hw.mmcsd_node_ok ? "No FAT32 card mounted" :
               "Slot unavailable");
    }

  if (app->hw.wifi_conn)
    {
      snprintf(sub_wifi, sizeof(sub_wifi), "%.18s  |  IP %s",
               app->hw.wifi_ssid[0] ? app->hw.wifi_ssid : "Connected",
               app->hw.wifi_ip);
    }
  else
    {
      snprintf(sub_wifi, sizeof(sub_wifi), "wlan0 %s  |  2.4 GHz STA + DHCP",
               app->hw.wifi_up ? "Active" : "Standby");
    }

  subs[0] = "ESP32-C3 RISC-V  |  Bus & Device Tree";
  subs[1] = "ADC Ladders, Battery, GPIO & SPI2 Test";
  subs[2] = sub_sd;
  subs[3] = sub_wifi;
  subs[4] = "SSD1677 800x480  |  Grayscale & Acuity";
  subs[5] = "Sleep Mode, Deep Hibernate & Reboot";

  x4_draw_header(app, "X4 OS  NuttX", hints, 4);

  /* Top 2x2 System Telemetry Summary Card (y = 64..174) */

  x4_ui_draw_card(&app->gfx, 16, 64, X4_UI_WIDTH - 32, 110,
                  "SYSTEM OVERVIEW", "RIGHT: APPLETS");
  x4_gfx_vline(&app->gfx, 240, 96, 72, X4_COLOR_BLACK);
  x4_gfx_hline_dotted(&app->gfx, 26, 133, X4_UI_WIDTH - 52, X4_COLOR_BLACK);

  snprintf(m_wifi, sizeof(m_wifi), "%s",
           app->hw.wifi_conn ? app->hw.wifi_ip :
           (app->hw.wifi_up ? "UP / Idle" : "Ready"));
  if (app->hw.sd_mounted)
    {
      snprintf(m_sd, sizeof(m_sd), "%luMB Free",
               (unsigned long)app->hw.sd_free_mb);
    }
  else
    {
      snprintf(m_sd, sizeof(m_sd), "No Card");
    }

  snprintf(m_pwr, sizeof(m_pwr), "%ld mV", (long)app->input.tel.bat_mv);
  if (app->hw.temp_ok)
    {
      snprintf(m_sys, sizeof(m_sys), "%ld.%ldC %luK",
               (long)(app->hw.temp_dc / 10),
               labs((long)(app->hw.temp_dc % 10)),
               (unsigned long)app->hw.mem_free_kb);
    }
  else
    {
      snprintf(m_sys, sizeof(m_sys), "%lu KB",
               (unsigned long)app->hw.mem_free_kb);
    }

  x4_gfx_font_text(&app->gfx, 28, 104, X4_FONT_SM, "Wi-Fi", X4_COLOR_BLACK);
  x4_gfx_font_right(&app->gfx, 228, 104, X4_FONT_MONO, m_wifi, X4_COLOR_BLACK);

  x4_gfx_font_text(&app->gfx, 252, 104, X4_FONT_SM, "Storage", X4_COLOR_BLACK);
  x4_gfx_font_right(&app->gfx, 452, 104, X4_FONT_MONO, m_sd, X4_COLOR_BLACK);

  x4_gfx_font_text(&app->gfx, 28, 144, X4_FONT_SM, "Battery", X4_COLOR_BLACK);
  x4_gfx_font_right(&app->gfx, 228, 144, X4_FONT_MONO, m_pwr, X4_COLOR_BLACK);

  x4_gfx_font_text(&app->gfx, 252, 144, X4_FONT_SM, "Sys/RAM", X4_COLOR_BLACK);
  x4_gfx_font_right(&app->gfx, 452, 144, X4_FONT_MONO, m_sys, X4_COLOR_BLACK);

  /* 6 Core System Cards */

  for (int i = 0; i < 6; i++)
    {
      x4_ui_draw_list_card(&app->gfx, 16, 188 + i * 91,
                           X4_UI_WIDTH - 32, 81, i,
                           labels[i], subs[i], NULL,
                           i == app->menu_sel);
    }
}

static void x4_render_applets(struct x4_launcher_s *app)
{
  static const struct x4_ui_hint_s hints[] =
    {
      { "UP/DN", "Select" },
      { "OK",    "Launch" },
      { "RIGHT", "Rescan SD" },
      { "BACK",  "Home" }
    };
  const int max_vis = 6;
  const int total = g_x4_builtin_applet_count + app->ext_app_count;
  const int start = (total > 0) ? ((app->applet_sel / max_vis) * max_vis) : 0;
  const int card_w = (total > max_vis) ? (X4_UI_WIDTH - 44) :
                                         (X4_UI_WIDTH - 32);
  char count_badge[32];

  x4_draw_header(app, "X4 Applets", hints, 4);

  snprintf(count_badge, sizeof(count_badge), "%d BUILT-IN + %d SD",
           g_x4_builtin_applet_count, app->ext_app_count);
  x4_ui_draw_card(&app->gfx, 16, 64, X4_UI_WIDTH - 32, 92,
                  "APPLET & MICROSD APP HOST", count_badge);
  x4_gfx_font_text(&app->gfx, 28, 104, X4_FONT_SM,
                   "Auto-discovers /mnt/sd/apps/*.x4app & /data/apps/*.x4app",
                   X4_COLOR_BLACK);
  x4_gfx_font_text(&app->gfx, 28, 126, X4_FONT_MONO,
                   app->ext_app_count > 0 ?
                   "Press OK to run  |  RIGHT rescans MicroSD card" :
                   "No .x4app on SD yet (copy to /mnt/sd/apps/)",
                   X4_COLOR_BLACK);

  for (int i = 0; i < max_vis && (start + i) < total; i++)
    {
      int idx = start + i;

      if (idx < g_x4_builtin_applet_count)
        {
          const struct x4_applet_s *ap = g_x4_builtin_applets[idx];
          x4_ui_draw_list_card(&app->gfx, 16, 174 + i * 94,
                               card_w, 82,
                               ap->icon_id, ap->name, ap->subtitle,
                               "BUILT-IN", idx == app->applet_sel);
        }
      else if (app->ext_apps != NULL)
        {
          const struct x4_extapp_meta_s *ext =
            &app->ext_apps[idx - g_x4_builtin_applet_count];
          x4_ui_draw_list_card(&app->gfx, 16, 174 + i * 94,
                               card_w, 82,
                               ext->icon_id, ext->name, ext->subtitle,
                               ext->on_internal_flash ? "FLASH" : "SD APP",
                               idx == app->applet_sel);
        }
    }

  if (total > max_vis)
    {
      x4_ui_draw_scrollbar(&app->gfx, X4_UI_WIDTH - 20, 174, 554,
                           total, max_vis, start);
    }
}

static void x4_render_hwid(struct x4_launcher_s *app)
{
  static const struct x4_ui_hint_s hints[] =
    {
      { "OK",   "Rescan" },
      { "BACK", "Home" },
      { "PWR",  "Clean" }
    };
  struct utsname uts;
  struct stat st;
  char buf[64];
  char mac_str[24];
  int mem_used_pct = 0;
  int y;

  x4_draw_header(app, "Hardware ID", hints, 3);

  x4_gfx_draw_rrect(&app->gfx, 16, 64, 218, 76, 8, 2, X4_COLOR_BLACK);
  x4_gfx_font_text(&app->gfx, 28, 74, X4_FONT_SM, "KERNEL / ARCH",
                   X4_COLOR_BLACK);
  if (uname(&uts) == 0)
    {
      snprintf(buf, sizeof(buf), "%s (%s)", uts.sysname, uts.machine);
      x4_gfx_font_text_max(&app->gfx, 28, 96, 194, X4_FONT_MD, buf,
                           X4_COLOR_BLACK);
      x4_gfx_font_text_max(&app->gfx, 28, 118, 194, X4_FONT_MONO,
                           uts.release, X4_COLOR_BLACK);
    }

  x4_gfx_draw_rrect(&app->gfx, 246, 64, 218, 76, 8, 2, X4_COLOR_BLACK);
  x4_gfx_font_text(&app->gfx, 258, 74, X4_FONT_SM, "HEAP FREE / TOTAL",
                   X4_COLOR_BLACK);
  snprintf(buf, sizeof(buf), "%lu / %lu KB",
           (unsigned long)app->hw.mem_free_kb,
           (unsigned long)app->hw.mem_total_kb);
  x4_gfx_font_text(&app->gfx, 258, 96, X4_FONT_MONO, buf, X4_COLOR_BLACK);
  if (app->hw.mem_total_kb > 0)
    {
      uint32_t used = (app->hw.mem_total_kb > app->hw.mem_free_kb) ?
                      (app->hw.mem_total_kb - app->hw.mem_free_kb) : 0;
      mem_used_pct = (int)((used * 100UL) / app->hw.mem_total_kb);
    }

  x4_gfx_progress_bar(&app->gfx, 258, 118, 194, 12, mem_used_pct,
                      X4_COLOR_BLACK);

  x4_gfx_draw_rrect(&app->gfx, 16, 152, X4_UI_WIDTH - 32, 262, 8, 2,
                    X4_COLOR_BLACK);
  y = 166;
  x4_ui_draw_kv_row(&app->gfx, y, "Display (/dev/fb0)",
                    app->hw.fb_ok ? "800x480 Y1 OK" : "MISSING", true);
  y += 41;
  x4_ui_draw_kv_row(&app->gfx, y, "MicroSD (/dev/mmcsd0)",
                    app->hw.mmcsd_node_ok ? "SPI2 READY" : "MISSING", true);
  y += 41;
  x4_ui_draw_kv_row(&app->gfx, y, "ADC1 (/dev/adc0)",
                    stat("/dev/adc0", &st) == 0 ? "CH0..CH2 OK" : "MISSING",
                    true);
  y += 41;
  x4_ui_draw_kv_row(&app->gfx, y, "GPIO (/dev/gpio0-1)",
                    stat("/dev/gpio0", &st) == 0 ? "PWR + USB OK" : "MISSING",
                    true);
  y += 41;
  x4_ui_draw_kv_row(&app->gfx, y, "Temp (/dev/temp)",
                    app->hw.temp_ok ? "INTERNAL OK" : "MISSING", true);
  y += 41;
  snprintf(mac_str, sizeof(mac_str), "%02x:%02x:%02x:%02x:%02x:%02x",
           app->hw.wifi_mac[0], app->hw.wifi_mac[1], app->hw.wifi_mac[2],
           app->hw.wifi_mac[3], app->hw.wifi_mac[4], app->hw.wifi_mac[5]);
  x4_ui_draw_kv_row(&app->gfx, y, "Wi-Fi MAC (wlan0)",
                    app->hw.wifi_ok ? mac_str : "UNAVAILABLE", false);

  x4_ui_draw_card(&app->gfx, 16, 426, X4_UI_WIDTH - 32, 310,
                  "ESP32-C3 /DEV/NXDIAG", NULL);
  if (app->nxdiag_buf != NULL)
    {
      x4_gfx_text_wrap(&app->gfx, 28, 466, X4_UI_WIDTH - 56, 260,
                       X4_FONT_MONO, app->nxdiag_buf, 0, NULL,
                       X4_COLOR_BLACK);
    }
}

static void x4_render_diag(struct x4_launcher_s *app)
{
  static const struct x4_ui_hint_s hints[] =
    {
      { "OK",    "Self-Test" },
      { "UP/DN", "Resample" },
      { "BACK",  "Home" }
    };
  const struct x4_telemetry_s *tel = &app->input.tel;
  char val[52];
  int adc1_pct;
  int adc2_pct;
  int y;

  x4_draw_header(app, "Live Diagnostics", hints, 3);

  x4_gfx_draw_rrect(&app->gfx, 16, 62, X4_UI_WIDTH - 32, 194, 8, 2,
                    X4_COLOR_BLACK);

  snprintf(val, sizeof(val), "%" PRId32 " mV (%u%%)",
           tel->bat_mv, tel->bat_pct);
  x4_gfx_font_text(&app->gfx, 28, 74, X4_FONT_MD, "Battery EMA (CH0)",
                   X4_COLOR_BLACK);
  x4_gfx_font_right(&app->gfx, X4_UI_WIDTH - 28, 76, X4_FONT_MONO, val,
                    X4_COLOR_BLACK);
  x4_gfx_progress_bar(&app->gfx, 28, 98, X4_UI_WIDTH - 56, 12,
                      tel->bat_pct, X4_COLOR_BLACK);

  adc1_pct = (app->input.adc1_idle_mv > 0) ?
             (int)((tel->adc1_mv * 100L) / app->input.adc1_idle_mv) : 0;
  snprintf(val, sizeof(val), "%" PRId32 " / %" PRId32 " mV",
           tel->adc1_mv, app->input.adc1_idle_mv);
  x4_gfx_font_text(&app->gfx, 28, 124, X4_FONT_MD, "Ladder ADC1 (CH1)",
                   X4_COLOR_BLACK);
  x4_gfx_font_right(&app->gfx, X4_UI_WIDTH - 28, 126, X4_FONT_MONO, val,
                    X4_COLOR_BLACK);
  x4_gfx_progress_bar(&app->gfx, 28, 148, X4_UI_WIDTH - 56, 12,
                      adc1_pct, X4_COLOR_BLACK);

  adc2_pct = (app->input.adc2_idle_mv > 0) ?
             (int)((tel->adc2_mv * 100L) / app->input.adc2_idle_mv) : 0;
  snprintf(val, sizeof(val), "%" PRId32 " / %" PRId32 " mV",
           tel->adc2_mv, app->input.adc2_idle_mv);
  x4_gfx_font_text(&app->gfx, 28, 174, X4_FONT_MD, "Ladder ADC2 (CH2)",
                   X4_COLOR_BLACK);
  x4_gfx_font_right(&app->gfx, X4_UI_WIDTH - 28, 176, X4_FONT_MONO, val,
                    X4_COLOR_BLACK);
  x4_gfx_progress_bar(&app->gfx, 28, 198, X4_UI_WIDTH - 56, 12,
                      adc2_pct, X4_COLOR_BLACK);

  snprintf(val, sizeof(val), "PWR:%s   USB 5V:%s",
           tel->pwr_down ? "LOW" : "HIGH",
           tel->usb_conn ? "PLUGGED" : "UNPLUGGED");
  x4_gfx_font_text(&app->gfx, 28, 224, X4_FONT_SM, val, X4_COLOR_BLACK);

  x4_gfx_draw_rrect(&app->gfx, 16, 268, X4_UI_WIDTH - 32, 224, 8, 2,
                    X4_COLOR_BLACK);
  y = 282;

  if (app->hw.temp_ok)
    {
      snprintf(val, sizeof(val), "%ld.%ld C",
               (long)(app->hw.temp_dc / 10),
               labs((long)(app->hw.temp_dc % 10)));
    }
  else
    {
      snprintf(val, sizeof(val), "N/A");
    }

  x4_ui_draw_kv_row(&app->gfx, y, "SoC Temperature", val, true);
  y += 42;

  if (app->hw.sd_mounted)
    {
      snprintf(val, sizeof(val), "%lu / %lu MB",
               (unsigned long)app->hw.sd_free_mb,
               (unsigned long)app->hw.sd_total_mb);
    }
  else
    {
      snprintf(val, sizeof(val), "Unmounted (%d)", app->hw.sd_errno);
    }

  x4_ui_draw_kv_row(&app->gfx, y, "MicroSD FAT32", val, true);
  y += 42;

  snprintf(val, sizeof(val), "%s (%s)",
           app->hw.wifi_conn ? "LINKED" :
           (app->hw.wifi_up ? "UP" : "DOWN"),
           app->hw.wifi_ip);
  x4_ui_draw_kv_row(&app->gfx, y, "Wi-Fi Radio", val, true);
  y += 42;

  snprintf(val, sizeof(val), "%lu/%lu KB | %s",
           (unsigned long)app->hw.mem_free_kb,
           (unsigned long)app->hw.mem_total_kb,
           app->hw.uptime_str);
  x4_ui_draw_kv_row(&app->gfx, y, "Free Heap / Up", val, false);

  x4_ui_draw_card(&app->gfx, 16, 504, X4_UI_WIDTH - 32, 232,
                  "HARDWARE SELF-TEST",
                  app->hw.selftest_ran ?
                  (app->hw.selftest_pass ? "PASS" : "CHECK") : "READY");

  if (app->hw.selftest_ran)
    {
      x4_gfx_font_text_max(&app->gfx, 28, 548, X4_UI_WIDTH - 56,
                           X4_FONT_MONO, app->hw.selftest_summary,
                           X4_COLOR_BLACK);
      x4_gfx_font_text_max(&app->gfx, 28, 578, X4_UI_WIDTH - 56,
                           X4_FONT_SM, app->hw.selftest_detail,
                           X4_COLOR_BLACK);
      x4_gfx_font_text(&app->gfx, 28, 624, X4_FONT_SM,
                       "Snapshot exported to /tmp/x4_state.txt",
                       X4_COLOR_BLACK);
    }
  else
    {
      x4_gfx_font_text(&app->gfx, 28, 554, X4_FONT_MD,
                       "Press OK to run bus & MicroSD R/W test",
                       X4_COLOR_BLACK);
      x4_gfx_font_text(&app->gfx, 28, 588, X4_FONT_SM,
                       "Verifies GPIO, ADC1 CH0-2, SPI2 EPD, FAT32 & wlan0",
                       X4_COLOR_BLACK);
    }
}

static void x4_render_files(struct x4_launcher_s *app)
{
  static const struct x4_ui_hint_s hints[] =
    {
      { "UP/DN", "Select" },
      { "OK",    "Open / Retry" },
      { "BACK",  "Up / Home" }
    };
  const int max_vis = 11;
  char badge[32];

  x4_draw_header(app, "MicroSD Browser", hints, 3);

  if (app->hw.sd_mounted)
    {
      snprintf(badge, sizeof(badge), "%luMB FREE",
               (unsigned long)app->hw.sd_free_mb);
    }
  else
    {
      snprintf(badge, sizeof(badge), "OFFLINE");
    }

  x4_ui_draw_card(&app->gfx, 16, 64, X4_UI_WIDTH - 32, 56, NULL, NULL);
  x4_gfx_icon16(&app->gfx, 28, 84, X4_MINI_FOLDER, X4_COLOR_BLACK);
  x4_gfx_font_text_max(&app->gfx, 52, 82, 280, X4_FONT_MONO,
                       app->sd_path[0] ? app->sd_path : "/mnt/sd",
                       X4_COLOR_BLACK);
  x4_gfx_font_right(&app->gfx, X4_UI_WIDTH - 28, 84, X4_FONT_SM,
                    badge, X4_COLOR_BLACK);

  if (!app->hw.sd_mounted || app->sd_dir_errno != 0 || app->sd_count == 0)
    {
      const char *msg = !app->hw.sd_mounted ? "MicroSD Not Mounted" :
                        (app->sd_dir_errno != 0 ? "Directory Read Error" :
                         "Folder Is Empty");
      const char *sub = app->sd_status[0] ? app->sd_status :
                        "Insert FAT32 MicroSD and press OK to retry";

      x4_ui_draw_card(&app->gfx, 24, 184, X4_UI_WIDTH - 48, 176, NULL, NULL);
      x4_gfx_icon24(&app->gfx, 228, 208, X4_ICON_SD, X4_COLOR_BLACK);
      x4_gfx_font_center(&app->gfx, X4_UI_WIDTH / 2, 250, X4_FONT_LG,
                         msg, X4_COLOR_BLACK);
      x4_gfx_font_center(&app->gfx, X4_UI_WIDTH / 2, 294, X4_FONT_SM,
                         sub, X4_COLOR_BLACK);
      return;
    }

  int start = (app->sd_sel / max_vis) * max_vis;
  for (int i = 0; i < max_vis && (start + i) < app->sd_count; i++)
    {
      const int idx = start + i;
      const struct x4_sd_entry_s *e = &app->sd_entries[idx];
      const int y = 132 + i * 54;
      const bool sel = (idx == app->sd_sel);
      const uint8_t fg = sel ? X4_COLOR_WHITE : X4_COLOR_BLACK;
      const int row_w = (app->sd_count > max_vis) ?
                        (X4_UI_WIDTH - 44) : (X4_UI_WIDTH - 32);
      char sz[24];

      if (sel)
        {
          x4_gfx_fill_rrect(&app->gfx, 16, y, row_w, 48, 8, X4_COLOR_BLACK);
        }
      else
        {
          x4_gfx_hline_dotted(&app->gfx, 24, y + 50, row_w - 16,
                              X4_COLOR_BLACK);
        }

      x4_gfx_icon16(&app->gfx, 28, y + 16,
                    e->is_dir ? X4_MINI_FOLDER : X4_MINI_FILE, fg);
      x4_gfx_font_text_max(&app->gfx, 54, y + 14, row_w - 156, X4_FONT_MD,
                           e->name, fg);

      if (e->is_dir)
        {
          x4_gfx_pill(&app->gfx, 16 + row_w - 64, y + 12, X4_FONT_SM,
                      "DIR", false, fg);
        }
      else
        {
          if (x4_name_has_ext(e->name, ".x4app"))
            {
              x4_gfx_pill(&app->gfx, 16 + row_w - 72, y + 12, X4_FONT_SM,
                          "X4APP", false, fg);
            }
          else if (x4_name_has_ext(e->name, ".bin"))
            {
              x4_gfx_pill(&app->gfx, 16 + row_w - 64, y + 12, X4_FONT_SM,
                          "FW", false, fg);
            }
          else
            {
              if (e->size >= 1024)
                {
                  snprintf(sz, sizeof(sz), "%lu.%lu KB",
                           (unsigned long)(e->size / 1024),
                           (unsigned long)((e->size % 1024) * 10 / 1024));
                }
              else
                {
                  snprintf(sz, sizeof(sz), "%lu B", (unsigned long)e->size);
                }

              x4_gfx_font_right(&app->gfx, 16 + row_w - 14, y + 16,
                                X4_FONT_MONO, sz, fg);
            }
        }
    }

  x4_ui_draw_scrollbar(&app->gfx, X4_UI_WIDTH - 20, 132, 594,
                       app->sd_count, max_vis, start);
}

static void x4_render_file_view(struct x4_launcher_s *app)
{
  static const struct x4_ui_hint_s hints[] =
    {
      { "UP/DN", "Scroll" },
      { "LEFT",  "Wrap/Mono" },
      { "BACK",  "Files" }
    };
  const enum x4_font_id_e font =
    app->view_wrap_mode ? X4_FONT_MD : X4_FONT_MONO;
  const int vis_lines = app->view_wrap_mode ? 23 : 27;
  int total_lines = 0;
  char mode_hdr[32];

  x4_draw_header(app, app->view_title, hints, 3);

  if (app->view_buf != NULL)
    {
      x4_gfx_text_wrap(NULL, 28, 104, X4_UI_WIDTH - 68, 620,
                       font, app->view_buf, 0, &total_lines, X4_COLOR_BLACK);
    }

  if (app->view_scroll > total_lines - vis_lines)
    {
      app->view_scroll = total_lines - vis_lines;
    }

  if (app->view_scroll < 0)
    {
      app->view_scroll = 0;
    }

  snprintf(mode_hdr, sizeof(mode_hdr), "%s L%d/%d",
           app->view_wrap_mode ? "READER" : "MONO",
           app->view_scroll + 1, total_lines > 0 ? total_lines : 1);
  x4_ui_draw_card(&app->gfx, 16, 64, X4_UI_WIDTH - 32, 672,
                  app->view_title, mode_hdr);

  if (app->view_buf != NULL)
    {
      x4_gfx_text_wrap(&app->gfx, 28, 104, X4_UI_WIDTH - 68, 620,
                       font, app->view_buf, app->view_scroll,
                       NULL, X4_COLOR_BLACK);
    }

  x4_ui_draw_scrollbar(&app->gfx, X4_UI_WIDTH - 30, 102, 620,
                       total_lines, vis_lines, app->view_scroll);
}

static void x4_render_fw_loader(struct x4_launcher_s *app)
{
  static const struct x4_ui_hint_s hints[] =
    {
      { "UP/DN", "Select" },
      { "OK",    "Execute" },
      { "BACK",  "Cancel" }
    };
  const struct x4_fw_info_s *fw = &app->fw_info;
  char sz_str[40];
  char entry_str[40];

  x4_draw_header(app, "Firmware Loader", hints, 3);

  x4_ui_draw_card(&app->gfx, 16, 64, X4_UI_WIDTH - 32, 266,
                  "ESP32-C3 IMAGE INSPECTOR",
                  fw->valid ? "VERIFIED" : "INVALID");

  x4_ui_draw_kv_row(&app->gfx, 108, "File", app->fw_name, true);

  snprintf(sz_str, sizeof(sz_str), "%lu.%lu KB (%u segs)",
           (unsigned long)(fw->file_size / 1024U),
           (unsigned long)((fw->file_size % 1024U) * 10U / 1024U),
           (unsigned int)fw->segment_count);
  x4_ui_draw_kv_row(&app->gfx, 148, "Image Size", sz_str, true);

  x4_ui_draw_kv_row(&app->gfx, 188, "Format", fw->type_label, true);

  if (fw->valid)
    {
      snprintf(entry_str, sizeof(entry_str), "0x%08lX (+0x%lX)",
               (unsigned long)fw->entry_addr,
               (unsigned long)fw->app_offset_in_file);
    }
  else
    {
      snprintf(entry_str, sizeof(entry_str), "N/A (chip 0x%04X)",
               (unsigned int)fw->chip_id);
    }

  x4_ui_draw_kv_row(&app->gfx, 228, "Entry / App", entry_str, true);

  x4_gfx_font_text_max(&app->gfx, 28, 278, X4_UI_WIDTH - 56, X4_FONT_SM,
                       app->fw_err[0] ? app->fw_err : fw->note,
                       X4_COLOR_BLACK);
  x4_gfx_font_text(&app->gfx, 28, 302, X4_FONT_MONO,
                   "/data Wi-Fi & device settings @ 0x300000 stay intact",
                   X4_COLOR_BLACK);

  /* Action 0: Chainload in Slot B (0x400000) */

  x4_ui_draw_list_card(&app->gfx, 16, 350, X4_UI_WIDTH - 32, 108,
                       X4_ICON_CHIP,
                       "Chainload in Slot B (0x400000)",
                       fw->can_chainload ?
                       "Temporary boot; reset returns to X4 OS" :
                       "Unavailable for this .bin file",
                       fw->can_chainload ? "SAFE BOOT" : "N/A",
                       app->fw_sel == 0);

  /* Action 1: Brick-safe staged Install-in-Place (0x000000) */

  x4_ui_draw_list_card(&app->gfx, 16, 474, X4_UI_WIDTH - 32, 108,
                       X4_ICON_REBOOT,
                       app->fw_confirm_install ?
                       "CONFIRM: Replace Active OS @ 0x0?" :
                       "Install to Internal Flash (0x0000)",
                       app->fw_confirm_install ?
                       "Press OK again to stage, verify & flash 0x0000" :
                       (fw->can_install_inplace ?
                        "Staged & verified in Slot B before writing 0x0" :
                        "Locked (needs 0x0 bootable image <= 3 MB)"),
                       app->fw_confirm_install ? "PRESS OK" :
                       (fw->can_install_inplace ? "INSTALL" : "LOCKED"),
                       app->fw_sel == 1);

  /* Action 2: Cancel */

  x4_ui_draw_list_card(&app->gfx, 16, 598, X4_UI_WIDTH - 32, 92,
                       X4_ICON_SD,
                       "Cancel & Return to Files",
                       "Go back to MicroSD File Browser without changes",
                       "BACK",
                       app->fw_sel == 2);
}

static void x4_render_wifi(struct x4_launcher_s *app)
{
  static const struct x4_ui_hint_s hints[] =
    {
      { "OK",    "Connect" },
      { "LEFT",  "Auto/DHCP" },
      { "RIGHT", "Scan" },
      { "BACK",  "Home" }
    };
  const int max_vis = 10;
  const char *state_tag = app->hw.wifi_conn ? "CONNECTED" :
                          (app->hw.wifi_up ? "IDLE" : "OFF");

  x4_draw_header(app, "Wi-Fi & DHCP", hints, 4);

  x4_gfx_draw_rrect(&app->gfx, 16, 64, X4_UI_WIDTH - 32, 92, 8, 2,
                    X4_COLOR_BLACK);
  {
    int pw = x4_gfx_pill(&app->gfx, 28, 74, X4_FONT_SM, state_tag,
                         app->hw.wifi_conn, X4_COLOR_BLACK);
    x4_gfx_font_text_max(&app->gfx, 38 + pw, 76, 190, X4_FONT_MD,
                         app->hw.wifi_ssid[0] ? app->hw.wifi_ssid :
                         "No Active AP",
                         X4_COLOR_BLACK);
    x4_gfx_font_right(&app->gfx, X4_UI_WIDTH - 28, 78, X4_FONT_MONO,
                      app->hw.wifi_ip, X4_COLOR_BLACK);
  }

  x4_gfx_hline_dotted(&app->gfx, 28, 108, X4_UI_WIDTH - 56, X4_COLOR_BLACK);
  x4_gfx_font_text_max(&app->gfx, 28, 120, X4_UI_WIDTH - 56, X4_FONT_SM,
                       app->wifi_status[0] ? app->wifi_status :
                       "Select an AP and press OK to enter password & join",
                       X4_COLOR_BLACK);

  if (app->wifi_aps == NULL || app->wifi_count <= 0)
    {
      x4_ui_draw_card(&app->gfx, 24, 200, X4_UI_WIDTH - 48, 180, NULL, NULL);
      x4_gfx_icon24(&app->gfx, 228, 222, X4_ICON_WIFI, X4_COLOR_BLACK);
      x4_gfx_font_center(&app->gfx, X4_UI_WIDTH / 2, 264, X4_FONT_LG,
                         "No Networks Listed", X4_COLOR_BLACK);
      x4_gfx_font_center(&app->gfx, X4_UI_WIDTH / 2, 306, X4_FONT_MD,
                         "Press RIGHT or OK to scan 2.4 GHz APs",
                         X4_COLOR_BLACK);
      x4_gfx_font_center(&app->gfx, X4_UI_WIDTH / 2, 338, X4_FONT_SM,
                         "Press LEFT to auto-join saved Wi-Fi (/data)",
                         X4_COLOR_BLACK);
      return;
    }

  int start = (app->wifi_sel / max_vis) * max_vis;
  for (int i = 0; i < max_vis && (start + i) < app->wifi_count; i++)
    {
      const int idx = start + i;
      const struct x4_wifi_ap_s *ap = &app->wifi_aps[idx];
      const int y = 170 + i * 56;
      const bool sel = (idx == app->wifi_sel);
      const uint8_t fg = sel ? X4_COLOR_WHITE : X4_COLOR_BLACK;
      const uint8_t bg = sel ? X4_COLOR_BLACK : X4_COLOR_WHITE;
      const int row_w = (app->wifi_count > max_vis) ?
                        (X4_UI_WIDTH - 44) : (X4_UI_WIDTH - 32);
      char dbm[16];
      const char *sec = ap->encode ? "WPA" : "OPEN";
      int sec_w = x4_gfx_text_width(X4_FONT_SM, sec) + 16;

      if (sel)
        {
          x4_gfx_fill_rrect(&app->gfx, 16, y, row_w, 50, 8, X4_COLOR_BLACK);
        }
      else
        {
          x4_gfx_hline_dotted(&app->gfx, 24, y + 52, row_w - 16,
                              X4_COLOR_BLACK);
        }

      x4_gfx_signal_bars(&app->gfx, 28, y + 16, ap->rssi, fg, bg);
      x4_gfx_font_text_max(&app->gfx, 62, y + 15, row_w - 196, X4_FONT_MD,
                           ap->ssid, fg);

      snprintf(dbm, sizeof(dbm), "%lddBm", (long)ap->rssi);
      x4_gfx_font_right(&app->gfx, 16 + row_w - sec_w - 22, y + 17,
                        X4_FONT_MONO, dbm, fg);
      x4_gfx_pill(&app->gfx, 16 + row_w - sec_w - 12, y + 14, X4_FONT_SM,
                  sec, false, fg);
    }

  x4_ui_draw_scrollbar(&app->gfx, X4_UI_WIDTH - 20, 170, 554,
                       app->wifi_count, max_vis, start);
}

static void x4_render_display_test(struct x4_launcher_s *app)
{
  static const struct x4_ui_hint_s hints[] =
    {
      { "OK",   "Deep Clean" },
      { "BACK", "Home" },
      { "PWR",  "Fast Clean" }
    };

  x4_draw_header(app, "Display Calibration", hints, 3);

  x4_gfx_draw_rrect(&app->gfx, 16, 64, X4_UI_WIDTH - 32, 142, 8, 2,
                    X4_COLOR_BLACK);
  x4_gfx_font_text(&app->gfx, 28, 76, X4_FONT_MD,
                   "SSD1677 800x480  |  Vectorized 1-Bit & Halftone",
                   X4_COLOR_BLACK);

  x4_gfx_fill_rect(&app->gfx, 28, 108, 100, 62, X4_COLOR_BLACK);
  x4_gfx_font_center(&app->gfx, 78, 176, X4_FONT_SM, "100%", X4_COLOR_BLACK);

  x4_gfx_fill_gray(&app->gfx, 136, 108, 100, 62, 2);
  x4_gfx_draw_rect(&app->gfx, 136, 108, 100, 62, X4_COLOR_BLACK);
  x4_gfx_font_center(&app->gfx, 186, 176, X4_FONT_SM, "50%", X4_COLOR_BLACK);

  x4_gfx_fill_gray(&app->gfx, 244, 108, 100, 62, 1);
  x4_gfx_draw_rect(&app->gfx, 244, 108, 100, 62, X4_COLOR_BLACK);
  x4_gfx_font_center(&app->gfx, 294, 176, X4_FONT_SM, "25%", X4_COLOR_BLACK);

  x4_gfx_draw_rect(&app->gfx, 352, 108, 100, 62, X4_COLOR_BLACK);
  x4_gfx_font_center(&app->gfx, 402, 176, X4_FONT_SM, "0%", X4_COLOR_BLACK);

  for (int row = 0; row < 6; row++)
    {
      for (int col = 0; col < 11; col++)
        {
          const uint8_t c = ((row + col) & 1) ?
                            X4_COLOR_BLACK : X4_COLOR_WHITE;
          x4_gfx_fill_rect(&app->gfx, 20 + col * 40, 224 + row * 40,
                           40, 40, c);
        }
    }

  x4_gfx_draw_rect(&app->gfx, 20, 224, 440, 240, X4_COLOR_BLACK);

  x4_gfx_draw_rrect(&app->gfx, 16, 480, X4_UI_WIDTH - 32, 254, 8, 2,
                    X4_COLOR_BLACK);
  x4_gfx_font_text(&app->gfx, 28, 496, X4_FONT_LG,
                   "Heading Large (23px Bold)", X4_COLOR_BLACK);
  x4_gfx_font_text(&app->gfx, 28, 534, X4_FONT_MD,
                   "Card Title Medium (18px Bold)", X4_COLOR_BLACK);
  x4_gfx_font_text(&app->gfx, 28, 568, X4_FONT_SM,
                   "Subtitle & Body Small (14px Semibold)", X4_COLOR_BLACK);
  x4_gfx_font_text(&app->gfx, 28, 600, X4_FONT_MONO,
                   "Mono: 0123456789 ABCDEF 192.168.1.42", X4_COLOR_BLACK);

  x4_gfx_hline_dotted(&app->gfx, 28, 634, X4_UI_WIDTH - 56, X4_COLOR_BLACK);
  x4_gfx_font_text(&app->gfx, 28, 650, X4_FONT_SM,
                   "32-Bit Word Diff + Sub-Window Partial LUT @ 10 MHz",
                   X4_COLOR_BLACK);
  x4_gfx_progress_bar(&app->gfx, 28, 686, X4_UI_WIDTH - 56, 16, 72,
                      X4_COLOR_BLACK);
}

static void x4_render_power(struct x4_launcher_s *app)
{
  static const struct x4_ui_hint_s hints[] =
    {
      { "UP/DN", "Select" },
      { "L/R",   "Auto-Sleep" },
      { "OK",    "Confirm" },
      { "BACK",  "Home" }
    };
  static const char *titles[3] =
    {
      "Sleep Mode (Instant Wake)",
      "Deep Hibernate (Power Off)",
      "Restart X4 System"
    };
  static const char *descs[3] =
    {
      "Suspend to RAM, radio off & E-Ink sleep",
      "Ultra-low-power deep sleep; cold-boot wake",
      "Warm reset into NuttX OS via boardctl"
    };
  static const char *badges[3] =
    {
      "RESUME",
      "~10 uA",
      "REBOOT"
    };
  char pwr_line[64];
  char idle_tag[32];

  x4_draw_header(app, "Power & Sleep", hints, 4);

  snprintf(idle_tag, sizeof(idle_tag), "AUTO: %s",
           g_autosleep_labels[app->autosleep_idx]);
  x4_ui_draw_card(&app->gfx, 16, 64, X4_UI_WIDTH - 32, 122,
                  "BATTERY & IDLE AUTO-SLEEP", idle_tag);

  snprintf(pwr_line, sizeof(pwr_line), "%ld mV (%u%%)  |  %s",
           (long)app->input.tel.bat_mv, app->input.tel.bat_pct,
           app->input.tel.usb_conn ? "USB 5V Connected" : "On Battery");
  x4_gfx_font_text(&app->gfx, 28, 102, X4_FONT_MD, pwr_line, X4_COLOR_BLACK);
  x4_gfx_progress_bar(&app->gfx, 28, 132, X4_UI_WIDTH - 56, 12,
                      app->input.tel.bat_pct, X4_COLOR_BLACK);
  x4_gfx_font_text(&app->gfx, 28, 154, X4_FONT_SM,
                   "Hold Power (0.6s) anywhere to Sleep  |  L/R sets Auto-Sleep",
                   X4_COLOR_BLACK);

  for (int i = 0; i < 3; i++)
    {
      x4_ui_draw_list_card(&app->gfx, 16, 206 + i * 106,
                           X4_UI_WIDTH - 32, 92, -1,
                           titles[i], descs[i], badges[i],
                           i == app->power_sel);
    }
}

static void x4_render(struct x4_launcher_s *app, bool full)
{
  switch (app->screen)
    {
      case SCR_HOME:
        x4_render_home(app);
        break;
      case SCR_APPLETS:
        x4_render_applets(app);
        break;
      case SCR_HWID:
        x4_render_hwid(app);
        break;
      case SCR_DIAG:
        x4_render_diag(app);
        break;
      case SCR_FILES:
        x4_render_files(app);
        break;
      case SCR_FILE_VIEW:
        x4_render_file_view(app);
        break;
      case SCR_FW_LOADER:
        x4_render_fw_loader(app);
        break;
      case SCR_WIFI:
        x4_render_wifi(app);
        break;
      case SCR_DISPLAY_TEST:
        x4_render_display_test(app);
        break;
      case SCR_POWER:
        x4_render_power(app);
        break;
    }

  x4_gfx_flush(&app->gfx, full);
}

static void x4_do_wifi_scan(struct x4_launcher_s *app)
{
  if (app->wifi_aps == NULL)
    {
      app->wifi_aps = (struct x4_wifi_ap_s *)
        calloc(X4_MAX_WIFI_APS, sizeof(struct x4_wifi_ap_s));
      if (app->wifi_aps == NULL)
        {
          snprintf(app->wifi_status, sizeof(app->wifi_status),
                   "Out of memory");
          return;
        }
    }

  app->wifi_sel = 0;
  snprintf(app->wifi_status, sizeof(app->wifi_status), "Scanning 2.4 GHz...");
  x4_ui_show_toast(&app->gfx, "Wi-Fi Scanner", "Scanning 2.4 GHz APs...");
  x4_hw_wifi_scan(app->wifi_aps, X4_MAX_WIFI_APS,
                  &app->wifi_count, app->wifi_status,
                  sizeof(app->wifi_status));
  x4_app_refresh_hw(&app->ctx);
}

static void x4_return_home(struct x4_launcher_s *app)
{
  x4_free_screen_buffers(app);
  x4_app_refresh_hw(&app->ctx);
  app->screen = SCR_HOME;
}

int main(int argc, FAR char *argv[])
{
  struct x4_launcher_s *app;
  bool dirty = true;
  bool full  = true;

  (void)argc;
  (void)argv;

#ifdef CONFIG_EXAMPLES_X4_LAUNCHER_SPAWN_NSH
  task_create("nsh", CONFIG_SYSTEM_NSH_PRIORITY, CONFIG_SYSTEM_NSH_STACKSIZE,
              x4_nsh_task, NULL);
#endif

  app = (struct x4_launcher_s *)calloc(1, sizeof(*app));
  if (app == NULL)
    {
      printf("x4_launcher: out of memory\n");
      return -ENOMEM;
    }

  if (x4_gfx_open(&app->gfx) < 0)
    {
      printf("x4_launcher: failed to open /dev/fb0\n");
      free(app);
      return -ENODEV;
    }

  x4_input_open(&app->input);
  app->autosleep_idx = (int)x4_hw_settings_get_int("autosleep_idx", 2);
  if (app->autosleep_idx < 0 || app->autosleep_idx > 3)
    {
      app->autosleep_idx = 2;
    }

  app->view_wrap_mode    = (x4_hw_settings_get_int("reader_wrap", 1) != 0);
  app->ctx.gfx           = &app->gfx;
  app->ctx.input         = &app->input;
  app->ctx.hw            = &app->hw;
  app->ctx.idle_sleep_ms = g_autosleep_presets_ms[app->autosleep_idx];

  x4_app_refresh_hw(&app->ctx);
  x4_hw_print_report(&app->hw);

  x4_render(app, full);
  dirty = false;
  full  = false;

  {
    char ssid[36];
    char pass[68];

    if (x4_hw_wifi_load_creds(ssid, sizeof(ssid), pass, sizeof(pass)))
      {
        if (x4_hw_wifi_auto_connect(app->wifi_status,
                                    sizeof(app->wifi_status)) == 0)
          {
            x4_app_refresh_hw(&app->ctx);
            dirty = true;
          }
      }
  }

  for (; ; )
    {
      struct x4_input_event_s evt;
      bool is_step;
      uint32_t tick_ms;

      if (dirty)
        {
          x4_render(app, full);
          dirty = false;
          full  = false;
        }

      tick_ms = (app->input.held_btn == X4_BTN_NONE &&
                 app->input.idle_ms >= 1500U) ? 75U : X4_LOOP_TICK_MS;

      if (!x4_input_poll(&app->input, tick_ms, &evt))
        {
          if (app->ctx.idle_sleep_ms > 0 &&
              !app->input.tel.usb_conn &&
              app->input.idle_ms >= app->ctx.idle_sleep_ms)
            {
              x4_power_enter_sleep(&app->gfx, &app->input, &app->hw, false);
              if (app->screen == SCR_POWER)
                {
                  app->screen = SCR_HOME;
                }

              x4_app_refresh_hw(&app->ctx);
              dirty = true;
              full  = true;
              continue;
            }

          usleep(tick_ms * 1000U);
          continue;
        }

      if (evt.button == X4_BTN_POWER)
        {
          if (evt.type == X4_EVT_SHORT_TAP)
            {
              dirty = true;
              full  = true;
            }
          else if (evt.type == X4_EVT_LONG_PRESS)
            {
              x4_power_enter_sleep(&app->gfx, &app->input, &app->hw, false);
              if (app->screen == SCR_POWER)
                {
                  app->screen = SCR_HOME;
                }

              x4_app_refresh_hw(&app->ctx);
              dirty = true;
              full  = true;
            }

          continue;
        }

      is_step = (evt.type == X4_EVT_PRESS || evt.type == X4_EVT_REPEAT);

      if (app->screen == SCR_HOME)
        {
          if (evt.button == X4_BTN_UP && is_step)
            {
              app->menu_sel = (app->menu_sel + 5) % 6;
              dirty = true;
            }
          else if (evt.button == X4_BTN_DOWN && is_step)
            {
              app->menu_sel = (app->menu_sel + 1) % 6;
              dirty = true;
            }
          else if (evt.button == X4_BTN_RIGHT && evt.type == X4_EVT_PRESS)
            {
              app->applet_sel = 0;
              x4_refresh_applets(app);
              app->screen     = SCR_APPLETS;
              dirty = true;
            }
          else if (evt.button == X4_BTN_CONFIRM && evt.type == X4_EVT_PRESS)
            {
              if (app->menu_sel == 0)
                {
                  x4_app_refresh_hw(&app->ctx);
                  x4_read_nxdiag(app);
                  app->screen = SCR_HWID;
                }
              else if (app->menu_sel == 1)
                {
                  x4_app_refresh_hw(&app->ctx);
                  app->screen = SCR_DIAG;
                }
              else if (app->menu_sel == 2)
                {
                  app->sd_count     = 0;
                  app->sd_dir_errno = 0;
                  snprintf(app->sd_path, sizeof(app->sd_path), "/mnt/sd");
                  x4_ui_show_toast(&app->gfx, "MicroSD", "Reading /mnt/sd...");
                  app->screen = SCR_FILES;
                  x4_load_sd_dir(app, "/mnt/sd");
                }
              else if (app->menu_sel == 3)
                {
                  app->screen = SCR_WIFI;
                  x4_do_wifi_scan(app);
                }
              else if (app->menu_sel == 4)
                {
                  app->screen = SCR_DISPLAY_TEST;
                  full = true;
                }
              else if (app->menu_sel == 5)
                {
                  x4_input_sample_all(&app->input);
                  app->power_sel = 0;
                  app->screen    = SCR_POWER;
                }

              dirty = true;
            }
        }
      else if (app->screen == SCR_APPLETS)
        {
          int total_ap = g_x4_builtin_applet_count + app->ext_app_count;

          if ((evt.button == X4_BTN_BACK || evt.button == X4_BTN_LEFT) &&
              evt.type == X4_EVT_PRESS)
            {
              x4_return_home(app);
              dirty = true;
            }
          else if (evt.button == X4_BTN_RIGHT && evt.type == X4_EVT_PRESS)
            {
              x4_ui_show_toast(&app->gfx, "Applets",
                               "Scanning /mnt/sd/apps & /data/apps...");
              x4_hw_reset_sd_probe();
              x4_refresh_applets(app);
              dirty = true;
            }
          else if (evt.button == X4_BTN_UP && is_step && total_ap > 0)
            {
              app->applet_sel = (app->applet_sel + total_ap - 1) % total_ap;
              dirty = true;
            }
          else if (evt.button == X4_BTN_DOWN && is_step && total_ap > 0)
            {
              app->applet_sel = (app->applet_sel + 1) % total_ap;
              dirty = true;
            }
          else if (evt.button == X4_BTN_CONFIRM && evt.type == X4_EVT_PRESS &&
                   total_ap > 0)
            {
              if (app->applet_sel < g_x4_builtin_applet_count)
                {
                  x4_applet_run_hosted(&app->ctx,
                                       g_x4_builtin_applets[app->applet_sel]);
                }
              else if (app->ext_apps != NULL)
                {
                  char ext_path[160];
                  char err_msg[80];
                  int ext_idx = app->applet_sel - g_x4_builtin_applet_count;

                  snprintf(ext_path, sizeof(ext_path), "%s",
                           app->ext_apps[ext_idx].path);
                  x4_ui_show_toast(&app->gfx, "Launching App",
                                   app->ext_apps[ext_idx].name);
                  if (x4_loader_run_app(&app->ctx, ext_path,
                                        err_msg, sizeof(err_msg)) < 0 &&
                      err_msg[0] != '\0')
                    {
                      x4_ui_show_toast(&app->gfx, "App Launch Error",
                                       err_msg);
                      usleep(1100000);
                    }
                }

              x4_app_refresh_hw(&app->ctx);
              x4_refresh_applets(app);
              dirty = true;
              full  = true;
            }
        }
      else if (app->screen == SCR_HWID)
        {
          if (evt.button == X4_BTN_BACK && evt.type == X4_EVT_PRESS)
            {
              x4_return_home(app);
              dirty = true;
            }
          else if (evt.button == X4_BTN_CONFIRM && evt.type == X4_EVT_PRESS)
            {
              x4_app_refresh_hw(&app->ctx);
              x4_read_nxdiag(app);
              dirty = true;
            }
        }
      else if (app->screen == SCR_DIAG)
        {
          if (evt.button == X4_BTN_BACK && evt.type == X4_EVT_PRESS)
            {
              x4_return_home(app);
              dirty = true;
            }
          else if (evt.button == X4_BTN_CONFIRM && evt.type == X4_EVT_PRESS)
            {
              x4_ui_show_toast(&app->gfx, "Self-Test", "Probing buses & SD...");
              x4_hw_run_selftest(&app->hw, app->input.adc_fd,
                                 app->input.gpio_pwr_fd,
                                 app->input.gpio_usb_fd, true);
              dirty = true;
            }
          else if (evt.type == X4_EVT_PRESS)
            {
              x4_app_refresh_hw(&app->ctx);
              x4_hw_print_report(&app->hw);
              dirty = true;
            }
        }
      else if (app->screen == SCR_FILES)
        {
          if (evt.button == X4_BTN_BACK && evt.type == X4_EVT_PRESS)
            {
              if (strcmp(app->sd_path, "/mnt/sd") != 0)
                {
                  char *slash = strrchr(app->sd_path, '/');
                  if (slash != NULL && slash > app->sd_path)
                    {
                      *slash = '\0';
                    }

                  x4_load_sd_dir(app, app->sd_path);
                }
              else
                {
                  x4_return_home(app);
                }

              dirty = true;
            }
          else if ((!app->hw.sd_mounted || app->sd_dir_errno != 0 ||
                    app->sd_count == 0) &&
                   evt.button == X4_BTN_CONFIRM && evt.type == X4_EVT_PRESS)
            {
              x4_load_sd_dir(app, app->sd_path[0] ? app->sd_path : "/mnt/sd");
              dirty = true;
            }
          else if (app->sd_count > 0 && app->sd_entries != NULL)
            {
              if (evt.button == X4_BTN_UP && is_step)
                {
                  app->sd_sel = (app->sd_sel + app->sd_count - 1) % app->sd_count;
                  dirty = true;
                }
              else if (evt.button == X4_BTN_DOWN && is_step)
                {
                  app->sd_sel = (app->sd_sel + 1) % app->sd_count;
                  dirty = true;
                }
              else if (evt.button == X4_BTN_CONFIRM && evt.type == X4_EVT_PRESS)
                {
                  const struct x4_sd_entry_s *e = &app->sd_entries[app->sd_sel];
                  if (e->is_dir)
                    {
                      char next[192];
                      snprintf(next, sizeof(next), "%s/%s",
                               app->sd_path, e->name);
                      x4_load_sd_dir(app, next);
                    }
                  else
                    {
                      if (x4_open_sd_file(app, e))
                        {
                          full = true;
                        }
                    }

                  dirty = true;
                }
            }
        }
      else if (app->screen == SCR_FW_LOADER)
        {
          if (evt.button == X4_BTN_BACK && evt.type == X4_EVT_PRESS)
            {
              if (app->fw_confirm_install)
                {
                  app->fw_confirm_install = false;
                }
              else
                {
                  app->screen = SCR_FILES;
                }

              dirty = true;
            }
          else if (evt.button == X4_BTN_UP && is_step)
            {
              app->fw_confirm_install = false;
              app->fw_sel = (app->fw_sel + 2) % 3;
              dirty = true;
            }
          else if (evt.button == X4_BTN_DOWN && is_step)
            {
              app->fw_confirm_install = false;
              app->fw_sel = (app->fw_sel + 1) % 3;
              dirty = true;
            }
          else if (evt.button == X4_BTN_CONFIRM && evt.type == X4_EVT_PRESS)
            {
              if (app->fw_sel == 2)
                {
                  app->fw_confirm_install = false;
                  app->screen = SCR_FILES;
                }
              else if (app->fw_sel == 0)
                {
                  app->fw_confirm_install = false;
                  if (!app->fw_info.can_chainload)
                    {
                      snprintf(app->fw_err, sizeof(app->fw_err),
                               "Cannot chainload: %.72s", app->fw_info.note);
                    }
                  else
                    {
                      x4_loader_stage_and_exec_firmware(
                        &app->ctx, app->fw_path, &app->fw_info, false,
                        app->fw_err, sizeof(app->fw_err));
                      full = true;
                    }
                }
              else if (app->fw_sel == 1)
                {
                  if (!app->fw_info.can_install_inplace)
                    {
                      app->fw_confirm_install = false;
                      snprintf(app->fw_err, sizeof(app->fw_err),
                               "Install blocked: needs 0x0 image <= 3 MB");
                    }
                  else if (!app->fw_confirm_install)
                    {
                      app->fw_confirm_install = true;
                      snprintf(app->fw_err, sizeof(app->fw_err),
                               "CONFIRM: Press OK again to overwrite 0x0000!");
                    }
                  else
                    {
                      app->fw_confirm_install = false;
                      x4_loader_stage_and_exec_firmware(
                        &app->ctx, app->fw_path, &app->fw_info, true,
                        app->fw_err, sizeof(app->fw_err));
                      full = true;
                    }
                }

              dirty = true;
            }
        }
      else if (app->screen == SCR_FILE_VIEW)
        {
          if (evt.button == X4_BTN_BACK && evt.type == X4_EVT_PRESS)
            {
              free(app->view_buf);
              app->view_buf = NULL;
              app->screen   = SCR_FILES;
              dirty = true;
            }
          else if (evt.button == X4_BTN_LEFT && evt.type == X4_EVT_PRESS)
            {
              app->view_wrap_mode = !app->view_wrap_mode;
              app->view_scroll    = 0;
              x4_hw_settings_set_int("reader_wrap",
                                     app->view_wrap_mode ? 1 : 0);
              dirty = true;
            }
          else if (evt.button == X4_BTN_UP && is_step)
            {
              app->view_scroll -= 8;
              if (app->view_scroll < 0)
                {
                  app->view_scroll = 0;
                }

              dirty = true;
            }
          else if (evt.button == X4_BTN_DOWN && is_step)
            {
              app->view_scroll += 8;
              dirty = true;
            }
        }
      else if (app->screen == SCR_WIFI)
        {
          if (evt.button == X4_BTN_BACK && evt.type == X4_EVT_PRESS)
            {
              x4_return_home(app);
              dirty = true;
            }
          else if (evt.button == X4_BTN_RIGHT && evt.type == X4_EVT_PRESS)
            {
              x4_do_wifi_scan(app);
              dirty = true;
            }
          else if (evt.button == X4_BTN_LEFT && evt.type == X4_EVT_PRESS)
            {
              if (app->hw.wifi_conn)
                {
                  x4_ui_show_toast(&app->gfx, "DHCP Client",
                                   "Renewing IPv4 lease...");
                  x4_hw_wifi_dhcp(app->wifi_status, sizeof(app->wifi_status));
                }
              else
                {
                  x4_ui_show_toast(&app->gfx, "Wi-Fi Auto-Join",
                                   "Loading saved credentials...");
                  x4_hw_wifi_auto_connect(app->wifi_status,
                                          sizeof(app->wifi_status));
                }

              x4_app_refresh_hw(&app->ctx);
              dirty = true;
            }
          else if (evt.button == X4_BTN_CONFIRM && evt.type == X4_EVT_PRESS)
            {
              if (app->wifi_count <= 0 || app->wifi_aps == NULL)
                {
                  x4_do_wifi_scan(app);
                }
              else
                {
                  const struct x4_wifi_ap_s *ap = &app->wifi_aps[app->wifi_sel];
                  char target_ssid[33];
                  char cfg_ssid[36];
                  char cfg_pass[68];
                  bool have_cfg;

                  strncpy(target_ssid, ap->ssid, sizeof(target_ssid) - 1);
                  target_ssid[sizeof(target_ssid) - 1] = '\0';

                  if (ap->encode == 0)
                    {
                      int cret;

                      x4_ui_show_toast(&app->gfx, "Joining Open AP",
                                       target_ssid);
                      cret = x4_hw_wifi_connect(target_ssid, "",
                                                app->wifi_status,
                                                sizeof(app->wifi_status));
                      x4_app_refresh_hw(&app->ctx);
                      if (cret == 0 || app->hw.wifi_conn)
                        {
                          x4_hw_wifi_save_creds(target_ssid, "");
                        }
                    }
                  else
                    {
                      char pass_buf[65];
                      char prompt[64];
                      uint32_t osk_flags = X4_OSK_FLAG_PASSWORD;

                      have_cfg = x4_hw_wifi_load_creds(cfg_ssid,
                                                       sizeof(cfg_ssid),
                                                       cfg_pass,
                                                       sizeof(cfg_pass));
                      if (have_cfg && strcmp(cfg_ssid, target_ssid) == 0 &&
                          strlen(cfg_pass) >= 8)
                        {
                          strncpy(pass_buf, cfg_pass, sizeof(pass_buf) - 1);
                          pass_buf[sizeof(pass_buf) - 1] = '\0';
                          osk_flags |= X4_OSK_FLAG_START_SUBMIT;
                        }
                      else
                        {
                          pass_buf[0] = '\0';
                        }

                      snprintf(prompt, sizeof(prompt), "SSID: %s",
                               target_ssid);

                      if (x4_app_prompt_text(&app->ctx, "Wi-Fi Password",
                                             prompt, "JOIN", pass_buf,
                                             sizeof(pass_buf), 8, osk_flags))
                        {
                          int cret;

                          x4_render_wifi(app);
                          x4_gfx_flush(&app->gfx, true);
                          x4_ui_show_toast(&app->gfx, "Joining Wi-Fi",
                                           target_ssid);
                          cret = x4_hw_wifi_connect(target_ssid, pass_buf,
                                                    app->wifi_status,
                                                    sizeof(app->wifi_status));
                          x4_app_refresh_hw(&app->ctx);
                          if (cret == 0 || app->hw.wifi_conn)
                            {
                              x4_hw_wifi_save_creds(target_ssid, pass_buf);
                            }
                        }

                      full = true;
                    }
                }

              dirty = true;
            }
          else if (app->wifi_count > 0)
            {
              if (evt.button == X4_BTN_UP && is_step)
                {
                  app->wifi_sel =
                    (app->wifi_sel + app->wifi_count - 1) % app->wifi_count;
                  dirty = true;
                }
              else if (evt.button == X4_BTN_DOWN && is_step)
                {
                  app->wifi_sel = (app->wifi_sel + 1) % app->wifi_count;
                  dirty = true;
                }
            }
        }
      else if (app->screen == SCR_DISPLAY_TEST)
        {
          if (evt.button == X4_BTN_BACK && evt.type == X4_EVT_PRESS)
            {
              app->screen = SCR_HOME;
              dirty = true;
            }
          else if (evt.button == X4_BTN_CONFIRM && evt.type == X4_EVT_PRESS)
            {
              x4_render_display_test(app);
              x4_gfx_flush_deep(&app->gfx);
            }
        }
      else if (app->screen == SCR_POWER)
        {
          if (evt.button == X4_BTN_BACK && evt.type == X4_EVT_PRESS)
            {
              app->screen = SCR_HOME;
              dirty = true;
            }
          else if (evt.button == X4_BTN_UP && is_step)
            {
              app->power_sel = (app->power_sel + 2) % 3;
              dirty = true;
            }
          else if (evt.button == X4_BTN_DOWN && is_step)
            {
              app->power_sel = (app->power_sel + 1) % 3;
              dirty = true;
            }
          else if (evt.button == X4_BTN_LEFT && evt.type == X4_EVT_PRESS)
            {
              app->autosleep_idx = (app->autosleep_idx + 3) % 4;
              app->ctx.idle_sleep_ms =
                g_autosleep_presets_ms[app->autosleep_idx];
              x4_hw_settings_set_int("autosleep_idx", app->autosleep_idx);
              dirty = true;
            }
          else if (evt.button == X4_BTN_RIGHT && evt.type == X4_EVT_PRESS)
            {
              app->autosleep_idx = (app->autosleep_idx + 1) % 4;
              app->ctx.idle_sleep_ms =
                g_autosleep_presets_ms[app->autosleep_idx];
              x4_hw_settings_set_int("autosleep_idx", app->autosleep_idx);
              dirty = true;
            }
          else if (evt.button == X4_BTN_CONFIRM && evt.type == X4_EVT_PRESS)
            {
              if (app->power_sel == 0)
                {
                  x4_power_enter_sleep(&app->gfx, &app->input,
                                       &app->hw, false);
                  app->screen = SCR_HOME;
                  x4_app_refresh_hw(&app->ctx);
                  dirty = true;
                  full  = true;
                }
              else if (app->power_sel == 1)
                {
                  x4_power_enter_sleep(&app->gfx, &app->input,
                                       &app->hw, true);
                }
              else if (app->power_sel == 2)
                {
                  x4_power_reboot();
                }
            }
        }
    }

  x4_free_screen_buffers(app);
  x4_input_close(&app->input);
  x4_gfx_close(&app->gfx);
  free(app);
  return 0;
}

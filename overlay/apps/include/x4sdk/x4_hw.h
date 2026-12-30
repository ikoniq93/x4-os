#ifndef __APPS_INCLUDE_X4SDK_X4_HW_H
#define __APPS_INCLUDE_X4SDK_X4_HW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define X4_MAX_WIFI_APS 16

struct x4_wifi_ap_s
{
  char     ssid[33];
  int32_t  rssi;
  uint16_t freq_mhz;
  uint16_t encode;
};

struct x4_hw_status_s
{
  bool     adc1_ok;
  bool     adc2_ok;
  bool     bat_ok;
  bool     pwr_ok;
  bool     usb_ok;
  bool     temp_ok;
  bool     fb_ok;
  bool     mmcsd_node_ok;
  bool     sd_mounted;
  bool     data_mounted;
  bool     wifi_ok;
  bool     wifi_up;
  bool     wifi_conn;

  int      sd_errno;
  int32_t  bat_mv;
  int32_t  adc1_mv;
  int32_t  adc2_mv;
  int32_t  adc1_idle_mv;
  int32_t  adc2_idle_mv;
  int32_t  temp_dc;     /* tenths of degrees C (e.g. 315 -> 31.5 C) */
  uint8_t  bat_pct;
  bool     pwr_down;
  bool     usb_conn;

  uint16_t fb_xres;
  uint16_t fb_yres;
  uint8_t  fb_bpp;
  uint32_t fb_size;

  uint32_t sd_total_mb;
  uint32_t sd_free_mb;
  uint32_t data_total_kb;
  uint32_t data_free_kb;

  uint8_t  wifi_mac[6];
  char     wifi_ip[20];
  char     wifi_ssid[33];

  uint32_t mem_total_kb;
  uint32_t mem_free_kb;
  char     uptime_str[24];

  bool     selftest_ran;
  bool     selftest_pass;
  bool     sd_saved;
  char     selftest_summary[128];
  char     selftest_detail[384];
};

bool x4_hw_read_temp_dc(int32_t *out_dc);
void x4_hw_reset_sd_probe(void);
bool x4_hw_probe_sd(bool *node_ok, bool *mounted, int *out_errno,
                    uint32_t *total_mb, uint32_t *free_mb);
bool x4_hw_probe_data(bool *mounted, uint32_t *total_kb, uint32_t *free_kb);
bool x4_hw_probe_fb(uint16_t *xres, uint16_t *yres,
                    uint8_t *bpp, uint32_t *fblen);
bool x4_hw_probe_wifi(bool bring_up, bool *is_up, uint8_t mac[6],
                      char *ip_buf, size_t ip_len);
bool x4_hw_wifi_set_power(bool up);
bool x4_hw_wifi_get_link(bool *is_conn, char *ssid_buf, size_t ssid_len,
                         char *ip_buf, size_t ip_len);
int  x4_hw_wifi_scan(struct x4_wifi_ap_s *aps, int max_aps, int *out_count,
                     char *err_buf, size_t err_len);
int  x4_hw_wifi_dhcp(char *status_buf, size_t status_len);
int  x4_hw_wifi_connect(const char *ssid, const char *passphrase,
                        char *status_buf, size_t status_len);
bool x4_hw_wifi_load_creds(char *ssid, size_t ssid_len,
                           char *pass, size_t pass_len);
bool x4_hw_wifi_save_creds(const char *ssid, const char *pass);
int  x4_hw_wifi_auto_connect(char *status_buf, size_t status_len);

/* Persistent key-value device settings stored in /data/settings.cfg */

bool    x4_hw_settings_get(const char *key, char *val_buf, size_t val_len);
bool    x4_hw_settings_set(const char *key, const char *val);
int32_t x4_hw_settings_get_int(const char *key, int32_t def_val);
bool    x4_hw_settings_set_int(const char *key, int32_t val);
void x4_hw_read_sysinfo(uint32_t *mem_total_kb, uint32_t *mem_free_kb,
                        char *uptime_buf, size_t uptime_len);
void x4_hw_write_tmp_state(const struct x4_hw_status_s *st);
void x4_hw_run_selftest(struct x4_hw_status_s *st, int adc_fd,
                        int pwr_fd, int usb_fd, bool save_to_sd);
void x4_hw_print_report(const struct x4_hw_status_s *st);

#endif /* __APPS_INCLUDE_X4SDK_X4_HW_H */

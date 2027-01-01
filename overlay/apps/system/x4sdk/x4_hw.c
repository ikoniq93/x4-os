#include <nuttx/config.h>

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <malloc.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <time.h>
#include <unistd.h>

#include <nuttx/analog/adc.h>
#include <nuttx/analog/ioctl.h>
#include <nuttx/ioexpander/gpio.h>
#include <nuttx/video/fb.h>

#ifdef CONFIG_WIRELESS_WAPI
#  include <nuttx/wireless/wireless.h>
#  include <wireless/wapi.h>
#endif

#ifdef CONFIG_NETUTILS_NETLIB
#  include "netutils/netlib.h"
#endif

#include <x4sdk/x4_hw.h>

bool x4_hw_read_temp_dc(int32_t *out_dc)
{
#ifdef CONFIG_ESPRESSIF_TEMP
  const char *path = CONFIG_ESPRESSIF_TEMP_PATH;
  int fd;
  float val = 0.0f;
  int ret;

  if (out_dc == NULL)
    {
      return false;
    }

  fd = open(path, O_RDONLY);
  if (fd < 0 && path[0] != '/')
    {
      fd = open("/dev/temp", O_RDONLY);
    }

  if (fd < 0)
    {
      return false;
    }

  ret = read(fd, (char *)&val, sizeof(val));
  close(fd);
  if (ret < 0)
    {
      return false;
    }

  *out_dc = (int32_t)(val * 10.0f);
  return true;
#else
  (void)out_dc;
  return false;
#endif
}

static bool     g_sd_backoff_active  = false;
static time_t   g_sd_next_retry_sec  = 0;
static int      g_sd_cached_err      = 0;
static time_t   g_sd_stat_ts         = 0;
static bool     g_sd_stat_valid      = false;
static uint32_t g_sd_cached_total_mb = 0;
static uint32_t g_sd_cached_free_mb  = 0;

void x4_hw_reset_sd_probe(void)
{
  g_sd_backoff_active = false;
  g_sd_next_retry_sec = 0;
  g_sd_cached_err     = 0;
  g_sd_stat_valid     = false;
  g_sd_stat_ts        = 0;
}

bool x4_hw_probe_sd(bool *node_ok, bool *mounted, int *out_errno,
                    uint32_t *total_mb, uint32_t *free_mb)
{
  struct stat st;
  struct statfs sfs;
  struct timespec ts;
  bool has_node;
  bool is_mounted = false;
  int err = 0;

  has_node = (stat("/dev/mmcsd0", &st) == 0);
  if (!has_node)
    {
      err = errno;
    }
  else
    {
      if (stat("/mnt/sd", &st) == 0)
        {
          is_mounted = true;
          g_sd_backoff_active = false;
        }
      else
        {
          bool allow_mount = true;

          if (g_sd_backoff_active &&
              clock_gettime(CLOCK_MONOTONIC, &ts) == 0 &&
              ts.tv_sec < g_sd_next_retry_sec)
            {
              allow_mount = false;
              err = g_sd_cached_err;
            }

          if (allow_mount)
            {
              if (mount("/dev/mmcsd0", "/mnt/sd", "vfat", 0, NULL) == 0)
                {
                  is_mounted = true;
                  g_sd_backoff_active = false;
                }
              else
                {
                  err = errno;
                  g_sd_cached_err = err;
                  if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
                    {
                      g_sd_backoff_active = true;
                      g_sd_next_retry_sec = ts.tv_sec + 15;
                    }
                }
            }
        }
    }

  if (is_mounted)
    {
      bool have_ts = (clock_gettime(CLOCK_MONOTONIC, &ts) == 0);
      bool use_cache = (g_sd_stat_valid && have_ts &&
                        (ts.tv_sec - g_sd_stat_ts) < 5);

      if (use_cache)
        {
          if (total_mb != NULL && free_mb != NULL)
            {
              *total_mb = g_sd_cached_total_mb;
              *free_mb  = g_sd_cached_free_mb;
            }
        }
      else if (statfs("/mnt/sd", &sfs) == 0)
        {
          uint32_t tot = (uint32_t)(((uint64_t)sfs.f_blocks * sfs.f_bsize) /
                                    (1024ULL * 1024ULL));
          uint32_t fre = (uint32_t)(((uint64_t)sfs.f_bfree * sfs.f_bsize) /
                                    (1024ULL * 1024ULL));

          g_sd_cached_total_mb = tot;
          g_sd_cached_free_mb  = fre;
          g_sd_stat_valid      = have_ts;
          g_sd_stat_ts         = have_ts ? ts.tv_sec : 0;

          if (total_mb != NULL && free_mb != NULL)
            {
              *total_mb = tot;
              *free_mb  = fre;
            }
        }
      else
        {
          /* Card was ejected or became unresponsive while mounted */

          err = errno;
          if (umount2("/mnt/sd", MNT_FORCE) < 0)
            {
              printf("[SD] umount2(/mnt/sd) failed: errno=%d\n", errno);
            }
          is_mounted = false;
          g_sd_stat_valid = false;
          g_sd_cached_err = err;
          if (have_ts)
            {
              g_sd_backoff_active = true;
              g_sd_next_retry_sec = ts.tv_sec + 15;
            }

          if (total_mb != NULL && free_mb != NULL)
            {
              *total_mb = 0;
              *free_mb  = 0;
            }
        }
    }
  else if (total_mb != NULL && free_mb != NULL)
    {
      *total_mb = 0;
      *free_mb  = 0;
    }

  if (node_ok != NULL)
    {
      *node_ok = has_node;
    }
  if (mounted != NULL)
    {
      *mounted = is_mounted;
    }
  if (out_errno != NULL)
    {
      *out_errno = err;
    }

  return is_mounted;
}

bool x4_hw_probe_data(bool *mounted, uint32_t *total_kb, uint32_t *free_kb)
{
  struct statfs sfs;
  bool ok = (statfs("/data", &sfs) == 0);

  if (mounted != NULL)
    {
      *mounted = ok;
    }

  if (total_kb != NULL && free_kb != NULL)
    {
      if (ok)
        {
          *total_kb = (uint32_t)(((uint64_t)sfs.f_blocks * sfs.f_bsize) /
                                 1024ULL);
          *free_kb  = (uint32_t)(((uint64_t)sfs.f_bfree * sfs.f_bsize) /
                                 1024ULL);
        }
      else
        {
          *total_kb = 0;
          *free_kb  = 0;
        }
    }

  return ok;
}

bool x4_hw_probe_fb(uint16_t *xres, uint16_t *yres,
                    uint8_t *bpp, uint32_t *fblen)
{
  struct fb_videoinfo_s vinfo;
  struct fb_planeinfo_s pinfo;
  int fd;
  int ret;

  fd = open("/dev/fb0", O_RDONLY);
  if (fd < 0)
    {
      return false;
    }

  memset(&vinfo, 0, sizeof(vinfo));
  memset(&pinfo, 0, sizeof(pinfo));
  ret = ioctl(fd, FBIOGET_VIDEOINFO, (unsigned long)&vinfo);
  if (ret == 0)
    {
      ret = ioctl(fd, FBIOGET_PLANEINFO, (unsigned long)&pinfo);
    }

  close(fd);
  if (ret < 0)
    {
      return false;
    }

  if (xres != NULL)
    {
      *xres = vinfo.xres;
    }
  if (yres != NULL)
    {
      *yres = vinfo.yres;
    }
  if (bpp != NULL)
    {
      *bpp = pinfo.bpp;
    }
  if (fblen != NULL)
    {
      *fblen = (uint32_t)pinfo.fblen;
    }

  return true;
}

#ifdef CONFIG_ESPRESSIF_WIFI
static void x4_wifi_read_ipv4(int sock, char *ip_buf, size_t ip_len)
{
  struct ifreq ifr;

  if (ip_buf == NULL || ip_len == 0)
    {
      return;
    }

  memset(&ifr, 0, sizeof(ifr));
  strlcpy(ifr.ifr_name, "wlan0", IFNAMSIZ);
  if (ioctl(sock, SIOCGIFADDR, (unsigned long)((uintptr_t)&ifr)) == 0)
    {
      struct sockaddr_in *sin = (struct sockaddr_in *)&ifr.ifr_addr;
      inet_ntop(AF_INET, &sin->sin_addr, ip_buf, ip_len);
    }
}

#  ifdef CONFIG_WIRELESS_WAPI
static bool x4_wifi_ensure_up(int sock)
{
  int is_up = 0;

  if (wapi_get_ifup(sock, "wlan0", &is_up) == 0 && is_up)
    {
      return true;
    }

  if (wapi_set_ifup(sock, "wlan0") == 0)
    {
      usleep(100000);
      return true;
    }

  return false;
}
#  endif
#endif

bool x4_hw_probe_wifi(bool bring_up, bool *is_up, uint8_t mac[6],
                      char *ip_buf, size_t ip_len)
{
  struct ifreq ifr;
  int sock;
  bool up = false;

  if (ip_buf != NULL && ip_len > 0)
    {
      snprintf(ip_buf, ip_len, "0.0.0.0");
    }

  if (mac != NULL)
    {
      memset(mac, 0, 6);
    }

#ifdef CONFIG_ESPRESSIF_WIFI
  sock = socket(AF_INET, SOCK_DGRAM, 0);
  if (sock < 0)
    {
      if (is_up != NULL)
        {
          *is_up = false;
        }
      return false;
    }

  memset(&ifr, 0, sizeof(ifr));
  strlcpy(ifr.ifr_name, "wlan0", IFNAMSIZ);
  if (ioctl(sock, SIOCGIFFLAGS, (unsigned long)((uintptr_t)&ifr)) < 0)
    {
      close(sock);
      if (is_up != NULL)
        {
          *is_up = false;
        }
      return false;
    }

  up = (ifr.ifr_flags & IFF_UP) != 0;
#  ifdef CONFIG_WIRELESS_WAPI
  if (bring_up && !up && x4_wifi_ensure_up(sock))
    {
      memset(&ifr, 0, sizeof(ifr));
      strlcpy(ifr.ifr_name, "wlan0", IFNAMSIZ);
      if (ioctl(sock, SIOCGIFFLAGS, (unsigned long)((uintptr_t)&ifr)) == 0)
        {
          up = (ifr.ifr_flags & IFF_UP) != 0;
        }
    }
#  else
  (void)bring_up;
#  endif

  if (mac != NULL)
    {
      memset(&ifr, 0, sizeof(ifr));
      strlcpy(ifr.ifr_name, "wlan0", IFNAMSIZ);
      if (ioctl(sock, SIOCGIFHWADDR, (unsigned long)((uintptr_t)&ifr)) == 0)
        {
          memcpy(mac, ifr.ifr_hwaddr.sa_data, 6);
        }
    }

  x4_wifi_read_ipv4(sock, ip_buf, ip_len);

  close(sock);
  if (is_up != NULL)
    {
      *is_up = up;
    }
  return true;
#else
  (void)bring_up;
  (void)ifr;
  (void)sock;
  (void)up;
  if (is_up != NULL)
    {
      *is_up = false;
    }
  return false;
#endif
}

bool x4_hw_wifi_set_power(bool up)
{
#if defined(CONFIG_ESPRESSIF_WIFI) && defined(CONFIG_WIRELESS_WAPI)
  int sock = socket(AF_INET, SOCK_DGRAM, 0);
  int ret;

  if (sock < 0)
    {
      return false;
    }

  if (up)
    {
      ret = x4_wifi_ensure_up(sock) ? 0 : -1;
    }
  else
    {
      int is_up = 0;
      if (wapi_get_ifup(sock, "wlan0", &is_up) == 0 && !is_up)
        {
          ret = 0;
        }
      else
        {
          ret = wapi_set_ifdown(sock, "wlan0");
        }
    }

  close(sock);
  return (ret == 0);
#else
  (void)up;
  return false;
#endif
}

bool x4_hw_wifi_get_link(bool *is_conn, char *ssid_buf, size_t ssid_len,
                         char *ip_buf, size_t ip_len)
{
  bool conn = false;

  if (ssid_buf != NULL && ssid_len > 0)
    {
      ssid_buf[0] = '\0';
    }

  if (ip_buf != NULL && ip_len > 0)
    {
      snprintf(ip_buf, ip_len, "0.0.0.0");
    }

#ifdef CONFIG_ESPRESSIF_WIFI
  {
    struct ifreq ifr;
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock >= 0)
      {
        memset(&ifr, 0, sizeof(ifr));
        strlcpy(ifr.ifr_name, "wlan0", IFNAMSIZ);
        if (ioctl(sock, SIOCGIFFLAGS, (unsigned long)((uintptr_t)&ifr)) == 0)
          {
            conn = (ifr.ifr_flags & IFF_RUNNING) != 0;
          }

#  ifdef CONFIG_WIRELESS_WAPI
        if (conn && ssid_buf != NULL && ssid_len > 0)
          {
            enum wapi_essid_flag_e flag = WAPI_ESSID_OFF;
            char essid[WAPI_ESSID_MAX_SIZE + 1];
            memset(essid, 0, sizeof(essid));
            if (wapi_get_essid(sock, "wlan0", essid, &flag) == 0 &&
                flag == WAPI_ESSID_ON)
              {
                strlcpy(ssid_buf, essid, ssid_len);
              }
          }
#  endif

        x4_wifi_read_ipv4(sock, ip_buf, ip_len);

        close(sock);
      }
  }
#endif

  if (is_conn != NULL)
    {
      *is_conn = conn;
    }

  return conn;
}

static void x4_trim_eol(char *s)
{
  size_t len;

  if (s == NULL)
    {
      return;
    }

  len = strlen(s);
  while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r' ||
                     s[len - 1] == ' ' || s[len - 1] == '\t'))
    {
      s[--len] = '\0';
    }
}

static bool x4_wifi_parse_creds_file(const char *path,
                                     char *ssid, size_t ssid_len,
                                     char *pass, size_t pass_len)
{
  FILE *fp;
  char line[128];
  bool have_kv = false;

  ssid[0] = '\0';
  pass[0] = '\0';

  fp = fopen(path, "r");
  if (fp == NULL)
    {
      return false;
    }

  while (fgets(line, sizeof(line), fp) != NULL)
    {
      x4_trim_eol(line);
      if (strncmp(line, "ssid=", 5) == 0)
        {
          strlcpy(ssid, line + 5, ssid_len);
          have_kv = true;
        }
      else if (strncmp(line, "psk=", 4) == 0)
        {
          strlcpy(pass, line + 4, pass_len);
          have_kv = true;
        }
      else if (strncmp(line, "pass=", 5) == 0)
        {
          strlcpy(pass, line + 5, pass_len);
          have_kv = true;
        }
      else if (!have_kv)
        {
          if (line[0] == '\0' || line[0] == '#')
            {
              continue;
            }

          if (ssid[0] == '\0')
            {
              strlcpy(ssid, line, ssid_len);
            }
          else if (pass[0] == '\0')
            {
              strlcpy(pass, line, pass_len);
              break;
            }
        }
    }

  fclose(fp);
  return (ssid[0] != '\0');
}

bool x4_hw_wifi_load_creds(char *ssid, size_t ssid_len,
                           char *pass, size_t pass_len)
{
  if (ssid == NULL || ssid_len == 0 || pass == NULL || pass_len == 0)
    {
      return false;
    }

  /* 1. Primary persistent internal flash (/data/wifi.txt) */

  if (x4_wifi_parse_creds_file("/data/wifi.txt",
                               ssid, ssid_len, pass, pass_len))
    {
      return true;
    }

  /* 2. Session RAM fallback (/tmp/x4_wifi.txt) */

  if (x4_wifi_parse_creds_file("/tmp/x4_wifi.txt",
                               ssid, ssid_len, pass, pass_len))
    {
      return true;
    }

  /* 3. Optional MicroSD import/fallback (/mnt/sd/wifi.txt) */

  return x4_wifi_parse_creds_file("/mnt/sd/wifi.txt",
                                  ssid, ssid_len, pass, pass_len);
}

bool x4_hw_wifi_save_creds(const char *ssid, const char *pass)
{
  struct statfs sfs;
  FILE *fp;
  bool saved = false;

  if (ssid == NULL || ssid[0] == '\0')
    {
      return false;
    }

  if (pass == NULL)
    {
      pass = "";
    }

  if (statfs("/data", &sfs) == 0)
    {
      fp = fopen("/data/wifi.txt", "w");
      if (fp != NULL)
        {
          int wret = fprintf(fp, "ssid=%s\npsk=%s\n", ssid, pass);
          int cret = fclose(fp);
          saved = (wret >= 0 && cret == 0);
        }
    }

  if (!saved)
    {
      fp = fopen("/tmp/x4_wifi.txt", "w");
      if (fp != NULL)
        {
          int wret = fprintf(fp, "ssid=%s\npsk=%s\n", ssid, pass);
          int cret = fclose(fp);
          saved = (wret >= 0 && cret == 0);
        }
    }

  return saved;
}

#define X4_MAX_SETTINGS_ENTRIES 24

static const char *x4_settings_path(void)
{
  static int8_t g_data_avail = -1;

  if (g_data_avail < 0)
    {
      struct statfs sfs;
      g_data_avail = (statfs("/data", &sfs) == 0) ? 1 : 0;
    }

  return (g_data_avail > 0) ? "/data/settings.cfg" : "/tmp/x4_settings.cfg";
}

bool x4_hw_settings_get(const char *key, char *val_buf, size_t val_len)
{
  FILE *fp;
  char line[128];
  size_t klen;

  if (key == NULL || key[0] == '\0' || val_buf == NULL || val_len == 0)
    {
      return false;
    }

  val_buf[0] = '\0';
  klen = strlen(key);

  fp = fopen(x4_settings_path(), "r");
  if (fp == NULL)
    {
      return false;
    }

  while (fgets(line, sizeof(line), fp) != NULL)
    {
      x4_trim_eol(line);
      if (strncmp(line, key, klen) == 0 && line[klen] == '=')
        {
          strlcpy(val_buf, line + klen + 1, val_len);
          fclose(fp);
          return true;
        }
    }

  fclose(fp);
  return false;
}

bool x4_hw_settings_set(const char *key, const char *val)
{
  struct kv_pair_s
    {
      char k[32];
      char v[64];
    };
  struct kv_pair_s *entries;
  const char *path;
  FILE *fp;
  char line[128];
  int count = 0;
  bool updated = false;

  if (key == NULL || key[0] == '\0' || strchr(key, '=') != NULL)
    {
      return false;
    }

  if (val == NULL)
    {
      val = "";
    }

  entries = (struct kv_pair_s *)calloc(X4_MAX_SETTINGS_ENTRIES,
                                       sizeof(*entries));
  if (entries == NULL)
    {
      return false;
    }

  path = x4_settings_path();
  fp = fopen(path, "r");
  if (fp != NULL)
    {
      while (fgets(line, sizeof(line), fp) != NULL &&
             count < X4_MAX_SETTINGS_ENTRIES)
        {
          char *eq;

          x4_trim_eol(line);
          if (line[0] == '\0' || line[0] == '#')
            {
              continue;
            }

          eq = strchr(line, '=');
          if (eq == NULL)
            {
              continue;
            }

          *eq = '\0';
          strlcpy(entries[count].k, line, sizeof(entries[count].k));
          if (strcmp(entries[count].k, key) == 0)
            {
              strlcpy(entries[count].v, val, sizeof(entries[count].v));
              updated = true;
            }
          else
            {
              strlcpy(entries[count].v, eq + 1, sizeof(entries[count].v));
            }

          count++;
        }

      fclose(fp);
    }

  if (!updated && count < X4_MAX_SETTINGS_ENTRIES)
    {
      strlcpy(entries[count].k, key, sizeof(entries[count].k));
      strlcpy(entries[count].v, val, sizeof(entries[count].v));
      count++;
      updated = true;
    }

  if (!updated)
    {
      free(entries);
      return false;
    }

  fp = fopen(path, "w");
  if (fp == NULL)
    {
      free(entries);
      return false;
    }

  for (int i = 0; i < count; i++)
    {
      fprintf(fp, "%s=%s\n", entries[i].k, entries[i].v);
    }

  fclose(fp);
  free(entries);
  return true;
}

int32_t x4_hw_settings_get_int(const char *key, int32_t def_val)
{
  char buf[24];
  char *endp = NULL;
  long parsed;

  if (!x4_hw_settings_get(key, buf, sizeof(buf)) || buf[0] == '\0')
    {
      return def_val;
    }

  parsed = strtol(buf, &endp, 10);
  if (endp == buf)
    {
      return def_val;
    }

  return (int32_t)parsed;
}

bool x4_hw_settings_set_int(const char *key, int32_t val)
{
  char buf[24];

  snprintf(buf, sizeof(buf), "%" PRId32, val);
  return x4_hw_settings_set(key, buf);
}

int x4_hw_wifi_dhcp(char *status_buf, size_t status_len)
{
#if defined(CONFIG_ESPRESSIF_WIFI) && defined(CONFIG_NETUTILS_DHCPC)
  bool conn = false;
  char ip[20];
  int ret;

  x4_hw_wifi_get_link(&conn, NULL, 0, ip, sizeof(ip));
  if (!conn)
    {
      if (status_buf != NULL && status_len > 0)
        {
          snprintf(status_buf, status_len, "Not associated");
        }
      return -ENOTCONN;
    }

  printf("[WIFI] Requesting DHCP lease on wlan0...\n");
  ret = netlib_obtain_ipv4addr("wlan0");
  if (ret < 0)
    {
      if (status_buf != NULL && status_len > 0)
        {
          snprintf(status_buf, status_len, "DHCP failed: %d", ret);
        }
      printf("[WIFI] DHCP failed: %d\n", ret);
      return ret;
    }

  x4_hw_wifi_get_link(&conn, NULL, 0, ip, sizeof(ip));
  if (status_buf != NULL && status_len > 0)
    {
      snprintf(status_buf, status_len, "IP %s", ip);
    }
  printf("[WIFI] DHCP lease acquired: %s\n", ip);
  return OK;
#else
  if (status_buf != NULL && status_len > 0)
    {
      snprintf(status_buf, status_len, "DHCPC disabled");
    }
  return -ENOSYS;
#endif
}

int x4_hw_wifi_connect(const char *ssid, const char *passphrase,
                       char *status_buf, size_t status_len)
{
#if defined(CONFIG_ESPRESSIF_WIFI) && defined(CONFIG_WIRELESS_WAPI)
  struct wpa_wconfig_s conf;
  struct ifreq ifr;
  int sock;
  int ret;
  bool has_psk = (passphrase != NULL && passphrase[0] != '\0');

  size_t ssid_len;
  size_t pass_len;

  if (ssid == NULL || ssid[0] == '\0')
    {
      if (status_buf != NULL && status_len > 0)
        {
          snprintf(status_buf, status_len, "Missing SSID");
        }
      return -EINVAL;
    }

  ssid_len = strlen(ssid);
  pass_len = has_psk ? strlen(passphrase) : 0;
  if (ssid_len > 32 || pass_len > 64)
    {
      if (status_buf != NULL && status_len > 0)
        {
          snprintf(status_buf, status_len, "SSID/PSK too long");
        }
      return -EINVAL;
    }

  sock = socket(AF_INET, SOCK_DGRAM, 0);
  if (sock < 0)
    {
      if (status_buf != NULL && status_len > 0)
        {
          snprintf(status_buf, status_len, "socket err: %d", errno);
        }
      return -errno;
    }

  x4_wifi_ensure_up(sock);
  close(sock);

  memset(&conf, 0, sizeof(conf));
  conf.ifname      = "wlan0";
  conf.sta_mode    = (enum wapi_mode_e)IW_MODE_INFRA;
  conf.ssid        = ssid;
  conf.ssidlen     = (uint8_t)ssid_len;
  if (has_psk)
    {
      conf.auth_wpa    = IW_AUTH_WPA_VERSION_WPA2;
      conf.cipher_mode = IW_AUTH_CIPHER_CCMP;
      conf.alg         = WPA_ALG_CCMP;
      conf.passphrase  = passphrase;
      conf.phraselen   = (uint8_t)pass_len;
    }
  else
    {
      conf.auth_wpa    = IW_AUTH_WPA_VERSION_DISABLED;
      conf.cipher_mode = IW_AUTH_CIPHER_NONE;
      conf.alg         = WPA_ALG_NONE;
      conf.passphrase  = "";
      conf.phraselen   = 0;
    }

  printf("[WIFI] Connecting STA to \"%s\" (%s)...\n",
         ssid, has_psk ? "WPA2-PSK" : "OPEN");

  ret = wpa_driver_wext_associate(&conf);
  if (ret < 0)
    {
      if (status_buf != NULL && status_len > 0)
        {
          snprintf(status_buf, status_len, "Assoc err: %d", ret);
        }
      printf("[WIFI] Association failed: %d\n", ret);
      return ret;
    }

  /* Verify L2 link up before starting DHCP */

  sock = socket(AF_INET, SOCK_DGRAM, 0);
  if (sock >= 0)
    {
      int wait_ms = 0;
      while (wait_ms < 5000)
        {
          memset(&ifr, 0, sizeof(ifr));
          strlcpy(ifr.ifr_name, "wlan0", IFNAMSIZ);
          if (ioctl(sock, SIOCGIFFLAGS, (unsigned long)((uintptr_t)&ifr)) == 0 &&
              (ifr.ifr_flags & IFF_RUNNING) != 0)
            {
              break;
            }
          usleep(100000);
          wait_ms += 100;
        }
      close(sock);
    }

  return x4_hw_wifi_dhcp(status_buf, status_len);
#else
  (void)ssid;
  (void)passphrase;
  if (status_buf != NULL && status_len > 0)
    {
      snprintf(status_buf, status_len, "Wi-Fi/WAPI disabled");
    }
  return -ENOSYS;
#endif
}

int x4_hw_wifi_auto_connect(char *status_buf, size_t status_len)
{
  struct stat st;
  char ssid[36];
  char pass[68];
  bool had_data_creds;
  int ret;

  if (!x4_hw_wifi_load_creds(ssid, sizeof(ssid), pass, sizeof(pass)))
    {
      if (status_buf != NULL && status_len > 0)
        {
          snprintf(status_buf, status_len, "No saved Wi-Fi credentials");
        }
      return -ENOENT;
    }

  had_data_creds = (stat("/data/wifi.txt", &st) == 0);
  ret = x4_hw_wifi_connect(ssid, pass, status_buf, status_len);
  if (ret == OK && !had_data_creds)
    {
      /* Migrate SD/tmp seed credentials into persistent /data flash */

      x4_hw_wifi_save_creds(ssid, pass);
    }

  return ret;
}

int x4_hw_wifi_scan(struct x4_wifi_ap_s *aps, int max_aps, int *out_count,
                     char *err_buf, size_t err_len)
{
  if (out_count != NULL)
    {
      *out_count = 0;
    }

#if defined(CONFIG_ESPRESSIF_WIFI) && defined(CONFIG_WIRELESS_WAPI)
  int sock;
  int ret;
  int tries = 25;
  struct wapi_list_s list;
  struct wapi_scan_info_s *info;
  int count = 0;

  sock = socket(AF_INET, SOCK_DGRAM, 0);
  if (sock < 0)
    {
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len, "socket() failed: %d", errno);
        }
      return -errno;
    }

  /* Ensure interface is up before active scan */

  x4_wifi_ensure_up(sock);

  ret = wapi_escan_init(sock, "wlan0", IW_SCAN_TYPE_ACTIVE, NULL);
  if (ret < 0)
    {
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len, "scan init err: %d", ret);
        }
      close(sock);
      return ret;
    }

  do
    {
      ret = wapi_scan_stat(sock, "wlan0");
      if (ret == 1)
        {
          usleep(200000);
        }
    }
  while (--tries > 0 && ret > 0);

  if (ret < 0)
    {
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len, "scan stat err: %d", ret);
        }
      close(sock);
      return ret;
    }

  memset(&list, 0, sizeof(list));
  ret = wapi_scan_coll(sock, "wlan0", &list);
  close(sock);
  if (ret < 0)
    {
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len, "scan collect err: %d", ret);
        }
      return ret;
    }

  for (info = list.head.scan; info != NULL && count < max_aps; info = info->next)
    {
      struct x4_wifi_ap_s *dst = &aps[count];
      memset(dst, 0, sizeof(*dst));
      if (info->has_essid && info->essid[0] != '\0')
        {
          strlcpy(dst->ssid, info->essid, sizeof(dst->ssid));
        }
      else
        {
          snprintf(dst->ssid, sizeof(dst->ssid), "<hidden>");
        }

      dst->rssi     = info->has_rssi ? info->rssi : -100;
      dst->freq_mhz = info->has_freq ? (uint16_t)(info->freq + 0.5) : 0;
      dst->encode   = (info->has_encode &&
                       (info->encode & IW_ENCODE_DISABLED) == 0) ? 1 : 0;
      count++;
    }

  wapi_scan_coll_free(&list);
  if (out_count != NULL)
    {
      *out_count = count;
    }
  if (err_buf != NULL && err_len > 0)
    {
      snprintf(err_buf, err_len, "Found %d AP(s)", count);
    }

  return OK;
#else
  (void)aps;
  (void)max_aps;
  if (err_buf != NULL && err_len > 0)
    {
      snprintf(err_buf, err_len, "Wi-Fi/WAPI disabled");
    }
  return -ENOSYS;
#endif
}

void x4_hw_read_sysinfo(uint32_t *mem_total_kb, uint32_t *mem_free_kb,
                        char *uptime_buf, size_t uptime_len)
{
  struct mallinfo mi = mallinfo();
  struct timespec ts;

  if (mem_total_kb != NULL)
    {
      *mem_total_kb = (uint32_t)((unsigned long)mi.arena / 1024UL);
    }
  if (mem_free_kb != NULL)
    {
      *mem_free_kb = (uint32_t)((unsigned long)mi.fordblks / 1024UL);
    }
  if (uptime_buf != NULL && uptime_len > 0)
    {
      if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
        {
          snprintf(uptime_buf, uptime_len, "%lu.%02lu s",
                   (unsigned long)ts.tv_sec,
                   (unsigned long)(ts.tv_nsec / 10000000L));
        }
      else
        {
          strlcpy(uptime_buf, "-", uptime_len);
        }
    }
}

void x4_hw_write_tmp_state(const struct x4_hw_status_s *st)
{
  FILE *fp;

  if (st == NULL)
    {
      return;
    }

  fp = fopen("/tmp/x4_state.txt", "w");
  if (fp == NULL)
    {
      return;
    }

  fprintf(fp,
          "bat_mv=%" PRId32 " bat_pct=%u usb=%d pwr=%d\n"
          "adc1_mv=%" PRId32 " adc1_idle=%" PRId32 " adc2_mv=%" PRId32
          " adc2_idle=%" PRId32 "\n"
          "temp_dc=%" PRId32 " sd_node=%d sd_mounted=%d sd_err=%d"
          " sd_free=%lu/%luMB\n"
          "fb=%ux%u:%u (%luB) wifi=%d up=%d conn=%d ssid=%s ip=%s mac=%02x:%02x:%02x:%02x:%02x:%02x\n"
          "mem=%lu/%luKB uptime=%s selftest=%s\n",
          st->bat_mv, st->bat_pct, st->usb_conn ? 1 : 0,
          st->pwr_down ? 1 : 0,
          st->adc1_mv, st->adc1_idle_mv, st->adc2_mv, st->adc2_idle_mv,
          st->temp_ok ? st->temp_dc : -999,
          st->mmcsd_node_ok ? 1 : 0, st->sd_mounted ? 1 : 0, st->sd_errno,
          (unsigned long)st->sd_free_mb, (unsigned long)st->sd_total_mb,
          st->fb_xres, st->fb_yres, st->fb_bpp, (unsigned long)st->fb_size,
          st->wifi_ok ? 1 : 0, st->wifi_up ? 1 : 0, st->wifi_conn ? 1 : 0,
          st->wifi_ssid[0] ? st->wifi_ssid : "-",
          st->wifi_ip[0] ? st->wifi_ip : "0.0.0.0",
          st->wifi_mac[0], st->wifi_mac[1], st->wifi_mac[2],
          st->wifi_mac[3], st->wifi_mac[4], st->wifi_mac[5],
          (unsigned long)st->mem_free_kb, (unsigned long)st->mem_total_kb,
          st->uptime_str,
          st->selftest_ran ? (st->selftest_pass ? "PASS" : "WARN") : "NONE");
  fclose(fp);
}

void x4_hw_run_selftest(struct x4_hw_status_s *st, int adc_fd,
                        int pwr_fd, int usb_fd, bool save_to_sd)
{
  bool val = false;
  bool sd_rw_ok = false;
  bool sd_skipped = false;
  const char *probe_msg = "X4_NUTTX_SPI2_OK\n";
  char readback[32];

  if (st == NULL)
    {
      return;
    }

  /* 1. GPIO checks */

  if (pwr_fd >= 0 && ioctl(pwr_fd, GPIOC_READ, (unsigned long)&val) == 0)
    {
      st->pwr_ok = true;
      st->pwr_down = !val;
    }
  else
    {
      int fd = open("/dev/gpio0", O_RDONLY);
      st->pwr_ok = (fd >= 0 &&
                    ioctl(fd, GPIOC_READ, (unsigned long)&val) == 0);
      if (st->pwr_ok)
        {
          st->pwr_down = !val;
        }
      if (fd >= 0)
        {
          close(fd);
        }
    }

  if (usb_fd >= 0 && ioctl(usb_fd, GPIOC_READ, (unsigned long)&val) == 0)
    {
      st->usb_ok = true;
      st->usb_conn = val;
    }
  else
    {
      int fd = open("/dev/gpio1", O_RDONLY);
      st->usb_ok = (fd >= 0 &&
                    ioctl(fd, GPIOC_READ, (unsigned long)&val) == 0);
      if (st->usb_ok)
        {
          st->usb_conn = val;
        }
      if (fd >= 0)
        {
          close(fd);
        }
    }

  /* 2. ADC1 CH0..CH2 check */

  if (adc_fd >= 0)
    {
      struct adc_msg_s samples[4];
      ssize_t nbytes;
      ioctl(adc_fd, ANIOC_RESET_FIFO, 0);
      if (ioctl(adc_fd, ANIOC_TRIGGER, 0) == 0)
        {
          nbytes = read(adc_fd, samples, sizeof(samples));
          if (nbytes > 0)
            {
              int n = (int)(nbytes / sizeof(struct adc_msg_s));
              for (int i = 0; i < n; i++)
                {
                  if (samples[i].am_channel == 0)
                    {
                      st->bat_mv = samples[i].am_data * 2;
                      st->bat_ok = (st->bat_mv > 0);
                    }
                  else if (samples[i].am_channel == 1)
                    {
                      st->adc1_mv = samples[i].am_data;
                      st->adc1_ok = true;
                    }
                  else if (samples[i].am_channel == 2)
                    {
                      st->adc2_mv = samples[i].am_data;
                      st->adc2_ok = true;
                    }
                }
            }
        }
    }

  /* 3. Internal temp, EPD FB, MicroSD, Wi-Fi */

  st->temp_ok = x4_hw_read_temp_dc(&st->temp_dc);
  st->fb_ok = x4_hw_probe_fb(&st->fb_xres, &st->fb_yres,
                             &st->fb_bpp, &st->fb_size);
  x4_hw_reset_sd_probe();
  x4_hw_probe_sd(&st->mmcsd_node_ok, &st->sd_mounted, &st->sd_errno,
                 &st->sd_total_mb, &st->sd_free_mb);
  x4_hw_probe_data(&st->data_mounted, &st->data_total_kb, &st->data_free_kb);
  st->wifi_ok = x4_hw_probe_wifi(false, &st->wifi_up, st->wifi_mac,
                                 st->wifi_ip, sizeof(st->wifi_ip));
  x4_hw_wifi_get_link(&st->wifi_conn, st->wifi_ssid, sizeof(st->wifi_ssid),
                      st->wifi_ip, sizeof(st->wifi_ip));
  x4_hw_read_sysinfo(&st->mem_total_kb, &st->mem_free_kb,
                     st->uptime_str, sizeof(st->uptime_str));

  /* 4. SPI2 MicroSD write + readback test (only when requested) */

  st->sd_saved = false;
  if (st->sd_mounted && save_to_sd)
    {
      FILE *fp = fopen("/mnt/sd/x4_diag.txt", "w");
      if (fp != NULL)
        {
          fprintf(fp, "%s", probe_msg);
          fprintf(fp, "Uptime: %s | Heap Free: %lu/%lu KB\n",
                  st->uptime_str,
                  (unsigned long)st->mem_free_kb,
                  (unsigned long)st->mem_total_kb);
          fprintf(fp, "Bat: %" PRId32 " mV | ADC1: %" PRId32 " mV | ADC2: %" PRId32
                  " mV | Temp: %" PRId32 ".%ld C\n",
                  st->bat_mv, st->adc1_mv, st->adc2_mv,
                  st->temp_dc / 10, labs((long)(st->temp_dc % 10)));
          fprintf(fp, "FB: %ux%u | SD: %lu/%lu MB | WiFi: %02x:%02x:%02x:%02x:%02x:%02x (%s)\n",
                  st->fb_xres, st->fb_yres,
                  (unsigned long)st->sd_free_mb, (unsigned long)st->sd_total_mb,
                  st->wifi_mac[0], st->wifi_mac[1], st->wifi_mac[2],
                  st->wifi_mac[3], st->wifi_mac[4], st->wifi_mac[5],
                  st->wifi_up ? "UP" : "DOWN");
          fclose(fp);

          memset(readback, 0, sizeof(readback));
          fp = fopen("/mnt/sd/x4_diag.txt", "r");
          if (fp != NULL)
            {
              if (fgets(readback, sizeof(readback), fp) != NULL &&
                  strcmp(readback, probe_msg) == 0)
                {
                  sd_rw_ok = true;
                  st->sd_saved = true;
                }
              fclose(fp);
            }
        }
    }
  else if (!st->sd_mounted || !save_to_sd)
    {
      sd_skipped = true;
    }

  st->selftest_ran = true;
  st->selftest_pass = st->pwr_ok && st->usb_ok && st->fb_ok &&
                      (adc_fd < 0 || (st->adc1_ok && st->adc2_ok)) &&
                      st->wifi_ok && (sd_rw_ok || sd_skipped);

  snprintf(st->selftest_summary, sizeof(st->selftest_summary),
           "%s | GPIO:%s ADC:%s FB:%s SD:%s WiFi:%s",
           st->selftest_pass ? "PASS" : "CHECK",
           (st->pwr_ok && st->usb_ok) ? "OK" : "ERR",
           adc_fd < 0 ? "GUI" :
             ((st->adc1_ok && st->adc2_ok) ? "OK" : "ERR"),
           st->fb_ok ? "OK" : "ERR",
           sd_rw_ok ? "RW" : (st->sd_mounted ? "MNT" : "NO-CARD"),
           st->wifi_ok ? (st->wifi_up ? "UP" : "RDY") : "ERR");

  snprintf(st->selftest_detail, sizeof(st->selftest_detail),
           "Temp:%s(%ld.%ldC) Heap:%luKB%s",
           st->temp_ok ? "OK" : "ERR",
           (long)(st->temp_dc / 10), labs((long)(st->temp_dc % 10)),
           (unsigned long)st->mem_free_kb,
           st->sd_saved ? " Saved:/mnt/sd/x4_diag.txt" : "");

  x4_hw_write_tmp_state(st);
  x4_hw_print_report(st);
}

void x4_hw_print_report(const struct x4_hw_status_s *st)
{
  if (st == NULL)
    {
      return;
    }

  printf("\n=== X4 Hardware Diagnostic Report ===\n");
  printf("GPIO : PWR(GPIO3)=%s (%s)  USB(GPIO20)=%s (%s)\n",
         st->pwr_ok ? "OK" : "ERR", st->pwr_down ? "LOW" : "HIGH",
         st->usb_ok ? "OK" : "ERR", st->usb_conn ? "HIGH" : "LOW");
  printf("ADC0 : BAT=%" PRId32 " mV (%u%%)  ADC1=%" PRId32 " mV (idle %" PRId32
         ")  ADC2=%" PRId32 " mV (idle %" PRId32 ")\n",
         st->bat_mv, st->bat_pct, st->adc1_mv, st->adc1_idle_mv,
         st->adc2_mv, st->adc2_idle_mv);
  if (st->temp_ok)
    {
      printf("TEMP : %ld.%ld C\n",
             (long)(st->temp_dc / 10), labs((long)(st->temp_dc % 10)));
    }
  else
    {
      printf("TEMP : unavailable\n");
    }
  printf("EPD  : %s (%ux%u, %u bpp, %lu B)\n",
         st->fb_ok ? "/dev/fb0 OK" : "/dev/fb0 ERR",
         st->fb_xres, st->fb_yres, st->fb_bpp, (unsigned long)st->fb_size);
  printf("SD   : dev=%s mounted=%s errno=%d (%lu/%lu MB free)\n",
         st->mmcsd_node_ok ? "yes" : "no",
         st->sd_mounted ? "/mnt/sd" : "no",
         st->sd_errno,
         (unsigned long)st->sd_free_mb,
         (unsigned long)st->sd_total_mb);
  printf("DATA : mounted=%s (%lu/%lu KB free)\n",
         st->data_mounted ? "/data" : "no",
         (unsigned long)st->data_free_kb,
         (unsigned long)st->data_total_kb);
  printf("WIFI : wlan0=%s up=%s conn=%s ssid=%s MAC=%02x:%02x:%02x:%02x:%02x:%02x IP=%s\n",
         st->wifi_ok ? "OK" : "ERR", st->wifi_up ? "yes" : "no",
         st->wifi_conn ? "yes" : "no",
         st->wifi_ssid[0] ? st->wifi_ssid : "-",
         st->wifi_mac[0], st->wifi_mac[1], st->wifi_mac[2],
         st->wifi_mac[3], st->wifi_mac[4], st->wifi_mac[5],
         st->wifi_ip);
  printf("SYS  : MemFree=%lu/%lu KB  Uptime=%s\n",
         (unsigned long)st->mem_free_kb, (unsigned long)st->mem_total_kb,
         st->uptime_str);
  if (st->selftest_ran)
    {
      printf("TEST : %s | %s\n", st->selftest_summary, st->selftest_detail);
    }
}

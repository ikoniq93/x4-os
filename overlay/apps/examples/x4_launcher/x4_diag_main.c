#include <nuttx/config.h>

#include <errno.h>
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <x4sdk/x4_gc.h>
#include <x4sdk/x4_hw.h>
#include <x4sdk/x4_loader.h>
#include <x4sdk/x4_power.h>

/* ESP32-C3 16 MHz hardware SYSTIMER microsecond counter */

extern int64_t esp_timer_get_time(void);

struct x4_gc_test_node_s
{
  struct x4_gc_test_node_s *next;
  char                     *label;
  uint32_t                  tag;
};

static void __attribute__((noinline)) x4_gc_spawn_garbage(void)
{
  for (int i = 0; i < 24; i++)
    {
      volatile void *tmp = x4_gc_alloc(128U);
      tmp = NULL;
      (void)tmp;
    }
}

static int __attribute__((noinline)) x4_run_gc_selftest(void)
{
  struct mallinfo mi_before = mallinfo();
  struct mallinfo mi_after;
  struct x4_gc_scope_s scope;
  struct x4_gc_stats_s st;
  struct x4_gc_test_node_s *root = NULL;
  void *explicit_blk;
  size_t swept;
  int64_t t0_us;
  int64_t t1_us;
  uint64_t sweep_us;

  x4_gc_scope_begin(&scope, &scope, NULL, 0);

  /* Build a 4-node reachable linked list with transitive string children */

  for (int i = 0; i < 4; i++)
    {
      struct x4_gc_test_node_s *n =
        (struct x4_gc_test_node_s *)x4_gc_calloc(1, sizeof(*n));
      if (n == NULL)
        {
          x4_gc_scope_end(&scope, "x4diag_gc", NULL);
          printf("x4diag gc: FAIL (alloc error)\n");
          return 1;
        }

      n->label = x4_gc_strdup("reachable-child-string");
      n->tag   = 0x58340000U + (uint32_t)i;
      n->next  = root;
      root     = n;
    }

  /* Test explicit O(1) free + duplicate-free guard */

  explicit_blk = x4_gc_alloc(64U);
  x4_gc_free(explicit_blk);
  x4_gc_free(explicit_blk); /* Duplicate free safely rejected */

  /* Spawn 24 unreachable 128-byte blocks in a popped stack frame */

  x4_gc_spawn_garbage();

  t0_us = esp_timer_get_time();
  swept = x4_gc_collect();
  t1_us = esp_timer_get_time();
  sweep_us = (t1_us >= t0_us) ? (uint64_t)(t1_us - t0_us) : 0ULL;

  /* Verify reachable graph survived mark-and-sweep intact */

  {
    int count = 0;
    for (struct x4_gc_test_node_s *it = root; it != NULL; it = it->next)
      {
        if (it->label == NULL ||
            strcmp(it->label, "reachable-child-string") != 0)
          {
            x4_gc_scope_end(&scope, "x4diag_gc", NULL);
            printf("x4diag gc: FAIL (reachable child corrupted)\n");
            return 1;
          }

        count++;
      }

    if (count != 4)
      {
        x4_gc_scope_end(&scope, "x4diag_gc", NULL);
        printf("x4diag gc: FAIL (expected 4 reachable nodes, got %d)\n",
               count);
        return 1;
      }
  }

  /* Scope end must auto-reclaim all remaining blocks */

  x4_gc_scope_end(&scope, "x4diag_gc", &st);
  mi_after = mallinfo();

  printf("=== X4 App-Scoped Hybrid GC Self-Test ===\n"
         "  Total Allocs:      %lu (peak %lu B)\n"
         "  Explicit Frees:    %lu (duplicate frees blocked: %lu)\n"
         "  Mid-Run GC Sweep:  %lu B (%lu blks) in %llu us\n"
         "  Exit Auto-Reclaim: %lu B (%lu blks)\n"
         "  OS Heap Free:      %d B before -> %d B after (delta %d B)\n"
         "  Result:            %s\n",
         (unsigned long)st.total_allocs,
         (unsigned long)st.peak_bytes,
         (unsigned long)st.explicit_frees,
         (unsigned long)st.rejected_frees,
         (unsigned long)swept,
         (unsigned long)st.gc_freed_blocks,
         (unsigned long long)sweep_us,
         (unsigned long)st.exit_freed_bytes,
         (unsigned long)st.exit_freed_blocks,
         mi_before.fordblks, mi_after.fordblks,
         mi_after.fordblks - mi_before.fordblks,
         (swept > 0 && st.rejected_frees == 1 &&
          mi_after.fordblks == mi_before.fordblks) ? "PASS" : "CHECK");

  return (swept > 0 && mi_after.fordblks == mi_before.fordblks) ? 0 : 1;
}

static int __attribute__((noinline)) x4_diag_cmd_wifi(int argc,
                                                      FAR char *argv[])
{
  char status[64];

  if (argc >= 3 && strcmp(argv[2], "off") == 0)
    {
      bool ok = x4_hw_wifi_set_power(false);
      printf("x4diag: wlan0 radio %s\n", ok ? "OFF" : "err");
      return ok ? 0 : 1;
    }

  if (argc >= 3 && strcmp(argv[2], "on") == 0)
    {
      bool ok = x4_hw_wifi_set_power(true);
      printf("x4diag: wlan0 radio %s\n", ok ? "ON" : "err");
      return ok ? 0 : 1;
    }

  if (argc >= 4 && strcmp(argv[2], "connect") == 0)
    {
      const char *ssid = argv[3];
      const char *psk  = (argc >= 5) ? argv[4] : "";
      int ret = x4_hw_wifi_connect(ssid, psk, status, sizeof(status));
      printf("x4diag: %s (%d)\n", status, ret);
      return ret == 0 ? 0 : 1;
    }

  if (argc >= 3 && strcmp(argv[2], "auto") == 0)
    {
      int ret = x4_hw_wifi_auto_connect(status, sizeof(status));
      printf("x4diag: %s (%d)\n", status, ret);
      return ret == 0 ? 0 : 1;
    }

  if (argc >= 3 && strcmp(argv[2], "dhcp") == 0)
    {
      int ret = x4_hw_wifi_dhcp(status, sizeof(status));
      printf("x4diag: %s (%d)\n", status, ret);
      return ret == 0 ? 0 : 1;
    }

  {
    struct x4_wifi_ap_s *aps =
      (struct x4_wifi_ap_s *)calloc(X4_MAX_WIFI_APS, sizeof(*aps));
    bool conn = false;
    char ssid[33];
    char ip[20];
    int count = 0;
    int ret;

    if (aps == NULL)
      {
        printf("x4diag: out of memory\n");
        return -ENOMEM;
      }

    x4_hw_wifi_get_link(&conn, ssid, sizeof(ssid), ip, sizeof(ip));
    printf("x4diag: wlan0 link=%s ssid=%s ip=%s\n",
           conn ? "UP" : "DOWN", conn && ssid[0] ? ssid : "-", ip);
    printf("x4diag: scanning 2.4 GHz Wi-Fi via wlan0...\n");
    ret = x4_hw_wifi_scan(aps, X4_MAX_WIFI_APS, &count,
                          status, sizeof(status));
    if (ret < 0)
      {
        printf("x4diag: Wi-Fi scan failed: %s (%d)\n", status, ret);
        free(aps);
        return ret;
      }

    printf("Found %d network(s):\n", count);
    for (int i = 0; i < count; i++)
      {
        printf("  %2d) %-32s %4d dBm  %u MHz  enc=0x%04x\n",
               i + 1, aps[i].ssid, (int)aps[i].rssi,
               aps[i].freq_mhz, aps[i].encode);
      }

    free(aps);
    return 0;
  }
}

static int __attribute__((noinline)) x4_diag_cmd_apps(void)
{
  struct x4_extapp_meta_s *apps =
    (struct x4_extapp_meta_s *)calloc(16, sizeof(*apps));
  int n;

  if (apps == NULL)
    {
      printf("x4diag: out of memory\n");
      return -ENOMEM;
    }

  n = x4_loader_discover_apps(apps, 16);
  printf("Discovered %d external .x4app package(s):\n", n);
  for (int i = 0; i < n; i++)
    {
      printf("  %2d) %-22s [%uB code + %uB bss] %s\n      %s\n",
             i + 1, apps[i].name,
             (unsigned int)apps[i].code_size,
             (unsigned int)apps[i].bss_size,
             apps[i].path, apps[i].subtitle);
    }

  free(apps);
  return 0;
}

static int __attribute__((noinline)) x4_diag_cmd_fw(int argc,
                                                    FAR char *argv[])
{
  struct x4_fw_info_s *info;
  char err[96];
  int rc = 1;

  if (argc < 4)
    {
      printf("Usage:\n"
             "  x4diag fw info <file.bin>\n"
             "  x4diag fw chainload <file.bin>\n"
             "  x4diag fw install <file.bin> --yes\n");
      return 1;
    }

  info = (struct x4_fw_info_s *)calloc(1, sizeof(*info));
  if (info == NULL)
    {
      printf("x4diag: out of memory\n");
      return -ENOMEM;
    }

  x4_loader_inspect_firmware(argv[3], info);
  printf("Firmware:  %s\n"
         "Format:    %s (valid=%s, chip=0x%04X)\n"
         "Size:      %lu bytes (install %lu bytes, %u segs)\n"
         "Entry:     0x%08lX (app offset +0x%lX)\n"
         "Chainload: %s  |  Install 0x0: %s\n"
         "Status:    %s\n",
         argv[3], info->type_label, info->valid ? "YES" : "NO",
         (unsigned int)info->chip_id,
         (unsigned long)info->file_size,
         (unsigned long)info->install_size,
         (unsigned int)info->segment_count,
         (unsigned long)info->entry_addr,
         (unsigned long)info->app_offset_in_file,
         info->can_chainload ? "READY" : "NO",
         info->can_install_inplace ? "READY" : "NO",
         info->note);

  if (strcmp(argv[2], "info") == 0)
    {
      rc = info->valid ? 0 : 1;
    }
  else if (strcmp(argv[2], "chainload") == 0)
    {
      int ret = x4_loader_stage_and_exec_firmware(NULL, argv[3], info,
                                                  false, err, sizeof(err));
      printf("x4diag fw chainload failed: %s (%d)\n", err, ret);
    }
  else if (strcmp(argv[2], "install") == 0)
    {
      if (argc < 5 || strcmp(argv[4], "--yes") != 0)
        {
          printf("Refusing 0x0 overwrite without explicit '--yes' flag.\n");
        }
      else
        {
          int ret = x4_loader_stage_and_exec_firmware(NULL, argv[3], info,
                                                      true, err, sizeof(err));
          printf("x4diag fw install failed: %s (%d)\n", err, ret);
        }
    }

  free(info);
  return rc;
}

int main(int argc, FAR char *argv[])
{
  struct x4_hw_status_s *st;
  FILE *fp;
  bool pass;

  if (argc > 1 && strcmp(argv[1], "reboot") == 0)
    {
      printf("x4diag: rebooting X4 OS...\n");
      x4_power_reboot();
      return 0;
    }

  if (argc > 1 && strcmp(argv[1], "wifi") == 0)
    {
      return x4_diag_cmd_wifi(argc, argv);
    }

  if (argc > 1 && strcmp(argv[1], "gc") == 0)
    {
      return x4_run_gc_selftest();
    }

  if (argc > 1 && strcmp(argv[1], "apps") == 0)
    {
      return x4_diag_cmd_apps();
    }

  if (argc > 1 && strcmp(argv[1], "fw") == 0)
    {
      return x4_diag_cmd_fw(argc, argv);
    }

  st = (struct x4_hw_status_s *)calloc(1, sizeof(*st));
  if (st == NULL)
    {
      printf("x4diag: out of memory\n");
      return -ENOMEM;
    }

  if (argc > 1 && strcmp(argv[1], "test") == 0)
    {
      x4_hw_run_selftest(st, -1, -1, -1, true);
      pass = st->selftest_pass;
      free(st);
      return pass ? 0 : 1;
    }

  /* Default: dump GUI telemetry snapshot from /tmp/x4_state.txt + live probe */

  fp = fopen("/tmp/x4_state.txt", "r");
  if (fp != NULL)
    {
      char line[128];
      printf("=== Launcher Live Snapshot (/tmp/x4_state.txt) ===\n");
      while (fgets(line, sizeof(line), fp) != NULL)
        {
          fputs(line, stdout);
        }

      fclose(fp);
    }
  else
    {
      printf("Note: /tmp/x4_state.txt not created yet (err=%d)\n", errno);
    }

  x4_hw_run_selftest(st, -1, -1, -1, false);
  free(st);
  printf("Usage: x4diag [test|gc|reboot|apps|fw <info|chainload|install> <file.bin>|wifi ...]\n");
  return 0;
}

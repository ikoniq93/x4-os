#include <nuttx/config.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/boardctl.h>
#include <sys/stat.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#include <arch/board/board.h>
#include <x4sdk/x4_loader.h>

/* ESP32-C3 SRAM Dual-Bus Base Constants */

#define X4_ESP32C3_DRAM_BASE  0x3fc80000UL
#define X4_ESP32C3_DRAM_END   0x3fce0000UL
#define X4_ESP32C3_IRAM_SHIFT 0x00700000UL
#define X4_ESP_IMAGE_MAGIC    0xe9U
#define X4_ESP32C3_CHIP_ID    0x0005U

/* =========================================================================
 * SDK Helper Implementations Exposed in struct x4_sdk_api_s
 * ========================================================================= */

static uint32_t x4_sdk_get_ticks_ms(void)
{
  struct timespec ts;

  if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
    {
      return (uint32_t)((uint64_t)ts.tv_sec * 1000ULL +
                        (uint64_t)(ts.tv_nsec / 1000000L));
    }

  return 0;
}

static void x4_sdk_sleep_ms(uint32_t ms)
{
  if (ms > 0)
    {
      usleep((useconds_t)ms * 1000U);
    }
}

static int x4_sdk_fs_read_file(const char *path, void *buf, size_t max_len)
{
  int fd;
  size_t total = 0;

  if (path == NULL || (buf == NULL && max_len > 0))
    {
      return -EINVAL;
    }

  fd = open(path, O_RDONLY);
  if (fd < 0)
    {
      return -errno;
    }

  while (total < max_len)
    {
      ssize_t n = read(fd, (uint8_t *)buf + total, max_len - total);
      if (n < 0)
        {
          int err = -errno;
          close(fd);
          return err;
        }

      if (n == 0)
        {
          break;
        }

      total += (size_t)n;
    }

  close(fd);
  return (int)total;
}

static int x4_sdk_fs_write_file(const char *path, const void *buf, size_t len)
{
  int fd;
  size_t total = 0;

  if (path == NULL || (buf == NULL && len > 0))
    {
      return -EINVAL;
    }

  fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0)
    {
      return -errno;
    }

  while (total < len)
    {
      ssize_t n = write(fd, (const uint8_t *)buf + total, len - total);
      if (n <= 0)
        {
          int err = (n < 0) ? -errno : -EIO;
          close(fd);
          return err;
        }

      total += (size_t)n;
    }

  fsync(fd);
  close(fd);
  return (int)total;
}

static void x4_sdk_log_printf(const char *fmt, ...)
{
  char buf[160];
  va_list ap;

  if (fmt == NULL)
    {
      return;
    }

  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);

  syslog(LOG_INFO, "[X4APP] %s", buf);
}

static const struct x4_sdk_api_s g_x4_sdk_api =
{
  .abi_version       = X4_EXTAPP_ABI_VER,

  .applet_run_hosted = x4_applet_run_hosted,
  .get_ui_status     = x4_app_get_ui_status,
  .refresh_hw        = x4_app_refresh_hw,
  .prompt_text       = x4_app_prompt_text,

  .gfx_clear         = x4_gfx_clear,
  .gfx_pixel         = x4_gfx_pixel,
  .gfx_hline         = x4_gfx_hline,
  .gfx_vline         = x4_gfx_vline,
  .gfx_hline_dotted  = x4_gfx_hline_dotted,
  .gfx_fill_rect     = x4_gfx_fill_rect,
  .gfx_draw_rect     = x4_gfx_draw_rect,
  .gfx_fill_gray     = x4_gfx_fill_gray,
  .gfx_fill_rrect    = x4_gfx_fill_rrect,
  .gfx_draw_rrect    = x4_gfx_draw_rrect,
  .gfx_font_height   = x4_gfx_font_height,
  .gfx_text_width    = x4_gfx_text_width,
  .gfx_font_text     = x4_gfx_font_text,
  .gfx_font_text_max = x4_gfx_font_text_max,
  .gfx_font_right    = x4_gfx_font_right,
  .gfx_font_center   = x4_gfx_font_center,
  .gfx_text_wrap     = x4_gfx_text_wrap,
  .gfx_bitmap        = x4_gfx_bitmap,
  .gfx_icon24        = x4_gfx_icon24,
  .gfx_icon16        = x4_gfx_icon16,
  .gfx_pill          = x4_gfx_pill,
  .gfx_progress_bar  = x4_gfx_progress_bar,
  .gfx_flush         = x4_gfx_flush,
  .gfx_flush_rect    = x4_gfx_flush_rect,
  .gfx_flush_deep    = x4_gfx_flush_deep,

  .ui_draw_chrome    = x4_ui_draw_chrome,
  .ui_draw_card      = x4_ui_draw_card,
  .ui_draw_kv_row    = x4_ui_draw_kv_row,
  .ui_draw_scrollbar = x4_ui_draw_scrollbar,
  .ui_draw_list_card = x4_ui_draw_list_card,
  .ui_show_toast     = x4_ui_show_toast,

  .input_poll        = x4_input_poll,
  .input_reset_state = x4_input_reset_state,
  .power_enter_sleep = x4_power_enter_sleep,
  .settings_get      = x4_hw_settings_get,
  .settings_set      = x4_hw_settings_set,
  .settings_get_int  = x4_hw_settings_get_int,
  .settings_set_int  = x4_hw_settings_set_int,

  .mem_alloc         = x4_gc_alloc,
  .mem_calloc        = x4_gc_calloc,
  .mem_free          = x4_gc_free,
  .fmt_vsnprintf     = vsnprintf,
  .fmt_snprintf      = snprintf,
  .get_ticks_ms      = x4_sdk_get_ticks_ms,
  .sleep_ms          = x4_sdk_sleep_ms,
  .fs_read_file      = x4_sdk_fs_read_file,
  .fs_write_file     = x4_sdk_fs_write_file,
  .log_printf        = x4_sdk_log_printf,

  .mem_realloc       = x4_gc_realloc,
  .gc_alloc_atomic   = x4_gc_alloc_atomic,
  .gc_strdup         = x4_gc_strdup,
  .gc_collect        = x4_gc_collect,
  .gc_pin            = x4_gc_pin,
  .gc_unpin          = x4_gc_unpin,
  .gc_get_stats      = x4_gc_get_stats,
};

const struct x4_sdk_api_s *x4_loader_get_sdk_api(void)
{
  return &g_x4_sdk_api;
}

/* =========================================================================
 * Part 1: .x4app Inspection, Discovery & Dual-Bus Relocating Loader
 * ========================================================================= */

static int x4_read_exact(int fd, void *buf, size_t len)
{
  size_t done = 0;

  while (done < len)
    {
      ssize_t n = read(fd, (uint8_t *)buf + done, len - done);
      if (n < 0)
        {
          return -errno;
        }

      if (n == 0)
        {
          return -EIO;
        }

      done += (size_t)n;
    }

  return 0;
}

static bool x4_has_ext_ci(const char *name, const char *ext)
{
  size_t nlen;
  size_t elen;

  if (name == NULL || ext == NULL)
    {
      return false;
    }

  nlen = strlen(name);
  elen = strlen(ext);
  if (nlen <= elen)
    {
      return false;
    }

  return strcasecmp(name + nlen - elen, ext) == 0;
}

static int x4_validate_extapp_hdr(int fd, struct x4_extapp_hdr_s *hdr,
                                  off_t file_size)
{
  uint64_t min_file_bytes;
  int ret;

  ret = x4_read_exact(fd, hdr, sizeof(*hdr));
  if (ret < 0)
    {
      return ret;
    }

  if (hdr->magic != X4_EXTAPP_MAGIC)
    {
      return -ENOEXEC;
    }

  if (hdr->abi_version != X4_EXTAPP_ABI_VER)
    {
      return -EPROTONOSUPPORT;
    }

  if (hdr->code_size < 16U || hdr->code_size > X4_EXTAPP_MAX_CODE ||
      hdr->bss_size > X4_EXTAPP_MAX_BSS ||
      hdr->reloc_count > X4_EXTAPP_MAX_RELOCS)
    {
      return -EFBIG;
    }

  if (hdr->entry_offset >= hdr->code_size || (hdr->entry_offset & 1U) != 0U)
    {
      return -EINVAL;
    }

  min_file_bytes = (uint64_t)sizeof(*hdr) +
                   (uint64_t)hdr->code_size +
                   (uint64_t)hdr->reloc_count * sizeof(uint32_t);
  if ((uint64_t)file_size < min_file_bytes)
    {
      return -EBADMSG;
    }

  hdr->name[sizeof(hdr->name) - 1]         = '\0';
  hdr->subtitle[sizeof(hdr->subtitle) - 1] = '\0';
  return 0;
}

int x4_loader_inspect_app(const char *path,
                          struct x4_extapp_meta_s *out_meta)
{
  struct x4_extapp_hdr_s hdr;
  struct stat st;
  int fd;
  int ret;

  if (path == NULL)
    {
      return -EINVAL;
    }

  fd = open(path, O_RDONLY);
  if (fd < 0)
    {
      return -errno;
    }

  if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode))
    {
      close(fd);
      return -EINVAL;
    }

  ret = x4_validate_extapp_hdr(fd, &hdr, st.st_size);
  close(fd);
  if (ret < 0)
    {
      return ret;
    }

  if (out_meta != NULL)
    {
      const char *base = strrchr(path, '/');
      base = (base != NULL) ? (base + 1) : path;

      memset(out_meta, 0, sizeof(*out_meta));
      snprintf(out_meta->path, sizeof(out_meta->path), "%s", path);
      snprintf(out_meta->name, sizeof(out_meta->name), "%s",
               (hdr.name[0] != '\0') ? hdr.name : base);
      snprintf(out_meta->subtitle, sizeof(out_meta->subtitle), "%s",
               (hdr.subtitle[0] != '\0') ? hdr.subtitle :
               "External .x4app applet");
      out_meta->icon_id           = (hdr.icon_id <= X4_ICON_REBOOT) ?
                                    hdr.icon_id : X4_ICON_CHIP;
      out_meta->code_size         = hdr.code_size;
      out_meta->bss_size          = hdr.bss_size;
      out_meta->on_internal_flash = (strncmp(path, "/data/", 6) == 0);
    }

  return 0;
}

static int x4_scan_app_dir(const char *dir_path,
                           struct x4_extapp_meta_s *out_list,
                           int count, int max_apps)
{
  DIR *dir;
  struct dirent *ent;

  dir = opendir(dir_path);
  if (dir == NULL)
    {
      return count;
    }

  while (count < max_apps && (ent = readdir(dir)) != NULL)
    {
      char full[160];
      struct x4_extapp_meta_s meta;
      bool dup = false;
      int i;

      if (ent->d_name[0] == '.' || !x4_has_ext_ci(ent->d_name, ".x4app"))
        {
          continue;
        }

      snprintf(full, sizeof(full), "%s/%s", dir_path, ent->d_name);
      if (x4_loader_inspect_app(full, &meta) != 0)
        {
          continue;
        }

      for (i = 0; i < count; i++)
        {
          if (strcmp(out_list[i].path, meta.path) == 0 ||
              strcasecmp(out_list[i].name, meta.name) == 0)
            {
              dup = true;
              break;
            }
        }

      if (!dup)
        {
          out_list[count++] = meta;
        }
    }

  closedir(dir);
  return count;
}

int x4_loader_discover_apps(struct x4_extapp_meta_s *out_list, int max_apps)
{
  int count = 0;
  int i;
  int j;

  if (out_list == NULL || max_apps <= 0)
    {
      return 0;
    }

  count = x4_scan_app_dir("/mnt/sd/apps", out_list, count, max_apps);
  count = x4_scan_app_dir("/mnt/sd", out_list, count, max_apps);
  count = x4_scan_app_dir("/data/apps", out_list, count, max_apps);

  for (i = 0; i < count - 1; i++)
    {
      for (j = i + 1; j < count; j++)
        {
          if (strcasecmp(out_list[i].name, out_list[j].name) > 0)
            {
              struct x4_extapp_meta_s tmp = out_list[i];
              out_list[i] = out_list[j];
              out_list[j] = tmp;
            }
        }
    }

  return count;
}

int x4_loader_run_app(struct x4_app_ctx_s *ctx, const char *path,
                      char *err_buf, size_t err_len)
{
  struct x4_extapp_hdr_s hdr;
  struct x4_gc_scope_s gc_scope;
  struct stat st;
  struct mallinfo mi;
  uint8_t *mem = NULL;
  size_t alloc_size;
  uint32_t delta;
  uint32_t i;
  x4_extapp_entry_t entry;
  int fd;
  int ret;

  if (err_buf != NULL && err_len > 0)
    {
      err_buf[0] = '\0';
    }

  if (ctx == NULL || path == NULL)
    {
      return -EINVAL;
    }

  fd = open(path, O_RDONLY);
  if (fd < 0)
    {
      int err = -errno;
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len, "Cannot open app (%d)", err);
        }

      return err;
    }

  if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode))
    {
      close(fd);
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len, "Not a regular file");
        }

      return -EINVAL;
    }

  ret = x4_validate_extapp_hdr(fd, &hdr, st.st_size);
  if (ret < 0)
    {
      close(fd);
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len,
                   (ret == -EPROTONOSUPPORT) ? "Unsupported .x4app ABI" :
                   "Invalid or corrupt .x4app");
        }

      return ret;
    }

  alloc_size = (size_t)((hdr.code_size + hdr.bss_size + 15U) & ~15U);
  mi = mallinfo();
  if ((size_t)mi.fordblks < (alloc_size + 12288U))
    {
      close(fd);
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len, "Need %u KB RAM (%u KB free)",
                   (unsigned int)((alloc_size + 1023U) / 1024U),
                   (unsigned int)((size_t)mi.fordblks / 1024U));
        }

      return -ENOMEM;
    }

  mem = (uint8_t *)memalign(16, alloc_size);
  if (mem == NULL)
    {
      close(fd);
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len, "Contiguous RAM alloc failed");
        }

      return -ENOMEM;
    }

  if ((uintptr_t)mem < X4_ESP32C3_DRAM_BASE ||
      ((uintptr_t)mem + alloc_size) > X4_ESP32C3_DRAM_END)
    {
      free(mem);
      close(fd);
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len, "Buffer outside dual-bus SRAM");
        }

      return -EFAULT;
    }

  ret = x4_read_exact(fd, mem, hdr.code_size);
  if (ret < 0)
    {
      free(mem);
      close(fd);
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len, "SD read error (%d)", ret);
        }

      return ret;
    }

  memset(mem + hdr.code_size, 0, alloc_size - hdr.code_size);

  /* Apply 32-bit pointer relocations in DRAM (.rodata / .data / .got) */

  delta = (uint32_t)((uintptr_t)mem - X4_ESP32C3_DRAM_BASE);
  for (i = 0; i < hdr.reloc_count; i++)
    {
      uint32_t r_off = 0;
      uint32_t val;

      ret = x4_read_exact(fd, &r_off, sizeof(r_off));
      if (ret < 0 || hdr.code_size < 4U || r_off > (hdr.code_size - 4U))
        {
          free(mem);
          close(fd);
          if (err_buf != NULL && err_len > 0)
            {
              snprintf(err_buf, err_len, "Bad relocation @ %u",
                       (unsigned int)i);
            }

          return (ret < 0) ? ret : -EBADMSG;
        }

      val = ((uint32_t)mem[r_off + 0U]) |
            ((uint32_t)mem[r_off + 1U] << 8) |
            ((uint32_t)mem[r_off + 2U] << 16) |
            ((uint32_t)mem[r_off + 3U] << 24);
      val += delta;
      mem[r_off + 0U] = (uint8_t)(val & 0xffU);
      mem[r_off + 1U] = (uint8_t)((val >> 8) & 0xffU);
      mem[r_off + 2U] = (uint8_t)((val >> 16) & 0xffU);
      mem[r_off + 3U] = (uint8_t)((val >> 24) & 0xffU);
    }

  close(fd);

  syslog(LOG_INFO,
         "[X4LOADER] Running '%s' (%u B code + %u B bss, %u relocs) @ %p\n",
         hdr.name, (unsigned int)hdr.code_size, (unsigned int)hdr.bss_size,
         (unsigned int)hdr.reloc_count, (void *)mem);

  asm volatile ("fence.i" ::: "memory");

  entry = (x4_extapp_entry_t)((uintptr_t)mem + X4_ESP32C3_IRAM_SHIFT +
                              (uintptr_t)hdr.entry_offset);

  if (ctx->input != NULL)
    {
      x4_input_reset_state(ctx->input);
    }

  ctx->exit_requested = false;
  ctx->dirty          = true;
  ctx->full_refresh   = true;

  /* Open app-scoped GC with the app's DRAM segment (.rodata/.data/.bss)
   * registered as static roots; sweeps 100% of remaining blocks on exit.
   */

  x4_gc_scope_begin(&gc_scope, &gc_scope, mem, alloc_size);
  ret = entry(ctx, &g_x4_sdk_api);
  x4_gc_scope_end(&gc_scope, hdr.name, NULL);

  if (ctx->input != NULL)
    {
      x4_input_reset_state(ctx->input);
    }

  free(mem);
  ctx->exit_requested = false;
  ctx->dirty          = true;
  ctx->full_refresh   = true;
  return ret;
}

/* =========================================================================
 * Part 2: ESP32-C3 Firmware (.bin) Validation, Slot-B Staging & Execution
 * ========================================================================= */

static bool x4_is_valid_c3_entry(uint32_t addr)
{
  return (addr >= 0x40380000U && addr < 0x403e0000U) ||
         (addr >= 0x42000000U && addr < 0x42800000U) ||
         (addr >= 0x50000000U && addr < 0x50002000U);
}

static int x4_validate_esp_subimage(int fd, uint32_t base_off,
                                    uint32_t file_size,
                                    uint16_t *out_chip,
                                    uint8_t *out_segs,
                                    uint32_t *out_entry,
                                    bool *out_has_rom_in_hdr,
                                    bool *out_has_trailing_rom,
                                    char *why, size_t why_len)
{
  uint8_t hdr[24];
  uint8_t work[256];
  uint8_t seg_cnt;
  uint16_t chip_id;
  uint32_t entry_addr;
  uint32_t cur;
  uint32_t csum_end;
  uint8_t csum = 0xefU;
  uint8_t file_csum = 0;
  bool has_rom_hdr = false;
  bool has_trail_rom = false;
  uint8_t s;

  if (base_off + sizeof(hdr) >= file_size)
    {
      if (why != NULL && why_len > 0)
        {
          snprintf(why, why_len, "File too small for ESP image header");
        }

      return -EINVAL;
    }

  if (lseek(fd, (off_t)base_off, SEEK_SET) < 0 ||
      x4_read_exact(fd, hdr, sizeof(hdr)) < 0)
    {
      if (why != NULL && why_len > 0)
        {
          snprintf(why, why_len, "Cannot read image header");
        }

      return -EIO;
    }

  if (hdr[0] != X4_ESP_IMAGE_MAGIC)
    {
      if (why != NULL && why_len > 0)
        {
          snprintf(why, why_len, "Missing 0xE9 ESP magic (got 0x%02X)",
                   (unsigned int)hdr[0]);
        }

      return -ENOEXEC;
    }

  seg_cnt    = hdr[1];
  entry_addr = ((uint32_t)hdr[4]) |
               ((uint32_t)hdr[5] << 8) |
               ((uint32_t)hdr[6] << 16) |
               ((uint32_t)hdr[7] << 24);
  chip_id    = (uint16_t)(((uint16_t)hdr[12]) | ((uint16_t)hdr[13] << 8));

  if (out_chip != NULL)
    {
      *out_chip = chip_id;
    }

  if (chip_id != X4_ESP32C3_CHIP_ID)
    {
      if (why != NULL && why_len > 0)
        {
          snprintf(why, why_len,
                   "Wrong MCU (chip ID 0x%04X, need ESP32-C3 0x0005)",
                   (unsigned int)chip_id);
        }

      return -EINVAL;
    }

  if (seg_cnt == 0U || seg_cnt > 16U || !x4_is_valid_c3_entry(entry_addr))
    {
      if (why != NULL && why_len > 0)
        {
          snprintf(why, why_len, "Invalid segment count (%u) or entry 0x%08lX",
                   (unsigned int)seg_cnt, (unsigned long)entry_addr);
        }

      return -EINVAL;
    }

  cur = base_off + 24U;
  for (s = 0; s < seg_cnt; s++)
    {
      uint8_t sh[8];
      uint32_t seg_load;
      uint32_t seg_len;
      uint32_t rem;

      if (cur + 8U > file_size ||
          lseek(fd, (off_t)cur, SEEK_SET) < 0 ||
          x4_read_exact(fd, sh, sizeof(sh)) < 0)
        {
          if (why != NULL && why_len > 0)
            {
              snprintf(why, why_len, "Truncated segment %u header",
                       (unsigned int)s);
            }

          return -EBADMSG;
        }

      seg_load = ((uint32_t)sh[0]) |
                 ((uint32_t)sh[1] << 8) |
                 ((uint32_t)sh[2] << 16) |
                 ((uint32_t)sh[3] << 24);
      seg_len  = ((uint32_t)sh[4]) |
                 ((uint32_t)sh[5] << 8) |
                 ((uint32_t)sh[6] << 16) |
                 ((uint32_t)sh[7] << 24);

      if (seg_len > file_size || (cur + 8U + seg_len) > file_size)
        {
          if (why != NULL && why_len > 0)
            {
              snprintf(why, why_len, "Segment %u exceeds file bounds",
                       (unsigned int)s);
            }

          return -EBADMSG;
        }

      if ((seg_load >= 0x3c000000U && seg_load < 0x3c800000U) ||
          (seg_load >= 0x42000000U && seg_load < 0x42800000U))
        {
          has_rom_hdr = true;
        }

      rem = seg_len;
      while (rem > 0U)
        {
          size_t chunk = (rem > sizeof(work)) ? sizeof(work) : (size_t)rem;
          size_t k;

          if (x4_read_exact(fd, work, chunk) < 0)
            {
              if (why != NULL && why_len > 0)
                {
                  snprintf(why, why_len, "Read failed in segment %u",
                           (unsigned int)s);
                }

              return -EIO;
            }

          for (k = 0; k < chunk; k++)
            {
              csum ^= work[k];
            }

          rem -= (uint32_t)chunk;
        }

      cur += 8U + seg_len;
    }

  csum_end = base_off + (((cur - base_off) + 16U) & ~15U);
  if (csum_end > file_size ||
      lseek(fd, (off_t)(csum_end - 1U), SEEK_SET) < 0 ||
      x4_read_exact(fd, &file_csum, 1) < 0)
    {
      if (why != NULL && why_len > 0)
        {
          snprintf(why, why_len, "Truncated image checksum trailer");
        }

      return -EBADMSG;
    }

  if (file_csum != csum)
    {
      if (why != NULL && why_len > 0)
        {
          snprintf(why, why_len,
                   "Checksum mismatch (calc 0x%02X != file 0x%02X)",
                   (unsigned int)csum, (unsigned int)file_csum);
        }

      return -EBADMSG;
    }

  /* Check for SIMPLE_BOOT (--ram-only-header) trailing DROM/IROM segments */

  if (!has_rom_hdr && (csum_end + 8U) < file_size)
    {
      uint32_t tcur = csum_end;
      int t;

      for (t = 0; t < 4 && (tcur + 8U) <= file_size; t++)
        {
          uint8_t sh[8];
          uint32_t sload;
          uint32_t slen;

          if (lseek(fd, (off_t)tcur, SEEK_SET) < 0 ||
              x4_read_exact(fd, sh, sizeof(sh)) < 0)
            {
              break;
            }

          sload = ((uint32_t)sh[0]) |
                  ((uint32_t)sh[1] << 8) |
                  ((uint32_t)sh[2] << 16) |
                  ((uint32_t)sh[3] << 24);
          slen  = ((uint32_t)sh[4]) |
                  ((uint32_t)sh[5] << 8) |
                  ((uint32_t)sh[6] << 16) |
                  ((uint32_t)sh[7] << 24);

          if ((sload >= 0x3c000000U && sload < 0x3c800000U) ||
              (sload >= 0x42000000U && sload < 0x42800000U))
            {
              if (slen > 0U && slen <= file_size &&
                  (tcur + 8U + slen) <= file_size)
                {
                  has_trail_rom = true;
                  break;
                }
            }
          else if (sload == 0U && slen <= 0x10000U &&
                   (tcur + 8U + slen) < file_size)
            {
              tcur += 8U + slen;
              continue;
            }

          break;
        }
    }

  if (out_segs != NULL)
    {
      *out_segs = seg_cnt;
    }

  if (out_entry != NULL)
    {
      *out_entry = entry_addr;
    }

  if (out_has_rom_in_hdr != NULL)
    {
      *out_has_rom_in_hdr = has_rom_hdr;
    }

  if (out_has_trailing_rom != NULL)
    {
      *out_has_trailing_rom = has_trail_rom;
    }

  return 0;
}

static uint32_t x4_trim_trailing_ff(int fd, uint32_t file_size)
{
  uint8_t buf[256];
  uint32_t end_pos = file_size;

  if (file_size <= X4_FW_PRIMARY_MAXSIZE)
    {
      return file_size;
    }

  while (end_pos > 65536U)
    {
      uint32_t chunk = (end_pos > sizeof(buf)) ? sizeof(buf) : end_pos;
      uint32_t i;
      bool all_ff = true;

      if (lseek(fd, (off_t)(end_pos - chunk), SEEK_SET) < 0 ||
          x4_read_exact(fd, buf, chunk) < 0)
        {
          break;
        }

      for (i = 0; i < chunk; i++)
        {
          if (buf[i] != 0xffU)
            {
              end_pos = (end_pos - chunk) + i + 1U;
              all_ff = false;
              break;
            }
        }

      if (!all_ff)
        {
          break;
        }

      end_pos -= chunk;
    }

  return end_pos;
}

int x4_loader_inspect_firmware(const char *path,
                               struct x4_fw_info_s *out_info)
{
  struct stat st;
  uint16_t chip = 0;
  uint8_t segs = 0;
  uint32_t entry = 0;
  bool has_rom_hdr = false;
  bool has_trail_rom = false;
  int fd;
  int ret;

  if (out_info == NULL || path == NULL)
    {
      return -EINVAL;
    }

  memset(out_info, 0, sizeof(*out_info));
  snprintf(out_info->type_label, sizeof(out_info->type_label),
           "Invalid Firmware");

  fd = open(path, O_RDONLY);
  if (fd < 0)
    {
      int err = -errno;
      snprintf(out_info->note, sizeof(out_info->note),
               "Cannot open file (%d)", err);
      return err;
    }

  if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) || st.st_size < 128)
    {
      close(fd);
      snprintf(out_info->note, sizeof(out_info->note),
               "File is empty or not a valid binary");
      return -EINVAL;
    }

  if ((uint64_t)st.st_size > (uint64_t)X4_FW_SLOTB_MAXSIZE * 4ULL)
    {
      close(fd);
      snprintf(out_info->note, sizeof(out_info->note),
               "Image exceeds 16 MB flash capacity");
      return -EFBIG;
    }

  out_info->file_size    = (uint32_t)st.st_size;
  out_info->install_size = x4_trim_trailing_ff(fd, out_info->file_size);

  ret = x4_validate_esp_subimage(fd, 0U, out_info->file_size,
                                 &chip, &segs, &entry,
                                 &has_rom_hdr, &has_trail_rom,
                                 out_info->note, sizeof(out_info->note));
  out_info->chip_id = chip;
  if (ret < 0)
    {
      close(fd);
      return ret;
    }

  out_info->valid         = true;
  out_info->segment_count = segs;
  out_info->entry_addr    = entry;

  if (!has_rom_hdr && has_trail_rom)
    {
      /* NuttX SIMPLE_BOOT / Direct-Boot 0x0 image */

      snprintf(out_info->type_label, sizeof(out_info->type_label),
               "ESP32-C3 Direct-Boot OS");
      out_info->app_offset_in_file  = 0U;
      out_info->can_chainload       =
        (out_info->install_size <= X4_FW_SLOTB_MAXSIZE);
      out_info->can_install_inplace =
        (out_info->install_size <= X4_FW_PRIMARY_MAXSIZE);
      snprintf(out_info->note, sizeof(out_info->note),
               out_info->can_install_inplace ?
               "Checksum OK - Chainload & 0x0 Install ready" :
               "Checksum OK - Chainload only (>3 MB /data limit)");
    }
  else if (has_rom_hdr)
    {
      /* Standalone ESP-IDF / Arduino app.bin (no 0x0 bootloader) */

      snprintf(out_info->type_label, sizeof(out_info->type_label),
               "ESP32-C3 Standalone App");
      out_info->app_offset_in_file  = 0U;
      out_info->can_chainload       =
        (out_info->install_size <= X4_FW_SLOTB_MAXSIZE);
      out_info->can_install_inplace = false;
      snprintf(out_info->note, sizeof(out_info->note),
               "Checksum OK - Slot-B Chainload ready (no 0x0 bootloader)");
    }
  else
    {
      /* 0x0 2nd-stage bootloader: locate merged app at 0x10000..0x40000 */

      static const uint32_t k_cand_offs[] =
      {
        0x10000U, 0x20000U, 0x30000U, 0x40000U
      };
      bool found_app = false;
      size_t c;

      for (c = 0; c < sizeof(k_cand_offs) / sizeof(k_cand_offs[0]); c++)
        {
          uint32_t aoff = k_cand_offs[c];
          uint16_t achip = 0;
          uint8_t asegs = 0;
          uint32_t aentry = 0;
          bool arom = false;
          bool atrail = false;

          if (aoff + 256U >= out_info->file_size)
            {
              break;
            }

          if (x4_validate_esp_subimage(fd, aoff, out_info->file_size,
                                       &achip, &asegs, &aentry,
                                       &arom, &atrail, NULL, 0) == 0 &&
              (arom || atrail))
            {
              found_app                    = true;
              out_info->is_merged_flash    = true;
              out_info->app_offset_in_file = aoff;
              out_info->entry_addr         = aentry;
              out_info->segment_count      = asegs;
              break;
            }
        }

      if (found_app)
        {
          snprintf(out_info->type_label, sizeof(out_info->type_label),
                   "ESP32-C3 Merged Flash");
          out_info->can_chainload       =
            (out_info->install_size <= X4_FW_SLOTB_MAXSIZE);
          out_info->can_install_inplace =
            (out_info->install_size <= X4_FW_PRIMARY_MAXSIZE);
          snprintf(out_info->note, sizeof(out_info->note),
                   out_info->can_install_inplace ?
                   "Checksum OK - Chainload & 0x0 Install ready" :
                   "Checksum OK - Chainload only (>3 MB /data limit)");
        }
      else
        {
          snprintf(out_info->type_label, sizeof(out_info->type_label),
                   "ESP32-C3 Bootloader Only");
          out_info->can_chainload       = false;
          out_info->can_install_inplace = false;
          snprintf(out_info->note, sizeof(out_info->note),
                   "No application payload found after bootloader");
        }
    }

  close(fd);
  return 0;
}

static void x4_draw_stage_modal(struct x4_app_ctx_s *ctx,
                                const char *phase_title,
                                const char *file_label,
                                const char *detail,
                                int pct, bool full)
{
  if (ctx == NULL || ctx->gfx == NULL || ctx->gfx->fbmem == NULL)
    {
      return;
    }

  if (full)
    {
      struct x4_ui_status_s uist;
      x4_app_get_ui_status(ctx, &uist);
      x4_gfx_clear(ctx->gfx, X4_COLOR_WHITE);
      x4_ui_draw_chrome(ctx->gfx, "FIRMWARE LOADER", &uist, NULL, 0);
    }

  x4_gfx_fill_rrect(ctx->gfx, 28, 250, 424, 240, 14, X4_COLOR_WHITE);
  x4_gfx_draw_rrect(ctx->gfx, 28, 250, 424, 240, 14, 3, X4_COLOR_BLACK);
  x4_gfx_fill_rect(ctx->gfx, 30, 252, 420, 44, X4_COLOR_BLACK);
  x4_gfx_font_center(ctx->gfx, 240, 265, X4_FONT_MD, phase_title,
                     X4_COLOR_WHITE);

  x4_gfx_font_center(ctx->gfx, 240, 322, X4_FONT_MD, file_label,
                     X4_COLOR_BLACK);
  x4_gfx_font_center(ctx->gfx, 240, 354, X4_FONT_SM, detail,
                     X4_COLOR_BLACK);

  if (pct >= 0)
    {
      char pct_str[24];
      x4_gfx_progress_bar(ctx->gfx, 56, 396, 368, 24, pct, X4_COLOR_BLACK);
      snprintf(pct_str, sizeof(pct_str), "%d%%", pct);
      x4_gfx_font_center(ctx->gfx, 240, 434, X4_FONT_MONO, pct_str,
                         X4_COLOR_BLACK);
    }

  if (full)
    {
      x4_gfx_flush(ctx->gfx, false);
    }
  else
    {
      x4_gfx_flush_rect(ctx->gfx, 24, 248, 432, 248);
    }
}

int x4_loader_stage_and_exec_firmware(struct x4_app_ctx_s *ctx,
                                      const char *path,
                                      const struct x4_fw_info_s *info,
                                      bool install_inplace,
                                      char *err_buf, size_t err_len)
{
  struct x4_fw_info_s local_info;
  const char *base_name;
  uint8_t *io_buf = NULL;
  uint8_t *ver_buf = NULL;
  uint32_t stage_bytes;
  uint32_t padded_bytes;
  uint32_t done;
  int last_pct = -20;
  int src_fd = -1;
  int fw_fd = -1;
  int ret;

  if (err_buf != NULL && err_len > 0)
    {
      err_buf[0] = '\0';
    }

  if (path == NULL)
    {
      return -EINVAL;
    }

  if (info == NULL)
    {
      ret = x4_loader_inspect_firmware(path, &local_info);
      if (ret < 0)
        {
          if (err_buf != NULL && err_len > 0)
            {
              snprintf(err_buf, err_len, "%s", local_info.note);
            }

          return ret;
        }

      info = &local_info;
    }

  if (!info->valid)
    {
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len, "%s", info->note);
        }

      return -ENOEXEC;
    }

  if (install_inplace && !info->can_install_inplace)
    {
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len,
                   "Image not bootable at 0x0 or >3 MB (/data protected)");
        }

      return -EPERM;
    }

  if (!install_inplace && !info->can_chainload)
    {
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len, "Image cannot be chainloaded in Slot B");
        }

      return -EINVAL;
    }

  stage_bytes  = info->install_size;
  padded_bytes = (stage_bytes + 4095U) & ~4095U;
  if (padded_bytes == 0U || padded_bytes > X4_FW_SLOTB_MAXSIZE)
    {
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len, "Image exceeds 4 MB Slot-B partition");
        }

      return -EFBIG;
    }

  io_buf  = (uint8_t *)malloc(4096U);
  ver_buf = (uint8_t *)malloc(4096U);
  if (io_buf == NULL || ver_buf == NULL)
    {
      free(io_buf);
      free(ver_buf);
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len, "Out of heap for 4 KB flash buffer");
        }

      return -ENOMEM;
    }

  src_fd = open(path, O_RDONLY);
  if (src_fd < 0)
    {
      int err = -errno;
      free(io_buf);
      free(ver_buf);
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len, "Cannot open firmware (%d)", err);
        }

      return err;
    }

  fw_fd = open("/dev/fwslot", O_RDWR);
  if (fw_fd < 0)
    {
      int err = -errno;
      close(src_fd);
      free(io_buf);
      free(ver_buf);
      if (err_buf != NULL && err_len > 0)
        {
          snprintf(err_buf, err_len, "/dev/fwslot unavailable (%d)", err);
        }

      return err;
    }

  base_name = strrchr(path, '/');
  base_name = (base_name != NULL) ? (base_name + 1) : path;

  /* Phase 1: Stream MicroSD .bin -> Slot B (0x400000) */

  x4_draw_stage_modal(ctx, "STAGING TO SLOT B", base_name,
                      "Writing 4 KB sectors to 0x400000...", 0, true);
  last_pct = 0;

  for (done = 0U; done < padded_bytes; done += 4096U)
    {
      uint32_t to_read = (done < stage_bytes) ?
                         ((stage_bytes - done > 4096U) ?
                          4096U : (stage_bytes - done)) : 0U;
      int pct;

      memset(io_buf, 0xff, 4096U);
      if (to_read > 0U)
        {
          ret = x4_read_exact(src_fd, io_buf, to_read);
          if (ret < 0)
            {
              close(fw_fd);
              close(src_fd);
              free(io_buf);
              free(ver_buf);
              if (err_buf != NULL && err_len > 0)
                {
                  snprintf(err_buf, err_len,
                           "SD read failed @ %u KB (system untouched!)",
                           (unsigned int)(done / 1024U));
                }

              return ret;
            }
        }

      if (write(fw_fd, io_buf, 4096U) != 4096)
        {
          int err = (errno != 0) ? -errno : -EIO;
          close(fw_fd);
          close(src_fd);
          free(io_buf);
          free(ver_buf);
          if (err_buf != NULL && err_len > 0)
            {
              snprintf(err_buf, err_len,
                       "Slot-B write error @ %u KB (%d)",
                       (unsigned int)(done / 1024U), err);
            }

          return err;
        }

      pct = (int)(((uint64_t)(done + 4096U) * 100ULL) / padded_bytes);
      if (pct >= last_pct + 15 || (done + 4096U) >= padded_bytes)
        {
          x4_draw_stage_modal(ctx, "STAGING TO SLOT B", base_name,
                              "Writing 4 KB sectors to 0x400000...",
                              pct, false);
          last_pct = pct;
        }
    }

  /* Phase 2: Full readback verification of Slot B before touching boot */

  if (lseek(src_fd, 0, SEEK_SET) < 0 || lseek(fw_fd, 0, SEEK_SET) < 0)
    {
      close(fw_fd);
      close(src_fd);
      free(io_buf);
      free(ver_buf);
      return -EIO;
    }

  x4_draw_stage_modal(ctx, "VERIFYING SLOT B", base_name,
                      "Readback checking staged flash image...", 0, false);
  last_pct = 0;

  for (done = 0U; done < padded_bytes; done += 4096U)
    {
      uint32_t to_read = (done < stage_bytes) ?
                         ((stage_bytes - done > 4096U) ?
                          4096U : (stage_bytes - done)) : 0U;
      int pct;

      memset(io_buf, 0xff, 4096U);
      if (to_read > 0U && x4_read_exact(src_fd, io_buf, to_read) < 0)
        {
          close(fw_fd);
          close(src_fd);
          free(io_buf);
          free(ver_buf);
          if (err_buf != NULL && err_len > 0)
            {
              snprintf(err_buf, err_len, "SD verify read failed");
            }

          return -EIO;
        }

      if (x4_read_exact(fw_fd, ver_buf, 4096U) < 0 ||
          memcmp(io_buf, ver_buf, 4096U) != 0)
        {
          close(fw_fd);
          close(src_fd);
          free(io_buf);
          free(ver_buf);
          if (err_buf != NULL && err_len > 0)
            {
              snprintf(err_buf, err_len,
                       "Flash verify mismatch @ %u KB (aborted safely)",
                       (unsigned int)(done / 1024U));
            }

          return -EBADMSG;
        }

      pct = (int)(((uint64_t)(done + 4096U) * 100ULL) / padded_bytes);
      if (pct >= last_pct + 25 || (done + 4096U) >= padded_bytes)
        {
          x4_draw_stage_modal(ctx, "VERIFYING SLOT B", base_name,
                              "Readback checking staged flash image...",
                              pct, false);
          last_pct = pct;
        }
    }

  close(fw_fd);
  close(src_fd);
  free(io_buf);
  free(ver_buf);
  sync();

  /* Phase 3: Quiesce E-Paper & Wi-Fi, then jump to High-IRAM ROM loader */

  if (install_inplace)
    {
      x4_draw_stage_modal(ctx, "INSTALLING FIRMWARE", base_name,
                          "Writing 0x000000 (~2s) & rebooting...", -1, false);
    }
  else
    {
      x4_draw_stage_modal(ctx, "CHAINLOADING SLOT B", base_name,
                          "Reset / power-cycle returns to X4 OS", -1, false);
    }

  if (ctx != NULL && ctx->gfx != NULL)
    {
      x4_gfx_set_power(ctx->gfx, false);
    }

  x4_hw_wifi_set_power(false);
  syslog(LOG_INFO,
         "[X4LOADER] Verified %u KB in Slot B; mode=%s\n",
         (unsigned int)(padded_bytes / 1024U),
         install_inplace ? "INSTALL_0x0000" : "CHAINLOAD_SLOTB");
  usleep(50000);

  if (install_inplace)
    {
      ret = boardctl(BOARDIOC_USER + X4_PM_CMD_INSTALL_SLOTB,
                     (uintptr_t)padded_bytes);
    }
  else
    {
      ret = boardctl(BOARDIOC_USER + X4_PM_CMD_BOOT_SLOTB,
                     (uintptr_t)(X4_FW_SLOTB_OFFSET +
                                 info->app_offset_in_file));
    }

  if (err_buf != NULL && err_len > 0)
    {
      snprintf(err_buf, err_len, "Boot handoff failed (%d)",
               (ret < 0) ? -errno : ret);
    }

  return (ret < 0) ? -errno : -EIO;
}

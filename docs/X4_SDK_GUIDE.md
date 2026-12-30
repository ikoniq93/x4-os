# XTEINK X4 NuttX SDK (`libx4sdk`) Developer Guide

`libx4sdk` (`CONFIG_SYSTEM_X4SDK=y`) is the lightweight C library suite for building fast, low-memory apps and plug-in applets on the **XTEINK X4** (ESP32-C3 RISC-V, 400 KB SRAM / no PSRAM, 16 MB Flash, GDEQ0426T82 / SSD1677 800×480 E-Paper rotated 270° to **480×800 portrait**).

Include the entire SDK with a single header from any NuttX app or applet:

```c
#include <x4sdk/x4_sdk.h>
```

---

## 1. SDK Modules Overview

| Header | Source (`apps/system/x4sdk/`) | Purpose |
| :--- | :--- | :--- |
| `<x4sdk/x4_gfx.h>` | `x4_gfx.c`, `x4_font.h` | Byte-span vectorized 1-bit `480x800` graphics, 4 flash-resident fonts (`MONO`, `SM`, `MD`, `LG`), word-wrapped text (`x4_gfx_text_wrap`), icons/bitmaps, pills, progress/battery/RSSI meters, and sub-window E-Paper flushing (`x4_gfx_flush_rect`). |
| `<x4sdk/x4_input.h>` | `x4_input.c` | Auto-calibrated ADC1 resistor-ladder (`CH1`, `CH2`) & GPIO (`GPIO3` Power, `GPIO20` USB) event loop with directional key-repeat, Power tap vs 600 ms hold detection, 1 Hz throttled EMA battery filtering, and idle timer tracking. |
| `<x4sdk/x4_ui.h>` | `x4_ui.c` | Ready-made X4 OS chrome (`x4_ui_draw_chrome`), titled cards (`x4_ui_draw_card`), key-value rows (`x4_ui_draw_kv_row`), halftone scrollbars (`x4_ui_draw_scrollbar`), selectable list cards (`x4_ui_draw_list_card`), modal toast overlays (`x4_ui_show_toast`), and the E-Paper On-Screen Keyboard widget (`x4_ui_osk_*`). |
| `<x4sdk/x4_power.h>` | `x4_power.c` | Graceful Suspend-to-RAM (`x4_power_enter_sleep(..., false)`), Deep Hibernate ~10 µA (`x4_power_enter_sleep(..., true)`), SSD1677 analog discharge + panel hibernate, `wlan0` shutdown/auto-resume, and warm reboot (`x4_power_reboot`). |
| `<x4sdk/x4_gc.h>` | `x4_gc.c` | App-scoped hybrid conservative mark-and-sweep garbage collector + 100% exit reclaimer (`x4_gc_alloc`, `x4_gc_alloc_atomic`, `x4_gc_calloc`, `x4_gc_realloc`, `x4_gc_strdup`, `x4_gc_free`, `x4_gc_collect`, `x4_gc_pin`). Uses 0 B idle RAM and protects the NuttX heap against invalid/double frees. |
| `<x4sdk/x4_hw.h>` | `x4_hw.c` | Persistent `/data` SPIFFS settings (`x4_hw_settings_*`) & Wi-Fi credential store (`/data/wifi.txt`), MicroSD probe/mount, `/dev/temp` Celsius sensor, Wi-Fi 2.4 GHz scan/connect/DHCP, heap/uptime inspection, and SPI2 self-test. |
| `<x4sdk/x4_app.h>` | `x4_app.c` | Zero-boilerplate lifecycle runner for **hosted Launcher applets** (`x4_applet_run_hosted`), **standalone NSH apps** (`x4_applet_run_standalone`), and modal text/password input (`x4_app_prompt_text`). |
| `<x4sdk/x4_loader.h>` | `x4_loader.c` | Dynamic dual-bus RISC-V `.x4app` MicroSD/flash applet loader (`x4_loader_discover_apps`, `x4_loader_run_app`) and ESP32-C3 `.bin` firmware validator, Slot-B stager (`0x400000`), chainloader, and brick-safe `0x0000` installer (`x4_loader_inspect_firmware`, `x4_loader_stage_and_exec_firmware`). |

---

## 2. Writing a Plug-In Applet (0 Bytes Idle RAM)

Hosted applets share the Launcher's open `/dev/fb0` and `/dev/adc0` descriptors and automatically inherit:
- **Short press `PWR` (`< 0.6 s`)**: Smooth ~1.4 s Fast-Full screen clean
- **Long hold `PWR` (`>= 0.6 s`)**: Graceful Suspend-to-RAM sleep + instant wake right back into your applet
- **Battery Idle Auto-Sleep**: Honors the user's configured idle sleep timer

### Minimal Applet Template

```c
#include <stdlib.h>
#include <stdio.h>
#include <x4sdk/x4_sdk.h>

struct hello_state_s
{
  int counter;
};

static struct hello_state_s *g_st;

static int hello_enter(struct x4_app_ctx_s *ctx, void *priv)
{
  (void)ctx;
  (void)priv;
  g_st = calloc(1, sizeof(*g_st)); /* Allocate state only while open */
  return (g_st != NULL) ? 0 : -12;
}

static void hello_leave(struct x4_app_ctx_s *ctx, void *priv)
{
  (void)ctx;
  (void)priv;
  free(g_st);
  g_st = NULL;
}

static void hello_render(struct x4_app_ctx_s *ctx, void *priv)
{
  static const struct x4_ui_hint_s hints[] =
    {
      { "UP/DN", "Adjust" },
      { "OK",    "Toast" },
      { "BACK",  "Exit" }
    };
  struct x4_ui_status_s st;
  char msg[48];

  (void)priv;
  x4_app_get_ui_status(ctx, &st);
  x4_ui_draw_chrome(ctx->gfx, "Hello Applet", &st, hints, 3);

  x4_ui_draw_card(ctx->gfx, 16, 80, X4_UI_WIDTH - 32, 180,
                  "MY X4 APPLET", "V1.0");
  snprintf(msg, sizeof(msg), "Counter Value: %d", g_st->counter);
  x4_gfx_font_center(ctx->gfx, X4_UI_WIDTH / 2, 165, X4_FONT_LG,
                     msg, X4_COLOR_BLACK);
}

static bool hello_event(struct x4_app_ctx_s *ctx,
                        const struct x4_input_event_s *evt, void *priv)
{
  (void)priv;
  if (evt->button == X4_BTN_BACK && evt->type == X4_EVT_PRESS)
    {
      x4_app_exit(ctx);
      return false;
    }

  if (evt->button == X4_BTN_UP &&
      (evt->type == X4_EVT_PRESS || evt->type == X4_EVT_REPEAT))
    {
      g_st->counter++;
      return true; /* Marks frame dirty for automatic sub-window flush */
    }

  if (evt->button == X4_BTN_CONFIRM && evt->type == X4_EVT_PRESS)
    {
      x4_ui_show_toast(ctx->gfx, "Hello!", "Sub-window toast flushed");
      return true;
    }

  return false;
}

const struct x4_applet_s g_hello_applet =
{
  .name      = "Hello Applet",
  .subtitle  = "Minimal libx4sdk example",
  .icon_id   = X4_ICON_CHIP,
  .on_enter  = hello_enter,
  .on_render = hello_render,
  .on_event  = hello_event,
  .on_leave  = hello_leave,
};
```

To expose the applet in the Launcher's **X4 Applets Drawer** (`RIGHT` from Home), add `&g_hello_applet` to `g_x4_builtin_applets[]` in `apps/examples/x4_launcher/x4_applets_builtin.c`.

To instead run an applet as a **standalone NSH command**:

```c
int main(int argc, char *argv[])
{
  (void)argc;
  (void)argv;
  return x4_applet_run_standalone(&g_hello_applet, 5UL * 60UL * 1000UL);
}
```

---

## 3. Device Performance Best Practices on XTEINK X4

1. **Allocate Large Buffers Only While Active:** The ESP32-C3 has 400 KB internal SRAM and no PSRAM (with ~96 KB reserved for dual E-Paper framebuffers + Wi-Fi/TCP/IP IOBs). Allocate buffers in `on_enter` and `free()` them in `on_leave`.
2. **Use Sub-Window Flushes for Small Dynamic Widgets:** `x4_epd_fb.c` automatically diffs `g_x4_fbmem` against `g_x4_prev_fbmem` using 32-bit words and only transmits dirty sub-windows over SPI2. When updating a single widget without redrawing full screen chrome, call `x4_gfx_flush_rect(ctx->gfx, x, y, w, h)` and return `false` from `on_event` (see `g_x4_tally_applet` in `x4_applets_builtin.c`).
3. **Avoid Floating-Point in Loops:** ESP32-C3 (`rv32imc`) has no hardware FPU; stick to integer/fixed-point arithmetic (`bat_mv`, `temp_dc` tenths of °C, `pct` 0..100).
4. **Store Persistent Settings in `/data`:** Internal flash at `0x300000` (512 KB wear-leveled SPIFFS) is mounted at `/data` and survives reboots, deep sleep, and `esptool write_flash 0x0 nuttx.bin` firmware updates. Use `x4_hw_settings_set()` / `x4_hw_settings_get()` (or write applet files under `/data/`) for user settings that should persist without a MicroSD card.

---

## 4. Building Standalone MicroSD Apps (`.x4app`)

External `.x4app` apps compile **without needing the NuttX source tree** using `sdk_apps/`:

- Header: `sdk_apps/x4app_sdk.h` (`X4APP_METADATA(...)` + `int X4APP_ENTRY x4app_main(ctx, sdk)`)
- Linker script: `sdk_apps/x4app.ld` (links `.text` in IRAM `0x40380000` and `.rodata`/`.data`/`.bss` in DRAM `0x3fc80000 + text_size` so PC-relative `auipc` accesses resolve natively to byte-accessible DRAM on ESP32-C3)
- Packer & static relocation verifier: `sdk_apps/pack_x4app.py`
- Build script:
  ```powershell
  powershell -ExecutionPolicy Bypass -File sdk_apps\build_sd_apps.ps1
  ```
- Deployment:
  - Copy `sdk_apps/dist/*.x4app` to `/apps/` on a FAT32 MicroSD card (mounted at `/mnt/sd/apps/`).
  - Open **X4 Applets** (`RIGHT` from Home, or press `RIGHT` inside Applets to rescan) OR select any `*.x4app` directly in **MicroSD File Browser**.
- Automatic Garbage Collection for `.x4app` & Hosted Applets:
  - `sdk->mem_alloc`, `sdk->mem_calloc`, `sdk->mem_realloc`, `sdk->gc_alloc_atomic`, and `sdk->gc_strdup` are automatically tracked in an app-scoped GC context (`0 B` idle RAM when closed).
  - Unreachable allocations are swept automatically via iterative conservative mark-and-sweep (`sdk->gc_collect()`, low-heap/churn thresholds, and 500 ms idle ticks in hosted applets), explicit `sdk->mem_free()` remains `O(1)` with double-free protection, and **100% of remaining allocations are reclaimed automatically on app exit**.
  - Run `x4diag gc` from `nsh>` to execute an on-device mark-and-sweep & zero-leak verification benchmark.

---

## 5. MicroSD Firmware Loader (`.bin` Chainload & In-Place Install)

Selecting any ESP32-C3 `*.bin` file in **MicroSD File Browser** (or running `x4diag fw info|chainload|install <path.bin>`) validates the `0xE9` image header, target chip ID (`0x0005` ESP32-C3), segment bounds, and XOR checksum, then offers two execution modes via `/dev/fwslot` (`0x400000..0x7fffff`, 4 MB Slot B):

1. **Chainload in Slot B (`0x400000`)**:
   - Streams and readback-verifies the `.bin` into `0x400000`, loads RAM segments, remaps the ESP32-C3 Cache MMU (`DR_REG_MMU_TABLE`) to Slot B, and jumps directly to the image entry point.
   - Supports **NuttX Direct-Boot (`nuttx.bin`)**, **Standalone ESP-IDF / Arduino App (`firmware.bin`)**, and **Merged Full-Flash (`0x0`)** images.
   - **Non-destructive:** Any hardware reset or power-cycle boots straight back into primary X4 OS at `0x000000`.
2. **Install to Internal Flash (`0x000000`)**:
   - Requires explicit two-step confirmation on device (`--yes` on CLI) and a `0x0`-bootable image `<= 3 MB` so `/data` (`0x300000..0x37ffff`) is never overwritten.
   - Stages and readback-verifies 100% of the image in Slot B (`0x400000`) first (so a bad MicroSD card or mid-read error cannot touch `0x000000`), then executes a self-contained high-IRAM mask-ROM sector copier (`0x400000 -> 0x000000`) and cold-reboots into the new firmware.

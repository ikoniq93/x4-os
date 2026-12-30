# X4 OS — Apache NuttX for the XTEINK X4

A lightweight **Apache NuttX**-based operating system, E-Paper launcher, developer SDK (`libx4sdk`), and dynamic `.x4app` runtime for the **XTEINK X4** ESP32-C3 e-reader.

## Features

- **4.26" E-Paper Display (`GDEQ0426T82` / `SSD1677`)**: 800×480 monochrome panel rotated 270° to **480×800 portrait** over 20 MHz `SPI2` with FNV-1a dirty-tile hashing (`3 KB` vs `48 KB` shadow buffer), sub-window partial refresh, smooth fast-full cleaning, and rounded-corner vector graphics (`x4_gfx`).
- **E-Paper Launcher & Diagnostics**: Card-based portrait launcher with live hardware telemetry, MicroSD file browser, Wi-Fi manager, firmware loader, and `x4diag` NSH CLI tool.
- **Wi-Fi STA + DHCP + On-Screen Keyboard**: 2.4 GHz scanning/connection with `MIN_MODEM` power saving and a built-in E-Paper On-Screen Keyboard (OSK) for passphrase entry.
- **Persistent `/data` Settings (SPIFFS)**: Stores user settings and Wi-Fi credentials in internal flash (`0x300000–0x37FFFF`) so preferences survive firmware updates.
- **Graceful Power Management**: Short-press `PWR` for fast-full screen clean; long-hold `PWR` (`>= 0.6 s`) for Suspend-to-RAM (plus Deep Hibernate support and battery idle auto-sleep).
- **Dynamic MicroSD `.x4app` Loader + Hybrid GC**: Dual-bus RISC-V relocating loader (`IRAM`/`DRAM`) runs standalone `.x4app` applets directly from `/mnt/sd/apps/` inside an app-scoped conservative mark-and-sweep garbage collector with 100% exit reclamation (`0 B` idle RAM).
- **Dual-Mode MicroSD `.bin` Firmware Loader**: Validates ESP32-C3 firmware images, stages them to **Slot B** (`0x400000–0x7FFFFF`), and supports both one-shot chainloading and 2-step confirmed `0x0000` installation.

---

## Hardware Pinout (Xteink X4)

| Subsystem | Specification |
| :--- | :--- |
| **MCU** | Espressif **ESP32-C3** (RISC-V `rv32imc` @ 160 MHz, 400 KB SRAM, no PSRAM) |
| **Flash** | 16 MB DIO SPI Flash (`0x000000–0xFFFFFF`) |
| **Display** | 4.26" 800×480 Monochrome E-Paper (`SSD1677`, rotated to `480×800`) |
| **Storage** | MicroSD (16 MHz shared `SPI2`, `/mnt/sd`) + 512 KB internal SPIFFS (`/data`) + 4 MB Slot B (`/dev/fwslot`) |
| **Console** | Native USB Serial/JTAG (`nsh>`) |

| Function | ESP32-C3 GPIO | Notes |
| :--- | :--- | :--- |
| `SPI2_SCK` | `GPIO 8` | Shared between E-Paper & MicroSD |
| `SPI2_MISO` | `GPIO 7` | MicroSD MISO |
| `SPI2_MOSI` | `GPIO 10` | Shared between E-Paper & MicroSD |
| `EPD_CS` | `GPIO 21` | E-Paper Chip Select (`20 MHz`) |
| `EPD_DC` | `GPIO 4` | E-Paper Data/Command |
| `EPD_RST` | `GPIO 5` | E-Paper Reset |
| `EPD_BUSY` | `GPIO 6` | E-Paper Busy |
| `SD_CS` | `GPIO 12` | MicroSD Chip Select (`16 MHz`) |
| `BTN_POWER` | `GPIO 3` | Active LOW, wake source (`/dev/gpio0`) |
| `BTN_ADC1` | `GPIO 1` | ADC1 resistor ladder (Back, Confirm, Left, Right) |
| `BTN_ADC2` | `GPIO 2` | ADC1 resistor ladder (Up, Down) |
| `BAT_ADC` | `GPIO 0` | Battery voltage divider |
| `USB_DETECT` | `GPIO 20` | USB power / charging state (`/dev/gpio1`) |

> `GPIO 11–17` are reserved for internal SPI flash; `GPIO 18–19` are reserved for native USB Serial/JTAG.

---

## Repository Structure

This repository is a clean overlay on top of pinned **Apache NuttX** and **nuttx-apps** commits:

```text
├── overlay/
│   ├── nuttx/boards/risc-v/esp32c3/xteink-x4/   # Board support, defconfig, SSD1677 FB, SPI/GPIO
│   └── apps/
│       ├── examples/x4_launcher/                # Launcher UI, built-in applets & x4diag CLI
│       ├── include/x4sdk/                       # libx4sdk public headers
│       └── system/x4sdk/                        # libx4sdk (gfx, ui, input, power, gc, hw, loader)
├── patches/
│   ├── nuttx.patch                              # Pinned upstream apache/nuttx patch
│   ├── nuttx-apps.patch                         # Pinned upstream apache/nuttx-apps patch (readline VT100 fix)
│   └── esp-hal-3rdparty.patch                   # Guard AMPDU macros in sdkconfig.h when disabled
├── sdk_apps/                                    # Standalone MicroSD .x4app SDK & example apps
│   ├── x4app_sdk.h
│   ├── x4app.ld
│   ├── pack_x4app.py
│   ├── build_sd_apps.ps1
│   └── examples/                                # snake_app.c, stopwatch_app.c
├── scripts/
│   ├── setup_nuttx.ps1                          # Clone pinned NuttX, apply patches & overlays
│   └── sync_from_nuttxspace.ps1                 # Export local nuttxspace/ changes back to overlay/patches
└── docs/
    └── X4_SDK_GUIDE.md                          # Developer guide for libx4sdk & applets
```

---

## Flashing Prebuilt Firmware

> **Back up your factory 16 MB flash first** before flashing custom firmware:
> ```powershell
> esptool --chip esp32c3 read-flash 0x0 0x1000000 x4_factory_backup.bin
> ```

1. Download `nuttx.bin` (and optional `snake.x4app` / `stopwatch.x4app`) from the [Releases](https://github.com/ikoniq93/x4-os/releases) page.
2. Flash `nuttx.bin` at offset `0x0`:
   ```powershell
   esptool --chip esp32c3 --baud 460800 write-flash 0x0 nuttx.bin
   ```
3. *(Optional)* Copy `.x4app` files into `/apps/` on your FAT32 MicroSD card to launch them from the **Applets** menu (or open them directly from the **Files** browser).

---

## Building from Source (Windows PowerShell)

### Prerequisites
- `git`, `cmake`, `ninja`, `python` (`esptool` installed)
- `riscv32-esp-elf-gcc` toolchain on `PATH` (or installed via PlatformIO)

### Build Steps

```powershell
# 1. Clone pinned apache/nuttx & apache/nuttx-apps, apply patches, and install overlays
.\scripts\setup_nuttx.ps1

# 2. Initial CMake configure (fetches esp-hal-3rdparty into nuttxspace/build)
cmake -B nuttxspace/build -S nuttxspace/nuttx -DBOARD_CONFIG=xteink-x4:launcher -GNinja

# 3. Apply the esp-hal-3rdparty AMPDU macro guard patch
.\scripts\setup_nuttx.ps1 -ApplyHalPatch

# 4. Build nuttx.bin
cmake --build nuttxspace/build
```

The resulting image is generated at `nuttxspace/build/nuttx.bin`.

### Pinned Upstream Commits
- `apache/nuttx`: `3cab7bd14611c77becae14416cb4060c24711efe`
- `apache/nuttx-apps`: `133785f38318f2fa653d59d059bed54096aeff7c`

---

## Building MicroSD `.x4app` Applets

```powershell
.\sdk_apps\build_sd_apps.ps1
```

Outputs `snake.x4app` and `stopwatch.x4app` to `sdk_apps/dist/`. Copy them to `/apps/` on your MicroSD card.

See [docs/X4_SDK_GUIDE.md](docs/X4_SDK_GUIDE.md) for the full `libx4sdk` API reference and applet templates.

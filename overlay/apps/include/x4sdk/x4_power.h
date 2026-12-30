#ifndef __APPS_INCLUDE_X4SDK_X4_POWER_H
#define __APPS_INCLUDE_X4SDK_X4_POWER_H

#include <stdbool.h>
#include <stdint.h>

#include <x4sdk/x4_gfx.h>
#include <x4sdk/x4_hw.h>
#include <x4sdk/x4_input.h>

/* Draw the X4 OS Sleep / Deep Hibernate lockscreen */

void x4_power_draw_lockscreen(struct x4_gfx_s *gfx,
                              const struct x4_telemetry_s *tel,
                              bool sd_mounted, uint32_t sd_free_mb,
                              bool deep_hibernate);

/* Graceful Suspend-to-RAM (deep_hibernate=false) or Deep Hibernate
 * (deep_hibernate=true). Automatically syncs filesystems, stops wlan0 radio,
 * draws the lockscreen, discharges & hibernates SSD1677, sleeps until GPIO3
 * Power button wakeup, wakes SSD1677, and optionally restores Wi-Fi.
 */

void x4_power_enter_sleep(struct x4_gfx_s *gfx,
                          struct x4_input_s *input,
                          struct x4_hw_status_s *hw,
                          bool deep_hibernate);

/* Warm reboot via NuttX boardctl(BOARDIOC_RESET) */

void x4_power_reboot(void);

#endif /* __APPS_INCLUDE_X4SDK_X4_POWER_H */

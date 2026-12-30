#ifndef __APPS_INCLUDE_X4SDK_X4_INPUT_H
#define __APPS_INCLUDE_X4SDK_X4_INPUT_H

#include <stdbool.h>
#include <stdint.h>

enum x4_btn_e
{
  X4_BTN_NONE = 0,
  X4_BTN_UP,
  X4_BTN_DOWN,
  X4_BTN_LEFT,
  X4_BTN_RIGHT,
  X4_BTN_CONFIRM,
  X4_BTN_BACK,
  X4_BTN_POWER
};

enum x4_evt_type_e
{
  X4_EVT_NONE = 0,
  X4_EVT_PRESS,      /* Initial debounced press (for non-power buttons) */
  X4_EVT_REPEAT,     /* Key-repeat tick while directional button is held */
  X4_EVT_LONG_PRESS, /* Held >= 600 ms (emitted once per hold, incl. Power) */
  X4_EVT_SHORT_TAP   /* Released < 600 ms (used for Power tap vs hold) */
};

struct x4_input_event_s
{
  enum x4_btn_e      button;
  enum x4_evt_type_e type;
  uint32_t           held_ms;
};

struct x4_telemetry_s
{
  int32_t bat_mv;
  int32_t adc1_mv;
  int32_t adc2_mv;
  uint8_t bat_pct;
  bool    adc1_ok;
  bool    adc2_ok;
  bool    pwr_down;
  bool    usb_conn;
};

struct x4_input_s
{
  int                   adc_fd;
  int                   gpio_pwr_fd;
  int                   gpio_usb_fd;
  int32_t               adc1_idle_mv;
  int32_t               adc2_idle_mv;
  int32_t               bat_ema_mv;
  enum x4_btn_e         held_btn;
  uint32_t              held_ms;
  uint32_t              next_repeat_ms;
  bool                  long_fired;
  uint32_t              housekeep_ms;
  uint32_t              idle_ms;
  struct x4_telemetry_s tel;
};

int  x4_input_open(struct x4_input_s *in);
void x4_input_close(struct x4_input_s *in);

/* Force a full sample including battery EMA and USB detect */

void x4_input_sample_all(struct x4_input_s *in);

/* Poll buttons over one tick_ms slice (e.g., 25 ms). Automatically throttles
 * slow battery/USB housekeeping and emits press, repeat, and long-press events.
 */

bool x4_input_poll(struct x4_input_s *in, uint32_t tick_ms,
                   struct x4_input_event_s *out_evt);

void x4_input_reset_state(struct x4_input_s *in);

#endif /* __APPS_INCLUDE_X4SDK_X4_INPUT_H */

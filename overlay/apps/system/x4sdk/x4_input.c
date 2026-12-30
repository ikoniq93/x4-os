#include <nuttx/config.h>

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <nuttx/analog/adc.h>
#include <nuttx/analog/ioctl.h>
#include <nuttx/ioexpander/gpio.h>

#include <x4sdk/x4_input.h>

/* ADC millivolt thresholds for X4 resistor ladders.
 * ESP32-C3 ADC_ATTEN_DB_12 curve-fitting calibration saturates around
 * ~2700-3050 mV when pulled to 3.3 V, so idle voltage is anchored per-boot.
 */
#define X4_MV_IDLE_DEFAULT   2850
#define X4_MV_IDLE_MIN_BOOT  2550
#define X4_MV_IDLE_MARGIN    170
#define X4_MV_UNCAL_CUTOFF   3500

#define X4_MV_RIGHT_MAX      380
#define X4_MV_LEFT_MIN       700
#define X4_MV_LEFT_MAX       1520
#define X4_MV_CONFIRM_MIN    1580
#define X4_MV_CONFIRM_MAX    2220
#define X4_MV_BACK_MIN       2230

#define X4_MV_DOWN_MAX       380
#define X4_MV_UP_MIN         1200
#define X4_MV_UP_MAX         2150

#define X4_REPEAT_INITIAL_MS 420
#define X4_REPEAT_PERIOD_MS  160
#define X4_LONG_PRESS_MS     600
#define X4_HOUSEKEEP_MS      1000

static uint8_t x4_bat_mv_to_pct(int32_t mv)
{
  if (mv <= 3300)
    {
      return 0;
    }

  if (mv >= 4180)
    {
      return 100;
    }

  return (uint8_t)(((mv - 3300) * 100) / (4180 - 3300));
}

static void x4_sample_hw(struct x4_input_s *in, bool full_housekeep)
{
  struct adc_msg_s samples[4];
  ssize_t nbytes;
  bool val = false;

  if (in->gpio_pwr_fd >= 0 &&
      ioctl(in->gpio_pwr_fd, GPIOC_READ, (unsigned long)&val) == 0)
    {
      in->tel.pwr_down = !val;
    }

  if (full_housekeep && in->gpio_usb_fd >= 0 &&
      ioctl(in->gpio_usb_fd, GPIOC_READ, (unsigned long)&val) == 0)
    {
      in->tel.usb_conn = val;
    }

  in->tel.adc1_ok = false;
  in->tel.adc2_ok = false;

  if (in->adc_fd >= 0)
    {
      ioctl(in->adc_fd, ANIOC_RESET_FIFO, 0);
      if (ioctl(in->adc_fd, ANIOC_TRIGGER, 0) == 0)
        {
          nbytes = read(in->adc_fd, samples, sizeof(samples));
          if (nbytes > 0)
            {
              int n = (int)(nbytes / sizeof(struct adc_msg_s));
              for (int i = 0; i < n; i++)
                {
                  if (samples[i].am_channel == 0 && full_housekeep)
                    {
                      int32_t raw_bat = samples[i].am_data * 2;
                      if (in->bat_ema_mv <= 0)
                        {
                          in->bat_ema_mv = raw_bat;
                        }
                      else
                        {
                          in->bat_ema_mv = (in->bat_ema_mv * 3 + raw_bat) / 4;
                        }

                      in->tel.bat_mv  = in->bat_ema_mv;
                      in->tel.bat_pct = x4_bat_mv_to_pct(in->bat_ema_mv);
                    }
                  else if (samples[i].am_channel == 1)
                    {
                      in->tel.adc1_mv = samples[i].am_data;
                      in->tel.adc1_ok = true;
                    }
                  else if (samples[i].am_channel == 2)
                    {
                      in->tel.adc2_mv = samples[i].am_data;
                      in->tel.adc2_ok = true;
                    }
                }
            }
        }
    }

  if (in->tel.adc1_ok &&
      in->tel.adc1_mv > in->adc1_idle_mv &&
      in->tel.adc1_mv <= 4500)
    {
      in->adc1_idle_mv = in->tel.adc1_mv;
    }

  if (in->tel.adc2_ok &&
      in->tel.adc2_mv > in->adc2_idle_mv &&
      in->tel.adc2_mv <= 4500)
    {
      in->adc2_idle_mv = in->tel.adc2_mv;
    }
}

static enum x4_btn_e x4_decode_btn(const struct x4_input_s *in)
{
  const struct x4_telemetry_s *t = &in->tel;

  if (t->pwr_down)
    {
      return X4_BTN_POWER;
    }

  if (t->adc1_ok)
    {
      if (in->adc1_idle_mv > X4_MV_UNCAL_CUTOFF)
        {
          int32_t raw = (t->adc1_mv * 4095) / 4400;
          if (raw < 3850)
            {
              if (raw <= 325)
                {
                  return X4_BTN_RIGHT;
                }

              if (raw >= 1150 && raw <= 1790)
                {
                  return X4_BTN_LEFT;
                }

              if (raw >= 2335 && raw <= 2975)
                {
                  return X4_BTN_CONFIRM;
                }

              if (raw >= 3150 && raw <= 3790)
                {
                  return X4_BTN_BACK;
                }
            }
        }
      else if (t->adc1_mv < in->adc1_idle_mv - X4_MV_IDLE_MARGIN)
        {
          if (t->adc1_mv <= X4_MV_RIGHT_MAX)
            {
              return X4_BTN_RIGHT;
            }

          if (t->adc1_mv >= X4_MV_LEFT_MIN && t->adc1_mv <= X4_MV_LEFT_MAX)
            {
              return X4_BTN_LEFT;
            }

          if (t->adc1_mv >= X4_MV_CONFIRM_MIN &&
              t->adc1_mv <= X4_MV_CONFIRM_MAX)
            {
              return X4_BTN_CONFIRM;
            }

          if (t->adc1_mv >= X4_MV_BACK_MIN)
            {
              return X4_BTN_BACK;
            }
        }
    }

  if (t->adc2_ok)
    {
      if (in->adc2_idle_mv > X4_MV_UNCAL_CUTOFF)
        {
          int32_t raw = (t->adc2_mv * 4095) / 4400;
          if (raw < 3850)
            {
              if (raw <= 325)
                {
                  return X4_BTN_DOWN;
                }

              if (raw >= 1885 && raw <= 2525)
                {
                  return X4_BTN_UP;
                }
            }
        }
      else if (t->adc2_mv < in->adc2_idle_mv - X4_MV_IDLE_MARGIN)
        {
          if (t->adc2_mv <= X4_MV_DOWN_MAX)
            {
              return X4_BTN_DOWN;
            }

          if (t->adc2_mv >= X4_MV_UP_MIN && t->adc2_mv <= X4_MV_UP_MAX)
            {
              return X4_BTN_UP;
            }
        }
    }

  return X4_BTN_NONE;
}

static bool x4_is_repeatable(enum x4_btn_e btn)
{
  return (btn == X4_BTN_UP || btn == X4_BTN_DOWN ||
          btn == X4_BTN_LEFT || btn == X4_BTN_RIGHT);
}

int x4_input_open(struct x4_input_s *in)
{
  memset(in, 0, sizeof(*in));
  in->adc_fd       = open("/dev/adc0", O_RDONLY);
  in->gpio_pwr_fd  = open("/dev/gpio0", O_RDONLY);
  in->gpio_usb_fd  = open("/dev/gpio1", O_RDONLY);
  in->adc1_idle_mv = X4_MV_IDLE_DEFAULT;
  in->adc2_idle_mv = X4_MV_IDLE_DEFAULT;

  x4_sample_hw(in, true);
  if (in->tel.adc1_ok && in->tel.adc1_mv >= X4_MV_IDLE_MIN_BOOT)
    {
      in->adc1_idle_mv = in->tel.adc1_mv;
    }

  if (in->tel.adc2_ok && in->tel.adc2_mv >= X4_MV_IDLE_MIN_BOOT)
    {
      in->adc2_idle_mv = in->tel.adc2_mv;
    }

  return (in->adc_fd >= 0 || in->gpio_pwr_fd >= 0) ? 0 : -ENODEV;
}

void x4_input_close(struct x4_input_s *in)
{
  if (in->adc_fd >= 0)
    {
      close(in->adc_fd);
      in->adc_fd = -1;
    }

  if (in->gpio_pwr_fd >= 0)
    {
      close(in->gpio_pwr_fd);
      in->gpio_pwr_fd = -1;
    }

  if (in->gpio_usb_fd >= 0)
    {
      close(in->gpio_usb_fd);
      in->gpio_usb_fd = -1;
    }
}

void x4_input_sample_all(struct x4_input_s *in)
{
  x4_sample_hw(in, true);
  in->housekeep_ms = 0;
}

void x4_input_reset_state(struct x4_input_s *in)
{
  in->held_btn       = X4_BTN_NONE;
  in->held_ms        = 0;
  in->next_repeat_ms = 0;
  in->long_fired     = false;
  in->idle_ms        = 0;
}

bool x4_input_poll(struct x4_input_s *in, uint32_t tick_ms,
                   struct x4_input_event_s *out_evt)
{
  enum x4_btn_e cur;
  bool do_housekeep = false;

  if (out_evt != NULL)
    {
      out_evt->button  = X4_BTN_NONE;
      out_evt->type    = X4_EVT_NONE;
      out_evt->held_ms = 0;
    }

  in->housekeep_ms += tick_ms;
  if (in->housekeep_ms >= X4_HOUSEKEEP_MS)
    {
      in->housekeep_ms = 0;
      do_housekeep     = true;
    }

  x4_sample_hw(in, do_housekeep);
  cur = x4_decode_btn(in);

  if (cur == X4_BTN_NONE)
    {
      /* If Power was released before long-press threshold, emit SHORT_TAP */

      if (in->held_btn == X4_BTN_POWER && !in->long_fired && in->held_ms > 0)
        {
          if (out_evt != NULL)
            {
              out_evt->button  = X4_BTN_POWER;
              out_evt->type    = X4_EVT_SHORT_TAP;
              out_evt->held_ms = in->held_ms;
            }

          in->held_btn   = X4_BTN_NONE;
          in->held_ms    = 0;
          in->long_fired = false;
          in->idle_ms    = 0;
          return true;
        }

      in->held_btn       = X4_BTN_NONE;
      in->held_ms        = 0;
      in->next_repeat_ms = 0;
      in->long_fired     = false;
      in->idle_ms       += tick_ms;
      return false;
    }

  in->idle_ms = 0;

  if (cur != in->held_btn)
    {
      /* 15 ms debounce confirmation on newly detected button */

      usleep(15000);
      x4_sample_hw(in, false);
      if (x4_decode_btn(in) != cur)
        {
          return false;
        }

      in->held_btn       = cur;
      in->held_ms        = 15;
      in->next_repeat_ms = X4_REPEAT_INITIAL_MS;
      in->long_fired     = false;

      /* Defer BTN_POWER emission so tap vs hold (600 ms) are distinct */

      if (cur == X4_BTN_POWER)
        {
          return false;
        }

      if (out_evt != NULL)
        {
          out_evt->button  = cur;
          out_evt->type    = X4_EVT_PRESS;
          out_evt->held_ms = in->held_ms;
        }

      return true;
    }

  /* Same button remains held */

  in->held_ms += tick_ms;

  if (!in->long_fired && in->held_ms >= X4_LONG_PRESS_MS &&
      (cur == X4_BTN_POWER || cur == X4_BTN_CONFIRM || cur == X4_BTN_BACK))
    {
      in->long_fired = true;
      if (out_evt != NULL)
        {
          out_evt->button  = cur;
          out_evt->type    = X4_EVT_LONG_PRESS;
          out_evt->held_ms = in->held_ms;
        }

      return true;
    }

  if (x4_is_repeatable(cur) && in->held_ms >= in->next_repeat_ms)
    {
      in->next_repeat_ms += X4_REPEAT_PERIOD_MS;
      if (out_evt != NULL)
        {
          out_evt->button  = cur;
          out_evt->type    = X4_EVT_REPEAT;
          out_evt->held_ms = in->held_ms;
        }

      return true;
    }

  return false;
}

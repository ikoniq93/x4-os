#include <nuttx/config.h>

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

#include <nuttx/ioexpander/gpio.h>
#include <arch/board/board.h>
#include <arch/chip/gpio_sig_map.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wundef"
#include "driver/gpio.h"
#pragma GCC diagnostic pop

#include "espressif/esp_gpio.h"

extern void esp_deep_sleep_wakeup_io_reset(void);

#if defined(CONFIG_DEV_GPIO) && !defined(CONFIG_GPIO_LOWER_HALF)

struct x4_gpio_dev_s
{
  struct gpio_dev_s gpio;
  uint8_t           pin;
  bool              pullup;
};

static int x4_gpin_read(struct gpio_dev_s *dev, bool *value)
{
  struct x4_gpio_dev_s *priv = (struct x4_gpio_dev_s *)dev;
  DEBUGASSERT(priv != NULL && value != NULL);
  *value = esp_gpioread(priv->pin);
  return OK;
}

static int x4_gpin_setpintype(struct gpio_dev_s *dev,
                              enum gpio_pintype_e pintype)
{
  struct x4_gpio_dev_s *priv = (struct x4_gpio_dev_s *)dev;
  DEBUGASSERT(priv != NULL);

  switch (pintype)
    {
      case GPIO_INPUT_PIN:
        esp_configgpio(priv->pin, INPUT);
        break;
      case GPIO_INPUT_PIN_PULLUP:
        esp_configgpio(priv->pin, INPUT_PULLUP);
        break;
      case GPIO_INPUT_PIN_PULLDOWN:
        esp_configgpio(priv->pin, INPUT_PULLDOWN);
        break;
      default:
        return -EINVAL;
    }

  return OK;
}

static const struct gpio_operations_s g_x4_gpin_ops =
{
  .go_read       = x4_gpin_read,
  .go_write      = NULL,
  .go_attach     = NULL,
  .go_enable     = NULL,
  .go_setpintype = x4_gpin_setpintype,
};

static struct x4_gpio_dev_s g_x4_gpins[BOARD_NGPIOIN] =
{
  {
    .pin    = X4_PIN_BTN_POWER,
    .pullup = true,
  },
  {
    .pin    = X4_PIN_USB_DETECT,
    .pullup = false,
  },
};

int esp_gpio_init(void)
{
  /* Release any deep-sleep pad hold on GPIO0..5 after hibernate wakeup */

  esp_deep_sleep_wakeup_io_reset();

  for (int i = 0; i < BOARD_NGPIOIN; i++)
    {
      g_x4_gpins[i].gpio.gp_pintype = g_x4_gpins[i].pullup ?
                                      GPIO_INPUT_PIN_PULLUP :
                                      GPIO_INPUT_PIN;
      g_x4_gpins[i].gpio.gp_ops     = &g_x4_gpin_ops;

      esp_configgpio(g_x4_gpins[i].pin,
                     g_x4_gpins[i].pullup ? INPUT_PULLUP : INPUT);
      gpio_pin_register(&g_x4_gpins[i].gpio, i);
    }

  /* Ensure GPIO3 (Power button) never isolates or floats in sleep mode */

  gpio_sleep_set_direction(X4_PIN_BTN_POWER, GPIO_MODE_INPUT);
  gpio_sleep_set_pull_mode(X4_PIN_BTN_POWER, GPIO_PULLUP_ONLY);
  gpio_sleep_sel_dis(X4_PIN_BTN_POWER);

  return OK;
}

#endif /* CONFIG_DEV_GPIO && !CONFIG_GPIO_LOWER_HALF */

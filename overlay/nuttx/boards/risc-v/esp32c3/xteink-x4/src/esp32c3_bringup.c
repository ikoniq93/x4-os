#include <nuttx/config.h>

#include <nuttx/debug.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <syslog.h>
#include <sys/mount.h>
#include <sys/stat.h>

#include <nuttx/fs/fs.h>
#include <nuttx/mtd/mtd.h>

#include "espressif/esp_start.h"

#ifdef CONFIG_ESPRESSIF_SPIFLASH
#  include "espressif/esp_spiflash_mtd.h"
#endif

#ifdef CONFIG_ESPRESSIF_ADC
#  include "esp_board_adc.h"
#endif

#ifdef CONFIG_TIMER
#  include "espressif/esp_gptimer.h"
#endif

#ifdef CONFIG_ONESHOT
#  include "espressif/esp_oneshot.h"
#endif

#ifdef CONFIG_RTC_DRIVER
#  include "espressif/esp_rtc.h"
#endif

#ifdef CONFIG_DEV_GPIO
#  include "espressif/esp_gpio.h"
#endif

#ifdef CONFIG_ESPRESSIF_SPI
#  include "espressif/esp_spi.h"
#  include "esp_board_spidev.h"
#endif

#ifdef CONFIG_MMCSD_SPI
#  include "esp_board_mmcsd.h"
#endif

#ifdef CONFIG_SYSTEM_NXDIAG_ESPRESSIF_CHIP_WO_TOOL
#  include "espressif/esp_nxdiag.h"
#endif

#ifdef CONFIG_VIDEO_FB
#  include <nuttx/video/fb.h>
#endif

#ifdef CONFIG_ESPRESSIF_TEMP
#  include "espressif/esp_temperature_sensor.h"
#endif

#ifdef CONFIG_ESPRESSIF_WIFI
#  include "esp_board_wlan.h"
#endif

#include <arch/board/board.h>
#include "xteink-x4.h"

#ifdef CONFIG_ESPRESSIF_SPIFLASH
static ssize_t x4_fwslot_read(FAR struct file *filep, FAR char *buffer,
                              size_t buflen)
{
  FAR struct mtd_dev_s *mtd = filep->f_inode->i_private;
  off_t pos = filep->f_pos;
  ssize_t nread;

  if (mtd == NULL || buffer == NULL)
    {
      return -EINVAL;
    }

  if (pos >= (off_t)X4_FW_SLOTB_MAXSIZE)
    {
      return 0;
    }

  if (pos + (off_t)buflen > (off_t)X4_FW_SLOTB_MAXSIZE)
    {
      buflen = (size_t)((off_t)X4_FW_SLOTB_MAXSIZE - pos);
    }

  nread = MTD_READ(mtd, pos, buflen, (FAR uint8_t *)buffer);
  if (nread > 0)
    {
      filep->f_pos += nread;
    }

  return nread;
}

static ssize_t x4_fwslot_write(FAR struct file *filep,
                               FAR const char *buffer, size_t buflen)
{
  FAR struct mtd_dev_s *mtd = filep->f_inode->i_private;
  struct mtd_geometry_s geo;
  off_t pos = filep->f_pos;
  size_t done = 0;
  int ret;

  if (mtd == NULL || buffer == NULL)
    {
      return -EINVAL;
    }

  ret = MTD_IOCTL(mtd, MTDIOC_GEOMETRY, (unsigned long)((uintptr_t)&geo));
  if (ret < 0 || geo.blocksize == 0 || geo.erasesize == 0)
    {
      return -EIO;
    }

  /* Require block-aligned writes (4 KB streaming chunks from stager) */

  if ((pos % (off_t)geo.blocksize) != 0 || (buflen % geo.blocksize) != 0)
    {
      return -EINVAL;
    }

  if (pos + (off_t)buflen > (off_t)X4_FW_SLOTB_MAXSIZE)
    {
      return -ENOSPC;
    }

  while (done < buflen)
    {
      off_t cur = pos + (off_t)done;
      size_t rem = buflen - done;
      size_t step = geo.erasesize - (size_t)(cur % (off_t)geo.erasesize);

      if (step > rem)
        {
          step = rem;
        }

      if ((cur % (off_t)geo.erasesize) == 0)
        {
          ret = MTD_ERASE(mtd, cur / (off_t)geo.erasesize, 1);
          if (ret < 0)
            {
              return (done > 0) ? (ssize_t)done : (ssize_t)ret;
            }
        }

      ret = MTD_BWRITE(mtd, cur / (off_t)geo.blocksize,
                       step / geo.blocksize,
                       (FAR const uint8_t *)buffer + done);
      if (ret < 0)
        {
          return (done > 0) ? (ssize_t)done : (ssize_t)ret;
        }

      done += step;
    }

  filep->f_pos += (off_t)done;
  return (ssize_t)done;
}

static off_t x4_fwslot_seek(FAR struct file *filep, off_t offset, int whence)
{
  off_t newpos;

  switch (whence)
    {
      case SEEK_SET:
        newpos = offset;
        break;
      case SEEK_CUR:
        newpos = filep->f_pos + offset;
        break;
      case SEEK_END:
        newpos = (off_t)X4_FW_SLOTB_MAXSIZE + offset;
        break;
      default:
        return -EINVAL;
    }

  if (newpos < 0 || newpos > (off_t)X4_FW_SLOTB_MAXSIZE)
    {
      return -EINVAL;
    }

  filep->f_pos = newpos;
  return newpos;
}

static const struct file_operations g_x4_fwslot_fops =
{
  NULL,            /* open */
  NULL,            /* close */
  x4_fwslot_read,  /* read */
  x4_fwslot_write, /* write */
  x4_fwslot_seek,  /* seek */
  NULL,            /* ioctl */
};

static int x4_init_fwslot_partition(void)
{
  struct mtd_dev_s *mtd_fw;
  int ret;

  mtd_fw = esp_spiflash_alloc_mtdpart(X4_FW_SLOTB_OFFSET,
                                      X4_FW_SLOTB_MAXSIZE);
  if (mtd_fw == NULL)
    {
      syslog(LOG_ERR, "ERROR: Failed to alloc /dev/fwslot MTD\n");
      return -ENOMEM;
    }

  ret = register_driver("/dev/fwslot", &g_x4_fwslot_fops, 0666, mtd_fw);
  if (ret < 0)
    {
      syslog(LOG_ERR, "ERROR: register_driver(/dev/fwslot) failed: %d\n",
             ret);
      return ret;
    }

  syslog(LOG_INFO, "INFO: Registered Slot-B firmware device /dev/fwslot (0x%x, %u KB)\n",
         (unsigned int)X4_FW_SLOTB_OFFSET,
         (unsigned int)(X4_FW_SLOTB_MAXSIZE / 1024U));
  return OK;
}
#endif

#if defined(CONFIG_ESPRESSIF_SPIFLASH) && defined(CONFIG_FS_SPIFFS)
static int x4_init_data_partition(void)
{
  struct mtd_dev_s *mtd;
  struct file f;
  bool initialized = false;
  int ret;

  mtd = esp_spiflash_alloc_mtdpart(CONFIG_ESPRESSIF_STORAGE_MTD_OFFSET,
                                   CONFIG_ESPRESSIF_STORAGE_MTD_SIZE);
  if (mtd == NULL)
    {
      syslog(LOG_ERR, "ERROR: Failed to alloc /data SPI Flash MTD\n");
      return -ENOMEM;
    }

  ret = register_mtddriver("/dev/espflash", mtd, 0755, NULL);
  if (ret < 0)
    {
      syslog(LOG_ERR, "ERROR: register_mtddriver(/dev/espflash) failed: %d\n",
             ret);
      return ret;
    }

  ret = nx_mount("/dev/espflash", "/data", "spiffs", 0, NULL);
  if (ret == OK)
    {
      if (file_open(&f, "/data/.x4_fs_v1", O_RDONLY) == OK)
        {
          file_close(&f);
          initialized = true;
        }
      else
        {
          nx_umount2("/data", MNT_FORCE);
        }
    }

  if (!initialized)
    {
      syslog(LOG_INFO,
             "INFO: Initializing /data SPIFFS partition (0x%x, %u KB)...\n",
             (unsigned int)CONFIG_ESPRESSIF_STORAGE_MTD_OFFSET,
             (unsigned int)(CONFIG_ESPRESSIF_STORAGE_MTD_SIZE / 1024));

      ret = MTD_IOCTL(mtd, MTDIOC_BULKERASE, 0);
      if (ret < 0)
        {
          syslog(LOG_ERR, "ERROR: /data MTDIOC_BULKERASE failed: %d\n", ret);
          return ret;
        }

      ret = nx_mount("/dev/espflash", "/data", "spiffs", 0, NULL);
      if (ret < 0)
        {
          syslog(LOG_ERR, "ERROR: Failed to mount /data SPIFFS: %d\n", ret);
          return ret;
        }

      if (file_open(&f, "/data/.x4_fs_v1",
                    O_WRONLY | O_CREAT | O_TRUNC, 0644) == OK)
        {
          file_write(&f, "X4FS1\n", 6);
          file_close(&f);
        }
    }

  syslog(LOG_INFO, "INFO: Mounted persistent SPIFFS storage at /data\n");
  return OK;
}
#endif

int esp_bringup(void)
{
  int ret = OK;

#ifdef CONFIG_FS_PROCFS
  ret = nx_mount(NULL, "/proc", "procfs", 0, NULL);
  if (ret < 0)
    {
      _err("Failed to mount procfs at /proc: %d\n", ret);
    }
#endif

#ifdef CONFIG_FS_TMPFS
  ret = nx_mount(NULL, CONFIG_LIBC_TMPDIR, "tmpfs", 0, NULL);
  if (ret < 0)
    {
      _err("Failed to mount tmpfs at %s: %d\n", CONFIG_LIBC_TMPDIR, ret);
    }
#endif

#if defined(CONFIG_ESPRESSIF_SPIFLASH) && defined(CONFIG_FS_SPIFFS)
  ret = x4_init_data_partition();
  if (ret < 0)
    {
      syslog(LOG_ERR, "ERROR: Failed to init /data storage: %d\n", ret);
    }
#endif

#ifdef CONFIG_ESPRESSIF_SPIFLASH
  ret = x4_init_fwslot_partition();
  if (ret < 0)
    {
      syslog(LOG_ERR, "ERROR: Failed to init /dev/fwslot: %d\n", ret);
    }
#endif

#ifdef CONFIG_TIMER
  ret = esp_timer_initialize(0);
  if (ret < 0)
    {
      _err("Failed to initialize Timer 0: %d\n", ret);
    }
#endif

#ifdef CONFIG_ONESHOT
  ret = esp_oneshot_initialize();
  if (ret < 0)
    {
      _err("Failed to initialize Oneshot Timer: %d\n", ret);
    }
#endif

#ifdef CONFIG_DEV_GPIO
  ret = esp_gpio_init();
  if (ret < 0)
    {
      syslog(LOG_ERR, "ERROR: Failed to init X4 GPIO driver: %d\n", ret);
    }
#endif

#ifdef CONFIG_ESPRESSIF_ADC
  ret = board_adc_init();
  if (ret < 0)
    {
      syslog(LOG_ERR, "ERROR: Failed to init X4 ADC driver: %d\n", ret);
    }
#endif

#ifdef CONFIG_ESPRESSIF_SPI2
  x4_spi_cs_init();
  ret = board_spidev_initialize(ESPRESSIF_SPI2);
  if (ret < 0)
    {
      syslog(LOG_ERR, "ERROR: Failed to init SPI2: %d\n", ret);
    }
#endif

#if defined(CONFIG_ESPRESSIF_SPI2) && defined(CONFIG_MMCSD_SPI)
  ret = esp_mmcsd_spi_initialize();
  if (ret < 0)
    {
      syslog(LOG_WARNING, "WARN: MicroSD slot init returned %d\n", ret);
    }
  else
    {
#  ifdef CONFIG_FS_FAT
      ret = nx_mount("/dev/mmcsd0", "/mnt/sd", "vfat", 0, NULL);
      if (ret < 0)
        {
          syslog(LOG_INFO, "INFO: No FAT MicroSD mounted at /mnt/sd (%d)\n", ret);
        }
      else
        {
          syslog(LOG_INFO, "INFO: Mounted /dev/mmcsd0 at /mnt/sd\n");
        }
#  endif
    }
#endif

#ifdef CONFIG_VIDEO_FB
  ret = fb_register(0, 0);
  if (ret < 0)
    {
      syslog(LOG_ERR, "ERROR: fb_register(0, 0) failed: %d\n", ret);
    }
#endif

#ifdef CONFIG_ESPRESSIF_TEMP
  {
    struct esp_temp_sensor_config_t cfg = TEMPERATURE_SENSOR_CONFIG(10, 50);
    ret = esp_temperature_sensor_initialize(cfg);
    if (ret < 0)
      {
        syslog(LOG_ERR, "ERROR: Failed to init temp sensor: %d\n", ret);
      }
  }
#endif

#ifdef CONFIG_RTC_DRIVER
  ret = esp_rtc_driverinit();
  if (ret < 0)
    {
      syslog(LOG_ERR, "ERROR: Failed to init RTC/HR timer: %d\n", ret);
    }
#endif

#ifdef CONFIG_ESPRESSIF_WIFI
  ret = board_wlan_init();
  if (ret < 0)
    {
      syslog(LOG_ERR, "ERROR: Failed to init Wi-Fi wlan0: %d\n", ret);
    }
#endif

#ifdef CONFIG_SYSTEM_NXDIAG_ESPRESSIF_CHIP_WO_TOOL
  ret = esp_nxdiag_initialize();
  if (ret < 0)
    {
      syslog(LOG_ERR, "ERROR: esp_nxdiag_initialize failed: %d\n", ret);
    }
#endif

  return OK;
}

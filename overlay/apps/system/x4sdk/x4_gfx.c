#include <nuttx/config.h>

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <nuttx/video/fb.h>

#include <x4sdk/x4_gfx.h>
#include "x4_font.h"

static const struct x4_font_s *x4_get_font(enum x4_font_id_e font_id)
{
  switch (font_id)
    {
      case X4_FONT_MONO:
        return &g_x4_font_mono;
      case X4_FONT_SM:
        return &g_x4_font_sm;
      case X4_FONT_LG:
        return &g_x4_font_lg;
      case X4_FONT_MD:
      default:
        return &g_x4_font_md;
    }
}

static const struct x4_glyph_s *x4_get_glyph(const struct x4_font_s *font,
                                             char ch)
{
  uint8_t idx = (uint8_t)ch;

  if (idx < 0x20 || idx > 0x7e)
    {
      idx = '?';
    }

  return &font->glyphs[idx - 0x20];
}

int x4_gfx_open(struct x4_gfx_s *ctx)
{
  struct fb_videoinfo_s vinfo;
  struct fb_planeinfo_s pinfo;
  int ret;

  memset(ctx, 0, sizeof(*ctx));
  ctx->fb_fd = open("/dev/fb0", O_RDWR);
  if (ctx->fb_fd < 0)
    {
      return -errno;
    }

  memset(&vinfo, 0, sizeof(vinfo));
  ret = ioctl(ctx->fb_fd, FBIOGET_VIDEOINFO, (unsigned long)&vinfo);
  if (ret < 0)
    {
      ret = -errno;
      close(ctx->fb_fd);
      ctx->fb_fd = -1;
      return ret;
    }

  memset(&pinfo, 0, sizeof(pinfo));
  ret = ioctl(ctx->fb_fd, FBIOGET_PLANEINFO, (unsigned long)&pinfo);
  if (ret < 0 || pinfo.fbmem == NULL)
    {
      ret = (ret < 0) ? -errno : -ENOMEM;
      close(ctx->fb_fd);
      ctx->fb_fd = -1;
      return ret;
    }

  ctx->fbmem  = (uint8_t *)pinfo.fbmem;
  ctx->fblen  = (uint32_t)pinfo.fblen;
  ctx->nat_w  = vinfo.xres;
  ctx->nat_h  = vinfo.yres;
  ctx->stride = pinfo.stride;
  return OK;
}

void x4_gfx_close(struct x4_gfx_s *ctx)
{
  if (ctx->fb_fd >= 0)
    {
      close(ctx->fb_fd);
      ctx->fb_fd = -1;
    }
}

void x4_gfx_clear(struct x4_gfx_s *ctx, uint8_t color)
{
  if (ctx->fbmem != NULL)
    {
      memset(ctx->fbmem, color ? 0xff : 0x00, ctx->fblen);
    }
}

void x4_gfx_pixel(struct x4_gfx_s *ctx, int x, int y, uint8_t color)
{
  int nx;
  int ny;
  uint32_t offset;
  uint8_t mask;

  if (ctx->fbmem == NULL ||
      x < 0 || x >= X4_UI_WIDTH || y < 0 || y >= X4_UI_HEIGHT)
    {
      return;
    }

  /* Rotate 270 deg onto 800x480 landscape panel */

  nx = y;
  ny = (int)ctx->nat_h - 1 - x;
  if (nx >= (int)ctx->nat_w || ny < 0)
    {
      return;
    }

  offset = (uint32_t)ny * ctx->stride + (uint32_t)(nx >> 3);
  mask   = (uint8_t)(0x80U >> (nx & 7));

  if (color)
    {
      ctx->fbmem[offset] |= mask;
    }
  else
    {
      ctx->fbmem[offset] &= (uint8_t)~mask;
    }
}

void x4_gfx_hline(struct x4_gfx_s *ctx, int x, int y, int w, uint8_t color)
{
  int x0;
  int x1;
  int ny_start;
  int count;
  uint8_t *ptr;
  uint8_t mask;

  if (ctx->fbmem == NULL || w <= 0 ||
      y < 0 || y >= X4_UI_HEIGHT || y >= (int)ctx->nat_w)
    {
      return;
    }

  x0 = (x < 0) ? 0 : x;
  x1 = (x + w > X4_UI_WIDTH) ? X4_UI_WIDTH : (x + w);
  if (x1 > (int)ctx->nat_h)
    {
      x1 = (int)ctx->nat_h;
    }

  if (x0 >= x1)
    {
      return;
    }

  ny_start = (int)ctx->nat_h - 1 - x0;
  count    = x1 - x0;
  ptr      = &ctx->fbmem[(uint32_t)ny_start * ctx->stride + (uint32_t)(y >> 3)];
  mask     = (uint8_t)(0x80U >> (y & 7));

  if (color)
    {
      for (int i = 0; i < count; i++)
        {
          *ptr |= mask;
          ptr -= ctx->stride;
        }
    }
  else
    {
      const uint8_t nmask = (uint8_t)~mask;
      for (int i = 0; i < count; i++)
        {
          *ptr &= nmask;
          ptr -= ctx->stride;
        }
    }
}

void x4_gfx_vline(struct x4_gfx_s *ctx, int x, int y, int h, uint8_t color)
{
  int y0;
  int y1;
  int ny;
  int b0;
  int b1;
  uint8_t lead;
  uint8_t tail;
  uint8_t *row;

  if (ctx->fbmem == NULL || h <= 0 || x < 0 || x >= X4_UI_WIDTH)
    {
      return;
    }

  ny = (int)ctx->nat_h - 1 - x;
  if (ny < 0 || ny >= (int)ctx->nat_h)
    {
      return;
    }

  y0 = (y < 0) ? 0 : y;
  y1 = (y + h > X4_UI_HEIGHT) ? X4_UI_HEIGHT : (y + h);
  if (y1 > (int)ctx->nat_w)
    {
      y1 = (int)ctx->nat_w;
    }

  if (y0 >= y1)
    {
      return;
    }

  row  = &ctx->fbmem[(uint32_t)ny * ctx->stride];
  b0   = y0 >> 3;
  b1   = (y1 - 1) >> 3;
  lead = (uint8_t)(0xffU >> (y0 & 7));
  tail = (uint8_t)(0xffU << (7 - ((y1 - 1) & 7)));

  if (b0 == b1)
    {
      const uint8_t m = (uint8_t)(lead & tail);
      if (color)
        {
          row[b0] |= m;
        }
      else
        {
          row[b0] &= (uint8_t)~m;
        }
    }
  else if (color)
    {
      row[b0] |= lead;
      if (b1 > b0 + 1)
        {
          memset(&row[b0 + 1], 0xff, (size_t)(b1 - b0 - 1));
        }

      row[b1] |= tail;
    }
  else
    {
      row[b0] &= (uint8_t)~lead;
      if (b1 > b0 + 1)
        {
          memset(&row[b0 + 1], 0x00, (size_t)(b1 - b0 - 1));
        }

      row[b1] &= (uint8_t)~tail;
    }
}

void x4_gfx_hline_dotted(struct x4_gfx_s *ctx, int x, int y, int w,
                         uint8_t color)
{
  int x0;
  int x1;
  int step;
  uint8_t *ptr;
  uint8_t mask;

  if (ctx->fbmem == NULL || w <= 0 ||
      y < 0 || y >= X4_UI_HEIGHT || y >= (int)ctx->nat_w)
    {
      return;
    }

  x0 = x;
  x1 = (x + w > X4_UI_WIDTH) ? X4_UI_WIDTH : (x + w);
  if (x1 > (int)ctx->nat_h)
    {
      x1 = (int)ctx->nat_h;
    }

  if (x0 < 0)
    {
      int rem = (-x0) % 3;
      x0 = (rem == 0) ? 0 : (3 - rem);
    }

  if (x0 >= x1)
    {
      return;
    }

  step = (int)ctx->stride * 3;
  ptr  = &ctx->fbmem[(uint32_t)((int)ctx->nat_h - 1 - x0) * ctx->stride +
                     (uint32_t)(y >> 3)];
  mask = (uint8_t)(0x80U >> (y & 7));

  if (color)
    {
      for (int px = x0; px < x1; px += 3)
        {
          *ptr |= mask;
          ptr -= step;
        }
    }
  else
    {
      const uint8_t nmask = (uint8_t)~mask;
      for (int px = x0; px < x1; px += 3)
        {
          *ptr &= nmask;
          ptr -= step;
        }
    }
}

void x4_gfx_fill_rect(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                      uint8_t color)
{
  int x0;
  int x1;
  int y0;
  int y1;
  int b0;
  int b1;
  uint8_t lead;
  uint8_t tail;
  uint8_t *row;

  if (ctx->fbmem == NULL || w <= 0 || h <= 0)
    {
      return;
    }

  x0 = (x < 0) ? 0 : x;
  x1 = (x + w > X4_UI_WIDTH) ? X4_UI_WIDTH : (x + w);
  if (x1 > (int)ctx->nat_h)
    {
      x1 = (int)ctx->nat_h;
    }

  y0 = (y < 0) ? 0 : y;
  y1 = (y + h > X4_UI_HEIGHT) ? X4_UI_HEIGHT : (y + h);
  if (y1 > (int)ctx->nat_w)
    {
      y1 = (int)ctx->nat_w;
    }

  if (x0 >= x1 || y0 >= y1)
    {
      return;
    }

  b0   = y0 >> 3;
  b1   = (y1 - 1) >> 3;
  lead = (uint8_t)(0xffU >> (y0 & 7));
  tail = (uint8_t)(0xffU << (7 - ((y1 - 1) & 7)));
  row  = &ctx->fbmem[(uint32_t)((int)ctx->nat_h - 1 - x0) * ctx->stride];

  if (b0 == b1)
    {
      const uint8_t m = (uint8_t)(lead & tail);
      if (color)
        {
          for (int px = x0; px < x1; px++)
            {
              row[b0] |= m;
              row -= ctx->stride;
            }
        }
      else
        {
          const uint8_t nm = (uint8_t)~m;
          for (int px = x0; px < x1; px++)
            {
              row[b0] &= nm;
              row -= ctx->stride;
            }
        }
    }
  else
    {
      const size_t mid_len = (size_t)(b1 - b0 - 1);
      if (color)
        {
          for (int px = x0; px < x1; px++)
            {
              row[b0] |= lead;
              if (mid_len > 0)
                {
                  memset(&row[b0 + 1], 0xff, mid_len);
                }

              row[b1] |= tail;
              row -= ctx->stride;
            }
        }
      else
        {
          const uint8_t nlead = (uint8_t)~lead;
          const uint8_t ntail = (uint8_t)~tail;
          for (int px = x0; px < x1; px++)
            {
              row[b0] &= nlead;
              if (mid_len > 0)
                {
                  memset(&row[b0 + 1], 0x00, mid_len);
                }

              row[b1] &= ntail;
              row -= ctx->stride;
            }
        }
    }
}

void x4_gfx_draw_rect(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                      uint8_t color)
{
  if (w <= 0 || h <= 0)
    {
      return;
    }

  x4_gfx_hline(ctx, x, y, w, color);
  x4_gfx_hline(ctx, x, y + h - 1, w, color);
  x4_gfx_vline(ctx, x, y, h, color);
  x4_gfx_vline(ctx, x + w - 1, y, h, color);
}

void x4_gfx_fill_gray(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                      uint8_t density)
{
  int x0;
  int x1;
  int y0;
  int y1;
  int b0;
  int b1;
  uint8_t lead;
  uint8_t tail;
  uint8_t *row;

  if (ctx->fbmem == NULL || w <= 0 || h <= 0)
    {
      return;
    }

  x0 = (x < 0) ? 0 : x;
  x1 = (x + w > X4_UI_WIDTH) ? X4_UI_WIDTH : (x + w);
  if (x1 > (int)ctx->nat_h)
    {
      x1 = (int)ctx->nat_h;
    }

  y0 = (y < 0) ? 0 : y;
  y1 = (y + h > X4_UI_HEIGHT) ? X4_UI_HEIGHT : (y + h);
  if (y1 > (int)ctx->nat_w)
    {
      y1 = (int)ctx->nat_w;
    }

  if (x0 >= x1 || y0 >= y1)
    {
      return;
    }

  b0   = y0 >> 3;
  b1   = (y1 - 1) >> 3;
  lead = (uint8_t)(0xffU >> (y0 & 7));
  tail = (uint8_t)(0xffU << (7 - ((y1 - 1) & 7)));
  row  = &ctx->fbmem[(uint32_t)((int)ctx->nat_h - 1 - x0) * ctx->stride];

  const size_t mid_len = (b1 > b0 + 1) ? (size_t)(b1 - b0 - 1) : 0;

  for (int px = x0; px < x1; px++)
    {
      const uint8_t pat = (density <= 1) ?
                          ((px & 1) ? 0xffU : 0x55U) :
                          ((px & 1) ? 0xaaU : 0x55U);

      if (b0 == b1)
        {
          const uint8_t m = (uint8_t)(lead & tail);
          row[b0] = (uint8_t)((row[b0] & ~m) | (pat & m));
        }
      else
        {
          row[b0] = (uint8_t)((row[b0] & ~lead) | (pat & lead));
          if (mid_len > 0)
            {
              memset(&row[b0 + 1], pat, mid_len);
            }

          row[b1] = (uint8_t)((row[b1] & ~tail) | (pat & tail));
        }

      row -= ctx->stride;
    }
}

void x4_gfx_fill_rrect(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                       int r, uint8_t color)
{
  if (w <= 0 || h <= 0)
    {
      return;
    }

  if (r < 0)
    {
      r = 0;
    }

  if (r * 2 > w)
    {
      r = w / 2;
    }

  if (r * 2 > h)
    {
      r = h / 2;
    }

  /* Vectorize full center body rectangle via byte-span fill_rect */

  if (h > 2 * r)
    {
      x4_gfx_fill_rect(ctx, x, y + r, w, h - 2 * r, color);
    }

  if (r <= 0)
    {
      return;
    }

  /* O(r) monotonic rounded-corner horizontal span sweep:
   * As dy increases 0..r-1, cy = r-1-dy decreases, so the largest cx
   * satisfying cx^2 + cy^2 <= r^2 increases monotonically from 0..r-1.
   */

  {
    const int r2 = r * r;
    int cx = 0;

    for (int dy = 0; dy < r; dy++)
      {
        const int cy  = r - 1 - dy;
        const int cy2 = cy * cy;
        int inset;
        int span;
        int by;

        while ((cx + 1) < r && ((cx + 1) * (cx + 1) + cy2) <= r2)
          {
            cx++;
          }

        inset = ((cx * cx + cy2) <= r2) ? (r - 1 - cx) : r;
        span  = w - 2 * inset;
        if (span > 0)
          {
            x4_gfx_hline(ctx, x + inset, y + dy, span, color);
            by = h - 1 - dy;
            if (by >= r && by != dy)
              {
                x4_gfx_hline(ctx, x + inset, y + by, span, color);
              }
          }
      }
  }
}

void x4_gfx_draw_rrect(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                       int r, int thickness, uint8_t color)
{
  int ir;
  int iw;
  int ih;

  if (w <= 0 || h <= 0 || thickness <= 0)
    {
      return;
    }

  if (r < 0)
    {
      r = 0;
    }

  if (r * 2 > w)
    {
      r = w / 2;
    }

  if (r * 2 > h)
    {
      r = h / 2;
    }

  ir = (r > thickness) ? (r - thickness) : 0;
  iw = w - 2 * thickness;
  ih = h - 2 * thickness;

  /* Vectorize straight vertical and horizontal border walls */

  if (h > 2 * r)
    {
      x4_gfx_fill_rect(ctx, x, y + r, thickness, h - 2 * r, color);
      x4_gfx_fill_rect(ctx, x + w - thickness, y + r, thickness, h - 2 * r,
                       color);
    }

  if (w > 2 * r)
    {
      x4_gfx_fill_rect(ctx, x + r, y, w - 2 * r, thickness, color);
      x4_gfx_fill_rect(ctx, x + r, y + h - thickness, w - 2 * r, thickness,
                       color);
    }

  if (r <= 0)
    {
      return;
    }

  /* Scan one r x r corner quadrant and mirror to all 4 corners */

  {
    const int r2  = r * r;
    const int ir2 = ir * ir;

    for (int dy = 0; dy < r; dy++)
      {
        const int cy = r - 1 - dy;
        const int cy2 = cy * cy;

        for (int dx = 0; dx < r; dx++)
          {
            const int cx = r - 1 - dx;
            bool in_inner = false;

            if ((cx * cx + cy2) > r2)
              {
                continue;
              }

            if (iw > 0 && ih > 0 && dx >= thickness && dy >= thickness)
              {
                const int idx = dx - thickness;
                const int idy = dy - thickness;

                if (ir <= 0 || idx >= ir || idy >= ir)
                  {
                    in_inner = true;
                  }
                else
                  {
                    const int icx = ir - 1 - idx;
                    const int icy = ir - 1 - idy;
                    in_inner = (icx * icx + icy * icy) <= ir2;
                  }
              }

            if (!in_inner)
              {
                x4_gfx_pixel(ctx, x + dx, y + dy, color);
                x4_gfx_pixel(ctx, x + w - 1 - dx, y + dy, color);
                x4_gfx_pixel(ctx, x + dx, y + h - 1 - dy, color);
                x4_gfx_pixel(ctx, x + w - 1 - dx, y + h - 1 - dy, color);
              }
          }
      }
  }
}

static void x4_blit_1bpp(struct x4_gfx_s *ctx, int base_x, int base_y,
                         int bw, int bh, const uint8_t *bmp, uint8_t fg)
{
  const int row_bytes = (bw + 7) >> 3;
  int max_x;
  int max_y;
  int rx0;
  int rx1;
  int ry0;
  int ry1;

  if (ctx->fbmem == NULL || bmp == NULL || bw <= 0 || bh <= 0)
    {
      return;
    }

  max_x = ((int)ctx->nat_h < X4_UI_WIDTH) ? (int)ctx->nat_h : X4_UI_WIDTH;
  max_y = ((int)ctx->nat_w < X4_UI_HEIGHT) ? (int)ctx->nat_w : X4_UI_HEIGHT;

  rx0 = (base_x < 0) ? -base_x : 0;
  rx1 = (base_x + bw > max_x) ? (max_x - base_x) : bw;
  ry0 = (base_y < 0) ? -base_y : 0;
  ry1 = (base_y + bh > max_y) ? (max_y - base_y) : bh;

  if (rx0 >= rx1 || ry0 >= ry1)
    {
      return;
    }

  {
    const int stride = (int)ctx->stride;
    const int nat_h1 = (int)ctx->nat_h - 1;
    uint8_t *col_start =
      &ctx->fbmem[(uint32_t)(nat_h1 - (base_x + rx0)) * (uint32_t)stride];

    for (int ry = ry0; ry < ry1; ry++)
      {
        const uint8_t *row = &bmp[ry * row_bytes];
        const int py       = base_y + ry;
        const uint8_t mask = (uint8_t)(0x80U >> (py & 7));
        uint8_t *col_p     = col_start + (py >> 3);

        if (fg)
          {
            for (int rx = rx0; rx < rx1; rx++)
              {
                if ((rx & 7) == 0 && (rx + 8) <= rx1 && row[rx >> 3] == 0)
                  {
                    col_p -= stride * 8;
                    rx += 7;
                    continue;
                  }

                if (row[rx >> 3] & (0x80U >> (rx & 7)))
                  {
                    *col_p |= mask;
                  }

                col_p -= stride;
              }
          }
        else
          {
            const uint8_t nmask = (uint8_t)~mask;

            for (int rx = rx0; rx < rx1; rx++)
              {
                if ((rx & 7) == 0 && (rx + 8) <= rx1 && row[rx >> 3] == 0)
                  {
                    col_p -= stride * 8;
                    rx += 7;
                    continue;
                  }

                if (row[rx >> 3] & (0x80U >> (rx & 7)))
                  {
                    *col_p &= nmask;
                  }

                col_p -= stride;
              }
          }
      }
  }
}

static int x4_draw_glyph(struct x4_gfx_s *ctx, int x, int y,
                         const struct x4_font_s *font, char ch, uint8_t fg)
{
  const struct x4_glyph_s *g = x4_get_glyph(font, ch);

  if (g->width > 0 && g->height > 0)
    {
      x4_blit_1bpp(ctx, x + g->xoff, y + g->yoff,
                   (int)g->width, (int)g->height,
                   &font->bitmap[g->offset], fg);
    }

  return (int)g->advance;
}

int x4_gfx_font_height(enum x4_font_id_e font_id)
{
  return (int)x4_get_font(font_id)->line_h;
}

int x4_gfx_text_width(enum x4_font_id_e font_id, const char *str)
{
  const struct x4_font_s *font = x4_get_font(font_id);
  int w = 0;

  if (str == NULL)
    {
      return 0;
    }

  while (*str != '\0')
    {
      w += (int)x4_get_glyph(font, *str)->advance;
      str++;
    }

  return w;
}

int x4_gfx_font_text(struct x4_gfx_s *ctx, int x, int y,
                     enum x4_font_id_e font_id, const char *str, uint8_t fg)
{
  const struct x4_font_s *font = x4_get_font(font_id);
  int cur_x = x;

  if (str == NULL)
    {
      return x;
    }

  while (*str != '\0')
    {
      const struct x4_glyph_s *g = x4_get_glyph(font, *str);
      if (cur_x + (int)g->advance > X4_UI_WIDTH)
        {
          break;
        }

      cur_x += x4_draw_glyph(ctx, cur_x, y, font, *str, fg);
      str++;
    }

  return cur_x;
}

int x4_gfx_font_text_max(struct x4_gfx_s *ctx, int x, int y, int max_w,
                         enum x4_font_id_e font_id, const char *str,
                         uint8_t fg)
{
  const struct x4_font_s *font = x4_get_font(font_id);
  int full_w;
  int ell_w;
  int cur_x = x;

  if (str == NULL || max_w <= 0)
    {
      return x;
    }

  full_w = x4_gfx_text_width(font_id, str);
  if (full_w <= max_w)
    {
      return x4_gfx_font_text(ctx, x, y, font_id, str, fg);
    }

  ell_w = (int)x4_get_glyph(font, '.')->advance * 2;
  while (*str != '\0')
    {
      const struct x4_glyph_s *g = x4_get_glyph(font, *str);
      if ((cur_x - x) + (int)g->advance + ell_w > max_w)
        {
          break;
        }

      cur_x += x4_draw_glyph(ctx, cur_x, y, font, *str, fg);
      str++;
    }

  cur_x += x4_draw_glyph(ctx, cur_x, y, font, '.', fg);
  cur_x += x4_draw_glyph(ctx, cur_x, y, font, '.', fg);
  return cur_x;
}

void x4_gfx_font_right(struct x4_gfx_s *ctx, int right_x, int y,
                       enum x4_font_id_e font_id, const char *str, uint8_t fg)
{
  int w = x4_gfx_text_width(font_id, str);
  x4_gfx_font_text(ctx, right_x - w, y, font_id, str, fg);
}

void x4_gfx_font_center(struct x4_gfx_s *ctx, int center_x, int y,
                        enum x4_font_id_e font_id, const char *str,
                        uint8_t fg)
{
  int w = x4_gfx_text_width(font_id, str);
  x4_gfx_font_text(ctx, center_x - (w / 2), y, font_id, str, fg);
}

int x4_gfx_text_wrap(struct x4_gfx_s *ctx, int x, int y, int max_w, int max_h,
                     enum x4_font_id_e font_id, const char *text,
                     int skip_lines, int *out_total_lines, uint8_t fg)
{
  const struct x4_font_s *font = x4_get_font(font_id);
  const int line_step = (int)font->line_h + 4;
  const char *p = text;
  int line_idx = 0;
  int drawn = 0;
  int cur_y = y;

  if (text == NULL || max_w <= 0)
    {
      if (out_total_lines != NULL)
        {
          *out_total_lines = 0;
        }

      return 0;
    }

  while (*p != '\0')
    {
      const char *line_start = p;
      const char *last_space = NULL;
      const char *line_end   = p;
      int w = 0;

      while (*p != '\0' && *p != '\n')
        {
          if (*p == '\r')
            {
              p++;
              continue;
            }

          char ch = (*p == '\t') ? ' ' : *p;
          int adv = (int)x4_get_glyph(font, ch)->advance;

          if (ch == ' ')
            {
              last_space = p;
            }

          if (w + adv > max_w && p > line_start)
            {
              if (last_space != NULL && last_space > line_start)
                {
                  line_end = last_space;
                  p = last_space + 1;
                }
              else
                {
                  line_end = p;
                }

              goto emit_line;
            }

          w += adv;
          p++;
        }

      line_end = p;
      if (*p == '\n')
        {
          p++;
        }

emit_line:
      if (ctx != NULL && line_idx >= skip_lines &&
          (max_h <= 0 || (cur_y + (int)font->line_h - y) <= max_h))
        {
          int cx = x;
          for (const char *c = line_start; c < line_end; c++)
            {
              if (*c == '\r')
                {
                  continue;
                }

              char ch = (*c == '\t') ? ' ' : *c;
              cx += x4_draw_glyph(ctx, cx, cur_y, font, ch, fg);
            }

          cur_y += line_step;
          drawn++;
        }

      line_idx++;
    }

  if (out_total_lines != NULL)
    {
      *out_total_lines = line_idx;
    }

  return drawn;
}

void x4_gfx_bitmap(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                   const uint8_t *bmp, uint8_t fg)
{
  x4_blit_1bpp(ctx, x, y, w, h, bmp, fg);
}

void x4_gfx_icon24(struct x4_gfx_s *ctx, int x, int y, int icon_idx,
                   uint8_t fg)
{
  if (icon_idx < 0 || icon_idx >= 6)
    {
      return;
    }

  x4_gfx_bitmap(ctx, x, y, 24, 24, g_x4_icons24[icon_idx], fg);
}

void x4_gfx_icon16(struct x4_gfx_s *ctx, int x, int y, int icon_idx,
                   uint8_t fg)
{
  if (icon_idx < 0 || icon_idx >= 2)
    {
      return;
    }

  x4_gfx_bitmap(ctx, x, y, 16, 16, g_x4_icons16[icon_idx], fg);
}

int x4_gfx_pill(struct x4_gfx_s *ctx, int x, int y,
                enum x4_font_id_e font_id, const char *str,
                bool filled, uint8_t fg)
{
  const int tw = x4_gfx_text_width(font_id, str);
  const int th = x4_gfx_font_height(font_id);
  const int pw = tw + 16;
  const int ph = th + 8;
  const uint8_t inv = (fg == X4_COLOR_BLACK) ? X4_COLOR_WHITE : X4_COLOR_BLACK;

  if (filled)
    {
      x4_gfx_fill_rrect(ctx, x, y, pw, ph, 5, fg);
      x4_gfx_font_text(ctx, x + 8, y + 4, font_id, str, inv);
    }
  else
    {
      x4_gfx_draw_rrect(ctx, x, y, pw, ph, 5, 1, fg);
      x4_gfx_font_text(ctx, x + 8, y + 4, font_id, str, fg);
    }

  return pw;
}

void x4_gfx_progress_bar(struct x4_gfx_s *ctx, int x, int y, int w, int h,
                         int pct, uint8_t fg)
{
  int fill_w;

  if (pct < 0)
    {
      pct = 0;
    }
  else if (pct > 100)
    {
      pct = 100;
    }

  x4_gfx_fill_gray(ctx, x + 1, y + 1, w - 2, h - 2, 1);
  x4_gfx_draw_rrect(ctx, x, y, w, h, 4, 1, fg);

  fill_w = ((w - 4) * pct) / 100;
  if (fill_w > 0)
    {
      x4_gfx_fill_rrect(ctx, x + 2, y + 2, fill_w, h - 4, 2, fg);
    }
}

void x4_gfx_battery(struct x4_gfx_s *ctx, int x, int y, uint8_t pct,
                    bool charging, uint8_t fg, uint8_t bg)
{
  int fill_w;

  if (pct > 100)
    {
      pct = 100;
    }

  /* Outer 28x15 body + 3x7 terminal nub */

  x4_gfx_draw_rrect(ctx, x, y, 28, 15, 3, 2, fg);
  x4_gfx_fill_rect(ctx, x + 28, y + 4, 3, 7, fg);

  fill_w = (20 * (int)pct) / 100;
  if (fill_w > 0)
    {
      x4_gfx_fill_rect(ctx, x + 4, y + 4, fill_w, 7, fg);
    }

  if (charging)
    {
      uint8_t mark = (pct >= 55) ? bg : fg;
      x4_gfx_fill_rect(ctx, x + 13, y + 4, 2, 7, mark);
      x4_gfx_fill_rect(ctx, x + 11, y + 6, 6, 3, mark);
    }
}

void x4_gfx_signal_bars(struct x4_gfx_s *ctx, int x, int y, int32_t rssi,
                        uint8_t fg, uint8_t bg)
{
  int bars = 1;

  (void)bg;
  if (rssi >= -55)
    {
      bars = 4;
    }
  else if (rssi >= -67)
    {
      bars = 3;
    }
  else if (rssi >= -78)
    {
      bars = 2;
    }

  for (int i = 0; i < 4; i++)
    {
      const int bh = 5 + i * 4;
      const int bx = x + i * 6;
      const int by = y + (17 - bh);

      if (i < bars)
        {
          x4_gfx_fill_rect(ctx, bx, by, 4, bh, fg);
        }
      else
        {
          x4_gfx_draw_rect(ctx, bx, by, 4, bh, fg);
        }
    }
}

int x4_gfx_flush(struct x4_gfx_s *ctx, bool full_refresh)
{
  struct fb_area_s area;

  if (ctx->fb_fd < 0)
    {
      return -ENODEV;
    }

  area.x = 0;
  area.y = 0;
  area.w = full_refresh ? 0 : ctx->nat_w;
  area.h = full_refresh ? 0 : ctx->nat_h;

  if (ioctl(ctx->fb_fd, FBIO_UPDATE, (unsigned long)&area) < 0)
    {
      return -errno;
    }

  return OK;
}

int x4_gfx_flush_rect(struct x4_gfx_s *ctx, int x, int y, int w, int h)
{
  struct fb_area_s area;
  int x0;
  int x1;
  int y0;
  int y1;

  if (ctx->fb_fd < 0)
    {
      return -ENODEV;
    }

  x0 = (x < 0) ? 0 : x;
  x1 = (x + w > X4_UI_WIDTH) ? X4_UI_WIDTH : (x + w);
  if (x1 > (int)ctx->nat_h)
    {
      x1 = (int)ctx->nat_h;
    }

  y0 = (y < 0) ? 0 : y;
  y1 = (y + h > X4_UI_HEIGHT) ? X4_UI_HEIGHT : (y + h);
  if (y1 > (int)ctx->nat_w)
    {
      y1 = (int)ctx->nat_w;
    }

  if (x0 >= x1 || y0 >= y1)
    {
      return OK;
    }

  area.x = (fb_coord_t)y0;
  area.w = (fb_coord_t)(y1 - y0);
  area.y = (fb_coord_t)((int)ctx->nat_h - x1);
  area.h = (fb_coord_t)(x1 - x0);

  if (ioctl(ctx->fb_fd, FBIO_UPDATE, (unsigned long)&area) < 0)
    {
      return -errno;
    }

  return OK;
}

int x4_gfx_flush_deep(struct x4_gfx_s *ctx)
{
  struct fb_area_s area;

  if (ctx->fb_fd < 0)
    {
      return -ENODEV;
    }

  area.x = 1;
  area.y = 0;
  area.w = 0;
  area.h = 0;

  if (ioctl(ctx->fb_fd, FBIO_UPDATE, (unsigned long)&area) < 0)
    {
      return -errno;
    }

  return OK;
}

int x4_gfx_set_power(struct x4_gfx_s *ctx, bool power_on)
{
  if (ctx->fb_fd < 0)
    {
      return -ENODEV;
    }

  if (ioctl(ctx->fb_fd, FBIOSET_POWER, (unsigned long)(power_on ? 1 : 0)) < 0)
    {
      return -errno;
    }

  return OK;
}

/* rsx2d UI layer: primitives and text as ps3_rsx2d commands. See
 * ps3_rsx2d_ui.h for the contract. */
#include <stddef.h>

#include "ps3_rsx2d.h"
#include "ps3_rsx2d_ui.h"
#include "ps3_rsx2d_font.h"

int ps3_rsx2d_ui_scale_for_height(uint32_t res_h)
{
  int u = (int)(res_h / 360u);
  return u < 1 ? 1 : (u > 4 ? 4 : u);
}

int ps3_rsx2d_ui_fill(ps3_rsx2d_cmd *cmds, int i, int max,
                      int x, int y, int w, int h, uint32_t rgb)
{
  if (i >= max || w <= 0 || h <= 0)
    return i;
  cmds[i].kind = PS3_RSX2D_CMD_FILL_RECT;
  cmds[i].x = x;
  cmds[i].y = y;
  cmds[i].w = w;
  cmds[i].h = h;
  cmds[i].u0 = cmds[i].v0 = cmds[i].u1 = cmds[i].v1 = 0;
  cmds[i].color = rgb;
  return i + 1;
}

int ps3_rsx2d_ui_blend(ps3_rsx2d_cmd *cmds, int i, int max,
                       int x, int y, int w, int h, uint32_t argb)
{
  if (i >= max || w <= 0 || h <= 0)
    return i;
  cmds[i].kind = PS3_RSX2D_CMD_BLEND_RECT;
  cmds[i].x = x;
  cmds[i].y = y;
  cmds[i].w = w;
  cmds[i].h = h;
  cmds[i].u0 = cmds[i].v0 = cmds[i].u1 = cmds[i].v1 = 0;
  cmds[i].color = argb;
  return i + 1;
}

int ps3_rsx2d_ui_icon(ps3_rsx2d_cmd *cmds, int i, int max,
                      int x, int y, int w, int h,
                      const uint16_t *uv, uint32_t argb)
{
  if (i >= max || w <= 0 || h <= 0 || uv == NULL)
    return i;
  cmds[i].kind = PS3_RSX2D_CMD_TEXTURED_QUAD_UI;
  cmds[i].x = x;
  cmds[i].y = y;
  cmds[i].w = w;
  cmds[i].h = h;
  cmds[i].u0 = uv[0];
  cmds[i].v0 = uv[1];
  cmds[i].u1 = uv[2];
  cmds[i].v1 = uv[3];
  cmds[i].color = argb;
  return i + 1;
}

static const uint16_t *glyph_for(unsigned char c)
{
  if (c < RSX2D_FONT_FIRST || c > RSX2D_FONT_LAST)
    return rsx2d_font['?' - RSX2D_FONT_FIRST];
  return rsx2d_font[c - RSX2D_FONT_FIRST];
}

static unsigned glyph_adv(unsigned char c)
{
  if (c < RSX2D_FONT_FIRST || c > RSX2D_FONT_LAST)
    return rsx2d_font_adv['?' - RSX2D_FONT_FIRST];
  return rsx2d_font_adv[c - RSX2D_FONT_FIRST];
}

int ps3_rsx2d_ui_text_width(const char *s, int scale)
{
  int n = 0;
  if (scale < 1)
    scale = 1;
  /* advances are the face's true advances, so the sum IS the string width */
  for (; s && *s; s++)
    n += (int)glyph_adv((unsigned char)*s);
  return n * scale;
}

int ps3_rsx2d_ui_text_height(int scale)
{
  return (scale < 1 ? 1 : scale) * RSX2D_FONT_CELL_H;
}

int ps3_rsx2d_ui_text(ps3_rsx2d_cmd *cmds, int i, int max,
                      int x, int y, const char *s, int scale, uint32_t argb)
{
  int pen = x;

  if (scale < 1)
    scale = 1;
  if (i >= max)
    return i;

  for (; s && *s; s++) {
    const uint16_t *g = glyph_for((unsigned char)*s);
    int c;

    for (c = 0; c < RSX2D_FONT_CELL_W; c++) {
      uint16_t bits = g[c];
      int r = 0;

      /* one quad per vertical run of lit pixels in this column */
      while (r < RSX2D_FONT_CELL_H) {
        int start;
        if (!(bits & (1u << r))) {
          r++;
          continue;
        }
        start = r;
        while (r < RSX2D_FONT_CELL_H && (bits & (1u << r)))
          r++;
        i = ps3_rsx2d_ui_blend(cmds, i, max, pen + c * scale,
                               y + start * scale, scale, (r - start) * scale,
                               argb);
        if (i >= max)
          return i;
      }
    }
    pen += (int)glyph_adv((unsigned char)*s) * scale;
  }
  return i;
}
#ifndef PS3_RSX2D_UI_H
#define PS3_RSX2D_UI_H

#include <stdint.h>

#include "ps3_rsx2d.h"

/* UI helpers that turn primitives and text into ps3_rsx2d commands.
 *
 * The renderer owns no UI state; these append commands to the caller's
 * command array (respecting its `max` bound, always returning the new
 * count), so they are safe to use from the app, a game loop, later a .prx.
 *
 * Everything here is quads + the baked monochrome bitmap font: no texture,
 * no shader, and alpha rides the per-command color field exactly the way the
 * BLEND_RECT pass already composites it. */

/* One UI layout unit per 360px of frame height, clamped to 1..4.
 * 720p -> 2, 1080p -> 3, so a panel designed in units keeps its proportions
 * across resolutions and scales up crisply (integer scale, the smooth path). */
int ps3_rsx2d_ui_scale_for_height(uint32_t res_h);

/* Append one filled (opaque) or blended (translucent, 0xAARRGGBB) quad.
 * Returns i if it did not fit, otherwise i + 1. Skipped (no-op) when
 * w/h <= 0 or i >= max. */
int ps3_rsx2d_ui_fill(ps3_rsx2d_cmd *cmds, int i, int max,
                      int x, int y, int w, int h, uint32_t rgb);
int ps3_rsx2d_ui_blend(ps3_rsx2d_cmd *cmds, int i, int max,
                       int x, int y, int w, int h, uint32_t argb);

/* Monochrome bitmap text metrics and rendering. `scale` < 1 is clamped to 1;
 * glyphs scale by exact integers and alpha is carried by `argb`. Text past
 * the array bound is truncated silently. */
int ps3_rsx2d_ui_text_width(const char *s, int scale);
int ps3_rsx2d_ui_text_height(int scale);
int ps3_rsx2d_ui_text(ps3_rsx2d_cmd *cmds, int i, int max,
                      int x, int y, const char *s, int scale, uint32_t argb);

#endif /* PS3_RSX2D_UI_H */
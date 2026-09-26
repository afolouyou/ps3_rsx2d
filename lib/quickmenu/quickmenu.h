/* Quick Menu — a PS4-style slide-in panel rendered with the rsx2d command
 * list. This is the UI layer on top of the renderer: it owns no GPU state,
 * it only appends translucent quads to the caller's ps3_rsx2d_cmd array.
 *
 * Everything here emits PS3_RSX2D_CMD_BLEND_RECT, so the whole panel lands in
 * the renderer's translucent pass and composites over whatever the host has
 * already drawn, in one ordering that does not depend on command order.
 *
 * The menu is resolution-independent: all metrics are multiples of a single
 * scale unit derived from the framebuffer height, so 720p and 1080p use the
 * same code path. Text is drawn from a baked 5x10 bitmap font, which is crisp
 * at integer scale and needs no texture or shader support.
 *
 * Typical budget: a fully open menu costs well under 3000 commands, mostly
 * text, against the renderer's 8192 cap. See qm_draw_text for the exact cost.
 */
#ifndef RSX2D_QUICKMENU_H
#define RSX2D_QUICKMENU_H

#include <stdint.h>

#include "ps3_rsx2d.h"

#define QM_MAX_ITEMS 12
#define QM_ITEM_NAME_MAX 24

/* Animation progress is tracked in 0..QM_STEPS so the slide is frame-rate
 * independent and free of float drift. */
#define QM_STEPS 1000
#define QM_OPEN_MS 200
#define QM_CLOSE_MS 170
#define QM_REPEAT_DELAY_MS 400
#define QM_REPEAT_RATE_MS 90

typedef struct qm_item {
  const char *name;
  int enabled; /* 0 draws the row dimmed and refuses activation */
} qm_item;

typedef struct quickmenu {
  qm_item items[QM_MAX_ITEMS];
  int item_count;
  int selected;

  int open;    /* desired state, set by qm_input / qm_toggle */
  int prog;    /* displayed progress, 0..QM_STEPS */
  int from, to;
  uint64_t anim_start_ms;
  int anim_ms;

  uint32_t res_w, res_h;

  /* nav auto-repeat, so holding a direction scrolls instead of stalling */
  uint64_t hold_since_ms;
  uint64_t hold_next_ms;

  int activated;   /* index of the item chosen this frame, else -1 */
  int nav_moved;   /* 1 if the selection changed this frame */
} quickmenu;

/* Baked 5x10 bitmap font metrics, in unscaled pixels. */
#define QM_FONT_W 7
#define QM_FONT_H 10
#define QM_FONT_ADVANCE 7
#define QM_FONT_LINE_H 11

/* Text width/height of `s` rendered at `scale`, excluding any trailing gap. */
int qm_text_width(const char *s, int scale);
int qm_text_height(int scale);

/* Append `s` to the command list as opaque (`argb` alpha is honoured) quads.
 * Each glyph column is merged into one quad per vertical run of set pixels,
 * so cost is roughly 2..4 quads per glyph column, not per pixel.
 * Returns the new command count, clamped to `max` -- text is silently
 * truncated rather than overflowing the array. */
int qm_draw_text(ps3_rsx2d_cmd *cmds, int count, int max,
                 int x, int y, const char *s, int scale, uint32_t argb);

void qm_init(quickmenu *m, const qm_item *items, int count,
             uint32_t res_w, uint32_t res_h);

/* Feed one frame of edge-detected pad state. Only meaningful while open. */
void qm_input(quickmenu *m, int up, int down, int cross, int circle,
              int triangle, int l1, int r1);

/* Advance the slide animation. Call once per frame before qm_draw. */
void qm_update(quickmenu *m);

void qm_toggle(quickmenu *m);
void qm_set_open(quickmenu *m, int open);
int qm_is_open(const quickmenu *m);
int qm_is_visible(const quickmenu *m); /* still animating in or out */

/* Append the panel. Returns the new command count, clamped to `max`.
 * Emits nothing at all while fully hidden. */
int qm_draw(quickmenu *m, ps3_rsx2d_cmd *cmds, int count, int max);

#endif /* RSX2D_QUICKMENU_H */

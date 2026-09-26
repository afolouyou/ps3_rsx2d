/* Quick Menu implementation. See quickmenu.h for the contract. */
#include <string.h>
#include <sys/time.h>

#include "font5x7.h"
#include "quickmenu.h"

/* PS4-ish palette. Alpha is in the top byte because the menu draws through
 * PS3_RSX2D_CMD_BLEND_RECT, whose color field is 0xAARRGGBB. */
#define QM_COL_PANEL     0xf01a2430u
#define QM_COL_HEADER    0xffe8eef5u
#define QM_COL_ITEM      0xd0c3ccd6u
#define QM_COL_ITEM_SEL  0xffe8eef5u
#define QM_COL_ITEM_OFF  0x7078818au
#define QM_COL_HIGHLIGHT 0xa8109ac4u
#define QM_COL_HINT      0x9c8a99a6u
#define QM_COL_RULE      0x4d44525eu

#define QM_HEADER "Quick Menu"

/* The PS3's newlib has no clock_gettime/CLOCK_MONOTONIC (they are gated
 * behind _POSIX_TIMERS and not implemented), so the slide is timed off
 * gettimeofday. That is wall-clock and can step backwards if the clock is
 * changed, so qm_update clamps the elapsed time and a backwards jump simply
 * restarts the ramp instead of running the animation in reverse. */
static uint64_t now_ms(void)
{
  struct timeval tv;
  if (gettimeofday(&tv, 0) != 0)
    return 0;
  return (uint64_t)tv.tv_sec * 1000u + (uint64_t)tv.tv_usec / 1000u;
}

/* ------------------------------------------------------------------ */
/* Text                                                                */
/* ------------------------------------------------------------------ */

static const uint16_t *glyph_for(unsigned char c)
{
  if (c < FONT5X7_FIRST || c > FONT5X7_LAST)
    return font5x7['?' - FONT5X7_FIRST];
  return font5x7[c - FONT5X7_FIRST];
}

int qm_text_width(const char *s, int scale)
{
  int n = 0;
  if (scale < 1)
    scale = 1;
  for (; s && *s; s++)
    n++;
  if (n == 0)
    return 0;
  /* no trailing inter-glyph gap on the last cell */
  return (n * QM_FONT_ADVANCE - 1) * scale;
}

int qm_text_height(int scale)
{
  return (scale < 1 ? 1 : scale) * QM_FONT_H;
}

static int push_rect(ps3_rsx2d_cmd *cmds, int count, int max,
                     int x, int y, int w, int h, uint32_t argb)
{
  if (count >= max || w <= 0 || h <= 0)
    return count;
  cmds[count].kind = PS3_RSX2D_CMD_BLEND_RECT;
  cmds[count].x = x;
  cmds[count].y = y;
  cmds[count].w = w;
  cmds[count].h = h;
  cmds[count].u0 = cmds[count].v0 = cmds[count].u1 = cmds[count].v1 = 0;
  cmds[count].color = argb;
  return count + 1;
}

int qm_draw_text(ps3_rsx2d_cmd *cmds, int count, int max,
                 int x, int y, const char *s, int scale, uint32_t argb)
{
  int pen = x;

  if (scale < 1)
    scale = 1;
  if (count >= max)
    return count;

  for (; s && *s; s++) {
    const uint16_t *g = glyph_for((unsigned char)*s);
    int c;

    for (c = 0; c < QM_FONT_W; c++) {
      uint16_t bits = g[c];
      int r = 0;

      /* one quad per vertical run of lit pixels in this column */
      while (r < QM_FONT_H) {
        int start;
        if (!(bits & (1u << r))) {
          r++;
          continue;
        }
        start = r;
        while (r < QM_FONT_H && (bits & (1u << r)))
          r++;
        count = push_rect(cmds, count, max, pen + c * scale, y + start * scale,
                          scale, (r - start) * scale, argb);
        if (count >= max)
          return count;
      }
    }
    pen += QM_FONT_ADVANCE * scale;
  }
  return count;
}

/* ------------------------------------------------------------------ */
/* Layout                                                              */
/* ------------------------------------------------------------------ */

/* One integer unit drives every metric, so the panel keeps its proportions
 * across resolutions instead of drifting. */
static int unit_for(uint32_t res_h)
{
  int u = (int)(res_h / 360u);
  if (u < 1)
    u = 1;
  if (u > 4)
    u = 4;
  return u;
}

typedef struct qm_metrics {
  int u;
  int panel_w;
  int pad;
  int header_h;
  int item_h;
  int gap;
  int text_scale;
  int top;
} qm_metrics;

static void metrics_for(const quickmenu *m, qm_metrics *o)
{
  o->u = unit_for(m->res_h);
  o->text_scale = o->u;
  o->panel_w = 175 * o->u;
  o->pad = 20 * o->u;
  o->header_h = 42 * o->u;
  o->item_h = 30 * o->u;
  o->gap = 4 * o->u;
  o->top = 30 * o->u;
}

/* ------------------------------------------------------------------ */
/* State                                                               */
/* ------------------------------------------------------------------ */

void qm_init(quickmenu *m, const qm_item *items, int count,
             uint32_t res_w, uint32_t res_h)
{
  memset(m, 0, sizeof(*m));
  if (count > QM_MAX_ITEMS)
    count = QM_MAX_ITEMS;
  if (count < 0)
    count = 0;
  if (items)
    memcpy(m->items, items, (size_t)count * sizeof(items[0]));
  m->item_count = count;
  m->selected = 0;
  m->open = 0;
  m->prog = 0;
  m->from = 0;
  m->to = 0;
  m->anim_ms = QM_CLOSE_MS;
  m->anim_start_ms = now_ms();
  m->res_w = res_w;
  m->res_h = res_h;
  m->activated = -1;
  m->nav_moved = 0;
}

void qm_set_open(quickmenu *m, int open)
{
  int target = open ? QM_STEPS : 0;

  if (m->open == (open ? 1 : 0) && m->from == m->to)
    return;

  m->open = open ? 1 : 0;
  m->from = m->prog;
  m->to = target;
  m->anim_ms = (target > m->from) ? QM_OPEN_MS : QM_CLOSE_MS;
  m->anim_start_ms = now_ms();
  m->hold_since_ms = 0;
  m->hold_next_ms = 0;
}

void qm_toggle(quickmenu *m)
{
  qm_set_open(m, !m->open);
}

int qm_is_open(const quickmenu *m)
{
  return m->open;
}

int qm_is_visible(const quickmenu *m)
{
  return m->prog > 0;
}

static void move_selection(quickmenu *m, int dir)
{
  int next = m->selected;

  if (m->item_count <= 0)
    return;
  next += dir;
  if (next < 0)
    next = 0;
  if (next > m->item_count - 1)
    next = m->item_count - 1;
  if (next == m->selected)
    return;
  m->selected = next;
  m->nav_moved = 1;
}

void qm_input(quickmenu *m, int up, int down, int cross, int circle,
              int triangle, int l1, int r1)
{
  uint64_t now = now_ms();
  int dir = 0;

  m->activated = -1;
  m->nav_moved = 0;

  /* L1/R1 toggle from anywhere, so the menu can be summoned mid-game. */
  if (l1 || r1)
    qm_toggle(m);

  if (!m->open || m->prog <= 0)
    return;

  if (circle || triangle)
    qm_set_open(m, 0);

  if (up)
    dir = -1;
  else if (down)
    dir = 1;

  if (dir != 0) {
    /* edge-triggered first, then auto-repeat while held */
    if (m->hold_since_ms == 0) {
      m->hold_since_ms = now;
      m->hold_next_ms = now + QM_REPEAT_DELAY_MS;
      move_selection(m, dir);
    } else if (now >= m->hold_next_ms) {
      m->hold_next_ms = now + QM_REPEAT_RATE_MS;
      move_selection(m, dir);
    }
  } else {
    m->hold_since_ms = 0;
    m->hold_next_ms = 0;
  }

  if (cross && m->item_count > 0 && m->items[m->selected].enabled)
    m->activated = m->selected;
}

void qm_update(quickmenu *m)
{
  uint64_t now = now_ms();
  uint64_t dt;

  if (m->from == m->to) {
    m->prog = m->to;
    return;
  }

  /* A backwards step (wall clock changed) yields a huge unsigned delta, so
   * treat anything past the animation length as "already finished" and any
   * clock that went backwards as "no time has passed". */
  if (now < m->anim_start_ms) {
    m->anim_start_ms = now;
    return;
  }
  dt = now - m->anim_start_ms;
  if (dt >= (uint64_t)m->anim_ms) {
    m->prog = m->to;
    m->from = m->to;
    return;
  }
  m->prog = m->from + (m->to - m->from) * (int)dt / m->anim_ms;
}

/* ------------------------------------------------------------------ */
/* Draw                                                                */
/* ------------------------------------------------------------------ */

/* ease-out cubic: fast start, gentle settle, like the console's own panels */
static int ease(int prog)
{
  double t = (double)prog / (double)QM_STEPS;
  double e = 1.0 - (1.0 - t) * (1.0 - t) * (1.0 - t);
  int v = (int)(e * (double)QM_STEPS + 0.5);
  return v < 0 ? 0 : (v > QM_STEPS ? QM_STEPS : v);
}

static uint32_t fade(uint32_t argb, int e)
{
  uint32_t a = (argb >> 24) & 0xffu;
  uint32_t rgb = argb & 0x00ffffffu;
  uint32_t na = (a * (uint32_t)e) / (uint32_t)QM_STEPS;
  return (na << 24) | rgb;
}

int qm_draw(quickmenu *m, ps3_rsx2d_cmd *cmds, int count, int max)
{
  qm_metrics mz;
  int e, x_off, panel_x, y, i;
  uint32_t panel_col, item_col;

  if (m->prog <= 0 || count >= max)
    return count;

  metrics_for(m, &mz);
  e = ease(m->prog);
  x_off = -(mz.panel_w * (QM_STEPS - e)) / QM_STEPS;
  panel_x = x_off;
  panel_col = fade(QM_COL_PANEL, e);

  /* panel body */
  count = push_rect(cmds, count, max, panel_x, 0, mz.panel_w, (int)m->res_h, panel_col);
  if (count >= max)
    return count;

  /* bright edge on the panel's trailing side, which reads as the PS4 look */
  count = push_rect(cmds, count, max, panel_x + mz.panel_w - mz.u,
                    0, mz.u, (int)m->res_h, fade(QM_COL_HIGHLIGHT, e / 2));
  if (count >= max)
    return count;

  y = mz.top;
  count = qm_draw_text(cmds, count, max, panel_x + mz.pad, y, QM_HEADER,
                       mz.text_scale, fade(QM_COL_HEADER, e));
  if (count >= max)
    return count;

  y += mz.header_h;
  count = push_rect(cmds, count, max, panel_x + mz.pad, y,
                    mz.panel_w - 2 * mz.pad, mz.u, fade(QM_COL_RULE, e));
  if (count >= max)
    return count;

  y += 2 * mz.u;
  for (i = 0; i < m->item_count; i++) {
    int sel = (i == m->selected);

    if (sel) {
      count = push_rect(cmds, count, max, panel_x + mz.u, y,
                        mz.panel_w - 2 * mz.u, mz.item_h, fade(QM_COL_HIGHLIGHT, e));
      if (count >= max)
        return count;
    }

    if (!m->items[i].enabled)
      item_col = fade(QM_COL_ITEM_OFF, e);
    else if (sel)
      item_col = fade(QM_COL_ITEM_SEL, e);
    else
      item_col = fade(QM_COL_ITEM, e);

    count = qm_draw_text(cmds, count, max, panel_x + mz.pad + mz.u,
                         y + (mz.item_h - qm_text_height(mz.text_scale)) / 2,
                         m->items[i].name, mz.text_scale, item_col);
    if (count >= max)
      return count;

    y += mz.item_h + mz.gap;
  }

  /* footer hint, pinned near the bottom of the panel */
  if (y + mz.item_h < (int)m->res_h) {
    int fy = (int)m->res_h - mz.pad - qm_text_height(mz.text_scale);
    count = qm_draw_text(cmds, count, max, panel_x + mz.pad, fy,
                         "L1 open  X select  O close",
                         mz.u < 2 ? 1 : mz.u - 1, fade(QM_COL_HINT, e));
  }

  return count;
}

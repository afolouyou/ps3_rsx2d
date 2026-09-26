/* rsx2d sample — exercises the full lib path:
 *   init -> 2 display buffers -> textured sprite + colored quads -> flip
 *   pad: LEFT/RIGHT switch scene, CROSS toggles texture, START quits.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <malloc.h>
#include <unistd.h>

#include <io/pad.h>

#include "ps3_rsx2d.h"

#define MAX_BUFFERS 2
#define MAX_COMMANDS 8192
#define HOST_SIZE (32 * 1024 * 1024)
#define TEX_W 64
#define TEX_H 64

#ifdef RSX2D_NIM
/* Frame builder implemented in Nim (nim/sample.nim) — proves the lib is
 * consumable from a Nim module compiled to C and linked into the same ELF. */
extern int rsx2d_nim_frame(ps3_rsx2d_cmd *cmds, int max_cmds);
extern const char *rsx2d_nim_tag(void);
#endif

/* Poll the first active pad. Returns flags (rising-edge latched) for
 * scene toggle and texture toggle every frame. */
static void read_pad(int *quit, int *scene_flip, int *tex_flip)
{
  static int prev_l = 0, prev_r = 0, prev_c = 0;
  padInfo info;
  padData data;

  memset(&info, 0, sizeof(info));
  ioPadGetInfo(&info);
  if (quit)
    *quit = 0;
  if (scene_flip)
    *scene_flip = 0;
  if (tex_flip)
    *tex_flip = 0;

  for (int i = 0; i < MAX_PADS; i++) {
    if (info.status[i]) {
      memset(&data, 0, sizeof(data));
      ioPadGetData(i, &data);
      if (quit && data.BTN_START)
        *quit = 1;
      if (scene_flip && (data.BTN_LEFT || data.BTN_RIGHT) && !(prev_l || prev_r))
        *scene_flip = 1;
      if (tex_flip && data.BTN_CROSS && !prev_c)
        *tex_flip = 1;
      prev_l = data.BTN_LEFT;
      prev_r = data.BTN_RIGHT;
      prev_c = data.BTN_CROSS;
      return;
    }
  }
  prev_l = prev_r = prev_c = 0;
}

static void make_checker(uint32_t *tex, int w, int h)
{
  int x, y;
  for (y = 0; y < h; y++) {
    for (x = 0; x < w; x++) {
      int on = ((x >> 3) ^ (y >> 3)) & 1;
      uint32_t a = ((x / 8 + y / 8) % 4 == 0) ? 0x80u : 0xffu;
      uint32_t c = on ? 0x27435eu : 0xe8eef2u; /* deep blue / off-white */
      tex[y * w + x] = (a << 24) | c;          /* A8R8G8B8 */
    }
  }
}

int main(s32 argc, const char *argv[])
{
  (void)argc;
  (void)argv;

  void *host_addr;
  ps3_rsx2d_fb fb[2];
  ps3_rsx2d_cmd cmds[MAX_COMMANDS];
  uint16_t width, height;
  uint32_t *tex;
  int current = 0;
  int scene = 0;
  int tex_on = 1;
  int quit = 0;

  for (int i = 0; i < MAX_BUFFERS; i++)
    memset(&fb[i], 0, sizeof(fb[i]));

  host_addr = memalign(1024 * 1024, HOST_SIZE);
  if (host_addr == NULL)
    return 1;

  if (!ps3_rsx2d_init(host_addr, HOST_SIZE)) {
    fprintf(stderr, "rsx2d: init failed\n");
    return 1;
  }
  ioPadInit(7);

  if (!ps3_rsx2d_get_resolution(&width, &height)) {
    fprintf(stderr, "rsx2d: no resolution\n");
    return 1;
  }

  for (int i = 0; i < MAX_BUFFERS; i++) {
    if (!ps3_rsx2d_add_framebuffer(&fb[i], width, height, i)) {
      fprintf(stderr, "rsx2d: framebuffer %d failed\n", i);
      return 1;
    }
  }

  tex = (uint32_t *)memalign(64, TEX_W * TEX_H * 4);
  if (tex == NULL)
    return 1;
  make_checker(tex, TEX_W, TEX_H);
  ps3_rsx2d_set_texture(TEX_W, TEX_H, tex);

#ifdef RSX2D_NIM
  fprintf(stderr, "rsx2d: nim-frame tag=%s\n", rsx2d_nim_tag());
#endif

  ps3_rsx2d_flip(MAX_BUFFERS - 1);

  while (!quit) {
    int scene_flip = 0, tex_flip = 0, count = 0;
    uint32_t bg = scene ? 0x20242a : 0x101824;

    read_pad(&quit, &scene_flip, &tex_flip);
    if (scene_flip)
      scene = 1 - scene;
    if (tex_flip)
      tex_on = 1 - tex_on;

    ps3_rsx2d_wait_flip();
    ps3_rsx2d_bind_framebuffer(&fb[current]);

    /* background bars */
    cmds[count].kind = PS3_RSX2D_CMD_FILL_RECT;
    cmds[count].x = 80;
    cmds[count].y = 60;
    cmds[count].w = width - 160;
    cmds[count].h = 60;
    cmds[count].color = 0x305f7a;
    count++;

    cmds[count].kind = PS3_RSX2D_CMD_FILL_RECT;
    cmds[count].x = 80;
    cmds[count].y = height - 60;
    cmds[count].w = width - 160;
    cmds[count].h = 32;
    cmds[count].color = 0x4a7a9c;
    count++;

    /* grid of colored swatches */
    for (int gy = 0; gy < 5; gy++) {
      int gx;
      for (gx = 0; gx < 9; gx++) {
        uint32_t col = 0x101824 +
                       (uint32_t)(gx * 0x001a20u) +
                       (uint32_t)(gy * 0x00001100u * 2u);
        if (count >= MAX_COMMANDS)
          break;
        cmds[count].kind = PS3_RSX2D_CMD_FILL_RECT;
        cmds[count].x = 100 + gx * 120;
        cmds[count].y = 180 + gy * 96;
        cmds[count].w = 96;
        cmds[count].h = 72;
        cmds[count].color = col;
        count++;
      }
    }

    if (tex_on) {
      /* full sprite with alpha blend + a tiled mini-sprite */
      cmds[count].kind = PS3_RSX2D_CMD_TEXTURED_QUAD;
      cmds[count].x = width - 160;
      cmds[count].y = height - 160;
      cmds[count].w = 128;
      cmds[count].h = 128;
      cmds[count].u0 = 0;
      cmds[count].v0 = 0;
      cmds[count].u1 = PS3_RSX2D_UV_SCALE;
      cmds[count].v1 = PS3_RSX2D_UV_SCALE;
      cmds[count].color = 0xffffff;
      count++;

      cmds[count].kind = PS3_RSX2D_CMD_TEXTURED_QUAD;
      cmds[count].x = 100;
      cmds[count].y = 80;
      cmds[count].w = 64;
      cmds[count].h = 64;
      cmds[count].u0 = 0;
      cmds[count].v0 = 0;
      cmds[count].u1 = (PS3_RSX2D_UV_SCALE / 2);
      cmds[count].v1 = (PS3_RSX2D_UV_SCALE / 2);
      cmds[count].color = 0xffffff;
      count++;
    }

#ifdef RSX2D_NIM
    {
      int ncount = rsx2d_nim_frame(cmds + count, MAX_COMMANDS - count);
      count += ncount;
    }
#endif

    ps3_rsx2d_clear(bg);
    ps3_rsx2d_draw(cmds, count);
    ps3_rsx2d_flip(fb[current].id);

    current = (current + 1) % MAX_BUFFERS;
  }

  ioPadEnd();
  ps3_rsx2d_clear_texture();
  ps3_rsx2d_shutdown();
  free(host_addr);
  free(tex);
  return 0;
}
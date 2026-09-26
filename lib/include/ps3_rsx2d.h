#ifndef PS3_RSX2D_H
#define PS3_RSX2D_H

#include <stdint.h>

/* rsx2d — 2D renderer for the PS3 RSX (PSL1GHT legacy surface).
 *
 * Command-list draw API: the app fills ps3_rsx2d_cmd[] per frame and
 * ps3_rsx2d_draw() splits it into three GPU passes:
 *   - PS3_RSX2D_CMD_FILL_RECT     : solid color quads, blend off
 *   - PS3_RSX2D_CMD_BLEND_RECT    : translucent quads, alpha from the color
 *                                   field (0xAARRGGBB); drawn in per-alpha
 *                                   runs through constant-color blending
 *   - PS3_RSX2D_CMD_TEXTURED_QUAD : quads sampling the sprite texture
 *                                   (single RGBA atlas), src-alpha blend
 *
 * NOTE: constant-color blending is used for BLEND_RECT because some emulator
 * paths (RPCS3) ignore the fragment alpha with SRC_ALPHA factors on the
 * display-buffer surface; NV4097_SET_BLEND_COLOR is packed 0xAARRGGBB and
 * works in both RPCS3 and real GCM.
 *
 * Pass order is fixed and independent of the order of the commands in the
 * array, so a translucent panel always lands above the opaque background and
 * below the sprites.
 *
 * No text, no HTML, no external assets. Singleton context.
 */

#define PS3_RSX2D_CMD_FILL_RECT     1u
#define PS3_RSX2D_CMD_BLEND_RECT    3u
#define PS3_RSX2D_CMD_TEXTURED_QUAD 2u

/* Fixed-point UV encoding used by TEXTURED_QUAD (matches the old glyph
 * path): u0..v1 are 16:0 fixed point over [0, 1] in PS3_RSX2D_UV_SCALE
 * units (e.g. u0=0 takes 0, u1=PS3_RSX2D_UV_SCALE takes 1.0). */
#define PS3_RSX2D_UV_SCALE 1024

typedef struct ps3_rsx2d_cmd {
  uint32_t kind;
  int32_t x;
  int32_t y;
  int32_t w;
  int32_t h;
  int32_t u0;
  int32_t v0;
  int32_t u1;
  int32_t v1;
  uint32_t color; /* 0x00RRGGBB for FILL_RECT, 0xAARRGGBB for BLEND_RECT */
} ps3_rsx2d_cmd;

typedef struct ps3_rsx2d_fb {
  int width;
  int height;
  int id;
  uint32_t *ptr;
  uint32_t offset;
} ps3_rsx2d_fb;

/* Initialize the RSX (command buffer + video + Z16 depth). host_addr/
 * host_size come from the app's own memalign'd region (see the sample). */
int ps3_rsx2d_init(void *host_addr, uint32_t host_size);
void ps3_rsx2d_shutdown(void);

int ps3_rsx2d_get_resolution(uint16_t *width, uint16_t *height);

/* Display buffers. Add one entry per back buffer, then alternate with
 * ps3_rsx2d_bind_framebuffer / ps3_rsx2d_flip. */
int ps3_rsx2d_add_framebuffer(ps3_rsx2d_fb *fb, uint16_t width, uint16_t height, int id);
void ps3_rsx2d_bind_framebuffer(const ps3_rsx2d_fb *fb);
void ps3_rsx2d_clear(uint32_t rgb);

/* Draw a command list. Unknown/culled commands are skipped. */
void ps3_rsx2d_draw(const ps3_rsx2d_cmd *cmds, int count);

void ps3_rsx2d_flip(int id);
void ps3_rsx2d_wait_flip(void);

/* Sprite texture for the TEXTURED_QUAD pass. Copies rgba (w*h*4) into
 * RSX local memory with a PPU->RSX cache sync. w/h must be > 0. */
int ps3_rsx2d_set_texture(int width, int height, const void *rgba);
void ps3_rsx2d_clear_texture(void);

#endif /* PS3_RSX2D_H */
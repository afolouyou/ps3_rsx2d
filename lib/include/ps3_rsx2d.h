#ifndef PS3_RSX2D_H
#define PS3_RSX2D_H

#include <stdint.h>

/* rsx2d — 2D renderer for the PS3 RSX (PSL1GHT legacy surface).
 *
 * Command-list draw API: the app fills ps3_rsx2d_cmd[] per frame. Commands
 * are emitted into per-kind vertex streams, then drawn as contiguous runs in
 * their original order. This preserves explicit layer and y-sort order while
 * still batching adjacent compatible commands:
 *   - PS3_RSX2D_CMD_FILL_RECT     : solid color quads, blend off
 *   - PS3_RSX2D_CMD_BLEND_RECT    : translucent quads, alpha from the color
 *                                   field (0xAARRGGBB); drawn in per-alpha
 *                                   runs through constant-color blending
 *   - PS3_RSX2D_CMD_TEXTURED_QUAD : quads sampling the sprite texture
 *                                   (single RGBA atlas), src-alpha blend
 *   - PS3_RSX2D_CMD_TEXTURED_QUAD_UI : the same, but sampling the second,
 *                                   independently allocated texture owned by
 *                                   ps3_rsx2d_set_ui_texture()
 *
 * Two independent RGBA textures exist so a UI layer can own its own atlas
 * (icon sheet, panel chrome) without fighting the scene for one allocation.
 * Texture unit 0 is reloaded as a run changes atlas.
 *
 * Alpha differs between the two textured kinds on purpose. TEXTURED_QUAD is
 * always fully opaque, whatever the alpha byte of the command color, so a
 * caller can pass a bare 0xRRGGBB color. TEXTURED_QUAD_UI honors that alpha
 * byte (0xAARRGGBB), which is what lets a white-on-alpha icon sheet be tinted
 * and faded per quad. RGB is a tint multiplier in both.
 *
 * How TEXTURED_QUAD_UI gets that alpha, because it is not the obvious thing:
 * the shape comes from a shader `discard` (shaders/texui.fcg, the UI pass's
 * own fragment program) and the alpha byte rides the same blend constant
 * NV4097_SET_BLEND_COLOR that BLEND_RECT uses -- one draw per distinct alpha
 * byte. Both are needed: RPCS3 ignores the fragment alpha with SRC_ALPHA, so
 * neither a vertex alpha nor a texture alpha can cut a shape or fade a quad.
 * The consequence is a hard 1-bit cutout edge rather than an antialiased one.
 *
 * NOTE: constant-color blending is used for BLEND_RECT because some emulator
 * paths (RPCS3) ignore the fragment alpha with SRC_ALPHA factors on the
 * display-buffer surface; NV4097_SET_BLEND_COLOR is packed 0xAARRGGBB and
 * works in both RPCS3 and real GCM.
 *
 * Submission order is significant: callers must submit background-to-
 * foreground. A UI quad only lands above a sprite if it is submitted after it.
 *
 * No text, no HTML, no external assets. Singleton context.
 */

#define PS3_RSX2D_CMD_FILL_RECT     1u
#define PS3_RSX2D_CMD_BLEND_RECT    3u
#define PS3_RSX2D_CMD_TEXTURED_QUAD 2u
#define PS3_RSX2D_CMD_TEXTURED_QUAD_UI 4u
/* Scene-atlas sprite with alpha cutout and constant-alpha fade. The alpha
 * byte of color is honored; RGB remains a tint. This is separate from the
 * legacy opaque TEXTURED_QUAD so bare 0xRRGGBB sprite callers stay valid. */
#define PS3_RSX2D_CMD_TEXTURED_QUAD_ALPHA 5u
/* State commands: x/y/w/h define a scissor in framebuffer pixels; RESET
 * restores the full framebuffer. They emit no geometry. */
#define PS3_RSX2D_CMD_SET_CLIP 6u
#define PS3_RSX2D_CMD_RESET_CLIP 7u

/* Texture slot is encoded in the high bits of kind, keeping the command ABI
 * stable. Slot code zero selects the legacy default (scene=0, UI=1); use the
 * helpers below to select any explicit slot 0..7. */
#define PS3_RSX2D_TEXTURE_SLOTS 8u
#define PS3_RSX2D_CMD_KIND_MASK 0xffu
#define PS3_RSX2D_CMD_TEXTURE_SLOT_SHIFT 8u
#define PS3_RSX2D_CMD_TEXTURE_SLOT_MASK (0x0fu << PS3_RSX2D_CMD_TEXTURE_SLOT_SHIFT)
#define PS3_RSX2D_CMD_WITH_TEXTURE(kind, slot) \
  ((uint32_t)(kind) | (((uint32_t)(slot) + 1u) << PS3_RSX2D_CMD_TEXTURE_SLOT_SHIFT))

/* Fixed-point UV encoding used by TEXTURED_QUAD and TEXTURED_QUAD_UI
 * (matches the old glyph path): u0..v1 are 16:0 fixed point over [0, 1] in
 * PS3_RSX2D_UV_SCALE units (e.g. u0=0 takes 0, u1=PS3_RSX2D_UV_SCALE takes
 * 1.0). The two passes share the encoding; only the texture they resolve it
 * against differs. */
#define PS3_RSX2D_UV_SCALE 4096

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

/* Presentation cadence. The renderer still uses GCM_FLIP_VSYNC by default;
 * 30 Hz means "present every second vblank", while the game/simulation may
 * continue to run at its own fixed rate. */
#define PS3_RSX2D_PRESENTATION_30HZ 30
#define PS3_RSX2D_PRESENTATION_60HZ 60

/* Set the target presentation rate (30 or 60). Returns 1 on success. */
int ps3_rsx2d_set_presentation_hz(int hz);
int ps3_rsx2d_get_presentation_hz(void);

/* Select a GCM flip mode. Valid modes are GCM_FLIP_VSYNC and GCM_FLIP_HSYNC
 * from <rsx/gcm_sys.h>. Returns 1 on success. */
int ps3_rsx2d_set_flip_mode(uint32_t mode);
uint32_t ps3_rsx2d_get_flip_mode(void);

/* Present a buffer at the configured cadence. Waits for the next target
 * vblank and returns 1 after issuing the flip. Use this instead of
 * ps3_rsx2d_flip when 30/60 control is desired. */
int ps3_rsx2d_present(int id);

/* Sprite texture for the TEXTURED_QUAD pass. Copies rgba (w*h*4) into
 * RSX local memory with a PPU->RSX cache sync. w/h must be > 0. */
int ps3_rsx2d_set_texture(int width, int height, const void *rgba);
void ps3_rsx2d_clear_texture(void);

/* UI texture for the TEXTURED_QUAD_UI pass: a second, independent RGBA
 * atlas, so an icon sheet or panel chrome can live apart from the scene
 * sprite. Same copy-and-sync contract as ps3_rsx2d_set_texture, separate
 * allocation; reallocates only when the new size exceeds the current one.
 * While no UI texture is set, TEXTURED_QUAD_UI commands are skipped. */
int ps3_rsx2d_set_ui_texture(int width, int height, const void *rgba);
void ps3_rsx2d_clear_ui_texture(void);

/* General atlas slots. Slots 0 and 1 are the legacy scene/UI textures;
 * callers may use slots 2..7 for map sheets, portrait sheets, etc. */
int ps3_rsx2d_set_texture_slot(int slot, int width, int height, const void *rgba);
void ps3_rsx2d_clear_texture_slot(int slot);

#endif /* PS3_RSX2D_H */

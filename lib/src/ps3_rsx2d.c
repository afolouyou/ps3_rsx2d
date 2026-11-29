#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sysutil/video.h>
#include <rsx/gcm_sys.h>
#include <rsx/mm.h>
#include <rsx/rsx.h>

#include "ps3_rsx2d.h"
#include "color_vpo.h"
#include "color_fpo.h"
#include "tex_vpo.h"
#include "tex_fpo.h"
#include "texui_fpo.h"

#define PS3_RSX2D_CB_SIZE 0x100000

#define PS3_RSX2D_MAX_CMDS 8192
#define PS3_RSX2D_MAX_VERTS (PS3_RSX2D_MAX_CMDS * 4)
#define PS3_RSX2D_FILL_FLOATS 7
#define PS3_RSX2D_MAX_BLEND_QUADS 8192
#define PS3_RSX2D_MAX_TEX_QUADS 8192
#define PS3_RSX2D_TEX_FLOATS 9

#define GCM_LABEL_INDEX 255

static gcmContextData *g_ctx;
static u32 g_res_width;
static u32 g_res_height;

static int g_presentation_hz = PS3_RSX2D_PRESENTATION_60HZ;
static int g_present_interval = 1;
static u64 g_next_present_vblank;
static u32 g_flip_mode = GCM_FLIP_VSYNC;

static u32 g_depth_offset;
static u32 g_depth_buffer_size;
static void *g_depth_buffer;

static void sync_range(void *ptr, u32 size)
{
  u8 *p = (u8 *)ptr;
  u8 *end = p + size;

  while (p < end) {
    __asm__ __volatile__("dcbst 0,%0" : : "r" (p) : "memory");
    p += 32;
  }
  __asm__ __volatile__("eieio\n\tisync" : : : "memory");
}

/* The stock PPC64 PSL1GHT lane exposes GCM's public context wrapper with
 * 32-bit PRX pointers.  Keep that context local to this renderer rather than
 * routing it through rsxInit's global gGcmContext wrapper: every submission
 * below already uses g_ctx explicitly.  The legacy staged SDK retains its
 * proven rsxInit path. */
static int rsx2d_init_context(void *host_addr, u32 host_size)
{
#if defined(__powerpc64__)
  if (gcmInitDefaultFifoMode(GCM_DEFAULT_FIFO_MODE_CONDITIONAL) != 0)
    return 0;
  if (gcmInitBody(&g_ctx, PS3_RSX2D_CB_SIZE, host_size, host_addr) != 0 ||
      g_ctx == NULL)
    return 0;
  return rsxHeapInit() != 0;
#else
  if (rsxInit(&g_ctx, PS3_RSX2D_CB_SIZE, host_size, host_addr) != 0 ||
      g_ctx == NULL)
    return 0;
  return 1;
#endif
}

static void wait_finish(gcmContextData *context, u32 label_value)
{
  rsxSetWriteBackendLabel(context, GCM_LABEL_INDEX, label_value);
  rsxFlushBuffer(context);
  while (*(vu32 *)gcmGetLabelAddress(GCM_LABEL_INDEX) != label_value) {
    usleep(30);
  }
}

static void wait_rsx_idle(gcmContextData *context)
{
  u32 label_value = 1;
  rsxSetWriteBackendLabel(context, GCM_LABEL_INDEX, label_value);
  rsxSetWaitLabel(context, GCM_LABEL_INDEX, label_value);
  wait_finish(context, label_value + 1);
}

/* ------------------------------------------------------------------ */
/* Pipeline: two fixed function programs (solid color, textured quad). */
/* ------------------------------------------------------------------ */

static rsxVertexProgram *g_rect_vp;
static rsxFragmentProgram *g_rect_fp;
static void *g_rect_vp_ucode;
static u32 g_rect_fp_offset;

#define PS3_RSX2D_RECT_VPO_WORDS ((160u + 3u) / 4u)
#define PS3_RSX2D_RECT_FPO_WORDS ((80u + 3u) / 4u)
static u32 g_rect_vp_blob[PS3_RSX2D_RECT_VPO_WORDS];
static u32 g_rect_fp_blob[PS3_RSX2D_RECT_FPO_WORDS];

static rsxProgramAttrib *g_attr_pos;
static rsxProgramAttrib *g_attr_color;

static void *g_fill_verts;
static void *g_blend_verts;

static rsxVertexProgram *g_tex_vp;
static rsxFragmentProgram *g_tex_fp;
static void *g_tex_vp_ucode;
static u32 g_tex_fp_offset;

/* UI fragment program: identical to g_tex_fp plus a texel-alpha cutout. */
static rsxFragmentProgram *g_texui_fp;
static u32 g_texui_fp_offset;

#define PS3_RSX2D_TEX_VPO_WORDS ((192u + 3u) / 4u)
#define PS3_RSX2D_TEX_FPO_WORDS ((128u + 3u) / 4u)
#define PS3_RSX2D_TEXUI_FPO_WORDS ((176u + 3u) / 4u)
static u32 g_tex_vp_blob[PS3_RSX2D_TEX_VPO_WORDS];
static u32 g_tex_fp_blob[PS3_RSX2D_TEX_FPO_WORDS];
static u32 g_texui_fp_blob[PS3_RSX2D_TEXUI_FPO_WORDS];

/* Ucode copies the RSX must own for the lifetime of the context. */
static void *g_rect_fp_ucode_mem;
static void *g_tex_fp_ucode_mem;
static void *g_texui_fp_ucode_mem;

static rsxProgramAttrib *g_tex_attr_pos;
static rsxProgramAttrib *g_tex_attr_color;
static rsxProgramAttrib *g_tex_attr_uv;
static rsxProgramAttrib *g_tex_unit;

static void *g_tex_verts;
static void *g_ui_verts;

/* Sprite texture (single RGBA atlas backing the TEXTURED_QUAD pass). */
static void *g_tex_mem;
static u32 g_tex_offset;
static u32 g_tex_cap;
static int g_tex_w;
static int g_tex_h;

/* UI texture (second RGBA atlas backing the TEXTURED_QUAD_UI pass). Kept
 * separate from the sprite one so each pass resolves its own UVs against its
 * own pixels; the pass reloads the same texture unit 0 between draws. */
static void *g_ui_mem;
static u32 g_ui_offset;
static u32 g_ui_cap;
static int g_ui_w;
static int g_ui_h;

typedef struct ps3_rsx2d_texture_slot {
  void *mem;
  u32 offset;
  u32 cap;
  int w;
  int h;
} ps3_rsx2d_texture_slot;

static ps3_rsx2d_texture_slot g_extra_tex[PS3_RSX2D_TEXTURE_SLOTS - 2u];

static int texture_slot_get(int slot, void **mem, u32 *offset, int *w, int *h)
{
  ps3_rsx2d_texture_slot *t;
  if (slot == 0) { *mem = g_tex_mem; *offset = g_tex_offset; *w = g_tex_w; *h = g_tex_h; return g_tex_mem != NULL; }
  if (slot == 1) { *mem = g_ui_mem; *offset = g_ui_offset; *w = g_ui_w; *h = g_ui_h; return g_ui_mem != NULL; }
  if (slot < 2 || slot >= (int)PS3_RSX2D_TEXTURE_SLOTS) return 0;
  t = &g_extra_tex[slot - 2]; *mem = t->mem; *offset = t->offset; *w = t->w; *h = t->h;
  return t->mem != NULL;
}

static int pipeline_init(void)
{
  void *fp_ucode = NULL;
  u32 fpsize = 0;
  u32 vpsize = 0;
  void *buf = NULL;

  memset(g_rect_vp_blob, 0, sizeof(g_rect_vp_blob));
  memset(g_rect_fp_blob, 0, sizeof(g_rect_fp_blob));
  memcpy(g_rect_vp_blob, ps3_rsx2d_color_vpo, ps3_rsx2d_color_vpo_size);
  memcpy(g_rect_fp_blob, ps3_rsx2d_color_fpo, ps3_rsx2d_color_fpo_size);

  g_rect_vp = (rsxVertexProgram *)g_rect_vp_blob;
  g_rect_fp = (rsxFragmentProgram *)g_rect_fp_blob;

  rsxVertexProgramGetUCode(g_rect_vp, &g_rect_vp_ucode, &vpsize);
  rsxFragmentProgramGetUCode(g_rect_fp, &fp_ucode, &fpsize);

  buf = rsxMemalign(64, fpsize);
  if (buf == NULL)
    return 0;
  memcpy(buf, fp_ucode, fpsize);
  if (rsxAddressToOffset(buf, &g_rect_fp_offset) != 0) {
    rsxFree(buf);
    return 0;
  }
  g_rect_fp_ucode_mem = buf;

  g_attr_pos = rsxVertexProgramGetAttrib(g_rect_vp, "position");
  g_attr_color = rsxVertexProgramGetAttrib(g_rect_vp, "color");
  if (g_attr_pos == NULL || g_attr_color == NULL) {
    rsxFree(buf);
    return 0;
  }

  g_fill_verts = rsxMemalign(64, PS3_RSX2D_MAX_VERTS * PS3_RSX2D_FILL_FLOATS * sizeof(float));
  if (g_fill_verts == NULL) {
    rsxFree(buf);
    return 0;
  }

  memset(g_tex_vp_blob, 0, sizeof(g_tex_vp_blob));
  memset(g_tex_fp_blob, 0, sizeof(g_tex_fp_blob));
  memcpy(g_tex_vp_blob, ps3_rsx2d_tex_vpo, ps3_rsx2d_tex_vpo_size);
  memcpy(g_tex_fp_blob, ps3_rsx2d_tex_fpo, ps3_rsx2d_tex_fpo_size);

  g_tex_vp = (rsxVertexProgram *)g_tex_vp_blob;
  g_tex_fp = (rsxFragmentProgram *)g_tex_fp_blob;

  rsxVertexProgramGetUCode(g_tex_vp, &g_tex_vp_ucode, &vpsize);
  rsxFragmentProgramGetUCode(g_tex_fp, &fp_ucode, &fpsize);

  buf = rsxMemalign(64, fpsize);
  if (buf == NULL) {
    rsxFree(g_fill_verts);
    g_fill_verts = NULL;
    return 0;
  }
  memcpy(buf, fp_ucode, fpsize);
  if (rsxAddressToOffset(buf, &g_tex_fp_offset) != 0) {
    rsxFree(buf);
    rsxFree(g_fill_verts);
    g_fill_verts = NULL;
    return 0;
  }
  g_tex_fp_ucode_mem = buf;

  g_tex_attr_pos = rsxVertexProgramGetAttrib(g_tex_vp, "position");
  g_tex_attr_color = rsxVertexProgramGetAttrib(g_tex_vp, "color");
  g_tex_attr_uv = rsxVertexProgramGetAttrib(g_tex_vp, "texcoord");
  g_tex_unit = rsxFragmentProgramGetAttrib(g_tex_fp, "texture");
  if (g_tex_attr_pos == NULL || g_tex_attr_color == NULL || g_tex_attr_uv == NULL ||
      g_tex_unit == NULL) {
    rsxFree(buf);
    rsxFree(g_fill_verts);
    g_fill_verts = NULL;
    return 0;
  }

  g_tex_verts = rsxMemalign(64, PS3_RSX2D_MAX_TEX_QUADS * 4 * PS3_RSX2D_TEX_FLOATS * sizeof(float));
  if (g_tex_verts == NULL) {
    rsxFree(buf);
    rsxFree(g_fill_verts);
    g_fill_verts = NULL;
    return 0;
  }

  /* Second fragment program: same inputs and sampler as g_tex_fp, but it
   * discards transparent texels. Both stay resident because one frame draws
   * the sprite pass and the UI pass with a different program. */
  memset(g_texui_fp_blob, 0, sizeof(g_texui_fp_blob));
  memcpy(g_texui_fp_blob, ps3_rsx2d_texui_fpo, ps3_rsx2d_texui_fpo_size);
  g_texui_fp = (rsxFragmentProgram *)g_texui_fp_blob;

  rsxFragmentProgramGetUCode(g_texui_fp, &fp_ucode, &fpsize);

  buf = rsxMemalign(64, fpsize);
  if (buf == NULL) {
    rsxFree(g_tex_verts);
    g_tex_verts = NULL;
    return 0;
  }
  memcpy(buf, fp_ucode, fpsize);
  if (rsxAddressToOffset(buf, &g_texui_fp_offset) != 0) {
    rsxFree(buf);
    rsxFree(g_tex_verts);
    g_tex_verts = NULL;
    return 0;
  }
  g_texui_fp_ucode_mem = buf;

  g_ui_verts = rsxMemalign(64, PS3_RSX2D_MAX_TEX_QUADS * 4 * PS3_RSX2D_TEX_FLOATS * sizeof(float));
  if (g_ui_verts == NULL) {
    rsxFree(g_tex_verts);
    g_tex_verts = NULL;
    rsxFree(buf);
    rsxFree(g_fill_verts);
    g_fill_verts = NULL;
    return 0;
  }

  g_blend_verts = rsxMemalign(64, PS3_RSX2D_MAX_BLEND_QUADS * 4 * PS3_RSX2D_FILL_FLOATS * sizeof(float));
  if (g_blend_verts == NULL) {
    rsxFree(g_tex_verts);
    g_tex_verts = NULL;
    rsxFree(buf);
    rsxFree(g_fill_verts);
    g_fill_verts = NULL;
    return 0;
  }

  return 1;
}

static void pipeline_free(void)
{
  int i;
  for (i = 0; i < (int)(PS3_RSX2D_TEXTURE_SLOTS - 2u); i++) {
    if (g_extra_tex[i].mem) rsxFree(g_extra_tex[i].mem);
    memset(&g_extra_tex[i], 0, sizeof(g_extra_tex[i]));
  }
  if (g_blend_verts)
    rsxFree(g_blend_verts);
  if (g_texui_fp_ucode_mem)
    rsxFree(g_texui_fp_ucode_mem);
  if (g_ui_verts)
    rsxFree(g_ui_verts);
  if (g_tex_verts)
    rsxFree(g_tex_verts);
  if (g_tex_fp_ucode_mem)
    rsxFree(g_tex_fp_ucode_mem);
  if (g_rect_fp_ucode_mem)
    rsxFree(g_rect_fp_ucode_mem);
  if (g_fill_verts)
    rsxFree(g_fill_verts);
  g_blend_verts = NULL;
  g_ui_verts = NULL;
  g_tex_verts = NULL;
  g_fill_verts = NULL;
  g_texui_fp_ucode_mem = NULL;
  g_tex_fp_ucode_mem = NULL;
  g_rect_fp_ucode_mem = NULL;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

int ps3_rsx2d_init(void *host_addr, uint32_t host_size)
{
  videoState state;
  videoConfiguration config;
  videoResolution resolution;
  u32 depth_size;

  if (host_addr == NULL)
    return 0;

  if (!rsx2d_init_context(host_addr, host_size))
    return 0;

  if (videoGetState(0, 0, &state) != 0 || state.state != 0) {
    rsxFinish(g_ctx, 0);
    g_ctx = NULL;
    return 0;
  }
  if (videoGetResolution(state.displayMode.resolution, &resolution) != 0) {
    rsxFinish(g_ctx, 0);
    g_ctx = NULL;
    return 0;
  }

  g_res_width = resolution.width;
  g_res_height = resolution.height;

  memset(&config, 0, sizeof(config));
  config.resolution = state.displayMode.resolution;
  config.format = VIDEO_BUFFER_FORMAT_XRGB;
  config.pitch = resolution.width * sizeof(u32);
  config.aspect = state.displayMode.aspect;

  wait_rsx_idle(g_ctx);
  if (videoConfigure(0, &config, NULL, 0) != 0) {
    rsxFinish(g_ctx, 0);
    g_ctx = NULL;
    return 0;
  }
  g_presentation_hz = PS3_RSX2D_PRESENTATION_60HZ;
  g_present_interval = 1;
  g_next_present_vblank = 0;
  g_flip_mode = GCM_FLIP_VSYNC;
  gcmSetFlipMode(g_flip_mode);

  /* Z16 depth: 2 bytes per texel, exact-size allocation. */
  depth_size = (u32)resolution.width * (u32)resolution.height * 2u;
  g_depth_buffer = rsxMemalign(64, depth_size);
  if (g_depth_buffer == NULL) {
    rsxFinish(g_ctx, 0);
    g_ctx = NULL;
    return 0;
  }
  if (rsxAddressToOffset(g_depth_buffer, &g_depth_offset) != 0) {
    rsxFree(g_depth_buffer);
    g_depth_buffer = NULL;
    rsxFinish(g_ctx, 0);
    g_ctx = NULL;
    return 0;
  }
  g_depth_buffer_size = depth_size;

  if (!pipeline_init()) {
    rsxFree(g_depth_buffer);
    g_depth_buffer = NULL;
    rsxFinish(g_ctx, 0);
    g_ctx = NULL;
    return 0;
  }

  gcmResetFlipStatus();
  return 1;
}

void ps3_rsx2d_shutdown(void)
{
  if (g_ctx == NULL)
    return;
  pipeline_free();
  ps3_rsx2d_clear_texture();
  if (g_depth_buffer) {
    rsxFree(g_depth_buffer);
    g_depth_buffer = NULL;
  }
  rsxFinish(g_ctx, 1);
  g_ctx = NULL;
}

int ps3_rsx2d_get_resolution(uint16_t *width, uint16_t *height)
{
  videoState state;
  videoResolution resolution;

  if (videoGetState(0, 0, &state) == 0 &&
      videoGetResolution(state.displayMode.resolution, &resolution) == 0) {
    if (width)
      *width = resolution.width;
    if (height)
      *height = resolution.height;
    return 1;
  }
  return 0;
}

void ps3_rsx2d_bind_framebuffer(const ps3_rsx2d_fb *buffer)
{
  gcmSurface sf;

  memset(&sf, 0, sizeof(sf));
  sf.colorFormat = GCM_SURFACE_X8R8G8B8;
  sf.colorTarget = GCM_SURFACE_TARGET_0;
  sf.colorLocation[0] = GCM_LOCATION_RSX;
  sf.colorOffset[0] = buffer->offset;
  sf.colorPitch[0] = (u32)sizeof(u32) * (u32)buffer->width;

  sf.colorLocation[1] = GCM_LOCATION_RSX;
  sf.colorLocation[2] = GCM_LOCATION_RSX;
  sf.colorLocation[3] = GCM_LOCATION_RSX;
  sf.colorOffset[1] = 0;
  sf.colorOffset[2] = 0;
  sf.colorOffset[3] = 0;
  sf.colorPitch[1] = 64;
  sf.colorPitch[2] = 64;
  sf.colorPitch[3] = 64;

  sf.depthFormat = GCM_SURFACE_ZETA_Z16;
  sf.depthLocation = GCM_LOCATION_RSX;
  sf.depthOffset = g_depth_offset;
  sf.depthPitch = (u32)sizeof(u16) * (u32)buffer->width;

  sf.type = GCM_SURFACE_TYPE_LINEAR;
  sf.antiAlias = GCM_SURFACE_CENTER_1;

  sf.width = (u16)buffer->width;
  sf.height = (u16)buffer->height;
  sf.x = 0;
  sf.y = 0;

  rsxSetSurface(g_ctx, &sf);
}

void ps3_rsx2d_clear(uint32_t rgb)
{
  uint32_t bg = 0xff000000 | (rgb & 0x00ffffff);
  rsxSetClearColor(g_ctx, bg);
  rsxSetClearDepthStencil(g_ctx, 0xffffffff);
  rsxClearSurface(g_ctx, GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B |
                            GCM_CLEAR_A | GCM_CLEAR_S | GCM_CLEAR_Z);
}

void ps3_rsx2d_wait_flip(void)
{
  while (gcmGetFlipStatus() != 0) {
    usleep(200);
  }
  gcmResetFlipStatus();
}

static int flip_buffer(int id)
{
  if (gcmSetFlip(g_ctx, id) != 0)
    return 0;

  rsxFlushBuffer(g_ctx);
  gcmSetWaitFlip(g_ctx);
  return 1;
}

void ps3_rsx2d_flip(int id)
{
  (void)flip_buffer(id);
}

int ps3_rsx2d_set_presentation_hz(int hz)
{
  if (hz != PS3_RSX2D_PRESENTATION_30HZ &&
      hz != PS3_RSX2D_PRESENTATION_60HZ)
    return 0;

  g_presentation_hz = hz;
  g_present_interval = (hz == PS3_RSX2D_PRESENTATION_30HZ) ? 2 : 1;
  /* Present the next frame immediately, then keep the new cadence. */
  g_next_present_vblank = 0;
  return 1;
}

int ps3_rsx2d_get_presentation_hz(void)
{
  return g_presentation_hz;
}

int ps3_rsx2d_set_flip_mode(uint32_t mode)
{
  if (mode != GCM_FLIP_VSYNC && mode != GCM_FLIP_HSYNC)
    return 0;

  g_flip_mode = mode;
  gcmSetFlipMode(mode);
  return 1;
}

uint32_t ps3_rsx2d_get_flip_mode(void)
{
  return g_flip_mode;
}

int ps3_rsx2d_present(int id)
{
  u64 now;
  u64 next;

  if (g_present_interval < 1)
    g_present_interval = 1;

  now = gcmGetVBlankCount();
  if (g_next_present_vblank == 0)
    g_next_present_vblank = now;

  /* Wait for the next scheduled vblank. If the caller fell behind (a long
   * frame or a debugger pause), present immediately and resynchronize rather
   * than building a backlog. */
  now = gcmGetVBlankCount();
  if (now < g_next_present_vblank) {
    while (now < g_next_present_vblank) {
      usleep(200);
      now = gcmGetVBlankCount();
    }
  } else if (now > g_next_present_vblank) {
    g_next_present_vblank = now;
  }

  ps3_rsx2d_wait_flip();
  if (!flip_buffer(id))
    return 0;

  next = gcmGetVBlankCount() + (u64)g_present_interval;
  g_next_present_vblank = next;
  return 1;
}

int ps3_rsx2d_add_framebuffer(ps3_rsx2d_fb *buffer, uint16_t width, uint16_t height, int id)
{
  int pitch = (int)sizeof(u32) * width;
  int size = pitch * height;

  buffer->ptr = (uint32_t *)rsxMemalign(64, size);
  if (buffer->ptr == NULL)
    return 0;

  if (rsxAddressToOffset(buffer->ptr, &buffer->offset) != 0) {
    rsxFree(buffer->ptr);
    buffer->ptr = NULL;
    return 0;
  }

  if (gcmSetDisplayBuffer(id, buffer->offset, pitch, width, height) != 0) {
    rsxFree(buffer->ptr);
    buffer->ptr = NULL;
    return 0;
  }

  buffer->width = width;
  buffer->height = height;
  buffer->id = id;
  return 1;
}

/* ------------------------------------------------------------------ */
/* Geometry emission (NDC, top-left origin).                           */
/* ------------------------------------------------------------------ */

static void emit_fill(float *v, int x, int y, int w, int h, uint32_t color)
{
  float l = (float)x / (float)g_res_width * 2.0f - 1.0f;
  float r = (float)(x + w) / (float)g_res_width * 2.0f - 1.0f;
  float t = 1.0f - (float)y / (float)g_res_height * 2.0f;
  float b = 1.0f - (float)(y + h) / (float)g_res_height * 2.0f;
  float fr = (float)((color >> 16) & 0xff) / 255.0f;
  float fg = (float)((color >> 8) & 0xff) / 255.0f;
  float fb = (float)(color & 0xff) / 255.0f;
  float fa = (float)((color >> 24) & 0xff) / 255.0f;

  v[0] = l;  v[1] = t; v[2] = 0.0f; v[3] = fr; v[4] = fg; v[5] = fb; v[6] = fa; /* TL */
  v[7] = r;  v[8] = t; v[9] = 0.0f; v[10] = fr; v[11] = fg; v[12] = fb; v[13] = fa; /* TR */
  v[14] = r; v[15] = b; v[16] = 0.0f; v[17] = fr; v[18] = fg; v[19] = fb; v[20] = fa; /* BR */
  v[21] = l; v[22] = b; v[23] = 0.0f; v[24] = fr; v[25] = fg; v[26] = fb; v[27] = fa; /* BL */
}

/* use_alpha 0 keeps the sprite-pass behaviour: the quad is always fully
 * opaque, whatever the alpha byte in the command colour, so existing
 * TEXTURED_QUAD callers that pass a bare RGB colour are unaffected.  With
 * use_alpha 1 the alpha byte of the command colour also reaches the vertex;
 * the UI pass does not blend from it (see the discard/constant-alpha note in
 * AGENTS.md) but it keeps the emitted quad self-describing. */
static void emit_texquad(float *v, const ps3_rsx2d_cmd *c, int use_alpha)
{
  int x = c->x;
  int y = c->y;
  int w = c->w;
  int h = c->h;
  float l = (float)x / (float)g_res_width * 2.0f - 1.0f;
  float r = (float)(x + w) / (float)g_res_width * 2.0f - 1.0f;
  float t = 1.0f - (float)y / (float)g_res_height * 2.0f;
  float b = 1.0f - (float)(y + h) / (float)g_res_height * 2.0f;
  float fr = (float)((c->color >> 16) & 0xff) / 255.0f;
  float fg = (float)((c->color >> 8) & 0xff) / 255.0f;
  float fb = (float)(c->color & 0xff) / 255.0f;
  float fa = use_alpha ? (float)((c->color >> 24) & 0xff) / 255.0f : 1.0f;
  float u0 = (float)c->u0 / (float)PS3_RSX2D_UV_SCALE;
  float v0 = (float)c->v0 / (float)PS3_RSX2D_UV_SCALE;
  float u1 = (float)c->u1 / (float)PS3_RSX2D_UV_SCALE;
  float v1 = (float)c->v1 / (float)PS3_RSX2D_UV_SCALE;

  v[0] = l; v[1] = t; v[2] = 0.0f; v[3] = fr; v[4] = fg; v[5] = fb; v[6] = fa; v[7] = u0; v[8] = v0;
  v[9] = r; v[10] = t; v[11] = 0.0f; v[12] = fr; v[13] = fg; v[14] = fb; v[15] = fa; v[16] = u1; v[17] = v0;
  v[18] = r; v[19] = b; v[20] = 0.0f; v[21] = fr; v[22] = fg; v[23] = fb; v[24] = fa; v[25] = u1; v[26] = v1;
  v[27] = l; v[28] = b; v[29] = 0.0f; v[30] = fr; v[31] = fg; v[32] = fb; v[33] = fa; v[34] = u0; v[35] = v1;
}

/* Load one of the two atlases into the shared texture unit and bind the
 * fragment program for the pass. Blend state is left to the caller: the
 * sprite pass and the UI pass do not blend the same way. */
static void tex_pass_begin(void *mem, u32 offset, int tw, int th,
                           rsxFragmentProgram *fp, u32 fp_offset)
{
  gcmTexture tex;

  sync_range(mem, (u32)tw * (u32)th * 4u);

  memset(&tex, 0, sizeof(tex));
  tex.format = GCM_TEXTURE_FORMAT_A8R8G8B8 | GCM_TEXTURE_FORMAT_LIN;
  tex.mipmap = 1;
  tex.dimension = GCM_TEXTURE_DIMS_2D;
  tex.cubemap = GCM_FALSE;
  tex.remap = (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_B_SHIFT) |
              (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_G_SHIFT) |
              (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_R_SHIFT) |
              (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_A_SHIFT) |
              (GCM_TEXTURE_REMAP_COLOR_B << GCM_TEXTURE_REMAP_COLOR_B_SHIFT) |
              (GCM_TEXTURE_REMAP_COLOR_G << GCM_TEXTURE_REMAP_COLOR_G_SHIFT) |
              (GCM_TEXTURE_REMAP_COLOR_R << GCM_TEXTURE_REMAP_COLOR_R_SHIFT) |
              (GCM_TEXTURE_REMAP_COLOR_A << GCM_TEXTURE_REMAP_COLOR_A_SHIFT);
  tex.width = (u16)tw;
  tex.height = (u16)th;
  tex.depth = 1;
  tex.pitch = (u32)tw * 4u;
  tex.location = GCM_LOCATION_RSX;
  tex.offset = offset;
  rsxLoadTexture(g_ctx, g_tex_unit->index, &tex);

  rsxTextureControl(g_ctx, g_tex_unit->index, GCM_TRUE, 0 << 8, 12 << 8,
                    GCM_TEXTURE_MAX_ANISO_1);
  /* The renderer is for pixel-art sprites at integer scales. Point sampling
   * keeps every source texel exact; linear sampling blended neighbouring
   * atlas cells at tile edges and produced a visible grid across the map. */
  rsxTextureFilter(g_ctx, g_tex_unit->index, 0,
                   GCM_TEXTURE_NEAREST, GCM_TEXTURE_NEAREST, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
  rsxTextureWrapMode(g_ctx, g_tex_unit->index,
                     GCM_TEXTURE_CLAMP_TO_EDGE, GCM_TEXTURE_CLAMP_TO_EDGE,
                     GCM_TEXTURE_CLAMP_TO_EDGE, 0, GCM_TEXTURE_ZFUNC_LESS, 0);
  rsxSetBlendFunc(g_ctx, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA, GCM_SRC_ALPHA,
                  GCM_ONE_MINUS_SRC_ALPHA);
  rsxSetBlendEquation(g_ctx, GCM_FUNC_ADD, GCM_FUNC_ADD);
  rsxSetBlendEnable(g_ctx, GCM_TRUE);

  rsxLoadVertexProgram(g_ctx, g_tex_vp, g_tex_vp_ucode);
  rsxLoadFragmentProgramLocation(g_ctx, fp, fp_offset, GCM_LOCATION_RSX);

  rsxInvalidateTextureCache(g_ctx, GCM_INVALIDATE_TEXTURE);
}

/* Bind one of the textured passes' vertex arrays and issue the draw for
 * quads [first_quad, first_quad + quads). */
static void tex_pass_draw(void *verts, int first_quad, int quads)
{
  u32 v_offset;

  verts = (float *)verts + first_quad * 4 * PS3_RSX2D_TEX_FLOATS;
  sync_range(verts, (u32)quads * 4u * PS3_RSX2D_TEX_FLOATS * sizeof(float));
  rsxAddressToOffset(verts, &v_offset);
  rsxBindVertexArrayAttrib(g_ctx, g_tex_attr_pos->index, 0, v_offset,
                           PS3_RSX2D_TEX_FLOATS * sizeof(float), 3, GCM_VERTEX_DATA_TYPE_F32,
                           GCM_LOCATION_RSX);
  rsxBindVertexArrayAttrib(g_ctx, g_tex_attr_color->index, 0,
                           v_offset + 3 * sizeof(float), PS3_RSX2D_TEX_FLOATS * sizeof(float),
                           4, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
  rsxBindVertexArrayAttrib(g_ctx, g_tex_attr_uv->index, 0,
                           v_offset + 7 * sizeof(float), PS3_RSX2D_TEX_FLOATS * sizeof(float),
                           2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);

  rsxDrawVertexArray(g_ctx, GCM_TYPE_QUADS, 0, quads * 4);
  rsxInvalidateVertexCache(g_ctx);
}

typedef struct ps3_rsx2d_draw_run {
  u16 first;
  u16 count;
  u8 kind;
  u8 alpha;
  u8 texture_slot;
  u16 clip_x, clip_y, clip_w, clip_h;
} ps3_rsx2d_draw_run;

/* Singleton renderer: frame submission is not re-entrant, so keeping the
 * run table out of the PPU stack preserves the small default thread stack. */
static ps3_rsx2d_draw_run g_draw_runs[PS3_RSX2D_MAX_CMDS];

static void rect_pass_draw(void *verts, int first_quad, int quads)
{
  u32 v_offset;
  float *first;

  if (quads <= 0)
    return;
  first = (float *)verts + first_quad * 4 * PS3_RSX2D_FILL_FLOATS;
  sync_range(first, (u32)quads * 4u * PS3_RSX2D_FILL_FLOATS * sizeof(float));
  rsxLoadVertexProgram(g_ctx, g_rect_vp, g_rect_vp_ucode);
  rsxLoadFragmentProgramLocation(g_ctx, g_rect_fp, g_rect_fp_offset, GCM_LOCATION_RSX);
  rsxAddressToOffset(first, &v_offset);
  rsxBindVertexArrayAttrib(g_ctx, g_attr_pos->index, 0, v_offset,
                           PS3_RSX2D_FILL_FLOATS * sizeof(float), 3,
                           GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
  rsxBindVertexArrayAttrib(g_ctx, g_attr_color->index, 0,
                           v_offset + 3 * sizeof(float),
                           PS3_RSX2D_FILL_FLOATS * sizeof(float), 4,
                           GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
  rsxDrawVertexArray(g_ctx, GCM_TYPE_QUADS, 0, quads * 4);
  rsxInvalidateVertexCache(g_ctx);
}

void ps3_rsx2d_draw(const ps3_rsx2d_cmd *commands, int count)
{
  int i, runs_n = 0, fill_count = 0, blend_count = 0, tex_count = 0, ui_count = 0;
  int clip_x = 0, clip_y = 0, clip_w = (int)g_res_width, clip_h = (int)g_res_height;
  u16 x = 0, y = 0, w = (u16)g_res_width, h = (u16)g_res_height;
  f32 min = 0.0f, max = 1.0f, scale[4], offset[4];

  if (count <= 0)
    return;
  if (count > PS3_RSX2D_MAX_CMDS)
    count = PS3_RSX2D_MAX_CMDS;

  /* Emit each kind into its RSX-local vertex stream, but record contiguous
   * compatible runs in submission order. This preserves caller ordering for
   * y-sorted entities and interleaved scene/UI composition without giving up
   * the inexpensive one-draw batch for an ordinary run of like commands. */
  for (i = 0; i < count; i++) {
    const ps3_rsx2d_cmd *c = &commands[i];
    u32 kind = c->kind & PS3_RSX2D_CMD_KIND_MASK;
    u32 slot_code = (c->kind & PS3_RSX2D_CMD_TEXTURE_SLOT_MASK) >> PS3_RSX2D_CMD_TEXTURE_SLOT_SHIFT;
    u8 texture_slot = (u8)(slot_code ? slot_code - 1u :
                            (kind == PS3_RSX2D_CMD_TEXTURED_QUAD_UI ? 1u : 0u));
    int slot = -1;
    u8 alpha = (u8)(c->color >> 24);

    if (kind == PS3_RSX2D_CMD_RESET_CLIP) {
      clip_x = 0; clip_y = 0; clip_w = (int)g_res_width; clip_h = (int)g_res_height;
      continue;
    }
    if (kind == PS3_RSX2D_CMD_SET_CLIP) {
      int right, bottom;
      clip_x = c->x < 0 ? 0 : c->x; clip_y = c->y < 0 ? 0 : c->y;
      right = c->x + c->w; bottom = c->y + c->h;
      if (right > (int)g_res_width) right = (int)g_res_width;
      if (bottom > (int)g_res_height) bottom = (int)g_res_height;
      clip_w = right > clip_x ? right - clip_x : 0;
      clip_h = bottom > clip_y ? bottom - clip_y : 0;
      continue;
    }
    if (kind == PS3_RSX2D_CMD_FILL_RECT && fill_count < PS3_RSX2D_MAX_CMDS) {
      emit_fill((float *)g_fill_verts + fill_count * 4 * PS3_RSX2D_FILL_FLOATS,
                c->x, c->y, c->w, c->h, c->color);
      slot = fill_count++;
    } else if (kind == PS3_RSX2D_CMD_BLEND_RECT && blend_count < PS3_RSX2D_MAX_BLEND_QUADS) {
      emit_fill((float *)g_blend_verts + blend_count * 4 * PS3_RSX2D_FILL_FLOATS,
                c->x, c->y, c->w, c->h, c->color);
      slot = blend_count++;
    } else if ((kind == PS3_RSX2D_CMD_TEXTURED_QUAD ||
                kind == PS3_RSX2D_CMD_TEXTURED_QUAD_ALPHA) &&
               tex_count < PS3_RSX2D_MAX_TEX_QUADS) {
      emit_texquad((float *)g_tex_verts + tex_count * 4 * PS3_RSX2D_TEX_FLOATS, c,
                   kind == PS3_RSX2D_CMD_TEXTURED_QUAD_ALPHA);
      slot = tex_count++;
    } else if (kind == PS3_RSX2D_CMD_TEXTURED_QUAD_UI && ui_count < PS3_RSX2D_MAX_TEX_QUADS) {
      emit_texquad((float *)g_ui_verts + ui_count * 4 * PS3_RSX2D_TEX_FLOATS, c, 1);
      slot = ui_count++;
    }
    if (slot < 0)
      continue;

    if (runs_n > 0 && g_draw_runs[runs_n - 1].kind == kind &&
        g_draw_runs[runs_n - 1].texture_slot == texture_slot &&
        g_draw_runs[runs_n - 1].clip_x == (u16)clip_x && g_draw_runs[runs_n - 1].clip_y == (u16)clip_y &&
        g_draw_runs[runs_n - 1].clip_w == (u16)clip_w && g_draw_runs[runs_n - 1].clip_h == (u16)clip_h &&
        ((kind != PS3_RSX2D_CMD_BLEND_RECT &&
          kind != PS3_RSX2D_CMD_TEXTURED_QUAD_UI &&
          kind != PS3_RSX2D_CMD_TEXTURED_QUAD_ALPHA) ||
         g_draw_runs[runs_n - 1].alpha == alpha)) {
      g_draw_runs[runs_n - 1].count++;
    } else {
      g_draw_runs[runs_n].first = (u16)slot;
      g_draw_runs[runs_n].count = 1;
      g_draw_runs[runs_n].kind = (u8)kind;
      g_draw_runs[runs_n].alpha = alpha;
      g_draw_runs[runs_n].texture_slot = texture_slot;
      g_draw_runs[runs_n].clip_x = (u16)clip_x; g_draw_runs[runs_n].clip_y = (u16)clip_y;
      g_draw_runs[runs_n].clip_w = (u16)clip_w; g_draw_runs[runs_n].clip_h = (u16)clip_h;
      runs_n++;
    }
  }

  rsxSetColorMask(g_ctx, GCM_COLOR_MASK_B | GCM_COLOR_MASK_G |
                          GCM_COLOR_MASK_R | GCM_COLOR_MASK_A);
  scale[0] = w * 0.5f; scale[1] = h * -0.5f; scale[2] = (max - min) * 0.5f; scale[3] = 0.0f;
  offset[0] = x + w * 0.5f; offset[1] = y + h * 0.5f; offset[2] = (max + min) * 0.5f; offset[3] = 0.0f;
  rsxSetViewport(g_ctx, x, y, w, h, min, max, scale, offset);
  rsxSetScissor(g_ctx, x, y, w, h);
  rsxSetDepthTestEnable(g_ctx, GCM_FALSE);
  rsxSetDepthWriteEnable(g_ctx, 0);
  rsxSetLogicOpEnable(g_ctx, GCM_FALSE);
  rsxSetShadeModel(g_ctx, GCM_SHADE_MODEL_SMOOTH);
  rsxSetFrontFace(g_ctx, GCM_FRONTFACE_CCW);
  rsxSetZMinMaxControl(g_ctx, GCM_FALSE, GCM_TRUE, GCM_FALSE);
  for (i = 0; i < 8; i++) rsxSetViewportClip(g_ctx, i, w, h);

  for (i = 0; i < runs_n; i++) {
    const ps3_rsx2d_draw_run *run = &g_draw_runs[i];
    u32 ca = (u32)run->alpha << 24;
    void *texture_mem = NULL;
    u32 texture_offset = 0;
    int texture_w = 0, texture_h = 0;
    if (run->clip_w == 0 || run->clip_h == 0) continue;
    rsxSetScissor(g_ctx, run->clip_x, run->clip_y, run->clip_w, run->clip_h);
    switch (run->kind) {
    case PS3_RSX2D_CMD_FILL_RECT:
      rsxSetBlendEnable(g_ctx, GCM_FALSE);
      rect_pass_draw(g_fill_verts, run->first, run->count);
      break;
    case PS3_RSX2D_CMD_BLEND_RECT:
      if (ca == 0u) break;
      rsxSetBlendColor(g_ctx, ca, ca);
      rsxSetBlendFunc(g_ctx, GCM_CONSTANT_ALPHA, GCM_ONE_MINUS_CONSTANT_ALPHA,
                      GCM_CONSTANT_ALPHA, GCM_ONE_MINUS_CONSTANT_ALPHA);
      rsxSetBlendEquation(g_ctx, GCM_FUNC_ADD, GCM_FUNC_ADD);
      rsxSetBlendEnable(g_ctx, GCM_TRUE);
      rect_pass_draw(g_blend_verts, run->first, run->count);
      break;
    case PS3_RSX2D_CMD_TEXTURED_QUAD:
      if (!texture_slot_get(run->texture_slot, &texture_mem, &texture_offset, &texture_w, &texture_h) || texture_w <= 0 || texture_h <= 0) break;
      tex_pass_begin(texture_mem, texture_offset, texture_w, texture_h, g_tex_fp, g_tex_fp_offset);
      tex_pass_draw(g_tex_verts, run->first, run->count);
      break;
    case PS3_RSX2D_CMD_TEXTURED_QUAD_ALPHA:
      if (ca == 0u || !texture_slot_get(run->texture_slot, &texture_mem, &texture_offset, &texture_w, &texture_h) || texture_w <= 0 || texture_h <= 0) break;
      /* RPCS3 ignores ordinary fragment SRC_ALPHA on the display buffer.
       * texui provides a stable texel-alpha cutout; the command alpha fades
       * that cutout through the constant-alpha blend register. */
      tex_pass_begin(texture_mem, texture_offset, texture_w, texture_h,
                     g_texui_fp, g_texui_fp_offset);
      rsxSetBlendColor(g_ctx, ca, ca);
      rsxSetBlendFunc(g_ctx, GCM_CONSTANT_ALPHA, GCM_ONE_MINUS_CONSTANT_ALPHA,
                      GCM_CONSTANT_ALPHA, GCM_ONE_MINUS_CONSTANT_ALPHA);
      rsxSetBlendEquation(g_ctx, GCM_FUNC_ADD, GCM_FUNC_ADD);
      rsxSetBlendEnable(g_ctx, GCM_TRUE);
      tex_pass_draw(g_tex_verts, run->first, run->count);
      break;
    case PS3_RSX2D_CMD_TEXTURED_QUAD_UI:
      if (ca == 0u || !texture_slot_get(run->texture_slot, &texture_mem, &texture_offset, &texture_w, &texture_h) || texture_w <= 0 || texture_h <= 0) break;
      tex_pass_begin(texture_mem, texture_offset, texture_w, texture_h, g_texui_fp, g_texui_fp_offset);
      rsxSetBlendColor(g_ctx, ca, ca);
      rsxSetBlendFunc(g_ctx, GCM_CONSTANT_ALPHA, GCM_ONE_MINUS_CONSTANT_ALPHA,
                      GCM_CONSTANT_ALPHA, GCM_ONE_MINUS_CONSTANT_ALPHA);
      rsxSetBlendEquation(g_ctx, GCM_FUNC_ADD, GCM_FUNC_ADD);
      rsxSetBlendEnable(g_ctx, GCM_TRUE);
      tex_pass_draw(g_ui_verts, run->first, run->count);
      break;
    }
  }
  rsxSetBlendEnable(g_ctx, GCM_FALSE);
  rsxSetDepthTestEnable(g_ctx, GCM_TRUE);
  rsxSetDepthWriteEnable(g_ctx, 1);
}

int ps3_rsx2d_set_texture(int width, int height, const void *rgba)
{
  u32 size;

  if (rgba == NULL || width <= 0 || height <= 0)
    return 0;
  size = (u32)width * (u32)height * 4u;

  if (g_tex_mem == NULL || size > g_tex_cap) {
    void *mem;
    mem = rsxMemalign(64, size);
    if (mem == NULL)
      return 0;
    if (g_tex_mem != NULL)
      rsxFree(g_tex_mem);
    g_tex_mem = mem;
    g_tex_cap = size;
    if (rsxAddressToOffset(g_tex_mem, &g_tex_offset) != 0) {
      rsxFree(g_tex_mem);
      g_tex_mem = NULL;
      g_tex_cap = 0;
      return 0;
    }
  }

  memcpy(g_tex_mem, rgba, size);
  g_tex_w = width;
  g_tex_h = height;
  return 1;
}

void ps3_rsx2d_clear_texture(void)
{
  if (g_tex_mem) {
    rsxFree(g_tex_mem);
    g_tex_mem = NULL;
  }
  g_tex_offset = 0;
  g_tex_cap = 0;
  g_tex_w = 0;
  g_tex_h = 0;
}

int ps3_rsx2d_set_ui_texture(int width, int height, const void *rgba)
{
  u32 size;

  if (rgba == NULL || width <= 0 || height <= 0)
    return 0;
  size = (u32)width * (u32)height * 4u;

  if (g_ui_mem == NULL || size > g_ui_cap) {
    void *mem;
    mem = rsxMemalign(64, size);
    if (mem == NULL)
      return 0;
    if (g_ui_mem != NULL)
      rsxFree(g_ui_mem);
    g_ui_mem = mem;
    g_ui_cap = size;
    if (rsxAddressToOffset(g_ui_mem, &g_ui_offset) != 0) {
      rsxFree(g_ui_mem);
      g_ui_mem = NULL;
      g_ui_cap = 0;
      return 0;
    }
  }

  memcpy(g_ui_mem, rgba, size);
  g_ui_w = width;
  g_ui_h = height;
  return 1;
}

void ps3_rsx2d_clear_ui_texture(void)
{
  if (g_ui_mem) {
    rsxFree(g_ui_mem);
    g_ui_mem = NULL;
  }
  g_ui_offset = 0;
  g_ui_cap = 0;
  g_ui_w = 0;
  g_ui_h = 0;
}

int ps3_rsx2d_set_texture_slot(int slot, int width, int height, const void *rgba)
{
  ps3_rsx2d_texture_slot *t;
  u32 size;
  if (slot == 0) return ps3_rsx2d_set_texture(width, height, rgba);
  if (slot == 1) return ps3_rsx2d_set_ui_texture(width, height, rgba);
  if (slot < 2 || slot >= (int)PS3_RSX2D_TEXTURE_SLOTS || rgba == NULL || width <= 0 || height <= 0) return 0;
  t = &g_extra_tex[slot - 2]; size = (u32)width * (u32)height * 4u;
  if (t->mem == NULL || size > t->cap) {
    void *mem = rsxMemalign(64, size);
    if (mem == NULL) return 0;
    if (t->mem) rsxFree(t->mem);
    t->mem = mem; t->cap = size;
    if (rsxAddressToOffset(t->mem, &t->offset) != 0) { rsxFree(t->mem); memset(t, 0, sizeof(*t)); return 0; }
  }
  memcpy(t->mem, rgba, size); t->w = width; t->h = height; return 1;
}

void ps3_rsx2d_clear_texture_slot(int slot)
{
  ps3_rsx2d_texture_slot *t;
  if (slot == 0) { ps3_rsx2d_clear_texture(); return; }
  if (slot == 1) { ps3_rsx2d_clear_ui_texture(); return; }
  if (slot < 2 || slot >= (int)PS3_RSX2D_TEXTURE_SLOTS) return;
  t = &g_extra_tex[slot - 2]; if (t->mem) rsxFree(t->mem); memset(t, 0, sizeof(*t));
}

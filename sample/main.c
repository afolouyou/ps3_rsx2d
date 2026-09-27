/* rsx2d sample — exercises the full lib path:
 *   init -> 2 display buffers -> textured sprite + colored quads -> flip
 * plus the Quick Menu layer, opened with L1/R1.
 *   pad: LEFT/RIGHT switch scene when the menu is closed, START quits.
 *        L1/R1 toggle the Quick Menu; inside it UP/DOWN navigate (hold to
 *        scroll), LEFT/RIGHT cycle the value on CYCLE rows, CROSS activates
 *        an ACTION row or advances a CYCLE row, CIRCLE/TRIANGLE close.
 *        With the menu closed, CROSS becomes the sample's texture toggle.
 *   Quick Menu rows mirror a PS3-relevant list: Resume, Sound / Devices,
 *        Split/Second placeholder, Messages, Friends, Trophies, Screenshot,
 *        Online Status, Profile, Quit Game, then Customize (panel opacity)
 *        and Panel Side. PSN-backed rows report UNAVAILABLE honestly on
 *        RPCS3; Quit Game ends the loop; Customize/Panel Side drive the
 *        panel's opacity and rail side for real.
 *   sysutil: registers a callback so the open/close of the XMB system menu
 *        (PS button) reaches the sample. While the XMB overlay is up local
 *        input is ignored and the Quick Menu is shown in its last state;
 *        when it closes the menu is restored to how it was before.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <malloc.h>
#include <unistd.h>
#include <sys/time.h>

#include <io/pad.h>
#include <sysutil/sysutil.h>
#include <sys/prx.h>
#include <sys/systime.h>

/* PSL1GHT en/shared-guard bug: lv2/prx.h and sys/prx.h both guard on
 * __LV2_PRX_H__, so including one silently empties the other. sys/prx.h
 * carries the types/constants; the module-entry prototypes it would get
 * from lv2/prx.h never appear, so declare the four we call here. The
 * signatures match lv2/prx.h exactly (stable PS3 ABI). */
sysPrxId sysPrxLoadModule(const char *path, sysPrxFlags flags, sysPrxLoadModuleOption *opt);
s32 sysPrxStartModule(sysPrxId id, size_t args, void *argp, s32 *modres, sysPrxFlags flags, sysPrxStartModuleOption *opt);
s32 sysPrxStopModule(sysPrxId id, size_t args, void *argp, s32 *modres, sysPrxFlags flags, sysPrxStartModuleOption *opt);
sysPrxId sysPrxUnloadModule(sysPrxId id, sysPrxFlags flags, sysPrxLoadModuleOption *opt);

#include "ps3_rsx2d.h"
#include "ps3_rsx2d_ui.h"
#include "rsx2d_overlay.h"
#include "quickmenu.h"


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

/* Rising-edge pad state for one frame. up/down/left/right are *held* state
 * (the menu runs its own auto-repeat and cycles values with left/right);
 * everything else is edge-triggered. */
typedef struct {
  int quit;
  int scene_flip;
  int cross;
  int up, down, left, right, circle, triangle, l1, r1;
} pad_input;

/* Poll the first active pad. Buttons are latched on their rising edge so
 * holding them cannot repeat, except the four direction buttons which stay
 * held so the Quick Menu can scroll/cycle continuously while one is down. */
static void read_pad(pad_input *in)
{
  static padData prev;
  padInfo info;
  padData data;
  int i;

  memset(in, 0, sizeof(*in));
  memset(&info, 0, sizeof(info));
  ioPadGetInfo(&info);

  for (i = 0; i < MAX_PADS; i++) {
    if (!info.status[i])
      continue;

    memset(&data, 0, sizeof(data));
    ioPadGetData(i, &data);

    in->quit = data.BTN_START;
    in->scene_flip = (data.BTN_LEFT || data.BTN_RIGHT) && !(prev.BTN_LEFT || prev.BTN_RIGHT);
    in->cross = data.BTN_CROSS && !prev.BTN_CROSS;
    in->up = data.BTN_UP; /* held: qm_input applies its own auto-repeat */
    in->down = data.BTN_DOWN;
    in->left = data.BTN_LEFT;
    in->right = data.BTN_RIGHT;
    in->circle = data.BTN_CIRCLE && !prev.BTN_CIRCLE;
    in->triangle = data.BTN_TRIANGLE && !prev.BTN_TRIANGLE;
    in->l1 = data.BTN_L1 && !prev.BTN_L1;
    in->r1 = data.BTN_R1 && !prev.BTN_R1;

    prev = data;
    return;
  }

  /* No connected pad: drop the latches so a button held while the pad is
   * unplugged (or replugged) does not fire a spurious edge. */
  memset(&prev, 0, sizeof(prev));
}

/* Sysutil (XMB) event state. Written only from the callback (slot 0), read
 * once per frame after sysUtilCheckCallback. The callback must stay minimal:
 * no RSX calls, no drawing, no allocation — the XMB overlay owns the system
 * while these events are being delivered. */
static volatile int g_sys_exit;
static volatile int g_sys_menu_open;
static volatile int g_sys_drawing;
static volatile unsigned long g_sys_events;

static void on_sysutil_event(u64 status, u64 param, void *usrdata)
{
  (void)param;
  (void)usrdata;

  g_sys_events++;
  switch (status) {
  case SYSUTIL_EXIT_GAME:
    g_sys_exit = 1;
    break;
  case SYSUTIL_MENU_OPEN:
    g_sys_menu_open = 1;
    break;
  case SYSUTIL_MENU_CLOSE:
    g_sys_menu_open = 0;
    break;
  case SYSUTIL_DRAW_BEGIN:
    g_sys_drawing = 1;
    break;
  case SYSUTIL_DRAW_END:
    g_sys_drawing = 0;
    break;
  default:
    break;
  }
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

/* One-shot self test: draws a translucent red panel over a known background
 * and a textured quad, then reports the sampled pixels over the TTY. This
 * proves blending and texture sampling without a host-side window. */
static int selftest(uint16_t width, uint16_t height)
{
  ps3_rsx2d_fb fb;
  ps3_rsx2d_cmd cmds[8];
  uint32_t *tex;
  int count = 0;
  int bad = 0;
  int frames = 0;

  memset(&fb, 0, sizeof(fb));
  if (!ps3_rsx2d_add_framebuffer(&fb, width, height, 0)) {
    fprintf(stderr, "rsx2d: selftest framebuffer failed\n");
    return 1;
  }

  tex = (uint32_t *)memalign(64, TEX_W * TEX_H * 4);
  if (tex == NULL)
    return 1;
  /* Flat opaque blue over the whole texture: any other colour at the sprite
   * means the texture was not sampled. */
  for (int i = 0; i < TEX_W * TEX_H; i++)
    tex[i] = 0xff0000ffu;
  ps3_rsx2d_set_texture(TEX_W, TEX_H, tex);

  ps3_rsx2d_flip(0);

  cmds[count].kind = PS3_RSX2D_CMD_BLEND_RECT;
  cmds[count].x = 0;
  cmds[count].y = 0;
  cmds[count].w = width;
  cmds[count].h = height;
  cmds[count].color = 0x80ff0000u; /* 50% red */
  count++;

  cmds[count].kind = PS3_RSX2D_CMD_TEXTURED_QUAD;
  cmds[count].x = width / 4;
  cmds[count].y = height / 4;
  cmds[count].w = width / 2;
  cmds[count].h = height / 2;
  cmds[count].u0 = 0;
  cmds[count].v0 = 0;
  cmds[count].u1 = PS3_RSX2D_UV_SCALE;
  cmds[count].v1 = PS3_RSX2D_UV_SCALE;
  cmds[count].color = 0xffffffffu;
  count++;

  while (frames < 8) {
    ps3_rsx2d_wait_flip();
    ps3_rsx2d_bind_framebuffer(&fb);
    ps3_rsx2d_clear(0x00000000u);
    ps3_rsx2d_draw(cmds, count);
    ps3_rsx2d_flip(0);
    frames++;
    /* Let the RSX drain so the host-side capture is not mid-frame. */
    usleep(200000);
  }

  ps3_rsx2d_clear_texture();
  ps3_rsx2d_shutdown();

  {
    uint32_t *px = fb.ptr;
    uint32_t corner = px[(uint32_t)(height / 8) * (uint32_t)fb.width + (width / 8)];
    uint32_t centre = px[(uint32_t)(height / 2) * (uint32_t)fb.width + (width / 2)];
    uint32_t expected_corner = 0x80000000u; /* 50% red over black */

    fprintf(stderr, "rsx2d: selftest corner=%08x expect~%08x\n",
            corner, expected_corner);
    fprintf(stderr, "rsx2d: selftest centre=%08x expect 0000ffff\n", centre);

    if (corner < 0x60000000u || corner > 0xa0000000u) {
      fprintf(stderr, "rsx2d: selftest FAIL blend (no alpha applied)\n");
      bad = 1;
    }
    if (centre != 0x0000ffffu) {
      fprintf(stderr, "rsx2d: selftest FAIL texture (not sampled)\n");
      bad = 1;
    }
    if (!bad)
      fprintf(stderr, "rsx2d: selftest PASS\n");
  }

  free(tex);
  free(fb.ptr);
  return bad;
}

/* ---------------------------------------------------------------------
 * Quick Menu v2 item table. Rows are the PS3-realistic list agreed for the
 * UI; states are honest for the RPCS3 harness (every PSN-backed service
 * reports UNAVAILABLE, the two hardware-only ones MOCK). Customize drives
 * the panel's glass opacity for real, Panel Side its rail.
 * ------------------------------------------------------------------ */
enum {
  QM_IDX_RESUME = 0,
  QM_IDX_SOUND = 1,
  QM_IDX_CURGAME = 2,
  QM_IDX_SEP1 = 3,
  QM_IDX_MESSAGES = 4,
  QM_IDX_FRIENDS = 5,
  QM_IDX_TROPHIES = 6,
  QM_IDX_SCREENSHOT = 7,
  QM_IDX_STATUS = 8,
  QM_IDX_PROFILE = 9,
  QM_IDX_QUIT = 10,
  QM_IDX_SEP2 = 11,
  QM_IDX_CUSTOMIZE = 12,
  QM_IDX_SIDE = 13,
  QM_ITEM_COUNT = 14,
};

static const int g_opacity_opts[3] = { 60, 75, 90 };
static const char *g_opacity_names[3] = { "60%", "75%", "90%" };
static const char *g_side_names[2] = { "Left", "Right" };

static char g_opacity_val[16];
static char g_side_val[16];
static char g_username[SYSUTIL_SYSTEMPARAM_CURRENT_USERNAME_SIZE];
static char g_status[32];
static char g_hint[40];

static void quickmenu_build_items(qm_item *items, int enter_is_circle)
{
  int i;

  for (i = 0; i < QM_MAX_ITEMS; i++) {
    items[i].name = "";
    items[i].kind = QM_KIND_ACTION;
    items[i].state = QM_STATE_HIDDEN;
    items[i].cap = QM_CAP_NONE;
    items[i].value = NULL;
    items[i].badge = NULL;
    items[i].on = 0;
    items[i].options = 0;
    items[i].option = 0;
  }

  items[QM_IDX_RESUME].name = "Resume";
  items[QM_IDX_RESUME].state = QM_STATE_ENABLED;
  items[QM_IDX_RESUME].cap = QM_CAP_LOCAL;

  items[QM_IDX_SOUND].name = "Sound / Devices";
  items[QM_IDX_SOUND].state = QM_STATE_MOCK;
  items[QM_IDX_SOUND].cap = QM_CAP_SYSCONF;
  items[QM_IDX_SOUND].value = "mock";

  items[QM_IDX_CURGAME].name = "Split/Second";
  items[QM_IDX_CURGAME].state = QM_STATE_MOCK;
  items[QM_IDX_CURGAME].cap = QM_CAP_HW_ONLY;
  items[QM_IDX_CURGAME].value = "rsx2d sample";

  items[QM_IDX_SEP1].name = NULL;
  items[QM_IDX_SEP1].kind = QM_KIND_SEPARATOR;
  items[QM_IDX_SEP1].state = QM_STATE_ENABLED;

  items[QM_IDX_MESSAGES].name = "Messages";
  items[QM_IDX_MESSAGES].state = QM_STATE_UNAVAILABLE;
  items[QM_IDX_MESSAGES].cap = QM_CAP_NP;
  items[QM_IDX_MESSAGES].value = "Offline";

  items[QM_IDX_FRIENDS].name = "Online Friends";
  items[QM_IDX_FRIENDS].state = QM_STATE_UNAVAILABLE;
  items[QM_IDX_FRIENDS].cap = QM_CAP_NP;
  items[QM_IDX_FRIENDS].value = "Offline";

  items[QM_IDX_TROPHIES].name = "Trophies";
  items[QM_IDX_TROPHIES].state = QM_STATE_UNAVAILABLE;
  items[QM_IDX_TROPHIES].cap = QM_CAP_TROPHY;
  items[QM_IDX_TROPHIES].value = "0%";

  items[QM_IDX_SCREENSHOT].name = "Screenshot";
  items[QM_IDX_SCREENSHOT].state = QM_STATE_MOCK;
  items[QM_IDX_SCREENSHOT].cap = QM_CAP_SCREENSHOT;
  items[QM_IDX_SCREENSHOT].value = "mock";

  items[QM_IDX_STATUS].name = "Online Status";
  items[QM_IDX_STATUS].state = QM_STATE_UNAVAILABLE;
  items[QM_IDX_STATUS].cap = QM_CAP_NP;
  items[QM_IDX_STATUS].value = "Offline";

  items[QM_IDX_PROFILE].name = "Profile";
  items[QM_IDX_PROFILE].state = QM_STATE_ENABLED;
  items[QM_IDX_PROFILE].cap = QM_CAP_SYSPARAM;
  items[QM_IDX_PROFILE].value = g_username;

  items[QM_IDX_QUIT].name = "Quit Game";
  items[QM_IDX_QUIT].state = QM_STATE_ENABLED;
  items[QM_IDX_QUIT].cap = QM_CAP_LOCAL;
  /* hint the confirm button: on this console X is select, so a "check"
   * glyph reads better than a second X */
  items[QM_IDX_QUIT].value = enter_is_circle ? "O" : "X";

  items[QM_IDX_SEP2].name = NULL;
  items[QM_IDX_SEP2].kind = QM_KIND_SEPARATOR;
  items[QM_IDX_SEP2].state = QM_STATE_ENABLED;

  items[QM_IDX_CUSTOMIZE].name = "Customize";
  items[QM_IDX_CUSTOMIZE].kind = QM_KIND_CYCLE;
  items[QM_IDX_CUSTOMIZE].state = QM_STATE_ENABLED;
  items[QM_IDX_CUSTOMIZE].cap = QM_CAP_LOCAL;
  items[QM_IDX_CUSTOMIZE].options = 3;
  items[QM_IDX_CUSTOMIZE].option = 1; /* 75% */
  items[QM_IDX_CUSTOMIZE].value = g_opacity_val;

  items[QM_IDX_SIDE].name = "Panel Side";
  items[QM_IDX_SIDE].kind = QM_KIND_CYCLE;
  items[QM_IDX_SIDE].state = QM_STATE_ENABLED;
  items[QM_IDX_SIDE].cap = QM_CAP_LOCAL;
  items[QM_IDX_SIDE].options = 2;
  items[QM_IDX_SIDE].option = 0;
  items[QM_IDX_SIDE].value = g_side_val;
}

int main(s32 argc, const char *argv[])
{
  int boot_open = 1;
  int do_selftest = 0;
  int i;

  /* The Quick Menu starts open so the feature is visible on boot; L1, CIRCLE
   * or TRIANGLE close it. A boot flag is accepted for real hardware, but note
   * RPCS3 parses unknown --flags itself and refuses to boot, and it does not
   * pass the host environment through to the guest either, so neither is a
   * way to control this from an emulator command line. */
  for (i = 1; i < (int)argc; i++) {
    if (argv[i] && strcmp(argv[i], "--closed") == 0)
      boot_open = 0;
    if (argv[i] && strcmp(argv[i], "--selftest") == 0)
      do_selftest = 1;
  }

  void *host_addr;
  ps3_rsx2d_fb fb[2];
  ps3_rsx2d_cmd cmds[MAX_COMMANDS];
  uint16_t width, height;
  uint32_t *tex;
  int current = 0;
  int scene = 0;
  int tex_on = 1;
  int quit = 0;
  quickmenu menu;
  pad_input in;
  qm_item items[QM_MAX_ITEMS];
  rsx2d_overlay_api overlay_api;
  char prx_state[64];
  sysPrxId prx_id = 0;

  prx_state[0] = '\0';

  /* System truth the menu reflects: which of X/O is the enter button (feeds
   * the X/O-adaptive hints and the Quit Game confirm glyph), the console
   * user, and whether the user has an NP account backing the friend rows. */
  {
    s32 enter_button = 0;
    s32 has_np = 0;
    int enter_is_circle;

    sysUtilGetSystemParamInt(SYSUTIL_SYSTEMPARAM_ID_ENTER_BUTTON_ASSIGN,
                             &enter_button);
    enter_is_circle = (enter_button == 1);
    snprintf(g_hint, sizeof(g_hint), "%s select  %s back  L1 toggle",
             enter_is_circle ? "O" : "X", enter_is_circle ? "X" : "O");

    memset(g_username, 0, sizeof(g_username));
    sysUtilGetSystemParamString(SYSUTIL_SYSTEMPARAM_ID_CURRENT_USERNAME,
                                g_username, sizeof(g_username));

    sysUtilGetSystemParamInt(SYSUTIL_SYSTEMPARAM_ID_CURRENT_USER_HAS_NP_ACCOUNT,
                             &has_np);
    snprintf(g_status, sizeof(g_status), "NP %s  RPCS3",
             has_np ? "on" : "off");

    quickmenu_build_items(items, enter_is_circle);
  }

  /* Fill the cycle value labels qm_build pointed at the buffers with.
   * (The menu owns the option index; the host owns the display string.) */
  snprintf(g_opacity_val, sizeof(g_opacity_val), "%s",
           g_opacity_names[items[QM_IDX_CUSTOMIZE].option]);
  snprintf(g_side_val, sizeof(g_side_val), "%s",
           g_side_names[items[QM_IDX_SIDE].option]);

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
  sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, on_sysutil_event, NULL);

  /* Loadable Lv-2 overlay (AGENTS.md tier 4): load+start the PRX next to
   * this executable (RPCS3 maps the boot file's directory to /app_home),
   * hand it the api table via argp, then call back into it. The module
   * itself only fills the table and pings; later tiers move the whole
   * Quick Menu inside it. */
  {
    int rc, modres = 0;

    prx_id = sysPrxLoadModule("/app_home/rsx2d_overlay.fake.sprx", 0, NULL);
    if (prx_id < 0) {
      snprintf(prx_state, sizeof(prx_state), "PRX load rc=%d", (int)prx_id);
      prx_id = 0;
    } else {
      rc = sysPrxStartModule(prx_id, sizeof(overlay_api), &overlay_api,
                             &modres, 0, NULL);
      if (rc != 0 || modres != 0 || overlay_api.magic != RSX2D_OVERLAY_MAGIC ||
          overlay_api.abi_version != RSX2D_OVERLAY_ABI_VERSION ||
          overlay_api.started != 1 ||
          overlay_api.selftest != RSX2D_OVERLAY_PING_MAGIC * 2) {
        snprintf(prx_state, sizeof(prx_state),
                 "PRX start rc=%d res=%d magic=%08x selftest=%d", rc, modres,
                 (unsigned)overlay_api.magic, (int)overlay_api.selftest);
      } else {
        snprintf(prx_state, sizeof(prx_state), "PRX OK selftest=%d",
                 (int)overlay_api.selftest);
      }
    }
  }

  if (prx_state[0] != '\0')
    fprintf(stderr, "[PRX] %s\n", prx_state);


  if (!ps3_rsx2d_get_resolution(&width, &height)) {
    fprintf(stderr, "rsx2d: no resolution\n");
    return 1;
  }

  if (do_selftest) {
    int rc = selftest(width, height);
    free(host_addr);
    return rc;
  }

  qm_init(&menu, items, QM_ITEM_COUNT, width, height);
  menu.user = g_username[0] ? g_username : NULL; /* module draws "(no user)" */
  menu.status_text = g_status;
  menu.hint_text = g_hint;
  if (boot_open)
    qm_set_open(&menu, 1);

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

  /* XMB transition tracking: remember whether the Quick Menu was open before
   * the system menu (PS button) grabbed the screen so it can be restored on
   * close. */
  int menu_was_open = 0;
  int xmb_prev = 0;
  int loops = 0;

  while (!quit) {
    int scene_flip = 0, count = 0;
    int xmb_active;
    uint32_t bg = scene ? 0x20242a : 0x101824;

    sysUtilCheckCallback();

    read_pad(&in);
    quit = in.quit || g_sys_exit || (++loops > 600);
    scene_flip = in.scene_flip;

    xmb_active = (g_sys_menu_open || g_sys_drawing) ? 1 : 0;
    if (xmb_active && !xmb_prev) {
      /* XMB just opened: pin the menu open for the whole overlay duration
       * rather than bleeding local-button state into the system menu. */
      menu_was_open = qm_is_open(&menu);
      qm_set_open(&menu, 1);
    } else if (!xmb_active && xmb_prev) {
      /* XMB just closed: hand the menu back to its pre-overlay state. */
      qm_set_open(&menu, menu_was_open);
    }
    xmb_prev = xmb_active;

    if (!xmb_active) {
      qm_input(&menu, in.up, in.down, in.left, in.right, in.cross,
               in.circle, in.triangle, in.l1, in.r1);

      /* Apply the row the menu just touched. `changed` precedes `draw` in
       * this same frame, so a Customize/Panel Side edit shows immediately. */
      if (menu.changed >= 0) {
        switch (menu.changed) {
        case QM_IDX_CUSTOMIZE:
          menu.opacity_pct = g_opacity_opts[menu.items[menu.changed].option];
          snprintf(g_opacity_val, sizeof(g_opacity_val), "%s",
                   g_opacity_names[menu.items[menu.changed].option]);
          break;
        case QM_IDX_SIDE:
          menu.side = menu.items[menu.changed].option;
          snprintf(g_side_val, sizeof(g_side_val), "%s",
                   g_side_names[menu.items[menu.changed].option]);
          break;
        default:
          break;
        }
      }
      if (menu.activated >= 0) {
        switch (menu.activated) {
        case QM_IDX_RESUME:
          qm_set_open(&menu, 0);
          break;
        case QM_IDX_QUIT:
          quit = 1;
          break;
        case QM_IDX_SOUND:
          fprintf(stderr, "[QM] sound/devices: no audio backend (mock)\n");
          break;
        case QM_IDX_CURGAME:
          fprintf(stderr, "[QM] split/second: hook target placeholder\n");
          break;
        case QM_IDX_SCREENSHOT:
          fprintf(stderr, "[QM] screenshot: cellScreenShot not wired (mock)\n");
          break;
        default:
          break;
        }
      }

      /* CROSS activates the selected item while the menu is open; when the
       * menu is closed it doubles as the sample's texture toggle. The menu
       * owns one edge per button, so a CROSS consumed by the menu (activation
       * or value change) must not also flip tex_on underneath it. */
      if (in.cross && !qm_is_open(&menu) && menu.activated < 0 &&
          menu.changed < 0)
        tex_on = 1 - tex_on;

      /* LEFT/RIGHT are consumed by CYCLE rows while the menu is open; they
       * switch scenes only when it is closed. */
      if (scene_flip && !qm_is_open(&menu))
        scene = 1 - scene;
    }
    qm_update(&menu);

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

    /* Public UI layer demo: a scene label drawn straight through the library
     * helpers (the Quick Menu renders its own text with the very same call),
     * proving an external app can lay down primitives+text without the menu.
     * It also doubles as a sysutil echo: the XMB state plus how many system
     * events were delivered since boot, so a headless/log run can confirm
     * the callback fired even after the overlay has closed. Drawn BEFORE the
     * menu so the panel (and its header, which shares the top band) always
     * composite on top instead of being chewed by the debug text. */
    {
      char label[64];
      const char *state = xmb_active ? "XMB open" : "XMB idle";
      int us = 1;
      int lw;

      snprintf(label, sizeof(label), "rsx2d sample - %s events=%lu %s",
               state, g_sys_events, prx_state);
      lw = ps3_rsx2d_ui_text_width(label, us);
      count = ps3_rsx2d_ui_text(cmds, count, MAX_COMMANDS,
                                (int)width - 92 - lw, 14, label, us,
                                0xe0ffffffu);
    }

    /* Quick Menu last: it is the topmost layer, and the renderer sorts
     * translucent quads after everything else regardless of this order. */
    count = qm_draw(&menu, cmds, count, MAX_COMMANDS);

    ps3_rsx2d_clear(bg);
    ps3_rsx2d_draw(cmds, count);
    ps3_rsx2d_flip(fb[current].id);

    current = (current + 1) % MAX_BUFFERS;
  }

  ioPadEnd();
  sysUtilUnregisterCallback(SYSUTIL_EVENT_SLOT0);
  if (prx_id > 0) {
    int modres = 0;
    sysPrxStopModule(prx_id, 0, NULL, &modres, 0, NULL);
    sysPrxUnloadModule(prx_id, 0, NULL);
  }
  ps3_rsx2d_clear_texture();
  ps3_rsx2d_shutdown();
  free(host_addr);
  free(tex);
  return 0;
}
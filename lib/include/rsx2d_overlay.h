/* rsx2d_overlay.h — cooperative handoff ABI between the host and the
 * Loadable Lv-2 overlay module (AGENTS.md tier 4).
 *
 * The host calls sysPrxStartModule with an rsx2d_overlay_api* as argp;
 * the module's module_start fills it with its own function pointers,
 * so no import stubs / exports.yml are needed for tier 4. Once started,
 * the host calls through the table like any other C function.
 */
#ifndef RSX2D_OVERLAY_H
#define RSX2D_OVERLAY_H

#include <stdint.h>

#define RSX2D_OVERLAY_MAGIC       0x52583230u /* "RX20" */
#define RSX2D_OVERLAY_ABI_VERSION 1u

#define RSX2D_OVERLAY_PING_MAGIC  0x1200

typedef int (*rsx2d_overlay_ping_fn)(int value);

typedef struct rsx2d_overlay_api {
  uint32_t magic;
  uint32_t abi_version;
  uint32_t struct_size;
  uint32_t started;
  int32_t selftest;
  rsx2d_overlay_ping_fn ping;
} rsx2d_overlay_api;

#endif
/* rsx2d_vsh.h — cooperative handoff ABI for the VSH/XMB plugin candidate
 * module (AGENTS.md tier 5).
 *
 * The module is a resident Loadable Lv-2 PRX that, once started in the
 * XMB context, owns its own PPU thread. On RPCS3 the host (sample) loads
 * and starts it the same way as the tier-4 overlay, then probes the field
 * below to prove the module's thread is alive and owning real cycles.
 *
 * Everything the module needs goes through raw lv2 syscalls ("sc 0"); it
 * takes no import stubs, exports nothing, and links no libc code.
 *
 * ABI note: gcc emits GPRs in r3..r10 for the syscall argument block, so
 * the fields here are all naturally relocated on the host side.
 */
#ifndef RSX2D_VSH_H
#define RSX2D_VSH_H

#include <stdint.h>

#define RSX2D_VSH_MAGIC       0x52583231u /* "RX21" */
#define RSX2D_VSH_ABI_VERSION 1u

#define RSX2D_VSH_THREAD_PRIO     400
#define RSX2D_VSH_THREAD_STACK    0x8000u
#define RSX2D_VSH_FLAG_JOINABLE   1u
/* Bit the module's thread polls in api->reserved; module_stop or a
 * cooperative host sets it to ask the thread to exit. */
#define RSX2D_VSH_FLAG_STOP_REQUEST 0x80000000u

typedef struct rsx2d_vsh_api {
  uint32_t magic;          /* RSX2D_VSH_MAGIC once module_start ran */
  uint32_t abi_version;
  uint32_t struct_size;
  uint32_t started;        /* 1 while the module is resident and root */
  uint32_t thread_created; /* 1 if the resident thread came up */
  uint32_t reserved;       /* diagnostics: probe result nibbles */
  uint64_t thread_id;      /* module thread id (sys_ppu_thread_create) */
  uint64_t ticks;          /* heartbeat counter, advances while living */
  uint32_t thread_opd[2];  /* {code, rtoc} descriptor for the thread   */
  uint64_t param[2];       /* ppu_thread_param_t {entry, tls}          */
} rsx2d_vsh_api;

#endif
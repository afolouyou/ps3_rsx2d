/* rsx2d_hook.h — Phase 6 hook-payload ABI.
 *
 * The payload is a resident Loadable Lv-2 PRX that patches import CELLS in
 * the target (game / harness host) so the game's own import stubs call OUR
 * trampolines first. The host resolves the cells (by FNID / record scan or a
 * value scan) and hands the payload the cell addresses in this struct. The
 * payload owns the surgery only: save-original, write-our-opd, count-calls,
 * capture the RSX context from arg0, and restore everything on module_stop.
 *
 * Cell anatomy (PS3 import ABI): each imported function has a 4-byte CELL
 * in .data of the importing module which the loader fills with a function
 * DESCRIPTOR/OPD pointer {code, rtoc}. The import stub loads the cell value
 * as r12, then lwz code=0(r12), toc=4(r12), bctr. Patching the cell value to
 * point at our own OPD (whose [0] is our trampoline) redirects exactly one
 * import, leak-free, and the original OPD is preserved for restore/chaining.
 *
 * The module is pure asm (same reason as rsx2d_vsh: no GOT/TOC data reads,
 * no TLS). Offsets below are the single source of truth for the asm.
 */
#ifndef RSX2D_HOOK_H
#define RSX2D_HOOK_H

#include <stdint.h>

#define RSX2D_HOOK_MAGIC       0x484F4F4Bu /* "HOOK" */
#define RSX2D_HOOK_ABI_VERSION 1u
#define RSX2D_HOOK_MAX_CELLS   4u
#define RSX2D_HOOK_SIZE        0x64u /* sizeof(rsx2d_hook_api) */

typedef struct rsx2d_hook_cell {
  uint32_t cell_addr;   /* absolute address of the import cell     +0x00 */
  uint32_t fnid;        /* target function NID (host bookkeeping)  +0x04 */
  uint32_t saved;       /* original OPD pointer restored on stop   +0x08 */
  uint32_t calls;       /* chain call counter (trampoline-incremented) + */
} rsx2d_hook_cell;

typedef struct rsx2d_hook_api {
  uint32_t magic;       /* RSX2D_HOOK_MAGIC once module_start ran   */
  uint32_t abi_version;
  uint32_t struct_size;
  uint32_t n_cells;     /* how many of cells[] are live            */
  uint32_t installed;   /* how many cells were actually patched     */
  uint32_t stopped;     /* 1 after module_stop restored everything  */
  uint32_t reserved;
  uint32_t ctx_gcm;     /* CellGcmContextData* captured from arg0   */
  rsx2d_hook_cell cells[RSX2D_HOOK_MAX_CELLS]; /* slot i : +0x20+16i */
  uint32_t flags;       /* +0x60: bit0 = auto-restore on stop      */
} rsx2d_hook_api;

#endif
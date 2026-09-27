/* payload.c — Phase 6: hook-payload PRX (import-cell patcher + chain).
 *
 * A resident Loadable Lv-2 PRX that redirects chosen import CELLS of the
 * target (game on console, harness host on RPCS3) to our own trampolines.
 * See rsx2d_hook.h for the ABI and the cell/OPD anatomy.
 *
 * Design constraints (same discipline as vsh/vsh.c):
 *  - NO GOT/TOC data reads in the runtime path. prx-gen's data-pointer
 *    relocations are undependable, so module_start/module_stop and the
 *    trampolines are pure assembler in one section; every address they
 *    need is either link-time via @ha/@l (proven safe class) or carried
 *    in the host's api buffer (main-program memory, absolute pointer).
 *  - NO TLS, no imports, no libc.
 *
 * What the RESIDENT hook does:
 *  - module_start patches each live cell: reads the current value (the
 *    loader-resolved OPD address), stashes it in cells[s].saved, then
 *    points the cell at hook_opd_s, an OPD whose [0] = hook_tr_s.
 *  - Each import call now enters hook_tr_s with the game's ORIGINAL args
 *    still in r3..r10. The trampoline increments cells[s].calls, snaps
 *    arg0 (CellGcmContextData*) into api->ctx_gcm the first time for GCM
 *    slots, then chain-calls the ORIGINAL target by re-entering its saved
 *    OPD with untouched registers. The game's own import stub restores its
 *    r2 on return, so this is leak-free by construction.
 *  - module_stop reverses everything cell-by-cell (restore = chain off).
 */
__asm__(
    "  \n"
    /* ----------------------------------------------------------------
     * Writable anchor for the api pointer, reached from the trampolines
     * (and module_start/stop) via cross-section @ha/@l loads. The
     * trampolines are entered with game/loader registers live, so they
     * use only volatile r10/r11/r12 plus r0/r2 at the tail chain-jump.
     * ---------------------------------------------------------------- */
    ".section .data.sceFStub, \"aw\"\n"
    ".align 2\n"
    "hook_api_ptr:\n"
    "  .long 0\n"

    /* ----------------------------------------------------------------
     * Code: a single section so every bl/mflr or @ha/@l delta is a
     * link-time constant.
     * ---------------------------------------------------------------- */
    ".section .sceStub.text, \"ax\", @progbits\n"
    ".align 2\n"

    ".globl module_start\n"
    ".type module_start, @function\n"
    "module_start:\n"
    "  .long .L.ms_code, __lv2_toc_base\n"
    ".L.ms_code:\n"
    "  cmpldi 3, 0x60\n"
    "  blt    .L.ms_skip\n"
    "  cmpdi  4, 0\n"
    "  beq    .L.ms_skip\n"
    "  mflr   0\n"
    "  stdu   1, -48(1)\n"
    "  std    0, 40(1)\n"
    "  std    30, 32(1)\n"
    "  std    31, 24(1)\n"
    "  mr     31, 4\n"
    "  lis    12, hook_api_ptr@ha\n"
    "  addi   12, 12, hook_api_ptr@l\n"
    "  stw    31, 0(12)\n"
    "  lis    10, 0x484f\n"
    "  ori    10, 10, 0x4f4b\n"
    "  stw    10, 0x00(31)\n"
    "  li     10, 1\n"
    "  stw    10, 0x04(31)\n"
    "  mr     10, 3\n"
    "  stw    10, 0x08(31)\n"
    "  li     30, 0\n"
    "  li     11, 0\n"
    "  stw    11, 0x14(31)\n"
    "  stw    11, 0x60(31)\n"
    "  stw    11, 0x1c(31)\n"
    "  lis    10, 0\n"
    "  stw    10, 0x10(31)\n"

    /* Patch loop, unrolled: slot s cell at api+0x20+16s. */
    ".macro HOOK_PATCH s\n"
    "  lis    10, hook_opd_\\s@ha\n"
    "  addi   10, 10, hook_opd_\\s@l\n"
    "  lwz    11, (0x20+16*\\s)(31)\n"
    "  cmpwi  11, 0\n"
    "  beq    999f\n"
    "  lwz    12, 0(11)\n"
    "  cmpwi  12, 0\n"
    "  beq    999f\n"
    "  stw    10, 0(11)\n"
    "  stw    12, (0x20+16*\\s+8)(31)\n"
    "  addi   30, 30, 1\n"
    "999:\n"
    ".endm\n"
    "  HOOK_PATCH 0\n"
    "  HOOK_PATCH 1\n"
    "  HOOK_PATCH 2\n"
    "  HOOK_PATCH 3\n"
    "  stw    30, 0x0c(31)\n"
    "  stw    30, 0x10(31)\n"
    "  li     3, 0\n"
    "  ld     31, 24(1)\n"
    "  ld     30, 32(1)\n"
    "  ld     0, 40(1)\n"
    "  addi   1, 1, 48\n"
    "  mtlr   0\n"
    "  blr\n"
    ".L.ms_skip:\n"
    "  li     3, 0\n"
    "  blr\n"
    ".size module_start, . - .L.ms_code\n"

    ".globl module_stop\n"
    ".type module_stop, @function\n"
    "module_stop:\n"
    "  .long .L.mst_code, __lv2_toc_base\n"
    ".L.mst_code:\n"
    "  cmpdi  4, 0\n"
    "  beq    .L.mst_skip\n"
    "  mflr   0\n"
    "  stdu   1, -48(1)\n"
    "  std    0, 40(1)\n"
    "  std    31, 24(1)\n"
    "  mr     31, 4\n"
    ".macro HOOK_UNPATCH s\n"
    "  lwz    11, (0x20+16*\\s+8)(31)\n"
    "  cmpwi  11, 0\n"
    "  beq    999f\n"
    "  lwz    12, (0x20+16*\\s)(31)\n"
    "  cmpwi  12, 0\n"
    "  beq    999f\n"
    "  stw    11, 0(12)\n"
    "  li     10, 0\n"
    "  stw    10, (0x20+16*\\s+8)(31)\n"
    "  stw    10, (0x20+16*\\s+12)(31)\n"
    "999:\n"
    ".endm\n"
    "  HOOK_UNPATCH 0\n"
    "  HOOK_UNPATCH 1\n"
    "  HOOK_UNPATCH 2\n"
    "  HOOK_UNPATCH 3\n"
    "  li     10, 1\n"
    "  stw    10, 0x14(31)\n"
    "  li     10, 0\n"
    "  stw    10, 0x10(31)\n"
    "  li     3, 0\n"
    "  ld     31, 24(1)\n"
    "  ld     0, 40(1)\n"
    "  addi   1, 1, 48\n"
    "  mtlr   0\n"
    "  blr\n"
    ".L.mst_skip:\n"
    "  li     3, 0\n"
    "  blr\n"
    ".size module_stop, . - .L.mst_code\n"

    /* ----------------------------------------------------------------
     * Trampolines. Slot layout in the api:
     *   cells[s] { +0 cell_addr, +4 fnid, +8 saved, +12 calls }
     * ctx capture applies to the GCM slots (0,1,2: arg0 = context*).
     * Registers: args stay in r3..r10 untouched; we touch only volatile
     * r10/r11/r12 and (at the chain jump) r0/r2 exactly like a normal
     * OPD call. LR is never modified, so the original target returns
     * straight to the game's import stub.
     * ---------------------------------------------------------------- */
    ".macro HOOK_TR s, gcm\n"
    "  .p2align 2\n"
    "  .type hook_tr_\\s, @function\n"
    "hook_tr_\\s:\n"
    "  lis    12, hook_api_ptr@ha\n"
    "  addi   12, 12, hook_api_ptr@l\n"
    "  lwz    12, 0(12)\n"
    "  lwz    10, (0x20+16*\\s+12)(12)\n"
    "  addi   10, 10, 1\n"
    "  stw    10, (0x20+16*\\s+12)(12)\n"
    "  .if \\gcm\n"
    "  lwz    10, 0x1c(12)\n"
    "  cmpwi  10, 0\n"
    "  bne    998f\n"
    "  stw    3, 0x1c(12)\n"
    "998:\n"
    "  .endif\n"
    "  lwz    12, (0x20+16*\\s+8)(12)\n"
    "  lwz    0, 0(12)\n"
    "  lwz    2, 4(12)\n"
    "  mtctr  0\n"
    "  bctr\n"
    "  .size hook_tr_\\s, . - hook_tr_\\s\n"
    "  .p2align 3\n"
    "  .type hook_opd_\\s, @object\n"
    "hook_opd_\\s:\n"
    "  .long hook_tr_\\s, __lv2_toc_base\n"
    "  .size hook_opd_\\s, . - hook_opd_\\s\n"
    ".endm\n"
    "  HOOK_TR 0, 1\n"
    "  HOOK_TR 1, 1\n"
    "  HOOK_TR 2, 1\n"
    "  HOOK_TR 3, 0\n");
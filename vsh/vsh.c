/* vsh.c — Phase 5: minimal safe VSH/XMB plugin candidate module.
 *
 * A resident Loadable Lv-2 PRX that creates and owns its own PPU thread.
 * On RPCS3 the host (rsx2d sample) loads/starts it and probes the api
 * struct for the heartbeat; on CFW the exact same module_start/module_stop
 * run in the XMB context.
 *
 * Module-owned thread. The inner _sys_ppu_thread_create raw syscall (52)
 * is unusable here: RPCS3 returns CELL_EFAULT for it from both this PRX
 * and the main program, so like every real vsh plugin the module IMPORTS
 * the seven-argument sys_ppu_thread_create from sysPrxForUser. The import
 * record, FNIDs and the per-function stubs live in this file; RPCS3's
 * loader binds the stubs to the HLE functions at load time. Also imported:
 * sys_ppu_thread_join for module_stop's drain.
 *
 * PRX-GEN RELOCATION DECISION — nothing in the runtime path may read a
 * data address out of the GOT/TOC. prx-gen's data-pointer relocations are
 * undependable (a GOT slot sometimes comes out 0, varying between builds
 * of identical C), which manifests as a module_start that segfaults on
 * its very first `lwz` deref. module_start/module_stop/thread_body are
 * therefore pure assembler in one section: every guest address they need
 * (thread body, thread-name string) is derived from `bl; mflr` around a
 * link-time constant delta, never from a relocated TOC entry. Only the
 * proven-safe relocations remain: the `.sceStub.text` @ha/@l symbol loads
 * (verified) and the record's `.long` symbol references.
 *
 * Everything else stays import-free: the thread body and the loop
 * syscalls go through raw "sc 0" (lv2 syscall 41 = _sys_ppu_thread_exit,
 * 141 = sys_timer_usleep). The thread id out-pointer and the entry OPD
 * descriptor live in the host's api buffer (main-program memory, same
 * pool the HLE uses).
 */
__asm__(
    "  \n"
    /* ------------------------------------------------------------------
     * Import surface: sysPrxForUser :: sys_ppu_thread_create (0x24A1EA07),
     * sys_ppu_thread_join (0x13B1AADA). Same anatomy prx-gen's stub
     * archives produce: a name string, one FNID per function in
     * .rodata.sceFNID, one loader-patched cell per function in
     * .data.sceFStub (the loader writes the resolved HLE function
     * DESCRIPTOR {code,toc} address into the cell), a tail-jump
     * trampoline in .sceStub.text that reads the cell, and one 44-byte
     * .lib.stub record.
     * ------------------------------------------------------------------ */
    ".section .rodata.sceImportName, \"a\"\n"
    ".align 2\n"
    ".type vsh_libname, @object\n"
    "vsh_libname:\n"
    "  .string \"sysPrxForUser\"\n"
    ".size vsh_libname, . - vsh_libname\n"

    ".section .rodata.sceFNID, \"a\"\n"
    ".align 2\n"
    "vsh_fnid_create:\n"
    "  .long 0x24A1EA07\n"
    "vsh_fnid_join:\n"
    "  .long 0x13B1AADA\n"

    /* Loader-patched cells: init value = our own stub address. The loader
     * overwrites each cell with the resolved HLE descriptor address. */
    ".section .data.sceFStub, \"aw\"\n"
    ".align 2\n"
    "vsh_cell_create:\n"
    "  .long vsh_stub_create_\n"
    "vsh_cell_join:\n"
    "  .long vsh_stub_join_\n"

    /* ------------------------------------------------------------------
     * Runtime + import stubs, one section so every symbol delta used by
     * bl/mflr is a link-time constant (no data relocations).
     * ------------------------------------------------------------------ */
    ".section .sceStub.text, \"ax\", @progbits\n"
    ".align 2\n"

    /* Tail-jump trampolines: load the cell (a resolved function
     * DESCRIPTOR {code,toc} address per the RPCS3 prx-import linking),
     * deref it and call through a small frame that preserves this
     * module's r2 and LR, so the call is indistinguishable from a normal
     * C call. */
    ".type vsh_stub_create_, @function\n"
    "vsh_stub_create_:\n"
    "  mflr 0\n"
    "  stdu 1, -48(1)\n"
    "  std  0, 40(1)\n"
    "  std  2, 24(1)\n"
    "  lis  12, vsh_cell_create@ha\n"
    "  addi 12, 12, vsh_cell_create@l\n"
    "  lwz  12, 0(12)\n"
    "  lwz  0, 0(12)\n"
    "  lwz  2, 4(12)\n"
    "  mtctr 0\n"
    "  bctrl\n"
    "  ld   2, 24(1)\n"
    "  ld   0, 40(1)\n"
    "  addi 1, 1, 48\n"
    "  mtlr 0\n"
    "  blr\n"
    ".size vsh_stub_create_, . - vsh_stub_create_\n"
    ".type vsh_stub_join_, @function\n"
    "vsh_stub_join_:\n"
    "  mflr 0\n"
    "  stdu 1, -48(1)\n"
    "  std  0, 40(1)\n"
    "  std  2, 24(1)\n"
    "  lis  12, vsh_cell_join@ha\n"
    "  addi 12, 12, vsh_cell_join@l\n"
    "  lwz  12, 0(12)\n"
    "  lwz  0, 0(12)\n"
    "  lwz  2, 4(12)\n"
    "  mtctr 0\n"
    "  bctrl\n"
    "  ld   2, 24(1)\n"
    "  ld   0, 40(1)\n"
    "  addi 1, 1, 48\n"
    "  mtlr 0\n"
    "  blr\n"
    ".size vsh_stub_join_, . - vsh_stub_join_\n"

    /* Resident thread body. Entry convention of an HLE-created PPU thread:
     * it boots at this code with r2 = opd.rtoc (ignored here) and
     * r3 = the `arg` handed to sys_ppu_thread_create, which is the api
     * pointer. Loop: sleep 1 ms via raw syscall 141, bump api->ticks
     * (offset +0x20), poll the STOP flag bit31 of api->reserved
     * (offset +0x14), then exit via raw syscall 41. No TOC, no globals. */
    ".type vsh_thread_body, @function\n"
    "vsh_thread_body:\n"
    "  mflr 0\n"
    "  stdu 1, -48(1)\n"
    "  std  0, 40(1)\n"
    "  std  31, 24(1)\n"
    "  mr   31, 3\n"
    ".L.vsh_body_loop:\n"
    "  li   3, 1000\n"
    "  li   11, 141\n"
    "  sc\n"
    "  ld   10, 0x20(31)\n"
    "  addi 10, 10, 1\n"
    "  std  10, 0x20(31)\n"
    "  lwz  10, 0x14(31)\n"
    "  andis. 10, 10, 0x8000\n"
    "  beq  .L.vsh_body_loop\n"
    /* The join-under-unload race: RPCS3's _sys_ppu_thread_join can return
     * before the thread has actually exited, so an eager unload frees the
     * module code under the still-running thread (observed as "Access
     * violation executing location <module>"). Make the drain
     * deterministic: clear api->thread_id (offset +0x18) right here, before
     * the raw exit syscall, so module_stop can spin on it until the thread
     * is gone, independent of join semantics. */
    "  li   10, 0\n"
    "  std  10, 0x18(31)\n"
    "  li   3, 0\n"
    "  li   11, 41\n"
    "  sc\n"
    "  ld   31, 24(1)\n"
    "  ld   0, 40(1)\n"
    "  addi 1, 1, 48\n"
    "  mtlr 0\n"
    "  blr\n"
    ".size vsh_thread_body, . - vsh_thread_body\n"

    /* module_start: called by the loader with r3 = args, r4 = argp + and
     * r2 = this module's rtoc. Writes the api struct, fills the thread
     * OPD (body code address via bl/mflr, rtoc from r2), then calls the
     * create stub: sys_ppu_thread_create(&api->thread_id, &api->thread_opd,
     * api, 400, 0x8000, 1, name). GOT-free on purpose (see header). */
    ".globl module_start\n"
    ".type module_start, @function\n"
    "module_start:\n"
    "  .long .L.vsh_ms_code, __lv2_toc_base\n"
    ".L.vsh_ms_code:\n"
    "  cmpldi 3, 0x40\n"
    "  blt   .L.vsh_ms_skip\n"
    "  cmpdi 4, 0\n"
    "  beq   .L.vsh_ms_skip\n"
    "  mflr  0\n"
    "  stdu  1, -48(1)\n"
    "  std   0, 40(1)\n"
    "  std   30, 32(1)\n"
    "  std   31, 24(1)\n"
    "  mr    31, 4\n"
    "  lis   10, 0x5258\n"
    "  ori   10, 10, 0x3231\n"
    "  stw   10, 0x00(31)\n"
    "  li    10, 1\n"
    "  stw   10, 0x04(31)\n"
    "  li    10, 0x40\n"
    "  stw   10, 0x08(31)\n"
    "  li    10, 0\n"
    "  stw   10, 0x0c(31)\n"
    "  stw   10, 0x10(31)\n"
    "  std   10, 0x18(31)\n"
    "  std   10, 0x20(31)\n"
    "  bl    .L.vsh_ms_pc1\n"
    ".L.vsh_ms_pc1:\n"
    "  mflr  9\n"
    "  addi  9, 9, (vsh_thread_body - .L.vsh_ms_pc1)\n"
    "  stw   9, 0x28(31)\n"
    "  stw   2, 0x2c(31)\n"
    "  bl    .L.vsh_ms_pc2\n"
    ".L.vsh_ms_pc2:\n"
    "  mflr  9\n"
    "  addi  9, 9, (vsh_name_str - .L.vsh_ms_pc2)\n"
    "  addi  3, 31, 0x18\n"
    "  addi  4, 31, 0x28\n"
    "  mr    5, 31\n"
    "  li    6, 400\n"
    "  li    7, 0x7fff\n"
    "  addi  7, 7, 1\n"
    "  li    8, 1\n"
    "  bl    vsh_stub_create_\n"
    "  mr    30, 3\n"
    "  cmpwi 3, 0\n"
    "  bne   .L.vsh_ms_after\n"
    "  ld    10, 0x18(31)\n"
    "  cmpdi 10, 0\n"
    "  beq   .L.vsh_ms_after\n"
    "  li    10, 1\n"
    "  stw   10, 0x10(31)\n"
    ".L.vsh_ms_after:\n"
    "  rlwinm 10, 30, 0, 16, 31\n"
    "  stw   10, 0x14(31)\n"
    "  li    10, 1\n"
    "  stw   10, 0x0c(31)\n"
    "  li    3, 0\n"
    "  ld    31, 24(1)\n"
    "  ld    30, 32(1)\n"
    "  ld    0, 40(1)\n"
    "  addi  1, 1, 48\n"
    "  mtlr  0\n"
    "  blr\n"
    ".L.vsh_ms_skip:\n"
    "  li   3, 0\n"
    "  blr\n"
    ".size module_start, . - .L.vsh_ms_code\n"

    /* module_stop: r4 = argp (the host hands the api back so the module
     * can raise the STOP flag and drain the thread through the join stub
     * before clearing started; without argp it just returns resident). */
    ".globl module_stop\n"
    ".type module_stop, @function\n"
    "module_stop:\n"
    "  .long .L.vsh_mst_code, __lv2_toc_base\n"
    ".L.vsh_mst_code:\n"
    "  cmpdi 4, 0\n"
    "  beq   .L.vsh_mst_skip\n"
    "  mflr  0\n"
    "  stdu  1, -48(1)\n"
    "  std   0, 40(1)\n"
    "  std   30, 32(1)\n"
    "  std   31, 24(1)\n"
    "  mr    31, 4\n"
    "  lwz   10, 0x14(31)\n"
    "  oris  10, 10, 0x8000\n"
    "  stw   10, 0x14(31)\n"
    "  lwz   10, 0x10(31)\n"
    "  cmpwi 10, 1\n"
    "  bne   .L.vsh_mst_nojoin\n"
    "  addi  3, 31, 0x18\n"
    "  li    4, 0\n"
    "  bl    vsh_stub_join_\n"
    ".L.vsh_mst_nojoin:\n"
    /* Drain: after join (or if the join raced), spin on api->thread_id
     * (offset +0x18) going 0, which the thread clears immediately before
     * its raw exit syscall. Bounded guard in r30 (~5s at 1ms/iter), so a
     * wedged thread cannot hang module_stop forever. */
    "  li    30, 5000\n"
    ".L.vsh_mst_drain:\n"
    "  lwz   10, 0x18(31)\n"
    "  cmpdi 10, 0\n"
    "  beq   .L.vsh_mst_cleared\n"
    "  li    3, 1000\n"
    "  li    11, 141\n"
    "  sc\n"
    "  addic. 30, 30, -1\n"
    "  bgt   .L.vsh_mst_drain\n"
    ".L.vsh_mst_cleared:\n"
    "  li    10, 0\n"
    "  stw   10, 0x0c(31)\n"
    "  li    3, 0\n"
    "  ld    31, 24(1)\n"
    "  ld    30, 32(1)\n"
    "  ld    0, 40(1)\n"
    "  addi  1, 1, 48\n"
    "  mtlr  0\n"
    "  blr\n"
    ".L.vsh_mst_skip:\n"
    "  li   3, 0\n"
    "  blr\n"
    ".size module_stop, . - .L.vsh_mst_code\n"

    /* Thread-name string: matched by the create HLE, reachable only via
     * the bl/mflr delta above (no GOT entry). */
    "vsh_name_str:\n"
    "  .string \"rsx2d_vsh\"\n"
    "  .align 2\n"

    /* ------------------------------------------------------------------
     * Import record for sysPrxForUser (44-byte .lib.stub record; the
     * function count is recomputed by prx-gen from the FNID run).
     * ------------------------------------------------------------------ */
    ".section .lib.stub, \"a\"\n"
    ".align 2\n"
    ".type vsh_import_record, @object\n"
    "vsh_import_record:\n"
    "  .byte 0x2c    /* size = 44          */\n"
    "  .byte 0x00    /* unk0               */\n"
    "  .short 0x0001 /* version            */\n"
    "  .short 0x0009 /* attributes: named import */\n"
    "  .short 2      /* num_func           */\n"
    "  .short 0      /* num_var            */\n"
    "  .short 0      /* num_tlsvar         */\n"
    "  .byte 0x00    /* info_hash          */\n"
    "  .byte 0x00    /* info_tlshash       */\n"
    "  .short 0x0000 /* unk1               */\n"
    "  .long vsh_libname\n"
    "  .long vsh_fnid_create\n"
    "  .long vsh_cell_create\n"
    "  .long 0\n"
    "  .long 0\n"
    "  .long 0\n"
    "  .long 0\n"
    ".size vsh_import_record, . - vsh_import_record\n");

extern char vsh_stub_create_[];
extern char vsh_stub_join_[];
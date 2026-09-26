/* overlay.c — tier-4 Loadable Lv-2 PRX for rsx2d.
 *
 * The host loads this module with sysPrxLoadModule and starts it with a
 * pointer to an rsx2d_overlay_api as argp (hello-sprx-export handoff
 * pattern). module_start fills the struct in place with function pointers
 * that live in the module's address space; the host then calls through
 * them directly. No import stubs, no exports.yml.
 *
 * PSL1GHT signature: int module_start(size_t args, void *argp). Returning
 * SYS_PRX_RESIDENT (0) leaves the module resident after start.
 */
#include <stddef.h>
#include <sys/prx.h>

#include "rsx2d_overlay.h"

static int overlay_ping(int value)
{
  return RSX2D_OVERLAY_PING_MAGIC + value;
}

int module_start(size_t args, void *argp)
{
  rsx2d_overlay_api *api = argp;

  if (api != NULL && args >= sizeof(rsx2d_overlay_api)) {
    api->magic = RSX2D_OVERLAY_MAGIC;
    api->abi_version = RSX2D_OVERLAY_ABI_VERSION;
    api->struct_size = (uint32_t)sizeof(rsx2d_overlay_api);
    api->started = 1;
    api->selftest = overlay_ping(RSX2D_OVERLAY_PING_MAGIC);
    api->ping = overlay_ping;
  }
  return SYS_PRX_RESIDENT;
}

int module_stop(size_t args, void *argp)
{
  (void)args;
  (void)argp;
  return SYS_PRX_RESIDENT;
}
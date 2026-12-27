// SPDX-License-Identifier: MIT
// ldn-link (Switch 2 kaiHEN plugin): resident module that holds a laptop-free local-wireless
// network, role-driven by sdmc:/ldn-link/role.txt, reporting sdmc:/ldn-link/status.txt.
// The Tesla overlay writes role.txt and reads status.txt. Shared core in common/ldn_link.h.
#include <switch.h>
#include <kaihen/plugin.h>
#include "../common/ldn_link.h"

extern "C" {
u32 __nx_applet_type = AppletType_None;
size_t __nx_heap_size = 0x200000;
void __appInit(void) {}
void __appExit(void) {}
}

int main(void) {
  Handle ready;
  if (R_FAILED(pluginRuntimeInitialize(&ready))) return 1;
  svcSignalEvent(ready);  // HEN finishes startup; we publish no service
  if (R_FAILED(fsInitialize())) { pluginRuntimeExit(); return 0; }
  FsFileSystem sd;
  if (R_FAILED(fsOpenSdCardFileSystem(&sd))) { pluginRuntimeExit(); return 0; }
  ldn_link_init_fs(sd);
  ldn_link_run();  // never returns
  return 0;
}

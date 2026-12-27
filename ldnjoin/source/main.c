// SPDX-License-Identifier: MIT
// ldn-link (NX1 Atmosphere sysmodule): same resident module as the Switch 2 plugin, role-driven
// by sdmc:/ldn-link/role.txt, reporting sdmc:/ldn-link/status.txt. A sysmodule has no application
// NACP, so its LDN LocalCommunicationId is 0 (matches the host). Shared core in common/ldn_link.h.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include "../../common/ldn_link.h"

#define INNER_HEAP_SIZE 0x200000

#ifdef __cplusplus
extern "C" {
#endif
u32 __nx_applet_type = AppletType_None;
u32 __nx_fs_num_sessions = 1;
void __libnx_initheap(void) {
  static u8 inner_heap[INNER_HEAP_SIZE];
  extern void* fake_heap_start; extern void* fake_heap_end;
  fake_heap_start = inner_heap; fake_heap_end = inner_heap + sizeof(inner_heap);
}
void __appInit(void) {
  Result rc = smInitialize();
  if (R_FAILED(rc)) diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_InitFail_SM));
  rc = setsysInitialize();
  if (R_SUCCEEDED(rc)) { SetSysFirmwareVersion fw;
    if (R_SUCCEEDED(setsysGetFirmwareVersion(&fw))) hosversionSet(MAKEHOSVERSION(fw.major, fw.minor, fw.micro));
    setsysExit(); }
  rc = fsInitialize();
  if (R_FAILED(rc)) diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_InitFail_FS));
  // keep sm open: ldn is initialized later by the shared core
}
void __appExit(void) { fsExit(); smExit(); }
#ifdef __cplusplus
}
#endif

int main(int argc, char* argv[]) {
  (void)argc; (void)argv;
  FsFileSystem sd; Result rc = MAKERESULT(Module_Libnx, 1);
  // SD can be late right at boot; wait for it.
  for (int i = 0; i < 60 && R_FAILED(rc); i++) { rc = fsOpenSdCardFileSystem(&sd); if (R_FAILED(rc)) svcSleepThread(1000000000ull); }
  if (R_FAILED(rc)) { for (;;) svcSleepThread(5000000000ull); }
  ldn_link_init_fs(sd);
  ldn_link_run();  // never returns
  return 0;
}

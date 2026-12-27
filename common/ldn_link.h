// SPDX-License-Identifier: MIT
// ldn-link shared core: a resident module that holds a laptop-free local-wireless (LDN) network
// so unmodified LAN games can use it. Role-driven at runtime via sdmc:/ldn-link/role.txt
// ("off" | "host" | "client"), and reports sdmc:/ldn-link/status.txt (role, state, ip, peers).
// Used by both the Switch 2 kaiHEN plugin and the NX1 Atmosphere sysmodule (identical LDN API).
//
// Keys that make it work (proven 2026-12-26):
//   * HOST uses the system ldn service (no cross-generation auth challenge).
//   * Both sides have no application NACP -> LocalCommunicationId 0 -> ids match (no 0xc2cb).
//   * gethostid/nifm don't report LDN, but sockets bound by the GAME still route over it.
#pragma once
#include <switch.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define LDN_DIR    "/ldn-link"
#define LDN_ROLE   "/ldn-link/role.txt"
#define LDN_STATUS "/ldn-link/status.txt"
#define LDN_SCENE  0x4c54
#define LDN_VER    1
static const u8 LDN_PASS[16] = {'l','d','n','-','t','e','s','t','-','o','u','n','c','e','-','0'};

enum { LDN_OFF = 0, LDN_HOST = 1, LDN_CLIENT = 2 };

static FsFileSystem g_lfs;         // set by the wrapper via ldn_link_init_fs()
static s64 g_status_cap = 0;       // current status file size (we rewrite in place)
static const char* g_lsvc = "none";
static bool g_ldn_inited = false;  // true only between a successful ldn_open() and ldn_close()

static void ldn_link_init_fs(FsFileSystem fs) {
  g_lfs = fs;
  fsFsCreateDirectory(&g_lfs, LDN_DIR);
}

// role.txt -> role; also trims. Missing/empty = off.
static int ldn_read_role(void) {
  FsFile f;
  if (R_FAILED(fsFsOpenFile(&g_lfs, LDN_ROLE, FsOpenMode_Read, &f))) return LDN_OFF;
  char b[16] = {0}; u64 got = 0;
  fsFileRead(&f, 0, b, sizeof(b) - 1, FsReadOption_None, &got);
  fsFileClose(&f);
  if (!strncmp(b, "host", 4)) return LDN_HOST;
  if (!strncmp(b, "client", 6)) return LDN_CLIENT;
  return LDN_OFF;
}

static void ldn_write_status(const char* text) {
  s64 need = (s64)strlen(text);
  if (need != g_status_cap) { fsFsDeleteFile(&g_lfs, LDN_STATUS); fsFsCreateFile(&g_lfs, LDN_STATUS, need, 0); g_status_cap = need; }
  FsFile f;
  if (R_SUCCEEDED(fsFsOpenFile(&g_lfs, LDN_STATUS, FsOpenMode_Write, &f))) {
    fsFileSetSize(&f, need);
    fsFileWrite(&f, 0, text, (u64)need, FsWriteOption_Flush);
    fsFileClose(&f);
  }
}

// Safe when LDN is not initialized: never calls into the service unless g_ldn_inited.
static LdnState ldn_state(void) {
  if (!g_ldn_inited) return LdnState_None;
  LdnState s = LdnState_None; return R_SUCCEEDED(ldnGetState(&s)) ? s : LdnState_None;
}

static bool ldn_open(const char* who) {  // who: "host" prefers system service; "client" user is fine
  if (!strcmp(who, "host") && R_SUCCEEDED(ldnInitialize(LdnServiceType_System))) { g_lsvc = "system"; g_ldn_inited = true; return true; }
  if (R_SUCCEEDED(ldnInitialize(LdnServiceType_User))) { g_lsvc = "user"; g_ldn_inited = true; return true; }
  return false;
}

static void ldn_close(void) {
  if (!g_ldn_inited) { g_lsvc = "none"; return; }
  switch (ldn_state()) {
    case LdnState_AccessPointCreated: ldnDestroyNetwork(); ldnCloseAccessPoint(); break;
    case LdnState_AccessPoint: ldnCloseAccessPoint(); break;
    case LdnState_StationConnected: ldnDisconnect(); ldnCloseStation(); break;
    case LdnState_Station: ldnCloseStation(); break;
    default: break;
  }
  ldnExit();
  g_ldn_inited = false;
  g_lsvc = "none";
}

static bool ldn_host_create(void) {
  LdnSecurityConfig sec; memset(&sec, 0, sizeof(sec));
  sec.security_mode = LdnSecurityMode_Product; sec.passphrase_size = sizeof(LDN_PASS);
  memcpy(sec.passphrase, LDN_PASS, sizeof(LDN_PASS));
  LdnUserConfig me; memset(&me, 0, sizeof(me)); strcpy(me.user_name, "ldn-link");
  LdnNetworkConfig net; memset(&net, 0, sizeof(net));
  net.intent_id.local_communication_id = -1; net.intent_id.scene_id = LDN_SCENE;
  net.node_count_max = 8; net.local_communication_version = LDN_VER;
  if (R_FAILED(ldnOpenAccessPoint())) return false;
  if (R_FAILED(ldnCreateNetwork(&sec, &me, &net))) { ldnCloseAccessPoint(); return false; }
  return true;
}

static bool ldn_client_join(void) {
  LdnSecurityConfig sec; memset(&sec, 0, sizeof(sec));
  sec.security_mode = LdnSecurityMode_Product; sec.passphrase_size = sizeof(LDN_PASS);
  memcpy(sec.passphrase, LDN_PASS, sizeof(LDN_PASS));
  LdnUserConfig me; memset(&me, 0, sizeof(me)); strcpy(me.user_name, "ldn-link");
  if (ldn_state() != LdnState_Station) { if (R_FAILED(ldnOpenStation())) return false; }
  static LdnNetworkInfo buf[0x18];
  LdnScanFilter f; memset(&f, 0, sizeof(f));
  f.network_id.intent_id.scene_id = LDN_SCENE; f.flags = LdnScanFilterFlag_SceneId;
  s32 n = 0;
  if (R_FAILED(ldnScan(0, &f, buf, 0x18, &n)) || n <= 0) return false;
  if (R_FAILED(ldnConnect(&sec, &me, LDN_VER, 0, &buf[0]))) { ldnCloseStation(); ldnOpenStation(); return false; }
  return true;
}

// Compose and write the status file.
static void ldn_status_report(int role, const char* state) {
  const char* rn = role == LDN_HOST ? "host" : role == LDN_CLIENT ? "client" : "off";
  u32 ip = 0;
  LdnState st = ldn_state();
  if (st == LdnState_AccessPointCreated || st == LdnState_StationConnected) {
    LdnIpv4Address a; LdnSubnetMask m; memset(&a, 0, sizeof(a)); memset(&m, 0, sizeof(m));
    if (R_SUCCEEDED(ldnGetIpv4Address(&a, &m))) ip = a.addr;
  }
  char peerlines[320]; int pp = 0, peers = 0;
  peerlines[0] = 0;
  LdnNetworkInfo info; memset(&info, 0, sizeof(info));
  if (ip && R_SUCCEEDED(ldnGetNetworkInfo(&info))) {
    for (int i = 0; i < info.node_count && i < 8; i++) {
      u32 nip = info.nodes[i].ip_addr.addr;
      if (!info.nodes[i].is_connected || nip == ip) continue;
      peers++;
      pp += snprintf(peerlines + pp, sizeof(peerlines) - pp, "peer%d=%u.%u.%u.%u\n", peers,
                     nip >> 24, (nip >> 16) & 255, (nip >> 8) & 255, nip & 255);
    }
  }
  char full[640];
  snprintf(full, sizeof(full), "role=%s\nstate=%s\nservice=%s\nip=%u.%u.%u.%u\npeers=%d\n%s",
           rn, state, g_lsvc, ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255, peers, peerlines);
  ldn_write_status(full);
}

// The resident loop. Never returns. Re-reads role.txt every ~1s and transitions live.
static void ldn_link_run(void) {
  int cur = LDN_OFF; bool up = false; const char* state = "idle";
  for (;;) {
    int want = ldn_read_role();
    if (want != cur) {
      ldn_close(); up = false;
      cur = want;
      if (cur != LDN_OFF) {
        if (ldn_open(cur == LDN_HOST ? "host" : "client")) {
          up = (cur == LDN_HOST) ? ldn_host_create() : ldn_client_join();
          state = up ? (cur == LDN_HOST ? "hosting" : "joined") : (cur == LDN_HOST ? "host-failed" : "searching");
        } else state = "ldn-open-failed";
      } else state = "off";
    } else if (cur == LDN_CLIENT && !up) {
      up = ldn_client_join();            // keep retrying a join
      state = up ? "joined" : "searching";
    } else if (cur != LDN_OFF && up) {
      LdnState st = ldn_state();          // detect a dropped link
      if (st != LdnState_AccessPointCreated && st != LdnState_StationConnected) {
        up = false; state = (cur == LDN_HOST) ? "host-lost" : "searching";
      }
    }
    ldn_status_report(cur, state);
    svcSleepThread(1000000000ull);
  }
}

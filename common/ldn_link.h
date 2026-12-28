// SPDX-License-Identifier: MIT
// ldn-link shared core: a resident module that holds a laptop-free local-wireless (LDN) network
// so unmodified LAN games can use it. Role-driven at runtime via sdmc:/ldn-link/role.txt
// ("off" | "host" | "client"), and reports sdmc:/ldn-link/status.txt (role, state, ip, peers).
// Used by both the Switch 2 kaiHEN plugin and the NX1 Atmosphere sysmodule (identical LDN API).
//
// Keys that make it work (proven 2026-12-26):
//   * Both roles use the system ldn service (no cross-generation auth challenge).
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
#define LDN_MAX    "/ldn-link/max.txt"
#define LDN_LOG    "/ldn-link/log.txt"
#define LDN_LOG_MAX 0x8000         // the log starts over when it reaches this size
#define LDN_SCENE  0x4c54
#define LDN_VER    1
static const u8 LDN_PASS[16] = {'l','d','n','-','t','e','s','t','-','o','u','n','c','e','-','0'};

enum { LDN_OFF = 0, LDN_HOST = 1, LDN_CLIENT = 2 };

static FsFileSystem g_lfs;         // set by the wrapper via ldn_link_init_fs()
static s64 g_status_cap = 0;       // current status file size (we rewrite in place)
static const char* g_lsvc = "none";
static Result g_err = 0;            // last failure since the link was last up, and where it happened
static const char* g_err_step = "";
static int g_peers = 0;             // other consoles seen by the last status report
static bool g_restrict = false;    // wireless controller restriction to ask for when opening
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

// max.txt -> how many consoles the host allows, "4" or "8". Missing/anything else = 8. The console has
// separate Bluetooth modes for 4 and 8, so 4 may leave more room for wireless controllers.
static int ldn_read_max(void) {
  FsFile f;
  if (R_FAILED(fsFsOpenFile(&g_lfs, LDN_MAX, FsOpenMode_Read, &f))) return 8;
  char b[4] = {0}; u64 got = 0;
  fsFileRead(&f, 0, b, sizeof(b) - 1, FsReadOption_None, &got);
  fsFileClose(&f);
  return b[0] == '4' ? 4 : 8;
}

static void ldn_write_status(const char* text) {
  static char last[640];
  if (g_status_cap && !strcmp(text, last)) return;  // nothing new: leave the SD card alone
  s64 need = (s64)strlen(text);
  if (need != g_status_cap) { fsFsDeleteFile(&g_lfs, LDN_STATUS); fsFsCreateFile(&g_lfs, LDN_STATUS, need, 0); g_status_cap = need; }
  FsFile f;
  if (R_SUCCEEDED(fsFsOpenFile(&g_lfs, LDN_STATUS, FsOpenMode_Write, &f))) {
    fsFileSetSize(&f, need);
    if (R_SUCCEEDED(fsFileWrite(&f, 0, text, (u64)need, FsWriteOption_Flush))) snprintf(last, sizeof(last), "%s", text);
    fsFileClose(&f);
  }
}

static char g_log_seen[6][160];    // recent lines; emptied when the link or the role changes
static int g_log_next = 0;
static void ldn_log_new_phase(void) { memset(g_log_seen, 0, sizeof(g_log_seen)); g_log_next = 0; }

// One line per event, with the console's uptime. A retry that fails the same way as before is not
// logged again: it would write to the SD card every second.
static void ldn_log(const char* fmt, ...) {
  char msg[160], line[192];
  va_list va; va_start(va, fmt); vsnprintf(msg, sizeof(msg), fmt, va); va_end(va);
  for (int i = 0; i < 6; i++) if (!strcmp(msg, g_log_seen[i])) return;
  snprintf(g_log_seen[g_log_next], sizeof(g_log_seen[0]), "%s", msg);
  g_log_next = (g_log_next + 1) % 6;
  u64 ms = armTicksToNs(armGetSystemTick()) / 1000000ull;
  int n = snprintf(line, sizeof(line), "[%llu.%03llu] %s\n", (unsigned long long)(ms / 1000), (unsigned long long)(ms % 1000), msg);
  if (n <= 0) return;
  if (n >= (int)sizeof(line)) n = sizeof(line) - 1;
  fsFsCreateFile(&g_lfs, LDN_LOG, 0, 0);  // fails when it exists already
  FsFile f;
  if (R_FAILED(fsFsOpenFile(&g_lfs, LDN_LOG, FsOpenMode_Write | FsOpenMode_Append, &f))) return;
  s64 size = 0;
  if (R_FAILED(fsFileGetSize(&f, &size)) || size > LDN_LOG_MAX) { fsFileSetSize(&f, 0); size = 0; }
  fsFileWrite(&f, size, line, (u64)n, FsWriteOption_Flush);
  fsFileClose(&f);
}

// Remember and log a failure. Returns true on success.
static bool ldn_ok(const char* step, Result rc) {
  if (R_SUCCEEDED(rc)) return true;
  g_err = rc; g_err_step = step;
  ldn_log("%s failed: 0x%x (%s service)", step, (unsigned)rc, g_lsvc);
  return false;
}

// Safe when LDN is not initialized: never calls into the service unless g_ldn_inited.
static LdnState ldn_state(void) {
  if (!g_ldn_inited) return LdnState_None;
  LdnState s = LdnState_None; return R_SUCCEEDED(ldnGetState(&s)) ? s : LdnState_None;
}

// The restriction decides which Bluetooth mode the console uses while the network is up. Off should
// let wireless controllers stay connected. Only allowed right after opening the service, before an
// access point or station exists. The link works without it, so a failure is logged and ignored.
static void ldn_opened(void) {
  g_ldn_inited = true;
  Result rc = ldnSetWirelessControllerRestriction(g_restrict ? LdnWirelessControllerRestriction_Enabled
                                                             : LdnWirelessControllerRestriction_Disabled);
  if (R_FAILED(rc)) ldn_log("controller restriction not changed: 0x%x (%s service)", (unsigned)rc, g_lsvc);
  else ldn_log("controller restriction %s (%s service)", g_restrict ? "on" : "off", g_lsvc);
}

// The user service adds an authentication challenge that can reject a Switch 1 <-> Switch 2 join
// (0x28cb), so both roles prefer the system service. use_user picks the user service instead.
static bool ldn_open(bool use_user) {
  if (!use_user) {
    g_lsvc = "system";
    if (ldn_ok("open", ldnInitialize(LdnServiceType_System))) { ldn_opened(); return true; }
  }
  g_lsvc = "user";
  if (ldn_ok("open", ldnInitialize(LdnServiceType_User))) { ldn_opened(); return true; }
  g_lsvc = "none";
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

// A Switch 1 finds a Switch 2 host on the default 2.4 GHz channel at full signal, but often cannot
// connect (0x82cb). So a Switch 2 host goes through these setups until a console joins, and then stays
// on the one that worked. On hardware (2026-12-28) channel 1 joined in 4 s, the console's own choice
// (channel 11) never did, and channel 36 was refused (0xc6cb). Channel 0 = console's choice.
typedef struct { s16 channel; bool restrict_controllers; } LdnHostSetup;
#ifdef __SWITCH2__
static const LdnHostSetup HOST_SETUPS[] = { {1, false}, {6, false}, {0, false}, {0, true} };
#else
static const LdnHostSetup HOST_SETUPS[] = { {0, false} };
#endif
#define HOST_SETUP_COUNT ((int)(sizeof(HOST_SETUPS) / sizeof(HOST_SETUPS[0])))

static Result ldn_create_on(s16 channel, const LdnSecurityConfig* sec, const LdnUserConfig* me, LdnNetworkConfig* net) {
  if (!channel) return ldnCreateNetwork(sec, me, net);
  // Only the "private" call keeps the channel. With no address list the network is a normal one.
  u64 rnd[4];
  for (u64 i = 0; i < 4; i++) {
    rnd[i] = 0;
    svcGetInfo(&rnd[i], InfoType_RandomEntropy, INVALID_HANDLE, i);
    rnd[i] ^= armGetSystemTick() * 0x9E3779B97F4A7C15ull;
  }
  LdnSecurityParameter par; memset(&par, 0, sizeof(par));
  memcpy(&par, rnd, sizeof(par) < sizeof(rnd) ? sizeof(par) : sizeof(rnd));
  net->channel = channel;
  return ldnCreateNetworkPrivate(sec, &par, me, net, NULL, 0);
}

static bool ldn_host_create(s16 channel, int max) {
  LdnSecurityConfig sec; memset(&sec, 0, sizeof(sec));
  sec.security_mode = LdnSecurityMode_Product; sec.passphrase_size = sizeof(LDN_PASS);
  memcpy(sec.passphrase, LDN_PASS, sizeof(LDN_PASS));
  LdnUserConfig me; memset(&me, 0, sizeof(me)); strcpy(me.user_name, "ldn-link");
  LdnNetworkConfig net; memset(&net, 0, sizeof(net));
  net.intent_id.local_communication_id = -1; net.intent_id.scene_id = LDN_SCENE;
  net.node_count_max = max; net.local_communication_version = LDN_VER;
  if (!ldn_ok("open access point", ldnOpenAccessPoint())) return false;
  if (!ldn_ok("create network", ldn_create_on(channel, &sec, &me, &net))) { ldnCloseAccessPoint(); return false; }
  return true;
}

typedef enum { JOIN_OK, JOIN_NONE_FOUND, JOIN_REFUSED, JOIN_BROKEN } LdnJoin;

static LdnJoin ldn_client_join(void) {
  LdnSecurityConfig sec; memset(&sec, 0, sizeof(sec));
  sec.security_mode = LdnSecurityMode_Product; sec.passphrase_size = sizeof(LDN_PASS);
  memcpy(sec.passphrase, LDN_PASS, sizeof(LDN_PASS));
  LdnUserConfig me; memset(&me, 0, sizeof(me)); strcpy(me.user_name, "ldn-link");
  if (ldn_state() != LdnState_Station && !ldn_ok("open station", ldnOpenStation())) return JOIN_BROKEN;
  static LdnNetworkInfo buf[0x18];
  LdnScanFilter f; memset(&f, 0, sizeof(f));
  f.network_id.intent_id.scene_id = LDN_SCENE; f.flags = LdnScanFilterFlag_SceneId;
  s32 n = 0;
  if (!ldn_ok("scan", ldnScan(0, &f, buf, 0x18, &n))) return JOIN_BROKEN;
  if (n <= 0) return JOIN_NONE_FOUND;
  for (s32 i = 0; i < n && i < 0x18; i++) {
    ldn_log("found a network on channel %d, signal %d/3, %d of %d consoles", (int)buf[i].common.channel,
            (int)buf[i].common.link_level, (int)buf[i].node_count, (int)buf[i].node_count_max);
    if (ldn_ok("connect", ldnConnect(&sec, &me, LDN_VER, 0, &buf[i]))) return JOIN_OK;
    ldnCloseStation();
    if (!ldn_ok("open station", ldnOpenStation())) return JOIN_BROKEN;
  }
  return JOIN_REFUSED;
}

static u64 ldn_ms(void) { return armTicksToNs(armGetSystemTick()) / 1000000ull; }

// Channel the running network really uses, 0 when unknown.
static int ldn_channel(void) {
  static LdnNetworkInfo info;
  return R_SUCCEEDED(ldnGetNetworkInfo(&info)) ? (int)info.common.channel : 0;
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
  // "hosting" and "joined" stay bare: programs that read this file look for them. The other states
  // carry the last error code.
  bool up = !strcmp(state, "hosting") || !strcmp(state, "joined");
  char shown[48], err[64] = "";
  if (!up && role != LDN_OFF && g_err) {
    snprintf(shown, sizeof(shown), "%s 0x%x", state, (unsigned)g_err);
    snprintf(err, sizeof(err), "error=%s 0x%x\n", g_err_step, (unsigned)g_err);
  } else snprintf(shown, sizeof(shown), "%s", state);
  char full[640];
  snprintf(full, sizeof(full), "role=%s\nstate=%s\nservice=%s\n%sip=%u.%u.%u.%u\npeers=%d\n%s",
           rn, shown, g_lsvc, err, ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255, peers, peerlines);
  ldn_write_status(full);
  g_peers = peers;
}

// The resident loop. Never returns. Re-reads role.txt about once a second and transitions live.
// Whatever goes wrong (a failed step, sleep, a dropped link) it closes the service and starts over,
// so the user never has to switch the role off and on or restart the console.
#define LDN_EMPTY_SCANS 10   // reopen the service after this many scans without a network
#define LDN_REFUSALS 3       // change the client's setup after this many refused joins
#define LDN_HOST_WAIT_MS 30000  // a host tries its next setup when nobody joined for this long

static void ldn_link_run(void) {
  int cur = LDN_OFF; bool up = false; const char* state = "off";
  bool use_user = false; int empty = 0, refused = 0, tries = 0;
  int setup = 0; bool settled = false; u64 up_since = 0;  // settled: a console has joined this setup
  int max = ldn_read_max();
  ldn_log("ldn-link started");
  for (;;) {
    int want = ldn_read_role();
    if (want != cur) {
      ldn_close();
      cur = want; up = false; use_user = false; empty = refused = tries = 0; g_err = 0;
      setup = 0; settled = false; g_restrict = false; g_peers = 0;
      state = cur == LDN_HOST ? "starting" : cur == LDN_CLIENT ? "searching" : "off";
      ldn_log_new_phase();
      ldn_log("role: %s", cur == LDN_HOST ? "host" : cur == LDN_CLIENT ? "client" : "off");
      ldn_status_report(cur, state);
    }
    int want_max = ldn_read_max();
    if (want_max != max) {
      max = want_max;
      ldn_log_new_phase();
      ldn_log("max consoles: %d", max);
      // The size is fixed when the network is created, so open it again. Clients rejoin by themselves.
      if (cur == LDN_HOST && up) { ldn_close(); up = false; g_peers = 0; }
    }
    if (up) {
      LdnState st = ldn_state();
      if (st != (cur == LDN_HOST ? LdnState_AccessPointCreated : LdnState_StationConnected)) {
        LdnDisconnectReason why = LdnDisconnectReason_None;
        ldnGetDisconnectReason(&why);
        ldn_log_new_phase();
        ldn_log("link lost: state %d, reason %d", (int)st, (int)why);
        ldn_close(); up = false; empty = refused = 0;
        state = "reconnecting";
        ldn_status_report(cur, state);
      } else if (cur == LDN_HOST && !settled) {
        if (g_peers > 0) {
          settled = true;
          ldn_log("a console joined (setup %d: channel %d, controller restriction %s)", setup + 1,
                  (int)HOST_SETUPS[setup].channel, g_restrict ? "on" : "off");
        } else if (HOST_SETUP_COUNT > 1 && ldn_ms() - up_since >= LDN_HOST_WAIT_MS) {
          ldn_log_new_phase();
          ldn_log("nobody joined setup %d, trying the next one", setup + 1);
          ldn_close(); up = false;
          setup = (setup + 1) % HOST_SETUP_COUNT;
        }
      }
    }
    if (cur == LDN_HOST && !up && !g_ldn_inited) g_restrict = HOST_SETUPS[setup].restrict_controllers;
    if (cur != LDN_OFF && !up && (g_ldn_inited || ldn_open(use_user))) {
      if (cur == LDN_HOST) {
        up = ldn_host_create(HOST_SETUPS[setup].channel, max);
        if (!up) { ldn_close(); if (!settled) setup = (setup + 1) % HOST_SETUP_COUNT; }
      } else {
        switch (ldn_client_join()) {
          case JOIN_OK: up = true; break;
          case JOIN_NONE_FOUND:
            if (++empty >= LDN_EMPTY_SCANS) { empty = 0; ldn_close(); }
            break;
          case JOIN_REFUSED:
            tries++;
            if (++refused >= LDN_REFUSALS) {
              // 0x28cb is the authentication challenge: only the other service helps. Anything else
              // is the radio connection: alternate the controller restriction instead.
              refused = 0;
              if (g_err == 0x28cb) use_user = !use_user; else g_restrict = !g_restrict;
              ldn_close();
            }
            break;
          case JOIN_BROKEN: ldn_close(); break;
        }
      }
      if (up) {
        g_err = 0; empty = refused = 0;
        state = cur == LDN_HOST ? "hosting" : "joined";
        up_since = ldn_ms();
        if (cur == LDN_HOST) ldn_log("hosting (%s service, setup %d, channel %d, up to %d consoles)", g_lsvc, setup + 1, ldn_channel(), max);
        else ldn_log("joined (%s service, channel %d, controller restriction %s) after %d failed tries", g_lsvc,
                     ldn_channel(), g_restrict ? "on" : "off", tries);
        tries = 0;
      }
    }
    if (cur != LDN_OFF && !up && g_err && cur == LDN_HOST) state = "retrying";
    ldn_status_report(cur, state);
    svcSleepThread(cur == LDN_CLIENT && !up ? 300000000ull : 1000000000ull);
  }
}

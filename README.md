# LDN Link

**Laptop-free, router-free local wireless (LDN) for Nintendo Switch homebrew — for games that don't bring their own.**

LDN Link is a small resident module plus an Ultrahand/Tesla overlay that holds a Nintendo
**local-wireless (LDN)** network open in the background. Any LAN game that expects to find peers
on a local network — but doesn't set up its own local wireless — can then play **console to
console with nothing else in the room**: no Wi-Fi access point, no router, no PC hosting a hotspot.

It works **between a Switch 1 and a Switch 2** as well as same-generation, with no shared console
keys, by hosting through the system LDN service and giving both ends a matching
`LocalCommunicationId` of 0.

> Proven on real hardware: a Switch 2 hosting and a Switch 1 joining, with a real LAN game played
> over the link — no laptop, no router.

---

## How it works

A single radio can't be joined to a Wi-Fi access point *and* run local wireless at the same time,
and most "LAN" homebrew games just open a UDP socket and expect a local network to already exist.
LDN Link provides that network:

- A **resident module** opens an LDN network (as **host**) or joins one (as **client**) and simply
  holds it open. It owns the LDN session; your game, in its own process, opens ordinary sockets and
  routes over the link. (Horizon's `nifm`/`gethostid` don't report the LDN interface, but unicast
  and subnet-directed broadcast to the `169.254.x.x` link still route — which is all a LAN game
  needs.)
- An **overlay** (LDN Link) is the front end: pick **Off / Host / Client**, and see this console's
  state, its LDN IP, and the other consoles on the network.

Two control files on the SD card tie them together:

| File | Written by | Meaning |
|------|-----------|---------|
| `sdmc:/ldn-link/role.txt` | the overlay (or you) | `off`, `host`, or `client` |
| `sdmc:/ldn-link/status.txt` | the module | `role`, `state`, `service`, `ip`, `peers`, `peerN=` |

Two keys make cross-generation work:

1. **Host via the system LDN service** (`LdnServiceType_System`) — it skips the per-generation
   authentication challenge that blocks the user service across console generations.
2. **Both ends use `LocalCommunicationId` 0.** A process with no application NACP (a kaiHEN plugin,
   an Atmosphère sysmodule) reports id 0, so host and client always match — no per-title id wall.

> ⚠️ **Never call any `ldn*` function before `ldnInitialize` succeeds.** Doing so crashes the
> resident process while the loader still shows it "running". The shared core gates every LDN call
> behind an initialized flag; keep that invariant if you modify it.

---

## What works

LDN Link just provides the network — each game or app does its own LAN over it. What rides it well:

- **Xbox System Link titles** (via Switch recomp ports). System Link discovers peers by UDP
  broadcast on the local subnet, which is exactly what routes over the link. **Confirmed
  console-to-console with no router or laptop:** Call of Duty (Black Ops II, MW2, Advanced
  Warfare), Halo. Any System Link-capable port is a candidate.
- **Jak X: Combat Racing** (OpenGOAL) — confirmed.
- **Broadcast-based IP LAN in general** is the sweet spot — e.g. RetroArch netplay and the
  Doom/Quake-era ports use the same discovery model (not yet tested, but expected to work).

Per-app caveat: a game that refuses LAN unless it sees a "real" internet/Wi-Fi connection may
ignore the link. Discovery by broadcast or direct IP is what works.

## Repository layout

```
common/ldn_link.h        Shared core: role-driven host/client + status reporting (both consoles)
source/plugin_main.cpp    Switch 2 front end  -> kaiHEN plugin  (ldn-link.nso)
Makefile                  builds the Switch 2 plugin
ldnjoin/                  Switch 1 front end  -> Atmosphère sysmodule (title 0100000000004C44)
overlay/                  LDN Link overlay (one source, builds for both consoles)
```

The Switch 1 and Switch 2 versions share **all** of their logic (`common/ldn_link.h`); only the
thin process wrapper differs (kaiHEN plugin vs. Atmosphère sysmodule).

---

## Building

Requires [devkitPro](https://devkitpro.org/) with the Switch toolchain.

**Switch 2 kaiHEN plugin** — needs libounce and libkaihen (Switch 2 SDK):

```sh
make                     # -> ldn-link.nso
```

**Switch 1 Atmosphère sysmodule:**

```sh
cd ldnjoin && make       # -> ldnjoin.nsp + ldnjoin.npdm
```

**Overlay** (Switch 1 *and* Switch 2) — needs
[libultrahand](https://github.com/ppkantorski/libultrahand) (`nx2-develop` branch) placed at
`overlay/lib/libultrahand` (it is not vendored here):

```sh
cd overlay
git clone -b nx2-develop https://github.com/ppkantorski/libultrahand lib/libultrahand
make                     # Switch 1 overlay (.ovl, ULTR signature)
make ounce dist          # Switch 2 overlay (.ovl, ULTR2 signature)
```

---

## Installing

**Switch 2** (on the microSD/kaiHEN card):

- `kaihen/plugins/ldn-link/ldn-link.nso`
- `switch/.overlays/ldn-link.ovl`  (the `make ounce dist` build)

Hot-reload HEN so kaiHEN starts the plugin, then open it from Ultrahand.

**Switch 1** (Atmosphère):

- `atmosphere/contents/0100000000004C44/exefs.nsp`  ← the built `ldnjoin.nsp`
- `atmosphere/contents/0100000000004C44/flags/boot2.flag`  (empty file; starts it at boot)
- `switch/.overlays/ldn-link.ovl`  (the plain `make` build)

Reboot once so the sysmodule loads.

The module defaults to **off** — nothing starts until you pick a mode in the overlay.

---

## Using it

1. **Disconnect each console from Wi-Fi** (the radio does one thing at a time).
2. Open **LDN Link** on each console.
3. One console → **Host**; the others → **Client**.
4. Watch **Status**: the host shows `hosting` + an IP; a client shows `joined`. **Peers** lists the
   other consoles by IP.
5. Launch your LAN game on both.

Set every console back to **Off** when done to free the radio for normal Wi-Fi.

Either console can host. If the link drops, both sides start over and reconnect by themselves.

**Max consoles** (up to 4 / up to 8, default 8) sets how many consoles the host allows. Only the
host's setting counts. Changing it while hosting reopens the network, and the clients rejoin.

### "This feature can't be used while connected to local play"

The Switch 2 can show this message, which asks whether to disconnect from local play, when two
wireless controllers are connected while LDN Link is on. It comes from the console, not from LDN Link.

**Choose Cancel.** The link and the controllers keep working. Choosing to disconnect closes the
network. Setting Max consoles to 4 does not stop the message.

### Troubleshooting

- **State** shows an error code when a step keeps failing, for example `retrying 0x22cb`.
- `sdmc:/ldn-link/log.txt` lists what happened: roles, channels, joins, and drops.
- A Switch 2 host starts on channel 1. In our tests a Switch 1 could not join it on channel 11, the
  channel the console picked by itself. If nobody joins for 30 seconds, it tries the next setup.

---

## Credits & license

Written by **CL0SSIFY**, with assistance from Claude Code. MIT licensed — see [LICENSE](LICENSE).

The overlay is built on [libultrahand](https://github.com/ppkantorski/libultrahand) /
[Ultrahand-Overlay](https://github.com/ppkantorski/Ultrahand-Overlay) by ppkantorski (GPL), and
loads under [nx-ovlloader](https://github.com/ppkantorski/nx-ovlloader) + a kaiHEN overlay loader.
Those are dependencies, not included here.

Use at your own risk. This is a hobby homebrew tool for hardware you own.

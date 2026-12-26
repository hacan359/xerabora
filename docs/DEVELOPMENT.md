# Development

How to build each part, where it lives in the tree, and what the OPL
fork changes in the network modules.

## Building

**OPL fork** needs the ps2dev toolchain. The simplest route is the same
container the OPL project uses:

```
docker run --rm -v "$PWD":/src -w /src/opl ghcr.io/ps2homebrew/ps2homebrew:main make PADEMU=1 all
```

`make RA_DEBUG=1 all` builds the debug variant: it writes the loader's
module results to `RA/launch.txt` on the share. Inside the game it does
nothing extra.

**PC client** (`client/`) builds on its own, without the OPL fork: it
needs only rcheevos and the headers in `protocol/`. `make` on Linux needs
gcc and libcurl development headers. `make windows` cross-compiles a
static `xerabora.exe` with MinGW-w64 (`gcc-mingw-w64-x86-64` on
Debian/Ubuntu); HTTPS goes through WinHTTP, so the Windows build has no
external dependencies. `make macos` builds one file holding both Mac
architectures, against the libcurl the system ships.

The page is written in `client/ui/src`: a skeleton, one stylesheet per
concern, one script per tab, with Preact, htm, signals and the fonts
vendored in `client/ui/vendor`. `python3 tools/build-page.py` (from `client/`)
assembles `ui/index.html`, embeds it into `src/ui_page.c` and rebuilds
`docs/demo.html`; `--watch` does that on every save. While working on
it, `--ui-file client/ui/index.html` serves the assembled page from disk
without a rebuild of the client.

**Android app** (`android/`) builds the same client sources with the
Android NDK into an APK: `./gradlew assembleDebug` in `android/`, with
JDK 21, the Android SDK and the NDK installed. How it hooks into the
client, and how releases are signed, is in
[`android/DEVELOPMENT.md`](../android/DEVELOPMENT.md).

### Options for development

| Option | What it does |
|---|---|
| `--ui-file PATH` | Serves the page from this file instead of the built-in copy. |
| `--ui-only` | Serves the page and nothing else: no console, no login. |
| `--trace` | Logs every request to the RetroAchievements server and every rcheevos message. |
| `--dry-run` | Logs unlocks and leaderboard entries instead of sending them. |
| `--test-unlock` | Sends the console an unlock notice every 20 s, for runs on the bench. |
| `--survey HASH` | Loads the set of this image hash, prints what its watch list needs with no limit, and exits. |
| `--survey-console N` | The same for every game of console N (PS2 is 21) with at least `--min-ach` achievements, one line each. The last columns: the chains kept, the achievements that cannot unlock, those gained by the order of the chains, and the reasons. |
| `--min-ach N` | The floor for `--survey-console`, 60 by default. |
| `--badge FILE` | Sends an 8 KB 64x64 PSMCT16 badge to the console; the experiment in `PROTOCOL.md`. |
| `--window` | Opens the client in its own window; only in a `make windows-gui` build. |

Both the OPL fork and rcheevos are git submodules. Clone with
`--recurse-submodules`, or run `git submodule update --init --recursive`
after cloning. Building the client needs only `third_party/rcheevos`; the
`opl` submodule is there to build the console loader.

### Tests without a console

`test/ps2` holds tests that run the client against a stand-in
RetroAchievements server and a stand-in console: `ps2_changes.py` and
`ps2_ops.py` build the console side from the OPL source and run it under
`qemu-mipsel`; `ps2_full.py` and `ps2_same.py` send the requests a PS2
sends. Each file's first lines give its arguments. The tests need a
client built with `make TESTS=1`: only that build takes
`XERABORA_TEST_HOST`, the host for rcheevos requests in place of
retroachievements.org.

## Repository layout

| path | contents |
|---|---|
| `client/` | the PC client: the RetroAchievements client, its page (`ui/`), the protocol side |
| `android/` | the same client as an Android app: backends for `http.h` and `sound.h`, the service and the notifications ([`android/README.md`](../android/README.md)) |
| `protocol/` | the wire protocol &mdash; [`PROTOCOL.md`](../protocol/PROTOCOL.md) plus the shared `ra_snap.h` / `ra_watch.h` |
| `opl/` | submodule &rarr; the [OPL+RA fork](https://github.com/hacan359/Open-PS2-Loader/tree/ra), the PS2 agent. RA additions: `src/ra*.c`, `ee_core/src/ra.c`, `ee_core/src/ra_overlay.c`, `modules/network/raudp`, `modules/network/ps2ips-ra`, small changes in `SMSTCPIP` and `smap-ingame`; for a game started from the PC `src/pclaunch.c`, `modules/network/udpfs_*`, `modules/network/raudp_ms` and `modules/iopcore/cdvdman/device-udpfs.c` |
| `third_party/rcheevos` | submodule, rcheevos, unmodified |
| `docs/` | the project page, the usage guide, screenshots |
| `test/ps2/` | tests without a console (above); `client/ORIGIN.txt` names the source |
| `tools/` | development helpers |

## Any hardware, one protocol

The client knows nothing about the PS2. It identifies a game by the hash
an agent sends, asks the RetroAchievements server for the set, derives
the list of memory addresses the set reads, and hands that watch list to
the agent. From then on the agent streams those addresses every frame
and the client runs rcheevos. Unlock notices go the other way.

The whole exchange is a handful of UDP messages, documented in
[`protocol/PROTOCOL.md`](../protocol/PROTOCOL.md). An agent for another
console needs to read that console's memory, compute the RetroAchievements
hash, and speak the protocol. The client does the rest.

## Notes for OPL developers

- `modules/network/ps2ips-ra` is ps2sdk's `ps2ips.irx` with two fixes.
  In `do_recvfrom` the shared RPC buffer was overwritten before the DMA
  destination was read, so UDP receive on the EE never worked. In both
  `do_recv` and `do_recvfrom` the 144-byte `rests_pkt` was DMA'd into
  the EE's 128-byte `_intr_data`, zeroing the socket `close` pointer in
  `libps2ips` right behind it; every socket then leaked and the menu had
  one network operation per boot. The transfer is now capped at 128
  bytes. EE code receiving through `ps2ips` should still use 64-byte
  aligned buffers and lengths that are multiples of 64 (see `src/ranet.c`).
  Both candidates for upstreaming to ps2sdk.
- Non-blocking receive on the menu (netman) lwIP stack: setting the
  socket non-blocking with `fcntl(O_NONBLOCK)` did not take effect on
  hardware; `recvfrom` blocked the EE I/O thread forever when no reply
  came. `src/ranet.c` therefore passes `MSG_DONTWAIT` (value `0x08`, the
  lwIP/IOP value — not the EE `<sys/socket.h>` `0x80`, since the flag is
  forwarded verbatim over RPC to `lwip_recvfrom` on the IOP) on every
  receive, which lwIP honours per call.
- Inside a running game lwIP is idle in both directions: the SMAP receive
  FIFO fills and nobody drains it, and `lwip_sendto()` puts nothing on
  the wire. `raudp` therefore walks the receive descriptors itself and
  sends its replies down the same raw path as the telemetry.
- A game started from the PC runs on another network chain:
  `udpfs_smap`, `udpfs_ministack` and `udpfs_fhi`, adapted from
  Neutrino. lwIP is not loaded there, and `raudp_ms` is `raudp` built
  with `RA_MINISTACK`, which sends and receives through the ministack.
- `modules/network/common/smstcpip.h` declared `lwip_recvfrom` with six
  arguments; the SMSTCPIP implementation takes eight. Fixed here.
- The fork loads the network modules in every game mode, including USB,
  and builds `cdvdman` with `USE_DEV9=1` for the BDM variant.

<p align="center">
  <img src="docs/banner.png" alt="xeRAbora" width="720">
</p>

<p align="center">
  <a href="https://github.com/hacan359/xerabora/releases"><img src="https://img.shields.io/github/v/release/hacan359/xerabora?label=release" alt="Latest release"></a>
  <a href="https://github.com/hacan359/xerabora/actions/workflows/build.yml"><img src="https://github.com/hacan359/xerabora/actions/workflows/build.yml/badge.svg?branch=main" alt="Build"></a>
  <a href="https://github.com/hacan359/xerabora/releases"><img src="https://img.shields.io/github/downloads/hacan359/xerabora/total" alt="Downloads"></a>
  <img src="https://img.shields.io/badge/runs%20on-PS2%20%C2%B7%20Windows%20%C2%B7%20Linux%20%C2%B7%20macOS%20%C2%B7%20Android-555" alt="Runs on PS2, Windows, Linux, macOS, Android">
  <a href="https://discord.gg/JZVNPF7cS2"><img src="https://img.shields.io/badge/Discord-5865F2?logo=discord&logoColor=white" alt="Discord"></a>
  <a href="https://boosty.to/mastermates"><img src="https://img.shields.io/badge/Support-Boosty-F15F2C" alt="Support the project on Boosty"></a>
</p>

<p align="center">
  xeRAbora is free and made in spare time. If you want to support the work:
  <a href="https://boosty.to/mastermates">boosty.to/mastermates</a>
</p>

> **Something does not work?** Read [Before you report a problem](docs/TROUBLESHOOTING.md)
> first: one version everywhere, one client, a clean reset of the PC and
> the console, and the two logs that make a report useful.

# xeRAbora

**RetroAchievements on a real PlayStation 2.** You play on the console
and earn achievements on your RetroAchievements profile: PS2 games
through a patched Open PS2 Loader, PS1 games through POPStarter. The TV
flashes gold on each unlock. No emulator.

<p align="center">
  <img src="docs/screenshots/console.png" alt="LIVE on a PC and a phone while the console plays" width="720">
</p>

## What you get

- Achievements in PS2 games from a USB stick, an internal HDD, an MMCE
  card or the original disc.
- Achievements in PS1 games through POPStarter.
- A client for Windows, Linux, macOS and Android. With the phone app
  you need no PC.
- A live page while you play: progress in each achievement, what to go
  for next, what you can miss, leaderboards.
- Your library and game history from RetroAchievements.
- A clean screen to capture in OBS.
- A gamepad over the network (experimental).
- Games started from the PC: the disc images stay in a folder on your
  computer, and the client sends them to the console (experimental).
- English, Brazilian Portuguese, Spanish and Russian.

The [project page](https://hacan359.github.io/xerabora/) walks through
all of it with pictures.

## What you need

- A PS2 with a network adapter that already runs Open PS2 Loader (FMCB,
  FHDB or similar).
- Your games as `.iso` images, or the original discs. PS1 games as
  `.VCD` images in `POPS/` on a USB stick.
- A computer or an Android phone on the same home network.
- A [RetroAchievements](https://retroachievements.org) account.

## Setup

1. **Download two files** from the [latest release](../../releases/latest):
   `OPL-RA.ELF` for the console and the client for your computer.
2. **On the console,** put `OPL-RA.ELF` where your OPL is and start it
   instead of OPL. It is a full OPL build with the same game list.
3. **On the computer,** run `xerabora`. Its page opens in the browser.
   On the **SETTINGS** tab sign in with your RetroAchievements login and
   password, then paste the Web API key from your RA profile settings.
   You need the login to earn achievements and the key to see your
   library and game history.
4. **On the console,** select a game, press triangle and choose
   **RA: check game support**. Do it once per game, before the first
   start. You get the game's title and its achievement count on screen.
5. **Start the game.** Within 30 seconds you see the console on the
   **LIVE** tab. Each unlock goes to your profile and flashes gold on
   the TV.

Keep `xerabora` running while you play. A game you never checked starts
as plain OPL and earns nothing.

Which client to download:

| Your computer | File |
|---|---|
| Windows | `xerabora.exe` |
| Linux on a PC | `xerabora-linux-x86_64` |
| Linux on a Raspberry Pi 4 or 5 | `xerabora-linux-aarch64` |
| macOS, Intel or Apple Silicon | `xerabora-macos` |
| Android phone, no PC needed | `xerabora-android.apk` ([Android app](android/README.md)) |

On Linux and macOS run `chmod +x` on the file first.

Every menu item and message: [docs/USAGE.md](docs/USAGE.md).

> [!IMPORTANT]
> When the first number of the version changes, for example from 1.x to
> 2.0, update both `OPL-RA.ELF` and the client, then run **RA: check
> game support** again on every game you play.

## Troubleshooting

| What you see | What to do |
|---|---|
| The check at step 4 gets no answer | Choose **RA: test PC connection** in the same menu. If that fails too: keep `xerabora` running, put the computer on the same network as the console, allow inbound UDP 18194 in its firewall. |
| `RetroAchievements does not know this image` | RetroAchievements has no set for this image: a different dump, or a game without a set. The game plays without achievements. |
| The game runs, the **LIVE** tab stays empty | You started a game you never checked. Run **RA: check game support** on it and start it again. |
| Achievements stopped after an update | Run **RA: check game support** again on the game. |

Anything else: [Before you report a problem](docs/TROUBLESHOOTING.md).

## Original discs

Put the disc in the drive and press START for OPL's main menu. Choose
**RA: check disc support**, then **RA: launch disc**. OPL's virtual
memory cards, compatibility patches and cheats do not work with a real
disc. More in [USAGE](docs/USAGE.md#playing-from-the-original-disc).

## The client

One file, nothing to install. You use it as a page in your browser:
LIVE for the game you play now, LIBRARY for every game you have
touched, GAME for one set in full, BOARDS for leaderboards. Open the
same page from a phone on your Wi-Fi, or run the
[Android app](android/README.md) with no PC at all.

<p align="center">
  <img src="docs/screenshots/library.png" alt="LIBRARY: every system, one shelf" width="470">
  <img src="docs/screenshots/phone.png" alt="LIVE on a phone" width="234">
</p>

<p align="center">
  <img src="docs/screenshots/game.png" alt="GAME: one set in full" width="720">
</p>

Tabs, settings, sounds and command-line options:
[docs/CLIENT.md](docs/CLIENT.md).

## For streaming

Press **STREAM** in the header and capture the window in OBS. You get
the game, your count and points, and the achievements, in one of three
looks: COMIC, NEON CLASSIC or 8-BIT.

<p align="center">
  <img src="docs/screenshots/stream.png" alt="STREAM in COMIC as a list" width="400">
  <img src="docs/screenshots/stream-8bit.png" alt="STREAM in 8-BIT as a grid, with an unlock in the corner" width="400">
</p>

## A gamepad over the network (experimental)

Press buttons on the **PAD** tab and the console takes them as a
DualShock 2 in port 1, in OPL's menu and in the game. Use a gamepad
connected to the PC or the phone, the keyboard, or the drawing itself.
Turn it on in OPL first: **Network Settings** → **RA network gamepad
(experimental)** → On, then **Save Changes**. Games started from an SMB
share do not get it. Limits and fixes:
[docs/CLIENT.md](docs/CLIENT.md#a-gamepad-over-the-network-experimental).

<p align="center">
  <img src="docs/screenshots/pad.png" alt="PAD: a DualShock 2 on the page" width="720">
</p>

## Games from the PC (experimental)

Keep your `.iso` images in a folder on the computer and start them
from the client. The client sends the image to the console over the
network cable, and achievements work as usual.

1. In OPL: **Network Settings** → **RA games from the PC
   (experimental)** → On, then **Save Changes**.
2. In the client: **SETTINGS** → **GAMES ON THIS PC**, set the folder.
3. **LIBRARY** → **ON THIS PC** lists the images. With OPL's menu on
   the TV, press **START** on a game.

Limits and fixes:
[docs/CLIENT.md](docs/CLIENT.md#games-from-the-pc-experimental).

## For developers

- Build steps, the repository layout and notes on the OPL fork:
  [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).
- The UDP protocol between the console and the client:
  [protocol/PROTOCOL.md](protocol/PROTOCOL.md). The client knows
  nothing about the PS2, so an agent for another console can speak the
  same protocol.
- What the client's page gets from the client:
  [docs/STATE.md](docs/STATE.md), and every request it sends:
  [docs/API.md](docs/API.md).
- Hardcore, for authors of agents:
  [docs/HARDCORE.md](docs/HARDCORE.md).

## Privacy

The project runs no servers and collects no telemetry. Nothing is sent
to the authors.

- **On your computer.** The client keeps your RetroAchievements user
  name, the login token, the Web API key if you entered one, and
  `xerabora.log` in its folder
  ([where](docs/CLIENT.md#where-the-client-keeps-its-files)). It does
  not save your password. The files stay until you delete them; SIGN OUT
  on SETTINGS removes the token.
- **RetroAchievements.** The client sends your login, the hash of the
  running game, unlocks, leaderboard entries and Rich Presence to
  retroachievements.org, and loads badges and icons from there. The
  RetroAchievements privacy policy covers that data.
- **Discord.** With the DISCORD switch on, the client passes the game
  title and Rich Presence to the Discord app on the same computer. The
  switch is on by default; turn it off on SETTINGS.
- **GitHub.** The ABOUT block on SETTINGS requests the latest release
  number from api.github.com. The request carries no account data.
- **Your network.** The console sends game memory to the client over
  your local network. With OTHER DEVICES on, devices in the same
  network can open the client's page.

## License

The OPL fork keeps OPL's license (Academic Free License 3.0). The PC
client is released under the MIT license. rcheevos is MIT. The fonts
in `client/ui/vendor/fonts` are under the SIL Open Font License 1.1.
The controller drawing on the PAD tab is adapted from a drawing by
Tokyoship, CC BY 3.0 (`client/ui/vendor/LICENSE.pad-art`).

Source of the game patches:
[PCSX2/pcsx2_patches](https://github.com/PCSX2/pcsx2_patches).

Games from the PC use code from
[Neutrino](https://github.com/rickgaiser/neutrino) and
[RiptOPL](https://github.com/NathanNeurotic/RiptOPL) (Academic Free
License 3.0). Thanks to both projects and to
[NULD](https://github.com/danielnuld/nuld).

The RA mark belongs to RetroAchievements and the OPL name to the Open
PS2 Loader project; they appear here to show what this project connects.

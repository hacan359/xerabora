# xeRAbora usage guide

How to earn RetroAchievements on a real PlayStation 2: what to install,
what to press, and what each message on the TV means.

> [!WARNING]
> **Experimental.** A hobby project, not a finished product. Use it at
> your own risk. We test with games on a USB stick and with original
> discs.

## What you need

1. A PS2 that already runs Open PS2 Loader (FMCB, FHDB or similar).
2. A network connection on the PS2: the Network Adapter on a fat
   console, the built-in port on a slim. Set it up once in OPL,
   **Settings → Network Settings**. DHCP is fine.
3. A computer or an Android phone on the same home network.
4. A [RetroAchievements](https://retroachievements.org) account.
5. Your games:
   - PS2 games as `.iso` images on a USB stick, or the original discs.
     We test these two.
   - An internal HDD with an exFAT partition works like the stick for
     one tester.
   - An SD card in an MMCE device works too, see
     [Games on an MMCE device](#games-on-an-mmce-device).
   - PS1 games as `.VCD` images, see
     [PS1 games through POPStarter](#ps1-games-through-popstarter).

A game with achievements does not run from a network share yet. Keep
such games on the stick.

## Achievements in five steps

1. Download `OPL-RA.ELF` and the client from the
   [latest release](https://github.com/hacan359/xerabora/releases/latest).
2. Start `OPL-RA.ELF` on the console instead of OPL.
3. Run `xerabora` on the computer and sign in on the **SETTINGS** tab.
4. On the console, select a game, press △ and choose **RA: check game
   support**. Do it once per game, before the first start.
5. Start the game and play.

Keep `xerabora` running while you play. A game you never checked starts
as plain OPL and earns nothing.

## Installing OPL-RA.ELF

`OPL-RA.ELF` is a full OPL build. Put it where your OPL apps are. On a
USB stick:

```
E:\
├─ conf_apps.cfg
├─ APPS\
│   └─ OPL-RA.ELF
├─ DVD\                   your .iso images
├─ CD\   CFG\   LNG\   THM\   ART\   CHT\   VMC\
```

You can start it two ways:

1. **From FMCB, FHDB or wLaunchELF.** Point it at
   `mass0:/APPS/OPL-RA.ELF`. This way always works.
2. **From the Apps list of your OPL.** Add one line to `conf_apps.cfg`
   in the root of the stick:

   ```
   OPL+RA=mass0:APPS/OPL-RA.ELF
   ```

   On an SMB share the line is `OPL+RA=smb0:APPS\OPL-RA.ELF`. Save the
   file as plain ASCII with CRLF line endings.

If **OPL+RA** does not appear under Apps, your OPL reads its settings
from another device. Start the ELF the first way.

## The menu items

Select a game and press △. You get three new items.

### RA: test PC connection

Use it when you want to know whether the console reaches the client.

| On the TV | What to do |
|---|---|
| `PC client found at 192.168.1.87 xerabora/2.4.0` | Nothing. The connection works. |
| `No PC client answered within 3 seconds` | Start the client. Allow inbound UDP 18194 in the computer's firewall. |
| `The console could not open a network socket` | Check the cable and OPL's Network Settings. |

### RA: check game support

Run it once per game, before you start the game. A game you never
checked starts as plain OPL and earns nothing.

| On the TV | What to do |
|---|---|
| `<game title>: N achievements` | Start the game. |
| `RetroAchievements does not know this image` | Nothing. The game plays without achievements. |
| `The PC is still identifying the image` | Try again in a few seconds. |
| `The PC client did not answer` / `Error 2` | Run **RA: test PC connection**. |
| `The check did not finish` / `Error <n>` | Run the check again. If it fails the same way, report the number. |

You see these messages even when **Notifications** is off in OPL's
settings.

### Game patches

Experimental. Patches for about 4000 games: widescreen 16:9, 60 FPS,
no blur and the like. Open **Game patches** on the game, turn on the
ones you want and start the game. The choice stays with the game.

If a game misbehaves with a patch on, turn the patch off.

## Playing from the original disc

Put the disc in the drive and press START in the game list. OPL's main
menu has two more items.

1. **RA: check disc support.** Run it once per disc. If you see `The
   disc could not be read`, check the disc and the tray and try again.
   A disc the console cannot start from its own browser will not work
   here either.
2. **RA: launch disc.** The game starts and you earn achievements as
   from a stick.

With a real disc you cannot use OPL's virtual memory cards, its
compatibility patches or the power-off button combo. START+SELECT still
leaves the game.

**Experimental.** A disc game that cannot start may freeze the console
on a black screen until you switch the power off. We know one:
Transformers: The Game (`SLUS_216.02`). Shadow of the Colossus ran a
full session from the disc.

## While you play

- Keep the client running. You can restart it in the middle of a game.
- You get each achievement on the client's page, on your profile, and
  as a short gold flash on the TV.
- Some games have more achievements than a real console can follow.
  After the check you see how many of them you cannot earn.

## The client

You use the client as a page in your browser. Sign in on **SETTINGS**
with your RetroAchievements login and password, then paste the Web API
key from your RA profile settings ("Keys"). You need the login to earn
achievements and the key to see your library, leaderboards and profile.

Tabs, settings, sounds and command-line options are in
[CLIENT.md](CLIENT.md).

## Games on an MMCE device

An MMCE device (SD2PSX, MemCard PRO2 and others) sits in the memory
card slot and holds your `.iso` images on its SD card, in the same
folders as a stick: `DVD/` and `CD/`.

Turn it on once in OPL: **Settings → MMCE Settings → MMCE Start Mode:
Auto**, Slot: Auto, then **Save Changes**. Your games appear on the
**MMCE Games** page, and both RA menu items work there.

Videos in a game may stutter from an MMCE device. Achievements do not
depend on it.

## PS1 games through POPStarter

OPL-RA lists PS1 games from `POPS/` on a USB stick next to your PS2
games, marked **PS1**. You earn the achievements of the game's PS1 set.

Put these in `POPS/` on the stick, next to `DVD/` and `CD/`:

- `POPSTARTER.ELF`, krHACKen's POPStarter r13, with its files.
- `POPS.ELF` and `POPS_IOX.PAK`, Sony's emulator. We cannot give them
  to you; find them yourself.
- Each game as `<name>.VCD`. cue2pops makes one from a bin/cue.

Then do as with a PS2 game: **RA: check game support** once, then start
the game. OPL writes `POPS/XX.<name>.ELF` and `POPS/MODULE_9.IRX`; a
`MODULE_9.IRX` of your own gets overwritten.

What differs from a PS2 game:

- Achievements start 25 seconds after the game does.
- You see each achievement on the client's page. The TV does not flash
  under POPStarter yet.

**If your stick is exFAT,** turn on **Settings → PS1 USB drive is
exFAT**. Turn it off again for a FAT32 stick: with the setting on, a
game from a FAT32 stick stalls on its first video. The stick also needs
the BDMAssault files `usbd.irx.usbexfat` and `usbhdfsd.irx.usbexfat` in
`POPS/`.

Not covered: PS1 games on an MMCE device, an APA-formatted HDD or a
share. MX4SIO, iLink and an exFAT HDD go the same way as an exFAT
stick.

## Large sets

With a client and an `OPL-RA.ELF` of the same release, a set has up to
1440 pointer chains instead of 512, addresses built from two memory
values are followed, and a snapshot of more than three packets is sent
every frame as its changed blocks. A game checked with an older release
needs "RA: check game support" once more. An older `OPL-RA.ELF` works
with this client as before, with 512 chains and whole snapshots.

## Games from the PC

With **RA games from the PC (experimental)** on in OPL's **Network
settings**, the client starts a game from a folder of images on the
computer and sends it to the console over the network cable. Steps and
limits: [CLIENT](CLIENT.md#games-from-the-pc-experimental).

## Running from USB only (no share)

You need no network share. Set up **Network Settings** in OPL once so
the console has an address, and keep everything on the stick.

## Console behind a router

If the console and the computer are on different networks, the console
cannot find the client by itself. A PS2 behind a Raspberry Pi that
shares its Wi-Fi is the usual case. Give the console the computer's
address:

1. In OPL open **Settings → Network Settings**.
2. Set **RA client IP** to the computer's address.
3. Press **OK**, then **Save Changes**.
4. Run **RA: test PC connection**.

You need no port forwarding on the router.

## Notes and limits

- A game with achievements does not run from a network share yet: it
  stops loading about a minute in. Games without achievements run from
  a share as before.
- OPL-RA has no cheats and reads no `CHT/` files. Use stock OPL to play
  with cheats.
- If a game breaks with the in-game reset on (items missing, buttons
  dead; Sly Cooper does this), turn on **Mode 6** in the game's
  compatibility settings. You keep the achievements. RESET CONSOLE in
  the client does nothing in that mode.
- Name your images `Title.iso` or `SLUS_123.45.Title.iso`. ZSO and UL
  images and HDL partitions do not work.
- A few games take over the network when started from a disc, and the
  achievements stop. The same games work from a stick.
- In a few games the achievements never start. Report the game.
- Achievements are softcore only.

## Something does not work

See [Before you report a problem](TROUBLESHOOTING.md).

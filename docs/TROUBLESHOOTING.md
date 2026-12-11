# Before you report a problem

Most problems so far came from the setup, not from xeRAbora: an old
`OPL-RA.ELF` left on the stick, two clients running at once, a game
image the achievements were not made for, a game OPL itself cannot run.
Find your case in the table first. If it is not there, do the clean
start below, then write to us with the two logs.

## Common problems

| What you see | What to do |
|---|---|
| **OPL+RA** is not under Apps | Check the line in `conf_apps.cfg` in the root of the stick: `OPL+RA=mass0:APPS/OPL-RA.ELF`, plain ASCII, CRLF line endings. Or start the ELF from FMCB or wLaunchELF. |
| `No PC client answered within 3 seconds` | Start the client. Put the computer on the same network as the console. Allow `xerabora` in the computer's firewall (inbound UDP 18194; on Windows, private networks). |
| The test works, the check gets no answer | Run one client only, see [One client](#2-one-client). |
| `The console could not open a network socket` | Check the cable and OPL's Network settings. |
| `RetroAchievements does not know this image` | Your image is another version or region than the achievements were made for, or the game has none. The game plays without achievements. |
| `The check did not finish` with an error number | Run the check again. If the number repeats, report it. |
| The game runs, the **LIVE** tab stays empty | You never checked this game. Run **RA: check game support** on it and start it again. |
| Achievements stopped after an update | Run **RA: check game support** again on the game. |
| The game stops loading about a minute in | You started it from a network share. Put the image on a USB stick or use the disc. |
| The achievement is on the page, the TV did not flash | Look for `console acknowledged unlock notice` in `xerabora.log`. If the line is missing, check the network. If it is there, tell us the game. |
| "Port busy" on the page | Another copy of the client is running. Press QUIT in its header or end it in Task Manager. |
| Items missing or buttons dead in the game | Turn on **Mode 6** in the game's compatibility settings. |
| The console and the computer are on different networks | Set **RA client IP**, see [USAGE](USAGE.md#console-behind-a-router). |

## A clean start

### 1. One version everywhere

Take `OPL-RA.ELF` and the client from the same release, the
[latest one](https://github.com/hacan359/xerabora/releases/latest).
Delete every older `OPL-RA*.ELF` from the stick and every
`conf_apps.cfg` line that points at one.

After **RA: test PC connection** you see the client's version on the
TV, for example `xerabora/2.4.0`. If it is not the one you installed,
another client answered: go to the next step.

### 2. One client

Run one client on the whole network. A second copy on the same computer
only opens the page of the first, so an open page does not mean the new
version started.

- Windows: Task Manager (Ctrl+Shift+Esc) → Details → end every
  `xerabora.exe`, then start one.
- Linux, macOS: `pkill xerabora`, then start one.
- Android: **Quit** in the notification or on the page, then open the
  app again.

With a computer and a phone both running the client, the console talks
to whichever answered first. Quit one of them.

### 3. Reset the client

Close the client, then delete its folder. You sign in and paste the key
again afterwards.

| | |
|---|---|
| Windows | `%LOCALAPPDATA%\xerabora` (Win+R, paste, Enter) |
| Linux, macOS | `~/.config/xerabora` |
| Android | Settings → Apps → xeRAbora → Storage → Clear data |

Do this whenever you replace a game image with another copy of the same
game: the client remembers the old one.

### 4. Reset the console

On the stick (and on the share, if you use one) open the `RA` folder
and delete everything in it. Then run **RA: check game support** once
more for every game you play.

### 5. Check the image

Use a plain `.iso` in `DVD` or `CD`. ZSO and UL images and HDL
partitions do not work.

## Then test in this order

| Step | If it fails here |
|---|---|
| After **RA: test PC connection** you see the computer's address | Network, firewall, or two clients. See the table above. |
| After **RA: check game support** you see the game and its achievement count | See the table above for the message you got. |
| The game starts on **plain OPL** from the same device | If plain OPL cannot run it, neither can we. Report it to OPL. |
| The game starts on **OPL-RA** and you see it on the LIVE tab | The game hangs on its loading screen: this is ours. Collect the logs below. |
| You earn an achievement and the TV flashes | See "the TV did not flash" in the table above. |

## What to send us

Run the game with `OPL-RA-debug.ELF` from the same release. It plays
the same and writes `launch.txt` into the `RA` folder on the stick or
the share.

Then gather:

- the console: model (`SCPH-xxxxx`), fat or slim, which network
  adapter;
- where the game is: USB stick, internal HDD, MMCE, disc; the image's
  file name;
- the release you installed, and the client's version as you saw it on
  the TV;
- the client: Windows, Linux, macOS or the Android app;
- the game and its serial (`SLUS_xxx.xx`, from the OPL game list);
- what you did, step by step, and what you saw. If the game hangs, how
  many seconds after the start;
- `xerabora.log` from the client's folder (step 3). On Android: the
  Back button → **Send log**;
- `RA\launch.txt` from the stick or the share;
- whether the game runs on plain OPL from the same device.

## Where to write

Open one issue per game or per problem in the
[tracker](https://github.com/hacan359/xerabora/issues). Put the game
and its serial in the title, write what happened and what you expected,
and attach the two logs as files. For a quick question there is the
[Discord](https://discord.gg/JZVNPF7cS2).

Known limits are in [USAGE](USAGE.md#notes-and-limits).

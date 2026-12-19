# The xeRAbora client

What you find on each tab and how to set the client up for a phone, a
stream or the network gamepad. Setup is in the
[README](../README.md#setup), the console side in [USAGE](USAGE.md).

## The basics

- The client is one file. You install nothing.
- You use it as a page in your browser. On Windows a double click opens
  the page.
- Sign in on **SETTINGS** with your RetroAchievements login and
  password, and paste the Web API key from your RA profile settings.
  You need the login to earn achievements and the key to see your
  library, leaderboards and profile.
- Keep one page open while you play. The client closes about 15 seconds
  after you close its last page. The red **QUIT** in the header closes
  it at once.
- Run one copy at a time. A second start opens the page of the first.

<p align="center">
  <img src="screenshots/library.png" alt="LIBRARY: every system, one shelf" width="470">
  <img src="screenshots/phone.png" alt="LIVE on a phone" width="234">
</p>

## The tabs

| Tab | What you find there |
|---|---|
| **LIVE** | The game you play now: your achievements and points, progress inside an achievement ("3 of 10"), what to go for next, what you can miss, live leaderboards. |
| **LIBRARY** | Every game you have played on RetroAchievements, up to 500, with your progress in each. **ON THIS PC** lists the disc images in your games folder. |
| **GAME** | One game's achievements in full: points, rarity, the date you earned each one, other players' comments. |
| **BOARDS** | A game's leaderboards with the top entry and your own. |
| **PAD** | The network gamepad, see below. |
| **SETTINGS** | Your account, the Web API key, the look, and the switches: **OTHER DEVICES** opens the page to your Wi-Fi, **UNLOCK ON THE TV** shows unlocks on the TV. Turn that one off if the gold flash breaks the picture in a game. |

On LIVE and GAME you can filter the achievements (locked, unlocked,
missable, progression) and sort them (the author's order, the usual
path through the game, the time other players took, rarity). Press
**FILTER** to open the choices. **LIST** and **GRID** switch between
rows with text and badges alone. GAME has a third, **COMIC**: one panel
per achievement, the badge as a drawing, the title as its caption, the
points in the corner.

The language menu is in the header: English, Brazilian Portuguese,
Spanish and Russian. Each browser remembers its own choice.

<p align="center">
  <img src="screenshots/game.png" alt="GAME: one set in full" width="720">
</p>

## Without a console

Flip the switch at the top of LIVE from **CONSOLE** to **EMULATOR**,
and LIVE follows your RetroAchievements account. Start a game on any
emulator with RetroAchievements turned on, and within half a minute you
see that game, your new achievements and what to go for next. Progress
inside an achievement and live leaderboards need the PS2.

<p align="center">
  <img src="screenshots/follow.png" alt="LIVE, following: the game your account is in on an emulator" width="720">
</p>

## On a phone or a second screen

Turn on **OTHER DEVICES** on SETTINGS. You get an address such as
`http://192.168.1.5:18280/`. Open it on any phone, tablet or computer
on the same Wi-Fi. Up to four pages can watch at once.

From another device you see everything. You can sign in, change the
switches and quit only on the computer that runs the client.

On Windows, allow `xerabora.exe` in the firewall when it asks (private
networks).

To run the client on the phone itself, with no computer, install the
[Android app](../android/README.md).

## For streaming

Press **STREAM** in the header. You get one clean screen: the game,
your count and points, and the achievements. Capture that window in
OBS or keep it on a second monitor. **BACK TO TABS** returns.

Pick the look on SETTINGS: COMIC, NEON CLASSIC or 8-BIT.

<p align="center">
  <img src="screenshots/stream.png" alt="STREAM in COMIC as a list" width="400">
  <img src="screenshots/stream-8bit.png" alt="STREAM in 8-BIT as a grid, with an unlock in the corner" width="400">
</p>

For a layout of your own, start the client with `--obs DIR`. It writes
text labels and a `data.json` into that folder.

## A gamepad over the network (experimental)

Press buttons on the **PAD** tab and the console takes them as a
DualShock 2 in port 1, in OPL's menu and in the game. The picture stays
on the TV.

Turn it on in OPL first: **Network Settings** → **RA network gamepad
(experimental)** → On, then **Save Changes**.

<p align="center">
  <img src="screenshots/pad.png" alt="PAD: a DualShock 2 on the page" width="720">
</p>

- **How to press.** Use a gamepad connected to the computer or the
  phone (press any button on it first), the keyboard, or the drawing
  itself with a mouse or a finger.
- **No login needed.** The game does not need achievements either.
- **Your own pad keeps working.** Three seconds after you close the
  tab, the pad in port 1 works again. A game may show its "no
  controller" screen for a moment.
- **From a phone.** Open the page from the phone or run the Android
  app.
- **Keep the tab in front.** A hidden tab stops sending.

What does not work:

- games started from an SMB share;
- rumble;
- fast games over Wi-Fi feel the delay of your network.

If nothing happens when you press:

- Look at the line above the drawing. If the client has not found the
  console, check the switch in OPL.
- If it has, open the game's Pad Emulator settings in OPL. Turn off a
  USB or Bluetooth mode on port 1.

## Games from the PC (experimental)

The client serves a folder of PS2 disc images to the console, and you
start a game from the page. The image goes to the console over the
network instead of from a USB stick.

1. In OPL: **Network Settings** → **RA games from the PC
   (experimental)** → On, then **Save Changes**. The console needs a
   network cable; the computer can be on Wi-Fi.
2. On **SETTINGS**, under **GAMES ON THIS PC**, set the folder with
   your `.iso` images. The client hashes each image once and matches it
   to its RetroAchievements game. No Web API key is needed for that.
3. Open **LIBRARY** and press **ON THIS PC**. A game found
   on RetroAchievements shows its cover.
4. Leave OPL's menu on the TV and press **START** on a game. The same
   button is on the game's own page.

**START** is grey while the console is not in OPL's menu: it is off,
a game is running, or the setting in OPL is off.

On Windows, allow `xerabora.exe` in the firewall when Windows shows the prompt
(private networks). The console finds the client by broadcast on UDP
port 62966. Any device on your network can get the files in that
folder while the client runs.

The folder and **START** work on the computer that runs the client,
not from another device's page.

What does not work:

- images other than `.iso`;
- the game's own settings from OPL: virtual memory cards,
  compatibility modes and the video mode selector do not apply to a
  game started this way;
- an image not found on RetroAchievements starts and earns nothing;
- one console at a time.

`--games DIR` sets the folder from the command line.

## Sounds

You hear a sound when the console connects, when it goes silent for
five seconds, and on each achievement. `--no-sound` turns them off. To
use your own, put `connect.wav`, `disconnect.wav` or `achievement.wav`
into the `sounds` folder inside the client's folder.

## Where the client keeps its files

| | |
|---|---|
| Windows | `%LOCALAPPDATA%\xerabora` |
| Linux, macOS | `~/.config/xerabora` |

You find your saved login, the key and `xerabora.log` there. The client
does not save your password. The `games` file there, with the image
hash of each game you checked, is deprecated and goes away in the next
major version.

## macOS: the first start

macOS blocks a downloaded file on its first start. Open it once from
Finder's right-click menu, or run
`xattr -dr com.apple.quarantine xerabora-macos`.

## Command-line options

| Option | What it does |
|---|---|
| `--console` | Opens a console window with the log (Windows). |
| `--no-sound` | Turns the sounds off. |
| `--port N` | Uses another UDP port instead of 18194. |
| `--ui-port N` | Serves the page on another port instead of 18280. |
| `--no-ui` | Runs without the page. |
| `--server` | Keeps the client running with no page open, for a home server. |
| `--bind 0.0.0.0` | Opens the page to the network for this run, for a computer with no browser. `0.0.0.0` means every network; one address of the computer limits it to that one. |
| `--user NAME` | Signs in as NAME and saves the login. The password comes from `--password`, the `XERABORA_PASSWORD` variable or a prompt. |
| `--password PASS` | The password for `--user`. Other programs on the computer can see it; in a script use `XERABORA_PASSWORD`. |
| `--obs DIR` | Writes labels and `data.json` for OBS. |
| `--games DIR` | Serves the disc images in this folder to the console and saves the folder for the next starts. |
| `--game SERIAL=HASH` | Deprecated, goes away in the next major version. The console sends the image hash itself. |

These do one thing and exit:

| Option | What it does |
|---|---|
| `--api-key KEY` | Saves the Web API key. |
| `--logout` | Deletes the saved login. |
| `--library` | Prints your library from the Web API. |
| `--recent` | Prints your recent unlocks. |
| `--achievements ID` | Prints the achievements of game ID. |
| `--leaderboards ID` | Prints the leaderboards of game ID. |
| `--hashes ID` | Prints the image hashes RetroAchievements lists for game ID. |
| `--help` | Prints every option. |

On a computer with no browser, sign in once and save the key, then
start the client with the page open to the network:

```
xerabora --api-key KEY
xerabora --user NAME --bind 0.0.0.0 --server
```

Options for working on the client are in
[DEVELOPMENT](DEVELOPMENT.md#options-for-development).

`#tab=live`, `#lang=es` or `#theme=8bit` at the end of the page address
opens one window on that tab, in that language or in that look.

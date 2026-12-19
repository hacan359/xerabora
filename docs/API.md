# The client's HTTP requests

The client's page gets everything from the client over HTTP. A script
or a test can send the same requests. This page lists all of them.

    http://127.0.0.1:18280

The port is 18280 or one of the next four when it is taken; the log
names it. `--ui-port` sets another one.

- A `POST` body is a form: `key=value&key=value`.
- Every answer is JSON, UTF-8, except the page itself and `/events`.
- `{"ok":true}` means the client took the request. A request that
  fails answers `{"ok":false,"error":"..."}`.
- An unknown request answers `404`.

A release may change a request; the release notes name the change.

## Who may send what

The client answers on the same computer only. With OTHER DEVICES on,
or with `--bind`, it answers in the network too. From another device
every `GET` and `POST /pad` work; every other `POST` answers `403`:
settings, starts and quitting stay on the computer that runs the
client.

## State

| request | answer |
|---|---|
| `GET /state` | the console, the game, its achievements and the switches, described in [STATE](STATE.md) |
| `GET /events` | the same as a stream of server-sent events, below |

`/events` sends one `data:` line per event. A full `/state` object
comes once a second and after every change of layout. Between those,
one small object per snapshot carries the numbers that move:
`"delta":1`, `console` with `frames`, `gaps`, `dupes`, `torn`,
`seconds` and `hw`, and `live`, a list of `id`, `m` (progress as
text) and `p` (percent) for each achievement with progress. Four
streams at most are open at once.

## The console

| request | body | does | answer |
|---|---|---|---|
| `POST /reset` | | sends `RAR1`: the console leaves the game for OPL's menu | `ok` false when the client has no console address yet |
| `POST /pad` | `seq`, `b`, optional `lx` `ly` `rx` `ry` | sends one gamepad state, `RAJ1` | `ok`, and `sent` false when the client has no console address yet |

`/pad` fields are decimal. `b` is the sum of the bits of the pressed
buttons, in the order of [the protocol](../protocol/PROTOCOL.md#gamepad):
select 1, L3 2, R3 4, start 8, up 16, right 32, down 64, left 128, L2
256, R2 512, L1 1024, R1 2048, triangle 4096, circle 8192, cross
16384, square 32768. The sticks run 0 to 255, 128 at rest, which is
also the default. A new state takes a new `seq`.

One request sends one datagram. The console releases every button
500 ms after the last state, so a button held longer needs the same
request, with the same `seq`, at least every 250 ms. The page does
that itself.

## Games from the PC

| request | body | does |
|---|---|---|
| `GET /games` | | the images in the games folder, below |
| `POST /games/launch` | `rel` | starts the image on the console |
| `POST /games/dir` | `dir` | sets the games folder and saves it |
| `POST /games/rescan` | | scans the folder again |

`/games` answers:

| field | meaning |
|---|---|
| `dir` | the folder |
| `scanning` | true while the client hashes new images |
| `note` | a line for the page: how many images, how many of them have a RetroAchievements game |
| `ready` | true while the console sits in OPL's menu: a `RAM1` came in the last 6 s |
| `waiting` | true from a launch until the console answers, 20 s at most |
| `answer` | the last launch's outcome: the console's `RAL2` line, or `the console did not answer` |
| `games` | one object per image: `rel` (the path inside the folder), `serial`, `hash`, `id` (the RetroAchievements game, 0 for none), `title`, `icon`, `size` (bytes, as a string), `dvd`, `layers` |

`/games/launch` answers `ok` false with one of these errors:

- `no such image in the games folder`: no image has that `rel`, or the
  client found no boot file in it;
- `the console is not in the OPL menu`: `ready` is false;
- `the image could not be opened`.

`ok` true means the launch went out. Whether the console started the
game shows in `answer` and then in `/state`. The console sends nothing
for the first 30 s of a game.

## Switches

Each takes `on=1` or `on=0` and saves the choice, except TEST MODE,
which holds until the client exits.

| request | the switch on SETTINGS |
|---|---|
| `POST /lan` | OTHER DEVICES |
| `POST /notice` | UNLOCK ON THE TV |
| `POST /discord` | DISCORD |
| `POST /follow` | EMULATOR on LIVE |
| `POST /hardcore` | HARDCORE; also sends `RAR1`, so the running game ends |
| `POST /diag` | TEST MODE |

`POST /diag/save` writes a report of the tracked game into the folder
`diag.dir` in `/state` names, and answers its `path`.

## Account

| request | body | does |
|---|---|---|
| `POST /login` | `user`, `password` | signs in and saves the login token |
| `POST /logout` | | signs out and deletes the token |
| `POST /apikey` | `key` | saves the Web API key |
| `POST /quit` | | closes the client |

## RetroAchievements data

The page's tabs get the RetroAchievements Web API through the client,
which keeps the answers for a while. They need the Web API key.

| request | tab |
|---|---|
| `GET /profile` | the account |
| `GET /library` | LIBRARY |
| `GET /game?id=N` | GAME |
| `GET /boards?id=N` | BOARDS |
| `GET /comments?id=N` | the comments on GAME |

## For tests

The page does not send these two.

| request | body | does |
|---|---|---|
| `POST /udpfs/window` | `n`, 1 to 60 | sets how many packets of a game from the PC go out ahead of the console's last confirmation, until the client exits; answers the `window` in use. Without `n` it only answers. |
| `POST /udpfs/flush` | | writes the transfer counters of games from the PC into the log within a second |

The variable `XERABORA_UDPFS_WINDOW` sets the same window at start. The
default is 8.

`GET /`, `/index` and `/stream` serve the page.

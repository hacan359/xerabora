# GET /state

Everything on the client's page comes from one request:

    GET http://127.0.0.1:18280/state

The answer is one JSON object, UTF-8, built at the moment of the
request. The port is 18280, or the next free one; the client's log
names it. The address answers on the same computer only. With OTHER
DEVICES on, it also answers in the local network. The other requests
are in [API](API.md).

## The object

| key | what it holds |
|---|---|
| `version` | the client's version, a string |
| `login` | the RetroAchievements account |
| `console` | the link to the console |
| `game` | the game on LIVE and its achievements |
| `unlocks` | the unlocks of this run of the client, newest first, 16 at most |
| `follow` | the EMULATOR mode: the account's play taken from the Web API |
| `hardcore`, `lan`, `notice`, `discord`, `diag` | the switches on SETTINGS |

## login

| field | type | meaning |
|---|---|---|
| `ok` | bool | signed in |
| `webapi` | bool | a Web API key is saved |
| `user` | string | the user name |

## console

| field | type | meaning |
|---|---|---|
| `connected` | bool | snapshots are arriving |
| `ip` | string | the console's address |
| `status` | string | see below |
| `packets` | number | datagrams received |
| `frames` | number | complete snapshots |
| `gaps` | number | snapshots the console skipped |
| `dupes` | number | repeated snapshots |
| `torn` | number | incomplete snapshots |
| `watch` | object | `parts`, `bytes`, `addresses` of the watch list |
| `seconds` | number | length of the session |
| `hw` | object | the console's own link counters from the packet header |

`status` is one of:

| value | when |
|---|---|
| `active` | the set of the running game is loaded |
| `identifying` | the set is being loaded |
| `telemetry-only` | snapshots arrive, the set did not load |
| `no-hash` | the client has no image hash for the running serial |
| `stale` | the console's watch list does not match the loaded set |

`hw` fields: `send_us`, `send_max_us` (last and longest send,
microseconds), `send_fail`, `send_deferred`, `send_err`, `ee_skipped`,
`console_torn`, `ee_share` (the share of a frame spent copying memory, percent),
`rxq`, `rxq_max` (receive queue depth, last and highest), `link`
(speed and duplex, such as `100F`).

## game

| field | type | meaning |
|---|---|---|
| `id` | number | the RetroAchievements game id, 0 with no game |
| `serial` | string | the running game's serial; empty when the loaded set is not the running game |
| `hash` | string | the image hash of the loaded set |
| `title` | string | the game's title |
| `checked_only` | 0 or 1 | 1: the set was loaded by a check from the menu, the game is not running |
| `rp` | string | the Rich Presence line; empty unless the game is running |
| `achievements` | array | see below |
| `subsets` | array | `id`, `title`, `badge`, `achievements` (a count) for each subset |
| `tracking` | array | `id`, `title`, `value` for each leaderboard being tracked now |

In the EMULATOR mode `game` carries `console`, `icon` and
`"source":"web"` instead of `checked_only`, `rp` and `subsets`;
`serial` and `hash` are empty and `tracking` is empty.

### achievements

One object per achievement of the core set. Entries the server adds
with an id of 101000001 and above are left out.

| field | type | meaning |
|---|---|---|
| `id` | number | the achievement id |
| `title` | string | |
| `description` | string | |
| `badge` | string | the badge name; the image is `https://media.retroachievements.org/Badge/<badge>.png` |
| `measured` | string | progress as text, such as `6/6`; empty when there is none |
| `earned` | string | the unlock time, `YYYY-MM-DD HH:MM:SS` in UTC; empty while locked |
| `percent` | number | the same progress, 0 to 100 |
| `points` | number | |
| `state` | number | 0 inactive, 1 active, 2 unlocked, 3 disabled |
| `type` | number | 0 standard, 1 missable, 2 progression, 3 win condition |
| `bucket` | number | the group rcheevos puts it in: 1 locked, 2 unlocked, 3 unsupported, 4 unofficial, 5 recently unlocked, 6 active challenge, 7 almost there, 8 not synced |
| `subset` | number | the subset id, 0 for the core set |
| `mode` | number | where it is unlocked: bit 1 softcore, bit 2 hardcore |

## unlocks

| field | type | meaning |
|---|---|---|
| `id` | number | the achievement id |
| `title` | string | |
| `badge` | string | the badge name |
| `points` | number | |
| `ago` | number | seconds since the unlock |

## follow

`on` (the switch), `active` (it is the source of LIVE now), `game_id`,
`rp`, `rp_date`, `online`, `rp_ago`, `since`, `polled_ago`, `failures`,
and `session`: the unlocks seen while following, each with `id`,
`title`, `badge`, `points`, `hardcore`, `ago`.

## The switches

| key | fields |
|---|---|
| `hardcore` | `available` (the build has a key), `on` (the switch), `active` (the mode is on for the running game), `why` (the reason it is not: `build`, `off`, `console`, `mods`, or empty) |
| `lan` | `on`, `url` (the page's address in the network) |
| `notice` | `on` |
| `discord` | `available`, `on` |
| `diag` | `test` (TEST MODE), `dir` (the folder for reports) |

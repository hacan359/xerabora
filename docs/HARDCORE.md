# Hardcore

xeRAbora lets an agent implement the RetroAchievements hardcore mode.
This page is the concept and the conditions. The packets are in
[protocol/PROTOCOL.md](../protocol/PROTOCOL.md).

## Who does what

- **The agent** runs the game on the console. It keeps the hardcore
  rules there and reports what it applies to the game.
- **xeRAbora** is the transport. The client takes memory from the
  agent, evaluates the set with rcheevos and sends the unlocks to
  RetroAchievements. It checks that the agent holds a key the client
  has.

Compliance with the RetroAchievements hardcore requirements is the
responsibility of the agent's author: what the agent allows on the
console, and the approval of the agent by RetroAchievements.

## Conditions

1. **The key is not public.** It is not in the agent's source or
   repository. It enters the agent when its release is built.
2. **A new agent is added in the client.** The project adds a pair to
   the client: the agent's name and a secret. The author of the agent
   gets the secret privately.
3. **The agent reports `mods` as they are.** Any bit set keeps hardcore
   off for that game.

## How an agent is validated

The key is `<name>:<secret>`, letters and digits. The agent sends

    console -> PC   RAI1 <serial> <hash> <mods> <proof> <version>

once a second while a game runs.

| field | value |
|---|---|
| `mods` | two hex digits, a bit per thing that changes the game: `01` memory patches, `02` a forced video mode |
| `version` | the agent's version: semantic, a short commit hash may follow, such as `1.4.0` or `1.4.0-3f9c2ab`; 24 characters at most |
| `proof` | md5, 32 hex digits, of `<name>:<secret>:<serial>:<hash>:<mods>:<version>` |

The client computes the same md5 from the pair it holds. A match
means: the agent carries that secret, it runs this image, and `mods`
and `version` are what the agent reported. A proof made for one game,
one `mods` value or one version does not fit another. The secret does not travel over the
network.

## What RetroAchievements gets

The name from the matched pair and the agent's version go into the
client's User-Agent as the third word:

    xerabora/<client version> (<system>) <name>/<agent version>

| agent | User-Agent, the names are examples |
|---|---|
| a loader on a PlayStation 2 | `xerabora/2.5.0 (Windows) PS2loader/1.4.0` |
| a plugin on a PSP | `xerabora/2.5.0 (Windows) PSPplugin/0.5.1-3f9c2ab` |
| any agent without a key | `xerabora/2.5.0 (Windows) unofficial` |

## When hardcore is on

All four hold:

1. The client is a release build: it carries the pairs.
2. HARDCORE on SETTINGS is on. A build without a pair has no such
   switch.
3. The agent's `RAI1` carries a proof that matches a pair.
4. `mods` in that `RAI1` is `00`.

`/state` shows the result under `hardcore`: `available`, `on`, `active`
and `why`, the reason it is not active: `build` (no pair), `off` (the
switch), `console` (no proof, or no pair matches it), `mods`.

## What the client does

- Sets the mode before a set loads and again at the first `RAI1` of a
  game. A game can run in softcore for up to a second; when hardcore
  turns on, the achievements of the game start over.
- Sends `RAR1` when HARDCORE is switched: the game ends and the console
  returns to the agent's menu.
- Sends no patches while HARDCORE is on: the answer is
  `RAW1 OK 0 HARDCORE`.
- Submits leaderboard entries, as rcheevos does in hardcore.

## Status

- The client carries one pair today, for the project's own OPL agent.
  More than one pair is not built yet.
- The agent's version is not sent yet: `RAI1` ends at `proof`, the
  proof leaves the version out, and the third word is the name alone.
- RetroAchievements has not approved that pair. Until it does, the
  server adds an "Unknown Emulator" warning to every set and counts
  each unlock as softcore, whatever mode the client is in.
- To add an agent, open an issue in this repository.

# Wire protocol

The protocol between a console-side agent and the PC client. It carries
two things: a request/response exchange that identifies the running game
and hands the console a watch list, and a one-way stream of memory
snapshots the client feeds to rcheevos.

Everything runs over UDP. Text requests are ASCII; snapshot values are
raw bytes. The default port is 18194.

The design splits cleanly in two. The client and rcheevos are
console-agnostic: the client identifies a game from its hash (the RA
server resolves which console and title it is), derives the watch list
from the achievement set, reassembles snapshots, and unlocks
achievements. Everything console-specific lives in the agent: it reads
that console's memory, computes the RA image hash for that console, and
streams snapshots. Porting to another console means writing a new agent
that speaks this protocol, not changing the client.

`ra_snap.h` and `ra_watch.h` in this directory define the binary
structures. Both sides keep a matching copy; this document is the
contract.

## Addressing and NAT

Each request from the console includes the console's own IP and port.
The client replies to that address. This matters when the client runs
behind NAT (a container), where the source address is rewritten and a
reply sent back to it would not reach the console.

When the source differs from the address in the request, the client
replies to the source as well. A console behind a NAT router names a
private address the client cannot reach; the router's address and port
in the source lead back to it. Unlock notices and resets go to the
address of the console's latest telemetry, which through such a router
is the router's.

## Padding

Replies are padded to a multiple of 64 bytes and to at least 128 bytes.
A receiver that assembles datagrams through a DMA path (as the reference
PS2 agent does) can lose short or unaligned tails; padding keeps every
reply on the reliable path. One watch-list chunk is 896 bytes, which
with header and padding stays under a 960-byte receive ceiling.

## Discovery

    console -> PC   RAP1 <console-ip> <port>
    PC -> console   RAO1 OK <client>/<version> [changes]

The console broadcasts `RAP1`; a listening client answers with its name
and version. Used to confirm the link. A client that ends the answer
with ` changes` takes `RA1D` (see "Changes only"); an agent without
that support ignores the word.

A broadcast does not cross a router. A console that knows the client's
address (the PS2 agent takes it from its network settings) sends every
request there as well, by unicast. On a direct link the client may then
see the same request twice and answers each one.

## Identify a game

    console -> PC   RAQ1 <hash> <serial> <console-ip> <port> [<checksum> [<kinds> [<chains> [<ops>]]]]
    PC -> console   RAA1 OK <bytes> <chunks> [<achievements> <title>]
                    RAA1 WAIT
                    RAA1 NO

`hash` is the RA image hash the agent computed. `checksum`, eight hex
digits, is optional: all 32-bit words of the boot executable XORed.
`kinds`, hex, is a bit per kind of patch the agent wants attached (see
"Memory patches"); an agent that sends none gets none. `chains` is the
number of chain nodes the agent follows; without it the client sends a
list of 512 at most, since an agent drops all nodes of a longer one.
`ops` is 1 when the agent computes operation nodes (see "Fetch the watch
list"). The client sends the hash to the RA server:

- `RAA1 OK <bytes> <chunks>` — the game is known and its watch list is
  ready, `bytes` long, split into `chunks`. Newer clients append the
  achievement count and title as extra fields; older agents ignore them.
- `RAA1 WAIT` — the client is still asking the server. The console
  retries.
- `RAA1 NO` — the server does not know the image.

## Fetch the watch list

    console -> PC   RAG1 <hash> <index> <console-ip> <port>
    PC -> console   RAC1 <index> <length> <raw bytes>

The console requests each chunk by index until it has all `chunks`. Each
`RAC1` carries `length` raw bytes of the watch-list file after the text
header.

The watch-list file is a small header (`struct ra_watch_file`) followed
by `count` 32-bit entries. Each entry packs an address and a read size:

    address = entry & 0x0FFFFFFF        (low 28 bits, up to 256 MB)
    size    = entry >> 28               (high 4 bits)

The client builds this list from the game's achievement set, so the
agent never needs to know which addresses matter.

After the entries the file may carry a tail of chain nodes: a
`struct ra_node_file` header with the magic `RAN2` and a count, then
that many `struct ra_node`, three words each. A node names a parent,
the bits of the parent it uses, a scale, a static offset and a read
size:

    address = ((parent >> shift) & mask(width)) * scale + offset

in 32-bit arithmetic. A pointer step is shift 0, width 0 (the whole
value) and scale 1; a table lookup scales an index by the element
size. The parent is either an entry or an earlier node, and nodes come
in dependency order, so one pass resolves a chain of any depth. An
agent that does not know the magic stops after `count` entries and
sends direct values only. Before 1.2.0 the tail was `RANL` with
two-word nodes, parent plus offset; a 1.2.0 agent and client do not
read it.

The file ends with the image hash the list was built for: a
`struct ra_hash_file`, the magic `RAH1` and 32 hex digits. The agent
keeps it with the list and names it while the game runs (see "Which
game is running"). A list without it still works; the client then needs
its own record of the game's hash.

An agent that reads the tail resolves every chain in the same frame it
takes the snapshot, and appends an (address, value) pair per node after
the direct values. An address of 0 means the chain led outside memory
that frame. The `bytes` field in the file header counts the direct
values only; the snapshot header carries the full length, which is how
the client tells which kind of agent it is talking to.

### Operation nodes

An address can come from two memory values: a table's base plus an index
times an element size held in memory, a division, a remainder, an xor.
Two nodes carry that. The first has bit 28 set and the operation in its
top three bits (0 add, 1 multiply, 2 divide, 3 remainder, 4 and, 5 xor);
its own fields give the term A. The second has bit 29 set and gives the
term B the same way, or with bit 30 its offset alone. The first node's
value is `A op B` in 32 bits, 0 for a division by 0. Neither node loads
memory, and each still has its pair in a snapshot, address 0 and the
value. A list with such nodes starts its nodes with `RAN3` in place of
`RAN2`; it goes only to an agent whose `RAQ1` had `ops` set.

## Fetch the achievement set

Optional. The client sends the achievement set of an identified game.

    console -> PC   RAD1 <hash> <index> <console-ip> <port>
    PC -> console   RAE1 <index> <length> <total> <raw bytes>

`hash` is the one `RAA1 OK` answered for. `total` is the size of the
set in bytes, `length` the bytes in this chunk, 896 at most. The client
sends nothing when it holds no set for that hash.

The set is the RetroAchievements server's answer to the game-data
request, JSON, byte for byte: titles, descriptions, points, badge names
and the `MemAddr` definition of every achievement and leaderboard, and
the entries the server adds itself (a warning to the player has an ID
above 101000000). It holds nothing about the player. It stays on the
player's device and is not published.

## Memory patches

After the hash the file may carry one more tail: a
`struct ra_patch_file` with the magic `RAX1` and a word that holds the
count of entries in its low 16 bits and a bit per kind of patch in its
high 16, then that many `struct ra_patch`, two words each. They are
writes the agent repeats into the game's memory every frame.

The client keeps the patches, grouped into kinds numbered 0 to 15
(widescreen, frame rate and the like). The agent asks which kinds
exist for an executable and names the ones it wants in `RAQ1`:

    console -> PC   RAW1 <serial> <checksum> <console-ip> <port>
    PC -> console   RAW1 OK <n>
                    <kind> <entries> <name>        (n lines)

The lines are separated by `\n`; `name` runs to the end of its line
and is what the agent shows the user. With hardcore switched on the
client sends no patches and the first line is `RAW1 OK 0 HARDCORE`. When the client attaches
patches, the title in `RAA1 OK` ends in ` [patch]`. The kinds a stored
list carries are the agent's record of the user's choice: the
reference agent sends them again with every `RAQ1` for that game.

    w     = operation << 28 | flags | address      (address: low 25 bits)
    value = what to write, or the condition

| operation | meaning |
|---|---|
| 0, 1, 2 | write the low 8, 16 or all 32 bits of `value`, if memory holds something else |
| 3 | compare; when the comparison fails, skip the next entries that carry the `EXT` flag |

Flags: `ONCE` (`0x08000000`), write on the first pass only; `EXT`
(`0x04000000`), a failed condition can skip this entry. A condition's
`value` is the count of entries to skip (top byte, 0 means 1), the
comparison (bits 20-23: equal, not equal, less, greater, no common
bits, common bits), the width (bit 16: 0 for 16 bits, 1 for 8) and the
16 bits to compare with.

An agent that does not know the magic stops at the hash. The reference
PS2 agent takes a list only when every write lands between `0x100000`
and the end of RAM, and reports in each telemetry header, field `w`,
zero for no list or the number of writes made plus one.

## Telemetry

    console -> PC   RA15 <text header> <raw values>

While the game runs, the agent sends snapshots, several UDP packets per
snapshot. Each packet has a fixed-width text header and a block of raw
values. The values follow watch-list order, so addresses are not sent
again.

The header is `RA15`, then `label=value` fields separated by single
spaces, then one space and the values. A value is decimal, padded
with zeros to its width, except `err`, `lk` and `id` below. The reference agent sends:

    RA15 seq=000000 sz=0000 us=00000 mx=00000 rxq=000 fail=000000 err=+000
    sk=000000 lk=0000 sq=000000 ds=000000 bad=0000 n=0000 vb=0000 pt=0
    np=0 rc=0000000 fc=0000000 w=0000 id=SLUS_210.65~~~~ <values>

on one line. The client needs six fields to assemble a snapshot:

| field | width | meaning |
|---|---|---|
| `sq` | 6 | snapshot number; every packet of a snapshot carries the same one |
| `n` | 4 | entries in the watch list; a count other than the client's means the lists differ |
| `vb` | 4 | value bytes in this packet; 0 means the agent holds no watch list |
| `pt` | 1 | this packet's part, from 0 |
| `np` | 1 | parts in the snapshot |
| `id` | 15 | the game serial, padded with `~`; always the last field |

The values start at the offset of ` id=` plus 20. Every part but the
last carries the same number of bytes, so part `pt` lands at `pt`
times that number. A snapshot is complete when all `np` parts with the
same `sq` have arrived; its length shows whether chain nodes
follow the direct values (see "Fetch the watch list").

The other fields are counters the client shows in `/state` under `hw`
and may be missing from another agent:

| field | width | meaning |
|---|---|---|
| `seq` | 6 | packets sent |
| `sz` | 4 | payload size |
| `us`, `mx` | 5 | the last and the longest send, microseconds |
| `rxq` | 3 | depth of the receive queue |
| `fail` | 6 | send errors |
| `err` | 4 | the last error code with its sign: `+000`, `-005` |
| `sk` | 6 | sends deferred while the transmitter was busy |
| `lk` | 4 | link: speed `100`, `010` or `999` for unknown, then `F` or `H` for the duplex |
| `ds` | 6 | frames the agent skipped while the previous copy was in flight |
| `bad` | 4 | torn copies the agent caught and took again |
| `rc`, `fc` | 7 | CPU ticks spent copying the values of this snapshot, and ticks per frame |
| `w` | 4 | memory patches: 0 for no list, else the writes made plus one |

One snapshot is described by `struct ra_snap`: a 48-byte header (magic,
sequence number, frame counters, entry count, byte count, and the game
serial) followed by the packed values and a trailer word.

Tear protection: the agent may build the snapshot in a shared buffer
that is copied out non-atomically. The sequence number `seq` is repeated
in a trailer word placed after the values. A reader takes `seq` from the
header, copies the values, then checks the trailer against the header; a
mismatch means the snapshot changed mid-copy and is dropped.

### Changes only

A snapshot of more than three packets is too much for every frame. An
agent whose client answered `RAO1 ... changes` may send, in place of the
whole snapshot, the blocks that differ from the one before:

    console -> PC   RA1D <text header> <base:32> <size:32> { <block:16> <bytes> }

All numbers after the header are little-endian. `base` is the `sq` of the
snapshot this one builds on, not cut to six digits; `size` that of the whole
snapshot. A block is 32 bytes, the last one what is left. Each of the `np`
packets, three at most, starts with `base` and `size`. No blocks at all means
a frame in which nothing changed, and counts as a frame. A client that does not
hold `base` waits for the next whole snapshot, which comes once a second, or
requests one:

    PC -> console   RAF1 0

## Which game is running

    console -> PC   RAI1 <serial> <hash> [<mods> <proof> <version>]

Once a second while a game runs, when its watch list carries a hash.
The snapshot header names the game by serial only, and a serial does
not say which image it is. With this message a client that has never
seen the game, on another PC for example, loads the right set without
a new check from the menu.

An agent that sends no `RAI1` sends `RAQ1` again after the client
restarts. The reference client still keeps the pairs of serial and hash
from earlier checks in a `games` file; the file and the `--game` option
are deprecated and go away in the next major version.

`mods`, `proof` and `version` come from a release build of the agent.
`mods`, two hex digits, is a bit per thing that changes the game: 01
memory patches, 02 a forced video mode. `version` is the agent's
version: semantic, 24 characters at most of letters, digits, dots and
hyphens. `proof` is the md5, 32 hex digits, of
`<key>:<serial>:<hash>:<mods>:<version>`, where `key` is the build key
the release client carries too. A client grants hardcore only to a
proof that holds with `mods` 00. Since 2.6.0 the proof covers the
version; an agent of 2.5.0 and a client of 2.6.0 do not match.

## Start timing

    console -> PC   RAT1 <marks>

Once a second beside `RAI1`, from an agent that stamps its start.
`marks` is eight values of eight hex digits with nothing between them:
the EE Count register (294.912 MHz, 32 bits, wraps every 14.6 s) at
each step, in this order:

| # | step |
|---|---|
| 0 | the ELF load begins |
| 1 | the IOP carries the agent's modules |
| 2 | user memory wiped |
| 3 | the ELF is in memory |
| 4 | control goes to the ELF |
| 5 | the game requests an IOP reset |
| 6 | the IOP is back from the latest reboot |
| 7 | the agent's modules are loaded after it |

A step is timed by the difference to the one before it, modulo 2^32.
The reference client logs the eight once a start.

## Unlock notice

    PC -> console   RAU1 <achievement-id> <points>

Sent when rcheevos unlocks an achievement, to the address the console
gave in `RAP1`. It is the one message the client sends unprompted, so
the console must keep listening on that port after discovery. What the
console does with it is its own business -- the reference PS2 agent
shows a brief notice over the game. It may arrive more than once for the
same unlock; the console should show one notice per message it acts on
and may ignore repeats within a second. A console that does not
implement notices ignores it.

    console -> PC   RAK1 <seq> <detail...>

Optional acknowledgement, sent back to the datagram's source. `seq`
counts the notices the console has acted on; what follows is agent
specific and meant for a log (the PS2 agent reports the address of its
EE-side buffer and the SIF DMA result). The client logs the line.

    console -> PC   RAH1 <datagrams> <notices> <chunks> <mask> <done>

Optional heartbeat, every ten seconds, with what the agent's receive
side has seen since the game started. The client logs it; no heartbeat
means the agent's send path is down, zero datagrams while the client is
sending means nothing reaches the agent. The last three fields belonged
to the badge experiment below and are sent as zeros.

## Reset

    PC -> console   RAR1 <reserved>

Asks the agent to leave the game and return to its own menu, the way
the loader's in-game reset does. Sent to the same address as `RAU1`,
and answered with the same `RAK1`. The argument is not read; it is
there because the reference agent takes every message as a tag, a
space and a value. An agent that cannot reset ignores it. Where the
console lands afterwards is the loader's setting, not the protocol's.

## Start a game from the PC

    PC -> console   RAL1 <handle> <sectors> <layer1> <media> <boot file> <hash>
    console -> PC   RAL2 <boot file> OK
                    RAL2 <boot file> NO <reason>

The client serves a folder of disc images over UDPFS and starts one of
them on the console. Before it sends `RAL1` it opens the image on its
UDPFS server and keeps it open across new sessions; `handle` is the
server's number for it. `sectors` is the image size in 2048-byte
sectors, `layer1` the first sector of the second layer (0 for a single
layer), `media` is `cd` or `dvd`, `boot file` the name SYSTEM.CNF boots
(`SLUS_123.45`), and `hash` the RA image hash, or `-` when there is
none. The agent fetches the watch list by that hash as for `RAQ1`,
answers `RAL2`, and boots the game; in the game it finds the UDPFS
server by broadcast on UDP port 62966 and requests the image's sectors by `handle`.
UDPFS and its transport UDPRDMA are Neutrino's; the reference server
is `pc/udpfs_server.py` in the Neutrino repository.

The client sends `RAL1` to the address of the last `RAM1` and to the
subnet broadcast, and repeats it with every `RAM1` until `RAL2` comes.
The client sends it only while the menu's `RAM1` keeps coming; with a
game running there is no `RAM1` and nothing to start. An agent that
cannot start games ignores `RAL1`.

## Gamepad

    PC -> console   RAJ1 <seq> <buttons> <lx><ly><rx><ry>

The state of a gamepad on the PC, for an agent that can press buttons
on the console. Every field is hex of a fixed width, so a small agent
reads it by offset:

| offset | field | width |
|---|---|---|
| 0 | `RAJ1 ` | 5 |
| 5 | `seq`, grows with every state sent | 8 |
| 14 | `buttons`, a set bit is a pressed button | 4 |
| 19 | `lx` `ly` `rx` `ry`, `80` at rest | 8 |

Button bits, in the order of the PS2 pad library: SELECT `0001`, L3
`0002`, R3 `0004`, START `0008`, up `0010`, right `0020`, down `0040`,
left `0080`, L2 `0100`, R2 `0200`, L1 `0400`, R1 `0800`, triangle
`1000`, circle `2000`, cross `4000`, square `8000`.

The client sends a state when it changes and repeats the current one
every 250 ms, to the agent's address and to the subnet broadcast, like
`RAU1`; the two copies share a `seq`. There is no answer. The agent
decides what silence means. The reference PS2 agent releases every
button after 500 ms without a state and hands the port back to the real
pad after 3 s. In the loader's menu it takes the left stick as the
arrows. An agent without a gamepad ignores the message.

    console -> PC   RAM1 <reserved>

Sent every two seconds by an agent that accepts `RAJ1` or `RAL1`
while no game runs (the reference agent sends it from the loader's menu, from the
port it uses in a game). The client takes the console's address from it,
as it does from `RAH1`, and answers nothing.

`RAB1` and `RAK2` (a badge picture pushed to the console) were an
experiment; the reference agent no longer takes them, and the client
sends them only when started with `--badge`.

## What an agent must do

1. Answer `RAP1` with `RAO1`.
2. On request, compute the game's RA image hash and its serial, send
   `RAQ1`, and handle `OK` / `WAIT` / `NO`.
3. Fetch the watch list with `RAG1` and keep it.
4. Every frame, read the listed addresses and stream them as `RA15`
   snapshots in watch-list order.
5. Optionally, keep the discovery port open and act on `RAU1`, `RAR1`,
   `RAJ1` and `RAL1`.

The hash must match what RetroAchievements expects for that console. The
memory addresses and the hashing scheme are the only console-specific
parts; everything above the wire is generic.

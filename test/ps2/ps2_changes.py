#!/usr/bin/env python3
"""Sets with more than 512 pointer chains, and long snapshots sent
as what changed. A console made of our OPL's own code (ps2_console/) plays a game
in which each achievement is true for ONE frame, against the real client.

    ps2_changes.py OPL_SOURCE [STOCK_XERABORA]"""
import random, sys

from ps2_env import OURS
from ps2_play import ach, build, play

POINTER, OBJECT, BASE = 0x600000, 0x700000, 0x100000
FALSE_ID = 900000                       # achievements that must never unlock

build(sys.argv[1])
stock = sys.argv[2] if len(sys.argv) > 2 else None


def game(flash, pairs, direct=0, odd=False):
    """flash: achievements through the pointer, each true when its word is its number. pairs: two words through the
    pointer, far apart, that the game always changes in the same frame: an achievement that sees them differ is seeing
    two moments at once. direct: words read without a pointer. odd: a byte
    and wide values at odd addresses come first, so that nothing after them is aligned."""
    go = f"I:0xX{POINTER:06x}_"
    at = lambda k: f"0xX{4 * k:06x}"                                                # noqa: E731
    crooked = [ach(600000, "0xH100001=77"), ach(600001, "0x 100011=4660"), ach(600002, f"{go}0xX00f003=305419896")] if odd else []
    # an achievement that only names the first half, so that it stands at the other end of the list from the second
    first = [ach(FALSE_ID + 2 * k, f"{go}{at(k)}=4294967295") for k in range(pairs)]
    mid = [ach(1 + k, f"{go}{at(1000 + k)}={k + 1}") for k in range(flash)]
    last = [ach(FALSE_ID + 2 * k + 1, f"{go}{at(k)}!={at(4000 + k)}") for k in range(pairs)]
    plain = [ach(500000 + k, f"0xX{BASE + 4 * k:06x}={k + 1}") for k in range(direct)]
    return crooked + first + mid + last + plain


WAIT = 240                              # frames until the client has the set and the first snapshot


def story(flash, pairs, busy=(), direct=0):
    """Each flash word has its number for one frame, one after the other, several a frame. The pairs count up all the
    time. In the busy frames everything changes, as when a level loads."""
    r, steps, f = random.Random(5), [(0, POINTER, OBJECT)], WAIT
    per = max(1, flash // 400)
    for k in range(0, flash, per):
        while any(a - 2 <= f <= b + 2 for a, b in busy):
            f += 1
        for j in range(k, min(k + per, flash)):
            steps += [(f, OBJECT + 4 * (1000 + j), j + 1), (f + 1, OBJECT + 4 * (1000 + j), 0)]
        f += 1
    for k in range(direct):
        steps += [(WAIT + k % 300, BASE + 4 * k, k + 1), (WAIT + k % 300 + 1, BASE + 4 * k, 0)]
    for t in range(1, f + 30):
        for k in range(pairs):
            if t % (k % 7 + 1) == 0:
                steps += [(t, OBJECT + 4 * k, t), (t, OBJECT + 4 * (4000 + k), t)]
    for a, b in busy:
        for t in range(a, b):
            steps += [(t, OBJECT + 4 * (1000 + j), 0x40000000 + r.getrandbits(24)) for j in range(flash)]
        steps += [(b, OBJECT + 4 * (1000 + j), 0) for j in range(flash)]
    return steps


bad = 0


def check(what, ok, more=""):
    global bad
    bad += not ok
    print("ok   " if ok else "WRONG", what, flush=True)
    if not ok:
        print(more[-3000:])


def result(name, core, steps, want, *a, client=OURS, cap=1440, **k):
    data, got, log, con = play(client, cap, core, steps, *a, **k)
    ids = {x["ID"] for x in core}
    real, false = {i for i in got if i < FALSE_ID}, {i for i in got if i >= FALSE_ID}
    total = len([i for i in ids if i < FALSE_ID])
    last = con.strip().splitlines()[-1] if con.strip() else "nothing"
    check(f"{name}: {len(real)} of {total} one-frame moments seen, {len(false)} false\n          {last}", want(len(real), total) and not false, con + log)
    return data, got, log, con


every = lambda n, t: n == t             # noqa: E731
SMALL, BIG = game(300, 40), game(1200, 40)
# the byte at 0x100001, the 16 bits at 0x100011 and the word at the object + 0xf003, each for one frame
crooked = [(WAIT + 9, BASE, 77 << 8), (WAIT + 10, BASE, 0), (WAIT + 19, BASE + 0x10, 0x1234 << 8), (WAIT + 20, BASE + 0x10, 0),
           (WAIT + 29, OBJECT + 0xF000, 0x78 << 24), (WAIT + 29, OBJECT + 0xF004, 0x123456),
           (WAIT + 30, OBJECT + 0xF000, 0), (WAIT + 30, OBJECT + 0xF004, 0)]
small, big = story(300, 40), story(1200, 40)
result("380 chains, three packets a frame at most", SMALL, small, every)
new, *_ = result("1280 chains", BIG, big, every)
result("1280 chains, one packet in 50 lost", BIG, big, lambda n, t: n > t * .85, env={"LOSE": "50"}.items())
result("the same, and the console hears no request", BIG, big, lambda n, t: 0 < n < t, env={"LOSE": "50", "DEAF": "1"}.items())
result("1280 chains, two levels load", BIG, story(1200, 40, busy=((300, 360), (450, 520))), every)
result("a long list without many chains", game(400, 40, direct=1500), story(400, 40, direct=1500), every)
result("1280 chains at odd offsets", game(1200, 40, odd=True), big + crooked, every)
old, _, log, _ = result("a console that does not say how many: 512", BIG, big, lambda n, t: 0 < n < t // 2, cap=None)
_, _, log, _ = result("that list, still on the console", BIG, big, lambda n, t: 0 < n < t // 2, stored=old)
check("    and the log says there is a longer one", "check game support' again: more" in log, log)
result("no room behind the modules: no chains, and no harm", BIG, big, lambda n, t: n == 0, env={"MODULES_END": "0x000F9000"}.items())
if stock:
    result("a stock client with the same console", game(400, 40, direct=1500), story(400, 40, direct=1500),
           lambda n, t: t * .2 < n < t * .6, client=stock)
sys.exit(1 if bad else 0)

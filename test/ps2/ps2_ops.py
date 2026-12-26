#!/usr/bin/env python3
"""Addresses worked out from two memory values, by division, remainder,
xor, masks and inverted reads. Random ones, on a console made of our OPL's own code.
rcheevos works each address out on its own and asks the client for it; only if the console
came to the same one is there an answer that is not 0. Each achievement wants 100
frames of that in a row while the values change.

    ps2_ops.py OPL_SOURCE [SEED...]"""
import random, re, sys

from ps2_env import OURS
from ps2_play import ach, build, play

build(sys.argv[1])
INDEX, TABLE, SECOND = 0x100000, 0x800000, 0x900000     # small values; two tables without a 0 in them
# Each achievement has a part of the tables to itself: the client answers by address, and another's
# chain that ends at the same place would hide one that went wrong.
STEP = 0x410
N, WAIT = 110, 240
bad = 0


def expression(r, i):
    """The AddAddress in front of a read of the table, and the flags that come before it."""
    word = lambda: INDEX + 4 * r.randrange(32)          # noqa: E731

    def leaf(small=False):
        kind = r.choice(["0xH", "0xL", "0xU", "0xM", "0xR", "0xT"] + ([] if small else ["0x ", "0xX", "0xW", "~0xH", "~0xL", "~0xN"]))
        return kind + f"{word() + (r.randrange(3) if 'X' not in kind and 'W' not in kind else 0):06x}"

    def pair():
        k = r.randrange(8)
        if k == 0: return leaf()                                        # noqa: E701
        if k == 1: return f"{leaf()}*{r.choice([2, 3, 4, 12, 100])}"    # noqa: E701
        if k == 2: return f"{leaf()}/{r.choice([1, 3, 4, 7, 16])}"      # noqa: E701
        if k == 3: return f"{leaf()}^{r.choice([1, 5, 255, 4096])}"     # noqa: E701
        if k == 4: return f"{leaf()}&{r.choice([15, 10, 240, 4095, 0x1FFFFFF, 0xF0F0])}"  # noqa: E701
        if k == 5: return f"{leaf()}%{r.choice([2, 5, 10, 64])}"        # noqa: E701
        return f"{leaf(True)}{r.choice('*/^&%')}{leaf()}"

    if r.random() < 0.3:
        before, last = "", f"0x{r.choice('LU')}{word():06x}{r.choice('*/^&%')}0x{r.choice('LU')}{word():06x}"     # small enough as it is
    else:
        before = "".join(f"{r.choice('AAB')}:{pair()}_" for _ in range(r.randrange(4))) + f"K:{pair()}_"
        last = "{recall}" + f"&{r.choice([0x3FF, 0x3FC, 0x25A, 0x3F0])}"
    first, second = TABLE + STEP * i, SECOND + STEP * i
    if r.random() < 0.4:                                # and on from what is there
        return f"{before}I:{last}_I:0xX{first:06x}{r.choice(['&1023', '%1021', '/4194304', '&1016', '&682'])}_", second
    return f"{before}I:{last}_", first


def game(seed, n=N):
    r = random.Random(seed)
    core, steps = [], []
    for i in range(n):
        e, table = expression(r, i)
        core.append(ach(1 + i, f"{e}R:0x{r.choice('XH')}{table:06x}=0_{e}0xX{table:06x}!=0.100."))
    for f in range(0, WAIT + 200, 5):
        for w in range(32):
            v = r.choice([r.getrandbits(4), r.getrandbits(8), r.getrandbits(14), r.getrandbits(12) << 16, 0])
            steps.append((f, INDEX + 4 * w, v))
    for a in range(0, STEP * n, 4):                 # no byte of it is 0
        for t in (TABLE, SECOND):
            steps.append((WAIT, t + a, int.from_bytes(bytes(r.randrange(1, 256) for _ in range(4)), "little")))
    steps.append((WAIT + 260, INDEX, 0))
    return core, steps


for seed in map(int, sys.argv[2:] or ["1", "2", "3"]):
    core, steps = game(seed)
    logic = {a["ID"]: a["MemAddr"] for a in core}
    for cap, name in (("1440 1", "operations"), ("1440", "a console without them")):
        data, got, log, con = play(OURS, cap, core, steps)
        cannot = re.search(r"(\d+) cannot unlock here", log)
        cannot = int(cannot.group(1)) if cannot else -1
        magic = b"RAN3" in data
        ok = (len(got) == N - cannot and cannot < N // 20 and magic) if cap != "1440" else (len(got) <= N - cannot and not magic)
        bad += not ok
        print("ok   " if ok else "WRONG", f"seed {seed}, {name}: {len(got)} of {N} unlock, {cannot} said to be impossible;", re.search(r"list .*", con).group(0).split(",")[0], flush=True)
        if not ok:
            for i in sorted(set(logic) - got)[:12]:
                print("      ", i, logic[i])
            print("\n".join(x for x in log.splitlines() if "cannot" in x or "warn" in x)[:3000])
# The list from before operations, still on the console: the client finds that it is one and says so.
core, steps = game(1)
old, *_ = play(OURS, "1440", core, [(0, INDEX, 0)])
_, got, log, _ = play(OURS, "1440 1", core, steps, stored=old)
ok = len(got) <= 1 and "check game support' again: more" in log and "does not match" not in log
bad += not ok
print("ok   " if ok else "WRONG", f"an older list on the console: {len(got)} unlock, and the log says what to do")

# More than there is room for: what is said to be possible is, and nothing else happens.
core, steps = game(4, 240)
data, got, log, con = play(OURS, "1440 1", core, steps)
cannot = int(re.search(r"(\d+) cannot unlock here", log).group(1))
ok = 0 < cannot < 240 and len(got) == 240 - cannot
bad += not ok
print("ok   " if ok else "WRONG", f"240 where not all fit: {len(got)} unlock, {cannot} said to be impossible;", re.search(r"list \d.*", con).group(0).split(",")[0])
sys.exit(1 if bad else 0)

#!/usr/bin/env python3
"""Sets with more pointer chains than a PS2 follows. A stand-in PS2
takes its watch list from the client, plays a game in which every achievement
comes true, and counts what unlocks. No console and no account needed.

    ps2_full.py [STOCK_XERABORA]     with a stock client too, to compare"""
import json, os, signal, socket, struct, subprocess, sys, tempfile, time

from ps2_env import HASH, OURS, HERE, ask, free_port

SERIAL = "SLUS_123.45"
CHUNK = 1472 - 191                        # RA_SNAP_CHUNK_BYTES


def ach(i, title, logic):
    return {"ID": i, "Title": title, "Description": title, "Flags": 3, "Points": 5, "MemAddr": logic, "Author": "x",
            "BadgeName": "00001", "Created": 1, "Modified": 1}


class Case:
    """rich: chains rich presence reads; chains: achievements through the pointer; recall: achievements through the
    pointer remembered; boards, sub: leaderboards of the core set and achievements of a subset, through the pointer;
    plain: achievements without a pointer."""

    def __init__(self, rich=0, chains=0, recall=0, boards=0, sub=0, plain=1, console=21, unlocked=()):
        self.console, self.unlocked = console, unlocked
        k = 1 if console == 21 else 16        # a PS1 has 2 MB
        p, self.pointer, self.object, self.base = "0xX%06x", 0x600000 // k, 0x700000 // k, 0x100000 // k
        at = lambda i: p % (4 * i)            # noqa: E731
        go = "I:" + p % self.pointer + "_"
        self.rich = "Format:Num\nFormatType=VALUE\n\nDisplay:\n" + " ".join(f"@Num({go}M:{at(0x1800 + i)})" for i in range(rich)) + "\n"
        core = [ach(1 + i, f"Chain {i}", f"{go}{at(i)}={i + 1}") for i in range(chains)] + \
               [ach(2001 + i, f"Recall {i}", f"K:{p % self.pointer}_I:{{recall}}_{at(0x400 + i)}={0x400 + i + 1}") for i in range(recall)] + \
               [ach(5001 + i, f"Plain {i}", f"{p % (self.base + 4 * i)}={i + 1}") for i in range(plain)]
        lbs = [{"ID": 1 + i, "Title": f"Board {i}", "Description": "x", "Mem": f"STA:{go}{at(0x800 + i)}=1::CAN:0=1::SUB:0=1::VAL:{p % self.base}",
                "Format": "VALUE", "LowerIsBetter": 0, "Hidden": False} for i in range(boards)]
        extra = [ach(7001 + i, f"Subset {i}", f"{go}{at(0xC00 + i)}={0xC00 + i + 1}") for i in range(sub)]
        one = lambda n, kind, a, b: {"AchievementSetId": n, "GameId": 9998 + n, "Title": None if kind == "core" else "Extra",   # noqa: E731
                                     "Type": kind, "ImageIconUrl": "http://127.0.0.1/x.png", "Achievements": a, "Leaderboards": b}
        self.sets = [one(1, "core", core, lbs)] + ([one(2, "bonus", extra, [])] if sub else [])
        self.ids = {a["ID"] for a in core + extra}

    def memory(self, a, on):
        """What is at an address, before and after everything comes true."""
        if a == self.pointer:
            return self.object
        return ((a - self.object if a >= self.object else a - self.base) // 4 + 1) if on else 0


def parse(data):
    """The list as the PS2 reads it: entries, and nodes (parent, from a node, offset, scale)."""
    count = struct.unpack_from("<4I", data)[2]
    entries = struct.unpack_from(f"<{count}I", data, 16)
    at, nodes = 16 + 4 * count, []
    if data[at:at + 4] == b"RAN2":
        n = struct.unpack_from("<I", data, at + 4)[0]
        for i in range(n):
            w, off, scale = struct.unpack_from("<3I", data, at + 8 + 12 * i)
            nodes.append((w & 0xFFF, w >> 12 & 1, off, scale))
    return entries, nodes


def snapshot(memory, entries, nodes, on):
    vals = b"".join((memory(e & 0x0FFFFFFF, on) & (1 << 8 * (e >> 28)) - 1).to_bytes(e >> 28, "little") for e in entries)
    seen = []
    for parent, from_node, off, scale in nodes:
        v = seen[parent] if from_node else memory(entries[parent] & 0x0FFFFFFF, on)
        a = (v * scale + off) & 0xFFFFFFFF
        seen.append(memory(a, on))
        vals += struct.pack("<2I", a, seen[-1] & 0xFFFFFFFF)
    return vals


def run(client, case, old=None):
    """One game. old: the list the console has stored, else it takes the client's. Returns the list, the unlocks, the log."""
    with tempfile.TemporaryDirectory() as tmp:
        json.dump(case.sets, open(tmp + "/sets.json", "w"))
        web, udp = free_port(socket.SOCK_STREAM), free_port(socket.SOCK_DGRAM)
        ra = subprocess.Popen([sys.executable, os.path.join(HERE, "fake_ra.py"), str(web)], stdout=open(tmp + "/ra.log", "w"),
                              stderr=subprocess.DEVNULL, env={**os.environ, "SETS": tmp + "/sets.json", "CONSOLE": str(case.console),
                                                              "RICH": case.rich, "UNLOCKED": " ".join(map(str, case.unlocked))})
        time.sleep(0.7)                       # the server first: the client signs in at once
        ours = []
        p = subprocess.Popen([client, "--no-ui", "--no-sound", "--user", "tester", "--password", "x", "--port", str(udp), *ours],
                             stdout=open(tmp + "/log", "w"), stderr=subprocess.STDOUT,
                             env={**os.environ, "XDG_CONFIG_HOME": tmp, "XERABORA_TEST_HOST": f"http://127.0.0.1:{web}"})
        try:
            time.sleep(1)
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", 0)); s.settimeout(1)
            me = f"127.0.0.1 {s.getsockname()[1]}"
            head = ask(s, udp, f"RAQ1 {HASH} {SERIAL} {me}")
            assert head.startswith(b"RAA1 OK"), head
            data = b""
            for i in range(int(head.split()[3])):
                c = ask(s, udp, f"RAG1 {HASH} {i} {me}")
                kind, index, length = c.split(b" ", 3)[:3]
                assert kind == b"RAC1" and int(index) == i, c[:40]
                start = len(kind) + len(index) + len(length) + 3
                data += c[start:start + int(length)]
            entries, nodes = parse(old or data)
            for sq in range(1, 240):
                vals = snapshot(case.memory, entries, nodes, sq > 90)
                parts = [vals[i:i + CHUNK] for i in range(0, len(vals), CHUNK)]
                if sq % 30 == 1:
                    s.sendto(f"RAI1 {SERIAL} {HASH}".encode(), ("127.0.0.1", udp))
                for i, v in enumerate(parts):
                    s.sendto(f"RA15 seq={sq:06d} sz={len(v):04d} rxq=000 sq={sq:06d} n={len(entries):04d} vb={len(v):04d} pt={i} "
                             f"np={len(parts)} id={SERIAL.ljust(15, '~')} ".encode() + v, ("127.0.0.1", udp))
                time.sleep(1 / 60)
            time.sleep(2)
        finally:
            p.send_signal(signal.SIGTERM); p.wait(10); ra.kill(); ra.wait()
        got = {int(x.split()[1]) for x in open(tmp + "/ra.log") if x.startswith("UNLOCK")}
        return data, len(nodes), got, open(tmp + "/log").read()


stock = sys.argv[1] if len(sys.argv) > 1 else None
bad = 0


def check(what, ok):
    global bad
    bad += not ok
    print("ok   " if ok else "WRONG", what, flush=True)


CASES = [
    ("remembered pointers behind rich presence", Case(rich=450, recall=200)),
    ("a subset behind the core set's leaderboards", Case(chains=50, boards=450, sub=150)),
    ("a snapshot too long for all chains", Case(chains=300, plain=2600)),
    ("the same on a PS1, 256 chains at most", Case(rich=200, recall=150, console=12)),
]
for name, case in CASES:
    data, n, got, log = run(OURS, case)
    text = f"{name}: {len(got & case.ids)} of {len(case.ids)} unlock, {n} chains"
    if stock:
        old, m, was, _ = run(stock, case)
        text += f"; the stock client {len(was & case.ids)}, {m} chains"
        check(text, len(got) > len(was) and got <= case.ids and "check game support" in log)
        _, _, false, log = run(OURS, case, old)
        check(f"    its list still on the console: {len(false)} unlock"
              + (", and the log says it does not match" if m else ""), false <= was and (not m or not false and "does not match" in log))
    else:
        check(text, len(got) > len(case.ids) // 2 and "check game support" in log)

case = CASES[0][1]
again, *_ = run(OURS, Case(rich=450, recall=200, unlocked=range(2001, 2101)))
check("the list does not depend on what is unlocked", again == run(OURS, case)[0])
for name, case in (("a set that fits", Case(rich=100, chains=100, recall=50, boards=50, sub=50)),
                   ("too many achievements and nothing to leave out", Case(chains=700))):
    data, n, got, log = run(OURS, case)
    text = f"{name}: {len(got)} of {len(case.ids)} unlock, {n} chains"
    if stock:
        check(text + "; the list as the stock client's, byte for byte", data == run(stock, case)[0])
    else:
        check(text, "check game support" not in log)
sys.exit(1 if bad else 0)

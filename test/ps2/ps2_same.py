#!/usr/bin/env python3
"""Compares the watch list of two clients for an agent of release 2.8.0:
both get the same generated PS2 and PS1 sets and the requests that agent
sends (RAQ1 without the chains field, RAG1), and must answer with the
same bytes.

    ps2_same.py OTHER_XERABORA [SETS]"""
import json, os, random, signal, socket, subprocess, sys, tempfile, time

from ps2_env import HASH, HERE, OURS, ask, free_port

SIZES = ["0xH", "0x ", "0xX", "0xW", "0xM", "0xN", "0xT", "0xL", "0xU", "0xK", "0xI", "0xG"]


def condition(r):
    """One comparison, with none to three pointer steps before it, written the ways PS2 sets write them."""
    ops = []
    for _ in range(r.choice([0, 0, 1, 1, 2, 3])):
        ops.append("I:" + r.choice(["", "", "d", "p", "~"]) * (r.random() < .1) + "0xX%06x" % r.randrange(0x100000, 0x1FFFFFF, 4) +
                   r.choice(["", "", "&33554431", "&536870911", "*4", "&255", "/2", "^3"]))
    if r.random() < .15:
        ops.insert(0, "K:0xX%06x" % r.randrange(0x100000, 0x1FFFFFF, 4)); ops.append("I:{recall}&33554431")
    if r.random() < .1:
        ops.append("A:0xH%06x*%d" % (r.randrange(0x100000, 0x1FFFFFF), r.choice([1, 2, 12])))
    size = r.choice(SIZES)
    left = f"{r.choice(['', '', 'd', 'p'])}{size}{r.randrange(0, 0x1FFFFF0) if not ops else r.randrange(0, 0x800):06x}"
    return "_".join(ops + [f"{left}{r.choice(['=', '!=', '>', '<'])}{r.randrange(256)}"])


def sets(seed):
    r = random.Random(seed)
    return [[i + 1, f"Generated {i + 1}", "_".join(condition(r) for _ in range(r.randint(1, 4)))] for i in range(r.randint(5, 150))]


def answer(client, ours, port_web, tmp):
    udp, extra = free_port(socket.SOCK_DGRAM), []
    p = subprocess.Popen([client, "--no-ui", "--user", "tester", "--password", "x", "--port", str(udp), *extra],
                         stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT,
                         env={**os.environ, "XDG_CONFIG_HOME": tmp, "XERABORA_TEST_HOST": f"http://127.0.0.1:{port_web}"})
    try:
        time.sleep(1)
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", 0)); s.settimeout(1)
        me = f"127.0.0.1 {s.getsockname()[1]}"
        head = ask(s, udp, f"RAQ1 {HASH} SLUS_123.45 {me}")
        out = [head]
        if head.startswith(b"RAA1 OK"):
            for i in range(int(head.split()[3])):
                out.append(ask(s, udp, f"RAG1 {HASH} {i} {me}"))
        return out
    finally:
        p.send_signal(signal.SIGTERM); p.wait(10)


stock, count = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 20
bad = achievements = size = 0
for seed in range(count):
    console = 21 if seed % 4 else 12
    with tempfile.TemporaryDirectory() as tmp:
        f = os.path.join(tmp, "set.json"); s = sets(seed); json.dump(s, open(f, "w"))
        web = free_port(socket.SOCK_STREAM)
        ra = subprocess.Popen([sys.executable, os.path.join(HERE, "fake_ra.py"), str(web)], stdout=subprocess.DEVNULL,
                              stderr=subprocess.DEVNULL, env={**os.environ, "SET_FILE": f, "CONSOLE": str(console)})
        try:
            time.sleep(0.5)
            a, b = answer(stock, False, web, tmp + "/a"), answer(OURS, True, web, tmp + "/b")
        finally:
            ra.kill(); ra.wait()
    achievements += len(s); size += sum(map(len, a))
    if a != b:
        bad += 1
        print(f"set {seed} (console {console}, {len(s)} achievements) DIFFERS: {a[0][:60]!r} / {b[0][:60]!r}")
print(f"{count - bad} of {count} sets the same: {achievements} achievements, {size} bytes of answers compared")
sys.exit(1 if bad else 0)

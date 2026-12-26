"""For ps2_changes.py and ps2_ops.py: one game on a console made of our
OPL's own code (ps2_console/), against a client and a stand-in server."""
import json, os, signal, socket, subprocess, sys, tempfile, time

from ps2_env import HASH, OURS, HERE, ask, free_port

SERIAL = "SLUS_123.45"
work = tempfile.mkdtemp()


def build(opl):
    subprocess.run([os.path.join(HERE, "ps2_console", "build.sh"), os.path.abspath(opl), work], check=True)


def ach(i, logic):
    return {"ID": i, "Title": f"A{i}", "Description": "x", "Flags": 3, "Points": 5, "MemAddr": logic, "Author": "x",
            "BadgeName": "00001", "Created": 1, "Modified": 1}


def play(client, cap, core, steps, env=(), stored=None):
    """One game. cap: what the console says it can do, the end of its "RAQ1" (None: it says nothing). stored: the list it has already."""
    with tempfile.TemporaryDirectory() as tmp:
        json.dump([{"AchievementSetId": 1, "GameId": 9999, "Title": None, "Type": "core", "ImageIconUrl": "http://127.0.0.1/x.png",
                    "Achievements": core, "Leaderboards": []}], open(tmp + "/sets.json", "w"))
        web, udp = free_port(socket.SOCK_STREAM), free_port(socket.SOCK_DGRAM)
        ra = subprocess.Popen([sys.executable, os.path.join(HERE, "fake_ra.py"), str(web)], stdout=open(tmp + "/ra.log", "w"),
                              stderr=subprocess.DEVNULL, env={**os.environ, "SETS": tmp + "/sets.json", "CONSOLE": "21"})
        time.sleep(0.7)
        ours = []
        p = subprocess.Popen([client, "--no-ui", "--no-sound", "--user", "tester", "--password", "x", "--port", str(udp), *ours],
                             stdout=open(tmp + "/log", "w"), stderr=subprocess.STDOUT,
                             env={**os.environ, "XDG_CONFIG_HOME": tmp, "XERABORA_TEST_HOST": f"http://127.0.0.1:{web}"})
        try:
            time.sleep(1)
            data = stored
            if data is None:
                s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", 0)); s.settimeout(1)
                me = f"127.0.0.1 {s.getsockname()[1]}"
                head = ask(s, udp, f"RAQ1 {HASH} {SERIAL} {me} 00000000 0" + (f" {cap}" if cap else ""))
                assert head.startswith(b"RAA1 OK"), head
                data = b""
                for i in range(int(head.split()[3])):
                    c = ask(s, udp, f"RAG1 {HASH} {i} {me}")
                    parts = c.split(b" ", 3)[:3]
                    start = sum(map(len, parts)) + 3
                    data += c[start:start + int(parts[2])]
            open(tmp + "/list", "wb").write(data)
            with open(tmp + "/timeline", "w") as f:
                for frame, addr, value in sorted(steps):
                    f.write(f"{frame} {addr} {value}\n")
                f.write(f"{max(s[0] for s in steps) + 60} end 0\n")
            con = subprocess.run(["qemu-mipsel", os.path.join(work, "console"), tmp + "/list", SERIAL, str(udp), tmp + "/timeline"],
                                 capture_output=True, text=True, timeout=120, env={**os.environ, **dict(env)})
            time.sleep(4)               # the unlocks reach the server
        finally:
            p.send_signal(signal.SIGTERM); p.wait(10); ra.kill(); ra.wait()
        got = {int(x.split()[1]) for x in open(tmp + "/ra.log") if x.startswith("UNLOCK")}
        return data, got, open(tmp + "/log").read(), con.stdout + con.stderr

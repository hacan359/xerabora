"""What ps2_same.py and ps2_full.py share: asking the client as a PS2 does."""
import os, socket, time

HERE = os.path.dirname(os.path.abspath(__file__))
OURS = os.path.join(HERE, "..", "..", "client", "xerabora")
HASH = "0123456789abcdef0123456789abcdef"


def free_port(kind):
    s = socket.socket(socket.AF_INET, kind); s.bind(("127.0.0.1", 0))
    n = s.getsockname()[1]; s.close()
    return n


def ask(sock, port, text):
    for _ in range(40):
        sock.sendto(text.encode(), ("127.0.0.1", port))
        try:
            got = sock.recv(4096)
        except socket.timeout:
            continue
        if not got.startswith(b"RAA1 WAIT"):
            return got
        time.sleep(0.1)
    raise SystemExit("no answer from the client")

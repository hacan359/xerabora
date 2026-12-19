# Testing on a PlayStation 2: the concept

This page describes automated integration testing on a real PlayStation
2 through the xerabora client. Part one works in 2.7.0. Part two is a
plan for a later release and does not exist yet.

## The idea

The xerabora client on the PC already controls the console:

- it starts a game on the console from an image on the PC;
- it sends gamepad buttons over the network;
- it gets the game's memory every frame and turns it into progress and
  unlocks;
- it resets the console back to the menu.

The client serves all of this over HTTP on the PC. A test is a script
that sends these requests and checks the answers. No emulator is
involved.

## Part one: what works today

### Before a test

- The client runs on the PC, logged in, with the games folder set.
- The console sits in the OPL+RA menu on the same network.
- The image of the game is in the client's games folder.

### The requests

The client serves `http://127.0.0.1:18280`. A body is a form
(`key=value&key=value`); every answer is JSON.

| request | body | does |
|---|---|---|
| `GET /games` | | the images in the folder; `ready` is true while the console sits in the menu |
| `POST /games/launch` | `rel=<file name>` | starts the game on the console |
| `GET /state` | | what the console and the game are doing, described in `docs/STATE.md` |
| `POST /pad` | `seq=<n>&b=<buttons>` | presses gamepad buttons |
| `POST /reset` | | sends the console back to the menu |

These requests are the ones the client's own page uses. They work, but
they may still change before part two. All requests, with their
answers, are in [API](API.md).

### Try it by hand

From a terminal on the PC, with the console in the menu:

```
curl http://127.0.0.1:18280/games
curl -d "rel=Woody Woodpecker (USA).iso" http://127.0.0.1:18280/games/launch
curl http://127.0.0.1:18280/state
curl -X POST http://127.0.0.1:18280/reset
```

After the launch, wait about 40 s: the console sends nothing for the
first 30 s of a game. Then `/state` shows `"connected":true`, the
game's `serial` and a growing `frames` count.

### A test in Python

The same steps as a test that passes or fails, run with `pytest`:

```python
import time
import requests

C = "http://127.0.0.1:18280"


def until(check, seconds):
    end = time.time() + seconds
    while time.time() < end:
        if check():
            return True
        time.sleep(0.5)
    return False


def state():
    return requests.get(C + "/state").json()


def test_woody_starts_and_streams():
    # the console is in the menu
    assert until(lambda: requests.get(C + "/games").json()["ready"], 120)

    # start the game
    r = requests.post(C + "/games/launch", data={"rel": "Woody Woodpecker (USA).iso"}).json()
    assert r["ok"], r["error"]

    # the game runs and sends its memory
    assert until(lambda: state()["console"]["connected"], 60)
    assert state()["game"]["serial"] == "SLUS_203.41"

    # frames keep coming, none lost
    before = state()["console"]["frames"]
    time.sleep(10)
    after = state()["console"]
    assert after["frames"] - before > 500
    assert after["gaps"] == 0

    # back to the menu
    requests.post(C + "/reset")
```

### Gamepad buttons

`b` is the sum of the bits of the pressed buttons, in decimal:

| button | bit | button | bit |
|---|---|---|---|
| select | 1 | L2 | 256 |
| L3 | 2 | R2 | 512 |
| R3 | 4 | L1 | 1024 |
| start | 8 | R1 | 2048 |
| up | 16 | triangle | 4096 |
| right | 32 | circle | 8192 |
| down | 64 | cross | 16384 |
| left | 128 | square | 32768 |

A press is two requests: the button, then `b=0`. Every new state takes
a new `seq` (1, 2, 3...). The console releases every button 500 ms
after the last request, so to hold a button longer, send the same
request again, with the same `seq`, at least every 250 ms.

```python
seq = 0

def press(bits):
    global seq
    seq += 1
    requests.post(C + "/pad", data={"seq": seq, "b": bits})
    time.sleep(0.12)
    seq += 1
    requests.post(C + "/pad", data={"seq": seq, "b": 0})

press(16384)  # cross
```

In a game the console takes these buttons only with the network
gamepad on in OPL.

## Part two: the plan

Not built. The aim: a test written as a plain text file, with no code.

A test becomes a text file with one step a line:

```
launch   Woody Woodpecker (USA).iso
until    console.connected == true within 60s
wait     3s
press    cross
expect   game.serial == SLUS_203.41
reset
```

A runner shipped with the client goes through the steps, prints one
line a step and exits with 0 when every step passed, so a folder of
such files can run from CI.

Cases the format has to cover:

- a game starts and frames come without losses;
- wait, then press a button;
- a game from USB started through the OPL menu: three presses down,
  cross, then the serial after the start shows whether the right game
  came up;
- an achievement unlocks after a given input;
- a reset and a second start in one test;
- every image in the folder in turn, with its start time.

Also needed for part two: the requests above kept stable.

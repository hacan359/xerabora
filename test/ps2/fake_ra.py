"""A stand-in RetroAchievements server for end-to-end tests: one login,
one set, unlocks logged to stdout.
    fake_ra.py PORT"""
import json, sys, urllib.parse
from http.server import BaseHTTPRequestHandler, HTTPServer

ACH = [
    (1, "Direct byte", "0xH10000=1"),
    (2, "MEM2 big-endian", "0xI10001000=4660"),
    (3, "Pointer", "I:0xG6a1228&536870911_0xG000010=5"),
    (4, "Two pointers", "I:0xG6a1228&536870911_I:0xG000020&536870911_0xI000004=777"),
    (5, "Bit of a pointer", "I:0xG6a1228&536870911_0xT000030=1"),
    (6, "Last frame's pointer", "I:d0xG6a1228&536870911_0xH000040=7"),
    # true only on the frame the pointer moves: old object 9, new one 0
    # an address from two memory values: index * 16 + pointer, through Remember
    (9, "Table entry", "A:0xH010100*16_K:0xG6a1228&536870911_I:{recall}_0xH000008=42"),
    # an inverted bit picks the entry: (~bit0) * 16
    (10, "Inverted pick", "I:~0xM010200*16_0xH600070=5"),
    # a plain pointer remembered, then used whole (rcheevos tags the recall 32-bit LE)
    (11, "Remembered pointer", "K:0xG6a1228_I:{recall}&536870911_0xH000090=3"),
    (8, "Unreadable", "I:b0xG6a1228_0xH000010=5"),  # cannot be followed: a BCD read on the way
    (20, "Before it moved", "I:p0xG6a1228&536870911_0xH000060=5"),
    (21, "Before it moved, in the object", "I:0xG6a1228&536870911_I:p0xG000024&536870911_0xH000004=9"),
    (12, "Xor pick", "I:0xH010300^4_0xH600100=7"),           # (0 ^ 4) + 0x600100
    (13, "Product", "I:0xH010400*0xH010401_0xH600200=9"),    # 3 * 5 + 0x600200
    (14, "Divided", "I:0xH010500/4_0xH600300=6"),            # 20 / 4 + 0x600300
    # {recall} with nothing remembered: rcheevos takes 0
    (15, "Nothing remembered", "I:{recall}&536870911_0xH010600=4"),
    (16, "Nothing remembered, then a pointer", "I:{recall}&536870911_I:0xG010700&536870911_0xH0000a0=6"),
    (17, "Last frame's value remembered", "K:d0xG6a1228_I:{recall}&536870911_0xH0000a8=7"),
    # rcheevos gives an inverted read back plain: bit0 (0) * 16
    (18, "Inverted value remembered", "K:~0xM010200_I:{recall}*16_0xH600074=5"),
    # the pause's Remember comes later but is worked out first, so the recall before it has it
    (19, "Remembered by the pause", "I:{recall}_0xH0000b0=8_K:0xG6a1228&536870911_P:{recall}=1"),
    # a remembered sum is tagged with its last part's size, a byte, and not cut to it
    (22, "A sum of bytes remembered", "A:0xH010110_K:0xH010120_I:{recall}*16_0xH600502=3"),
    (7, "The moment it moves", "I:d0xG6a1228&536870911_0xH000050=9_I:0xG6a1228&536870911_0xH000050=0"),
]
import os
if os.environ.get("BIG"):
    # 700 more, each on its own 32-bit value: about 2.8 KB a snapshot
    ACH = ACH + [(100 + i, f"Filler {i}", f"0xX{0x700000 + 4 * i:x}=4294967295") for i in range(700)]
if os.environ.get("BYTES"):
    # BYTES more, each on its own byte: as many addresses as Super Smash Bros. Brawl and more
    ACH = ACH + [(20000 + i, f"Byte {i}", f"0xH{0x720000 + 2 * i:x}=255") for i in range(int(os.environ["BYTES"]))]
if os.environ.get("NODES"):
    # NODES more, each through the pointer to its own offset
    ACH = ACH + [(2000 + i, f"Chain {i}", f"I:0xG6a1228&536870911_0xG{0x1000 + 4 * i:06x}=4294967295") for i in range(int(os.environ["NODES"]))]
if os.environ.get("NODES8"):
    # NODES8 more, each a byte through the pointer: room in the list runs out before the snapshot
    ACH = ACH + [(9000 + i, f"Byte chain {i}", f"I:0xG6a1228&536870911_0xH{0x1000 + i:06x}=255") for i in range(int(os.environ["NODES8"]))]
if os.environ.get("SET_FILE"):                 # another set, for ps2_same.py: [[id, title, MemAddr], ...]
    ACH = json.load(open(os.environ["SET_FILE"]))
SET = {"Success": True, "GameId": 9999, "Title": "Fake Galaxy", "ConsoleId": int(os.environ.get("CONSOLE", "21")),
       "ImageIconUrl": "http://127.0.0.1/x.png", "RichPresenceGameId": 9999, "RichPresencePatch": os.environ.get("RICH", ""),
       "Sets": [{"AchievementSetId": 1, "GameId": 9999, "Title": None, "Type": "core",
                 "ImageIconUrl": "http://127.0.0.1/x.png",
                 "Achievements": [{"ID": i, "Title": t, "Description": t, "Flags": 3, "Points": 5,
                                   "MemAddr": m, "Author": "x", "BadgeName": "00001",
                                   "Created": 1, "Modified": 1} for i, t, m in ACH],
                 "Leaderboards": []}]}
if os.environ.get("SETS"):                     # all sets as they are, for ps2_full.py: a file with SET["Sets"]
    SET["Sets"] = json.load(open(os.environ["SETS"]))


class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def reply(self, obj, code=200):
        b = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def do_GET(self):
        path = urllib.parse.urlparse(self.path).path
        if path.endswith("API_GetGameList.php"):
            self.reply([{"ID": 9999, "Title": "Fake Galaxy", "ConsoleID": SET["ConsoleId"], "NumAchievements": len(ACH)},
                        {"ID": 9997, "Title": "Pok\u00e9 Quest | Poke Bouken", "ConsoleID": SET["ConsoleId"], "NumAchievements": 7},
                        {"ID": 9998, "Title": "Fake Galaxy [Subset - Extra]", "ConsoleID": SET["ConsoleId"], "NumAchievements": 1}])
        elif path.endswith("API_GetUserCompletionProgress.php"):
            self.reply({"Count": 1, "Total": 1, "Results": [{"GameID": 9999, "Title": "Fake Galaxy", "ConsoleID": SET["ConsoleId"], "ConsoleName": "PlayStation 2",
                        "MaxPossible": len(ACH), "NumAwarded": 3, "NumAwardedHardcore": 1}]})
        elif path.endswith("API_GetGameHashes.php"):
            self.reply({"Results": [{"MD5": os.environ.get("FAKE_RA_HASH", "0123456789abcdef0123456789abcdef"), "Name": "Fake Galaxy (USA) (En,Fr,Es)"},
                                    {"MD5": "fedcba9876543210fedcba9876543210", "Name": "Fake Galaxy (Europe) (En,Fr,De,Es,It)"},
                                    {"MD5": "00000000000000000000000000000001", "Name": "Fake Galaxy (USA) (Pt) (v1.0) (Fans)"}]})
        else:
            self.reply({"Success": False}, 404)

    def do_POST(self):
        n = int(self.headers.get("Content-Length", 0))
        q = urllib.parse.parse_qs(self.rfile.read(n).decode() + "&" + urllib.parse.urlparse(self.path).query)
        r = q.get("r", [""])[0]
        if r == "login2":
            self.reply({"Success": True, "User": "tester", "DisplayName": "tester", "Token": "tok",
                        "Score": 0, "SoftcoreScore": 0, "Messages": 0})
        elif r == "achievementsets":
            self.reply(SET)
        elif r == "gameid":
            self.reply({"Success": True, "GameID": 9999})
        elif r == "hashlibrary":                    # for counts.py: {hash: game id}
            self.reply({"Success": True, "MD5List": json.load(open(os.environ["HASHES"])) if "HASHES" in os.environ else {}})
        elif r == "startsession":
            self.reply({"Success": True, "Unlocks": [{"ID": int(i), "When": 1} for i in os.environ.get("UNLOCKED", "").split()], "HardcoreUnlocks": []})
        elif r == "awardachievement":
            a = q.get("a", ["?"])[0]
            print(f"UNLOCK {a}", flush=True)
            self.reply({"Success": True, "Score": 5, "SoftcoreScore": 5, "AchievementID": int(a),
                        "AchievementsRemaining": 5 - int(a)})
        else:
            self.reply({"Success": True})


HTTPServer(("127.0.0.1", int(sys.argv[1])), H).serve_forever()

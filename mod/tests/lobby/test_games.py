"""Whole games of Duel and pool between two whole mods through the real lobby server.

    test_games.py <test_duel_online.exe> <duel_side.dll> [mode...]

Only on 127.0.0.1. The mods press the menu's own buttons, see ConnectLobby in test_duel_online.cpp.
Afterwards nothing secret may be in what the mods and the server have written.
"""
import os
import subprocess
import sys

from relay_client import Server

SECRET = ("zebra", "quokka", "wrong one")


def main():
    exe, dll = sys.argv[1:3]
    folder = os.path.join(os.path.dirname(os.path.abspath(dll)), "duel_online")
    bad = 0
    # 0 a match and its rematch, 2 a slow line, 8 pool, 9 its hard moments, 10 leaving pool and lost lines, 11 leaving,
    # 12 a lost line, 13 a mod of another version: both read why, 16 guests who come and go
    # The modes: 2 the other one creates the lobby, h it is hidden, o it has no password
    whole, short = ["0", "2", "8", "9", "10", "11", "12", "13", "16"], ["0", "8", "10", "12", "13", "16"]
    for mode in sys.argv[3:] or ("lobby", "lobby2", "lobbyo", "lobby2o", "lobbyh", "lobby2h", "lobbyho", "lobby2ho"):
        server = Server("--rate", 100000000, "--burst", 100000000, "--join-every", 0.001, "--join-burst", 1000, "--report", 5)
        try:
            print("=====", mode, flush=True)
            r = subprocess.run([exe, dll, mode, str(server.port)] + (whole if mode in ("lobby", "lobby2o") else short), timeout=400).returncode
            bad += r != 0
        finally:
            server.stop()
        said = "\n".join(server.lines)
        print(server.lines[-2])
        bad += "carried 0," in said
        for side in ("host", "joiner"):
            for name in ("PegglePvP.log", "PegglePvP.old.log", "PegglePvP.ini"):
                try:
                    with open(os.path.join(folder, side, name), "rb") as f:
                        text = f.read().replace(b"\0", b"").decode("latin-1")
                except OSError:
                    continue
                said += text if name != "PegglePvP.ini" else ""
                if name == "PegglePvP.ini" and "Server=127.0.0.1:" not in text:
                    print("the server's address was not kept in", side)
                    bad += 1
                for secret in SECRET:
                    if secret in text.lower():
                        print("FAILED: %r is in %s of %s" % (secret, name, side))
                        bad += 1
        for secret in SECRET + ("127.0.0.1",):
            if secret in said.lower():
                print("FAILED: %r was written into a log" % secret, [l for l in said.splitlines() if secret in l.lower()][:3])
                bad += 1
    print("FAILED" if bad else "all games went well, and nothing secret was written")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

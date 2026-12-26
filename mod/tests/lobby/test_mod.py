"""The mod's side of a lobby (test_lobby.exe) with the real relay between, and with this program in
the place of a player, a stranger or the server. The exchange is written here once more, in Python,
so that a mistake in src/lobby.cpp can't hide behind itself. 127.0.0.1 only.

    python -I tests/lobby/test_mod.py <test_lobby.exe>
"""
import hashlib
import hmac
import os
import secrets
import socket
import subprocess
import sys
import threading
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from relay_client import JOIN, Client, Server, look, relay  # noqa: E402
from test_group import prime  # noqa: E402

EXE = ""
P = prime()
SIZE = 384
I_AM, PROVES, WRONG = 1, 2, 3


def mac(key, data):
    return hmac.new(key, data, hashlib.sha256).digest()


def number(n):
    return n.to_bytes(SIZE, "big")


class Words:
    def __init__(self, name, password):
        self.id = hashlib.pbkdf2_hmac("sha256", name.encode(), b"PegglePvP lobby 1 name\0", 100000, 16)
        self.w = hashlib.pbkdf2_hmac("sha256", password.encode(), b"PegglePvP lobby 1 password\0" + name.encode(), 600000, 32)
        if not password:                                    # an open lobby: anyone knows this
            self.w = hashlib.sha256(b"PegglePvP lobby 2 no password\0" + name.encode()).digest()
        h = b"".join(mac(self.w, b"PegglePvP lobby 1 base\0" + bytes([i])) for i in range(12))
        self.g = pow(int.from_bytes(h, "big") & ((1 << (8 * SIZE - 1)) - 1), 2, P)


class Side:
    """One player's half."""

    def __init__(self, words, host):
        self.words, self.host = words, host
        self.x = secrets.randbelow((P - 1) // 2 - 1) + 1
        self.mine = number(pow(words.g, self.x, P))

    def meet(self, theirs):
        z = number(pow(int.from_bytes(theirs, "big"), self.x, P))
        guest, host = (theirs, self.mine) if self.host else (self.mine, theirs)
        salt = hashlib.sha256(b"PegglePvP lobby 1\0" + self.words.id + guest + host).digest()
        root = mac(salt, z + self.words.w)
        self.guest_proof = mac(root, b"guest proof\0\1")
        self.host_proof = mac(root, b"host proof\0\1")


class Mod:
    """test_lobby.exe in the background."""

    def __init__(self, *args):
        self.lines = []
        self.p = subprocess.Popen([EXE] + [str(a) for a in args], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, creationflags=0x08000000 | 0x40)
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        for line in self.p.stdout:
            self.lines.append(line.decode("utf-8", "replace").rstrip("\r\n"))

    def says(self, part, timeout=20):
        end = time.time() + timeout
        while time.time() < end:
            if any(part in l for l in self.lines):
                return True
            time.sleep(0.02)
        return False

    def stop(self):
        try:
            self.p.stdin.write(b"\n")
            self.p.stdin.close()
        except OSError:
            pass
        try:
            self.p.wait(10)
        except subprocess.TimeoutExpired:
            self.p.kill()


NAME, PASSWORD = "my lobby", "secret 1"
WORDS = None
LISTENING, FAILED, CLOSED = "1 ", "4 ", "5 "


class Lobby(unittest.TestCase):
    def setUp(self):
        self.server = Server("--join-every", 0.001, "--join-burst", 1000, "--misses-per-minute", 100000)
        self.addCleanup(self.server.stop)
        self.port = self.server.port

    def mod(self, *args):
        m = Mod(*args)
        self.addCleanup(m.stop)
        return m

    def host(self, password="Secret 1 ", *listed):
        m = self.mod("create", self.port, "My  Lobby", password, *listed)
        self.assertTrue(m.says(LISTENING), m.lines)
        return m

    def join(self, words):
        c = Client(self.port, JOIN, words.id)
        self.assertEqual(c.answer, relay.YES)
        side = Side(words, False)
        c.send(relay.C_DATA, bytes([I_AM, 1]) + side.mine)
        reply = c.data(10)
        self.assertEqual((reply[:2], len(reply), reply[2 + SIZE:]), (bytes([I_AM, 1]), 2 + SIZE + 8, side.mine[:8]))
        side.meet(reply[2:2 + SIZE])
        return c, side

    def test_words(self):
        out = subprocess.run([EXE, "words", NAME, PASSWORD], stdout=subprocess.PIPE, timeout=60).stdout.decode().split()
        self.assertEqual(out, [WORDS.id.hex(), WORDS.w.hex(), number(WORDS.g).hex()])

    def test_two_mods(self):
        r = subprocess.run([EXE, "net", str(self.port)], stdout=subprocess.PIPE, timeout=120)
        self.assertEqual(r.returncode, 0, r.stdout.decode())

    def test_a_player_written_here(self):
        host = self.host()
        c, side = self.join(WORDS)
        c.send(relay.C_DATA, bytes([PROVES]) + side.guest_proof)
        self.assertEqual(c.data(10), bytes([PROVES]) + side.host_proof)
        c.data(10)                                          # the game's first message, encrypted
        c.send(relay.C_DATA, b"\0" * 40)                    # and nonsense in the place of ours
        self.assertTrue(host.says(LISTENING + "The data was changed on the way"), host.lines)
        self.assertTrue(c.gone(5))                          # sent away, and the lobby waits for somebody better
        c, side = self.join(WORDS)
        c.send(relay.C_DATA, bytes([PROVES]) + side.guest_proof)
        self.assertEqual(c.data(10), bytes([PROVES]) + side.host_proof)
        self.assertFalse(host.says(CLOSED, 0.1), host.lines)

    def test_an_open_lobby(self):
        """Without a password: the same exchange with words that anyone knows, still encrypted."""
        host = self.host("-", "listed")
        self.assertEqual(look(self.port), [(b"my lobby", 0, 0, 1)])
        out = subprocess.run([EXE, "list", str(self.port)], stdout=subprocess.PIPE, timeout=60).stdout.decode().split("\r\n")
        self.assertEqual(out[:2], ["my lobby|0|0|0", "that is all"])
        c, side = self.join(WORDS)                          # a password where there is none: told so, and it counts for nothing
        c.send(relay.C_DATA, bytes([PROVES]) + side.guest_proof)
        self.assertEqual(c.data(10), bytes([WRONG, 1]))
        self.assertTrue(c.gone(5))
        c, side = self.join(Words(NAME, ""))
        c.send(relay.C_DATA, bytes([PROVES]) + side.guest_proof)
        self.assertEqual(c.data(10), bytes([PROVES]) + side.host_proof)
        self.assertGreater(len(c.data(10)), 16)
        self.assertEqual(look(self.port), [(b"my lobby", 0, 0, 2)])
        self.assertFalse(any("so far" in l for l in host.lines), host.lines)

    def test_no_password_is_no_key(self):
        """A lobby with a password never lets in who says that there is none."""
        host = self.host("Secret 1 ", "listed")
        self.assertEqual(look(self.port), [(b"my lobby", 1, 0, 1)])
        c, side = self.join(Words(NAME, ""))
        c.send(relay.C_DATA, bytes([PROVES]) + side.guest_proof)
        self.assertEqual(c.data(10), bytes([WRONG]))
        self.assertTrue(c.gone(5))
        self.assertTrue(host.says("so far: 1."), host.lines)

    def test_a_guest_who_does_nothing_useful(self):
        """Anyone can prove themselves to an open lobby. It must survive whatever they do then."""
        host = self.host("-")
        for bad in (b"", b"x", b"\0" * 17, os.urandom(8192), None):
            c, side = self.join(Words(NAME, ""))
            c.send(relay.C_DATA, bytes([PROVES]) + side.guest_proof)
            self.assertEqual(c.data(10), bytes([PROVES]) + side.host_proof)
            if bad is None:
                c.cut()
            else:
                c.send(relay.C_DATA, bad)
                self.assertTrue(c.gone(30), len(bad))
            c.close()
        c, side = self.join(Words(NAME, ""))
        self.assertEqual([l for l in host.lines if l[:2] in (FAILED, CLOSED)], [])

    def test_versions(self):
        old = self.mod("list", self.listen_as(b"PGLR\x01\x06\0\0"))
        self.assertTrue(old.says("The lobby server is too old for this mod."), old.lines)
        new = self.mod("create", self.listen_as(b"PGLR\x03\x06\0\0"), NAME, PASSWORD)
        self.assertTrue(new.says("This mod is too old for the lobby server."), new.lines)

    def listen_as(self, answer):
        """A server that says this to one caller."""
        s = socket.socket()
        s.bind(("127.0.0.1", 0))
        s.listen(1)
        s.settimeout(20)
        self.addCleanup(s.close)

        def serve():
            try:
                conn, _ = s.accept()
                self.addCleanup(conn.close)
                conn.sendall(answer)
            except OSError:
                pass
        threading.Thread(target=serve, daemon=True).start()
        return s.getsockname()[1]

    def test_damaged_lists(self):
        def frame(payload, kind=relay.S_LIST):
            return b"PGLR\x02\0\0\0" + relay.FRAME.pack(len(payload), kind) + payload
        ok = b"\1\0\1\x08my lobby"
        good = self.mod("list", self.listen_as(frame(ok)))
        self.assertTrue(good.says("that is all"), good.lines)
        self.assertEqual(good.lines[0], "my lobby|1|0|0")
        for bad in (ok[:-1], ok + b"\0", ok + ok[:3], b"\2" + ok[1:], b"\1\x09\1\1a", b"\1\0\x09\1a", b"\0\0\1\0", b"\0\0\1\2%s", b"\0\0\1\2\xff\xfe",
                    b"\0\0\1\x08^ff0000^", ok * 65, os.urandom(1500), b"\0" * 8000):
            m = self.mod("list", self.listen_as(frame(bad)))
            self.assertTrue(m.says("damaged list"), (bad[:20], m.lines))
            self.assertEqual(len(m.lines), 1)               # nothing of it is shown
        for bad, part in ((frame(ok, relay.S_DATA), "damaged list"), (b"PGLR\x02\0\0\0" + b"\xff\xff\x12", "lobby server"),
                          (b"PGLR\x02\0\0\0", "as it should"), (b"PGLR\x02\x05\0\0", "Too many refreshes"), (b"<html>  ", "isn't a lobby server")):
            m = self.mod("list", self.listen_as(bad))
            self.assertTrue(m.says(part, 25), (bad, m.lines))

    def test_guessing(self):
        host = self.host()
        for n in range(1, 11):
            c, side = self.join(Words(NAME, "guess %d" % n))
            c.send(relay.C_DATA, bytes([PROVES]) + side.guest_proof)
            self.assertEqual(c.data(10), bytes([WRONG]))    # nothing to learn from but this
            self.assertTrue(c.gone(5))
            if n < 10:
                self.assertTrue(host.says("so far: %d." % n), host.lines)
        self.assertTrue(host.says(FAILED + "Too many wrong passwords"), host.lines)
        time.sleep(0.3)
        self.assertEqual(Client(self.port, JOIN, WORDS.id).answer, relay.NO_LOBBY)

    def test_nonsense_from_a_guest(self):
        host = self.host()
        good = Side(WORDS, False).mine
        for bad in (b"", b"\0", bytes([I_AM]), bytes([I_AM, 1]), bytes([I_AM, 1]) + good[:-1], bytes([I_AM, 1]) + good + b"x",
                    bytes([I_AM, 1]) + number(0), bytes([I_AM, 1]) + number(1), bytes([I_AM, 1]) + number(P - 1),
                    bytes([I_AM, 1]) + number(P), bytes([I_AM, 1]) + b"\xff" * SIZE, bytes([PROVES]) + b"x" * 32,
                    bytes([WRONG]), bytes([9]) * 100, os.urandom(8192)):
            c = Client(self.port, JOIN, WORDS.id)
            self.assertEqual(c.answer, relay.YES)
            c.send(relay.C_DATA, bad)
            if bad:
                self.assertTrue(c.gone(5), bad[:4])
                self.assertEqual(c.last, [])
            c.close()
        c = Client(self.port, JOIN, WORDS.id)               # another version: told so
        c.send(relay.C_DATA, bytes([I_AM, 2]) + b"longer than now" * 40)
        self.assertEqual(c.data(), bytes([I_AM, 1]))
        self.assertTrue(c.gone(5))
        self.assertTrue(host.says("different version"), host.lines)
        c, side = self.join(WORDS)                          # and none of that counts as a wrong password
        c.send(relay.C_DATA, bytes([PROVES]) + side.guest_proof)
        self.assertEqual(c.data(10), bytes([PROVES]) + side.host_proof)
        self.assertFalse(any("so far" in l for l in host.lines), host.lines)

    def test_a_silent_guest(self):
        host = self.host()
        c = Client(self.port, JOIN, WORDS.id)
        start = time.time()
        self.assertTrue(c.gone(15))                         # sent away, so that the friend can come
        self.assertGreater(time.time() - start, 8)
        c, side = self.join(WORDS)
        c.send(relay.C_DATA, bytes([PROVES]) + side.guest_proof)
        self.assertEqual(c.data(10), bytes([PROVES]) + side.host_proof)
        self.assertTrue(c.gone(40))                         # we say nothing more, so there is no game; the lobby stays
        self.assertFalse(host.says(CLOSED, 0.1), host.lines)
        self.join(WORDS)

    def test_server_stops(self):
        host = self.host()
        both = self.mod("both", self.port, 30)
        self.assertTrue(both.says("connected"), both.lines)
        self.server.stop()
        self.assertTrue(host.says(FAILED + "The lobby server is stopping"), host.lines)
        self.assertTrue(both.says("guest 5 The lobby server is stopping"), both.lines)
        self.assertTrue(both.says("host 5 The lobby server is stopping"), both.lines)
        self.server.start()                                 # and everything works again
        r = subprocess.run([EXE, "net", str(self.port)], stdout=subprocess.PIPE, timeout=120)
        self.assertEqual(r.returncode, 0, r.stdout.decode())

    def test_server_falls_over(self):
        host = self.host()
        both = self.mod("both", self.port, 30)
        self.assertTrue(both.says("connected"), both.lines)
        self.server.kill()
        for m, part in ((host, FAILED + "The connection to the lobby server was lost"), (both, "guest 5 The connection to the lobby"),
                        (both, "host 5 The connection to the lobby")):
            self.assertTrue(m.says(part), m.lines)


class FakeServer(unittest.TestCase):
    """What a lobby server that has fallen into wrong hands can and can't do."""

    def listen(self):
        s = socket.socket()
        s.bind(("127.0.0.1", 0))
        s.listen(1)
        s.settimeout(20)
        self.addCleanup(s.close)
        return s, s.getsockname()[1]

    def client(self, conn):
        c = Client.__new__(Client)
        c.s, c.buf = conn, b""
        self.addCleanup(c.close)
        return c

    def test_something_else_there(self):
        for answer, part in ((b"HTTP/1.1 400 Bad Request\r\n\r\n", "isn't a lobby server"), (b"", "hung up"),
                             (b"PGLR\x01\0\0\0", "server is too old"), (b"PGLR\x02\x63\0\0", "didn't understand"),
                             (b"PGLR\x02\x05\0\0", "Too many tries"), (b"PGLR\x02\x04\0\0", "full"),
                             (b"PGLR\x02\0\0\0" + b"\xff\xff\0", "lost")):
            door, port = self.listen()
            m = Mod("create", port, NAME, PASSWORD)
            self.addCleanup(m.stop)
            conn, _ = door.accept()
            conn.sendall(answer)
            if not answer:
                conn.close()
            self.assertTrue(m.says(part), (answer, m.lines))
            conn.close()

    def test_what_the_server_sees(self):
        """Everything between two mods, read and changed by the server."""
        door, port = self.listen()
        door.listen(2)
        both = Mod("both", port, 30)
        self.addCleanup(both.stop)
        host = self.client(door.accept()[0])
        seen = host.exactly(relay.HELLO.size, 20)
        host.raw(relay.REPLY.pack(relay.MAGIC, relay.VERSION, 0, 0))
        guest = self.client(door.accept()[0])
        seen += guest.exactly(relay.HELLO.size, 20)
        guest.raw(relay.REPLY.pack(relay.MAGIC, relay.VERSION, 0, 0))
        host.send(relay.S_CAME)
        for source, to in ((guest, host), (host, guest), (guest, host), (host, guest)):
            part = source.data(10)
            seen += part
            to.send(relay.S_DATA, part)
        first = host.data(10)
        seen += first
        for word in (b"both", b"long enough", hashlib.pbkdf2_hmac("sha256", b"long enough", b"PegglePvP lobby 1 password\0both", 600000, 32),
                     hashlib.sha256(b"both").digest(), hashlib.sha256(b"both").digest()[:16]):
            self.assertNotIn(word, seen)
        guest.send(relay.S_DATA, first[:-1] + bytes([first[-1] ^ 1]))    # one bit
        self.assertTrue(both.says("changed on the way", 15), both.lines)

    def test_in_the_middle(self):
        """The server plays the host itself. It learns whether one guess is right, and no more."""
        door, port = self.listen()
        m = Mod("join", port, NAME, PASSWORD)
        self.addCleanup(m.stop)
        guest = self.client(door.accept()[0])
        guest.exactly(relay.HELLO.size, 20)
        guest.raw(relay.REPLY.pack(relay.MAGIC, relay.VERSION, 0, 0))
        side = Side(Words(NAME, "a guess"), True)
        theirs = guest.data(10)[2:]
        side.meet(theirs)
        guest.send(relay.S_DATA, bytes([I_AM, 1]) + Side(WORDS, True).mine + b"notyours")    # meant for another try: passed over
        guest.send(relay.S_DATA, bytes([I_AM, 1]) + side.mine + theirs[:8])
        self.assertNotEqual(guest.data(10)[1:], side.guest_proof)
        guest.send(relay.S_DATA, bytes([PROVES]) + side.host_proof)
        self.assertTrue(m.says("doesn't know the password"), m.lines)


if __name__ == "__main__":
    import warnings
    warnings.simplefilter("ignore", ResourceWarning)
    EXE = os.path.abspath(sys.argv.pop(1))
    WORDS = Words(NAME, PASSWORD)
    unittest.main(verbosity=2, warnings="ignore")

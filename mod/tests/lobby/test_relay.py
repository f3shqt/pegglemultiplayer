"""Tests of server/peggle_lobby.py: the real program, on 127.0.0.1 only, against clients that
behave and clients that don't.

    python -I tests/lobby/test_relay.py
"""
import os
import socket
import struct
import sys
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from relay_client import JOIN, OPEN, Client, Gone, Server, look, relay, shown  # noqa: E402

A, B, C = b"lobby-a-0123456!", b"lobby-b-0123456!", b"lobby-c-0123456!"


def pair(port, key=A, **more):
    host = Client(port, OPEN, key, **more)
    assert host.answer == relay.YES, host.answer
    guest = Client(port, JOIN, key, **more)
    assert guest.answer == relay.YES, guest.answer
    assert host.recv() == (relay.S_CAME, b"")
    return host, guest


class Once(unittest.TestCase):
    """One relay for the tests that leave it as they found it."""

    @classmethod
    def setUpClass(cls):
        cls.server = Server("--frames", 100000, "--misses-per-minute", 100000, "--join-every", 0.001, "--join-burst", 1000)
        cls.port = cls.server.port

    @classmethod
    def tearDownClass(cls):
        log = cls.server.log()
        code = cls.server.stop()
        assert code == 0, (code, log)
        assert "Traceback" not in log and "Error" not in log, log
        # Nothing that tells who was there or which lobby
        for secret in ("127.0.0", "lobby-", "zebra", A.hex(), B.hex()):
            assert secret not in cls.server.log(), secret

    def test_carries_both_ways(self):
        host, guest = pair(self.port)
        for size in (0, 1, 17, 4096, 8192):
            block = os.urandom(size)
            host.send(relay.C_DATA, block)
            self.assertEqual(guest.recv(), (relay.S_DATA, block))
            guest.send(relay.C_DATA, block[::-1])
            self.assertEqual(host.recv(), (relay.S_DATA, block[::-1]))
        # Many small ones in one go, cut anywhere
        blocks = [os.urandom(i % 50) for i in range(2000)]
        stream = b"".join(relay.FRAME.pack(len(b), relay.C_DATA) + b for b in blocks)
        for at in range(0, len(stream), 777):
            host.raw(stream[at:at + 777])
        for b in blocks:
            self.assertEqual(guest.recv(), (relay.S_DATA, b))
        host.close(), guest.close()

    def test_answers(self):
        host = Client(self.port, OPEN, A)
        self.assertEqual(host.answer, relay.YES)
        self.assertEqual(Client(self.port, OPEN, A).answer, relay.TAKEN)
        self.assertEqual(Client(self.port, JOIN, B).answer, relay.NO_LOBBY)
        guest = Client(self.port, JOIN, A)
        self.assertEqual(guest.answer, relay.YES)
        self.assertEqual(Client(self.port, JOIN, A).answer, relay.FULL)
        for version in (1, 3):                          # the mod before this one, and one to come
            other = Client(self.port, OPEN, A, version=version)
            self.assertEqual((other.answer, other.version), (relay.OTHER_VERSION, relay.VERSION))
            self.assertTrue(other.gone(3))
        self.assertEqual(Client(self.port, 9, A).answer, relay.NOT_UNDERSTOOD)
        host.close(), guest.close()

    def test_not_a_mod(self):
        for junk in (b"GET / HTTP/1.1\r\nHost: x\r\n\r\n", b"\x16\x03\x01\x02\x00\x01", b"P", b"PGL", b"PGLX" + b"\0" * 20,
                     b"\0" * 40, os.urandom(40), b"SSH-2.0-x\r\n", os.urandom(5000)):
            c = Client(self.port, hello=False)
            c.raw(junk)
            if junk in (b"P", b"PGL"):      # could still become a mod: waits for the rest
                self.assertTrue(c.silent(0.3))
                c.raw(b"!!!")
            with self.assertRaises(Gone):   # no answer at all
                c.exactly(1, 3)
        host, guest = pair(self.port)       # and it still works
        host.close(), guest.close()

    def test_frames(self):
        host, guest = pair(self.port)
        host.send(relay.C_PING, b"12345678")
        self.assertEqual(host.recv(), (relay.S_PONG, b"12345678"))
        self.assertTrue(guest.silent())
        host.send(relay.C_PING, b"x" * 17)              # too long
        self.assertTrue(host.gone(3))
        self.assertEqual(guest.recv(), (relay.S_LEFT, b""))
        self.assertTrue(guest.gone(3))
        for bad in (relay.FRAME.pack(8193, relay.C_DATA) + b"x" * 8193, relay.FRAME.pack(0, 99), relay.FRAME.pack(65535, 7)):
            host, guest = pair(self.port)
            host.raw(bad)
            self.assertTrue(host.gone(3))
            self.assertEqual(host.last, [])
            guest.close()
        host = Client(self.port, OPEN, A)               # nobody there yet: lost, not kept
        for _ in range(100):
            host.send(relay.C_DATA, b"x" * 8192)
        host.send(relay.C_PING, b"read all that?")
        self.assertEqual(host.recv(10), (relay.S_PONG, b"read all that?"))
        guest = Client(self.port, JOIN, A)
        self.assertEqual(host.recv(), (relay.S_CAME, b""))
        host.send(relay.C_DATA, b"now")
        self.assertEqual(guest.recv(), (relay.S_DATA, b"now"))
        host.close(), guest.close()

    def test_leaving(self):
        host, guest = pair(self.port)
        guest.send(relay.C_DATA, b"bye")
        guest.s.shutdown(socket.SHUT_WR)                # as the mod does
        self.assertEqual(host.recv(), (relay.S_DATA, b"bye"))
        self.assertEqual(host.recv(), (relay.S_LEFT, b""))
        self.assertTrue(guest.gone(3))
        guest = Client(self.port, JOIN, A)              # the lobby is still there
        self.assertEqual(guest.answer, relay.YES)
        self.assertEqual(host.recv(), (relay.S_CAME, b""))
        host.send(relay.C_DATA, b"last words")
        host.close()                                    # the one who opened it goes: the lobby goes
        self.assertEqual(guest.recv(), (relay.S_DATA, b"last words"))
        self.assertEqual(guest.recv(), (relay.S_LEFT, b""))
        self.assertTrue(guest.gone(3))
        self.assertEqual(Client(self.port, JOIN, A).answer, relay.NO_LOBBY)
        host, guest = pair(self.port)                   # a cut line: the same
        guest.cut()
        self.assertEqual(host.recv(), (relay.S_LEFT, b""))
        host.cut()
        time.sleep(0.2)
        self.assertEqual(Client(self.port, JOIN, A).answer, relay.NO_LOBBY)

    def test_sending_away(self):
        host, guest = pair(self.port)
        guest.send(relay.C_SEND_AWAY)                   # only the one who opened the lobby may
        self.assertTrue(guest.gone(3))
        self.assertEqual(host.recv(), (relay.S_LEFT, b""))
        host.send(relay.C_SEND_AWAY)                    # nobody there: nothing happens
        guest = Client(self.port, JOIN, A)
        self.assertEqual(host.recv(), (relay.S_CAME, b""))
        for n in range(5):
            host.send(relay.C_DATA, b"wrong password")
            host.send(relay.C_SEND_AWAY)
            self.assertEqual(guest.recv(), (relay.S_DATA, b"wrong password"))   # still hears why
            self.assertTrue(guest.gone(3))
            self.assertEqual(guest.last, [])
            self.assertTrue(host.silent(0.1))           # no news for the one who asked
            guest = Client(self.port, JOIN, A)
            self.assertEqual(guest.answer, relay.YES)
            self.assertEqual(host.recv(), (relay.S_CAME, b""))
        guest.send(relay.C_DATA, b"ok")
        self.assertEqual(host.recv(), (relay.S_DATA, b"ok"))
        host.close(), guest.close()

    def test_sent_away_for_good(self):
        host, guest = pair(self.port)
        host.send(relay.C_SEND_AWAY, b"\1")
        self.assertTrue(guest.gone(3))
        self.assertEqual(guest.last, [(relay.S_END, bytes([relay.END_SENT_AWAY]))])
        self.assertTrue(host.silent(0.1))
        self.assertEqual(Client(self.port, JOIN, A).answer, relay.SENT_AWAY)
        friend = Client(self.port, JOIN, A, source="127.0.0.2")     # others still can
        self.assertEqual((friend.answer, host.recv()), (relay.YES, (relay.S_CAME, b"")))
        friend.send(relay.C_DATA, b"hello")
        self.assertEqual(host.recv(), (relay.S_DATA, b"hello"))
        host.close(), friend.close()
        time.sleep(0.2)
        host, guest = pair(self.port)                   # and a new lobby knows nothing of it
        host.close(), guest.close()

    # ---------------------------------------------------------------- the list
    def test_list(self):
        self.assertEqual(look(self.port), [])
        hidden = Client(self.port, OPEN, C)
        self.assertEqual(look(self.port), [])           # nothing at all about a hidden one
        a = Client(self.port, OPEN, A, more=shown(b"zebra's lobby", 1, 0))
        b = Client(self.port, OPEN, B, more=shown(b"b" * 24, 0, 2))
        self.assertEqual((a.answer, b.answer), (relay.YES, relay.YES))
        self.assertEqual(look(self.port), [(b"zebra's lobby", 1, 0, 1), (b"b" * 24, 0, 2, 1)])
        guest = Client(self.port, JOIN, A)              # a listed one is joined like any other
        self.assertEqual((guest.answer, a.recv()), (relay.YES, (relay.S_CAME, b"")))
        a.send(relay.C_GAME, b"\1")
        a.send(relay.C_DATA, b"x")
        self.assertEqual(guest.recv(), (relay.S_DATA, b"x"))        # the other player hears nothing of that
        self.assertEqual(look(self.port)[0], (b"zebra's lobby", 1, 1, 2))
        guest.close()
        self.assertEqual(a.recv(), (relay.S_LEFT, b""))
        self.assertEqual(look(self.port)[0], (b"zebra's lobby", 1, 1, 1))
        a.close()
        time.sleep(0.2)
        self.assertEqual(look(self.port), [(b"b" * 24, 0, 2, 1)])
        b.cut(), hidden.close()
        time.sleep(0.2)
        self.assertEqual(look(self.port), [])

    def test_name_taken(self):
        """The same name twice in the list would only confuse, whatever number goes with it."""
        a = Client(self.port, OPEN, A, more=shown(b"zebra"))
        self.assertEqual(Client(self.port, OPEN, B, more=shown(b"zebra")).answer, relay.TAKEN)
        self.assertEqual(Client(self.port, OPEN, A, more=shown(b"zebra 2")).answer, relay.TAKEN)
        a.close()

    def test_nasty_names(self):
        for name in (b"", b" ", b" a", b"a ", b"a  b", b"A", b"a\nb", b"a\0", b"\0", b"^ff0000^a", b"%s%n", b"a\\b", b"a|b", b"a/b", b"<b>", b"a:b", b"\xc3\xa4",
                     b"\xff", b"\x7f", b"\x1b[2j", b"a\n", b"$(x)", b"`x`", b"a\tb", b"a" * 25, b"a" * 300):
            self.assertEqual(Client(self.port, OPEN, A, more=shown(name)).answer, relay.NOT_UNDERSTOOD, name)
        for more in (shown(b"a", 2), shown(b"a", 255), shown(b"a", 0, 3), shown(b"a", 0, 255), b"\1", b"\1\0"):
            self.assertEqual(Client(self.port, OPEN, A, more=more).answer, relay.NOT_UNDERSTOOD, more)
        for what in (JOIN, relay.LIST):                 # these say nothing more
            self.assertEqual(Client(self.port, what, more=shown(b"zebra")).answer, relay.NOT_UNDERSTOOD)
        self.assertEqual(Client(self.port, relay.LIST, A).answer, relay.NOT_UNDERSTOOD)
        self.assertEqual(Client(self.port, OPEN, A, size=65535).answer, relay.NOT_UNDERSTOOD)   # does not wait for so much
        self.assertEqual(look(self.port), [])

    def test_name_in_pieces(self):
        whole = relay.HELLO.pack(relay.MAGIC, relay.VERSION, OPEN, 7, A) + shown(b"zebra")
        c = Client(self.port, hello=False)
        for i in range(len(whole)):
            c.raw(whole[i:i + 1])
            time.sleep(0.005)
        self.assertEqual(c.read_answer(), relay.YES)
        self.assertEqual(look(self.port), [(b"zebra", 1, 0, 1)])
        c.close()
        time.sleep(0.2)
        c = Client(self.port, hello=False)              # all at once, with a frame behind it
        c.raw(whole + relay.FRAME.pack(1, relay.C_GAME) + b"\2" + relay.FRAME.pack(2, relay.C_PING) + b"hi")
        self.assertEqual((c.read_answer(), c.recv()), (relay.YES, (relay.S_PONG, b"hi")))
        self.assertEqual(look(self.port), [(b"zebra", 1, 2, 1)])
        c.close()

    def test_changing_the_game(self):
        """Only the one who opened a listed lobby may, and only to a game that there is."""
        for more, who, said in ((shown(b"zebra"), 0, b"\3"), (shown(b"zebra"), 0, b""), (shown(b"zebra"), 0, b"\0\0"),
                                (shown(b"zebra"), 1, b"\1"), (b"", 0, b"\1")):
            host = Client(self.port, OPEN, A, more=more)
            guest = Client(self.port, JOIN, A)
            self.assertEqual(host.recv(), (relay.S_CAME, b""))
            bad = (host, guest)[who]
            bad.send(relay.C_GAME, said)
            self.assertTrue(bad.gone(3))
            host.close(), guest.close()
            time.sleep(0.1)

    def test_many_lobbies_at_once(self):
        pairs = [pair(self.port, bytes([65 + i]) * 16) for i in range(10)]
        for i, (h, g) in enumerate(pairs):
            h.send(relay.C_DATA, b"to guest %d" % i)
            g.send(relay.C_DATA, b"to host %d" % i)
        for i, (h, g) in enumerate(pairs):
            self.assertEqual(g.recv(), (relay.S_DATA, b"to guest %d" % i))
            self.assertEqual(h.recv(), (relay.S_DATA, b"to host %d" % i))
            h.close(), g.close()

    def test_nonsense_after_the_hello(self):
        import random
        rnd = random.Random(7)
        for round in range(60):
            host, guest = pair(self.port)
            who = host if round % 2 else guest
            try:
                for _ in range(rnd.randrange(1, 6)):
                    kind = rnd.choice([0, 0, 1, 2, 3, 16, 17, 20, 255])
                    size = rnd.choice([0, 1, 16, 17, 100, 8192, 8193, 40000])
                    body = os.urandom(rnd.randrange(0, size + 1))    # often shorter than it says
                    who.raw(relay.FRAME.pack(size, kind) + body)
                who.raw(os.urandom(rnd.randrange(0, 3000)))
            except OSError:
                pass
            host.close(), guest.close()
        host, guest = pair(self.port)
        host.send(relay.C_DATA, b"still fine")
        self.assertEqual(guest.recv(), (relay.S_DATA, b"still fine"))
        host.close(), guest.close()


class Limits(unittest.TestCase):
    def serve(self, *args):
        self.server = Server(*args)
        self.addCleanup(self.finish)
        return self.server.port

    def finish(self):
        log = self.server.log()
        self.assertEqual(self.server.stop(), 0, log)
        self.assertNotIn("Traceback", log)
        self.assertNotIn("127.0.0", log)

    def test_connections(self):
        port = self.serve("--connections", 6, "--lobbies", 2)
        held = [Client(port, hello=False) for _ in range(6)]
        full = Client(port, hello=False)
        self.assertEqual(full.read_answer(), relay.RELAY_FULL)      # before it has said a word
        self.assertTrue(full.gone(3))
        for c in held[:4]:
            c.close()
        time.sleep(0.3)
        a, b = Client(port, OPEN, A), Client(port, OPEN, B)
        self.assertEqual((a.answer, b.answer), (relay.YES, relay.YES))
        self.assertEqual(Client(port, OPEN, C).answer, relay.RELAY_FULL)   # lobbies
        a.close()
        time.sleep(0.3)
        self.assertEqual(Client(port, OPEN, C).answer, relay.YES)

    def test_few_addresses_do_not_fill_it(self):
        cfg = relay.arguments([])
        self.assertGreaterEqual(cfg.lobbies, 24 * cfg.lobbies_per_address)      # it takes that many addresses
        self.assertGreaterEqual(cfg.connections, 24 * cfg.per_address)
        self.assertLess(2 * cfg.connections, 512 - 64)  # LimitNOFILE in setup.sh, with those that are being refused

    def test_per_address(self):
        port = self.serve("--per-address", 3)
        mine = [Client(port, hello=False) for _ in range(3)]
        self.assertEqual(Client(port, hello=False).read_answer(), relay.RELAY_FULL)
        other = Client(port, OPEN, A, source="127.0.0.2")           # someone else is not held up by that
        self.assertEqual(other.answer, relay.YES)
        mine[0].close()
        time.sleep(0.3)
        guest = Client(port, JOIN, A)
        self.assertEqual(guest.answer, relay.YES)

    def test_connecting_too_often(self):
        port = self.serve("--tries-per-minute", 20)
        answers = [Client(port, JOIN, B, source="127.0.0.3").answer for _ in range(30)]
        self.assertEqual(answers[:10], [relay.NO_LOBBY] * 10)
        self.assertEqual(answers[-5:], [relay.TOO_MANY] * 5)
        self.assertEqual(Client(port, OPEN, A).answer, relay.YES)   # from another address

    def test_looking_for_lobbies(self):
        port = self.serve("--misses-per-minute", 5)
        host = Client(port, OPEN, A, source="127.0.0.2")
        self.assertEqual(host.answer, relay.YES)
        answers = [Client(port, JOIN, bytes([i]) * 16).answer for i in range(8)]
        self.assertEqual(answers, [relay.NO_LOBBY] * 5 + [relay.TOO_MANY] * 3)
        self.assertEqual(Client(port, JOIN, A).answer, relay.TOO_MANY)      # not even the one that exists
        self.assertEqual(Client(port, JOIN, A, source="127.0.0.4").answer, relay.YES)

    def test_guessing_passwords(self):
        """A password was wrong: the one who opened the lobby sends the other one away, and that counts."""
        port = self.serve("--misses-per-minute", 3, "--join-burst", 100)
        host = Client(port, OPEN, A, source="127.0.0.2")
        answers = []
        for _ in range(5):
            guest = Client(port, JOIN, A)
            answers.append(guest.answer)
            if guest.answer == relay.YES:
                self.assertEqual(host.recv(), (relay.S_CAME, b""))
                host.send(relay.C_SEND_AWAY)
            self.assertTrue(guest.gone(2))
        self.assertEqual(answers, [relay.YES] * 3 + [relay.TOO_MANY] * 2)
        self.assertEqual(Client(port, JOIN, A, source="127.0.0.4").answer, relay.YES)

    def test_guessing_at_one_lobby(self):
        """The mod closes its lobby after ten wrong passwords. One address must not get that far, not even
        when it leaves before it is sent away."""
        for stays in (True, False):
            port = self.serve("--wrong", 4, "--wrong-again", 1800, "--join-burst", 100, "--misses-per-minute", 1000)
            host = Client(port, OPEN, A, source="127.0.0.2")
            answers = []
            for _ in range(8):
                guest = Client(port, JOIN, A)
                answers.append(guest.answer)
                if guest.answer == relay.YES:
                    if not stays:
                        guest.close()
                        self.assertEqual(host.recv(), (relay.S_CAME, b""))
                        self.assertEqual(host.recv(), (relay.S_LEFT, b""))
                    host.send(relay.C_SEND_AWAY)
                    time.sleep(0.05)
                guest.close()
            self.assertEqual(answers, [relay.YES] * 4 + [relay.TOO_MANY] * 4)
            self.assertEqual(Client(port, JOIN, A, source="127.0.0.4").answer, relay.YES)
            self.server.stop()

    def test_keeping_the_place_busy(self):
        """One address comes and goes all the time: a friend from another one gets in all the same."""
        port = self.serve("--join-again", 20, "--join-every", 4, "--join-burst", 5)
        host = Client(port, OPEN, A, source="127.0.0.2")
        answers = []
        for _ in range(10):
            guest = Client(port, JOIN, A)
            answers.append(guest.answer)
            guest.close()
            time.sleep(0.05)
        self.assertEqual(answers, [relay.YES] * 4 + [relay.TOO_MANY] * 6)
        self.assertEqual(Client(port, JOIN, A, source="127.0.0.4").answer, relay.YES)
        host.close()

    def test_lobbies_per_address(self):
        port = self.serve("--lobbies-per-address", 2)
        mine = [Client(port, OPEN, bytes([i]) * 16) for i in range(3)]
        self.assertEqual([c.answer for c in mine], [relay.YES, relay.YES, relay.TOO_MANY_LOBBIES])
        self.assertEqual(Client(port, OPEN, A, source="127.0.0.2").answer, relay.YES)
        mine[0].close()
        time.sleep(0.3)
        self.assertEqual(Client(port, OPEN, B).answer, relay.YES)

    def test_listed_per_address(self):
        port = self.serve("--listed-per-address", 2)
        mine = [Client(port, OPEN, bytes([i]) * 16, more=shown(b"zebra %d" % i)) for i in range(3)]
        self.assertEqual([c.answer for c in mine], [relay.YES, relay.YES, relay.TOO_MANY_LOBBIES])
        hidden, other = Client(port, OPEN, A), Client(port, OPEN, B, more=shown(b"b"), source="127.0.0.2")
        self.assertEqual((hidden.answer, other.answer), (relay.YES, relay.YES))
        self.assertEqual(len(look(port)), 3)
        mine[0].close()
        time.sleep(0.3)
        again = Client(port, OPEN, C, more=shown(b"c"))
        self.assertEqual(again.answer, relay.YES)
        self.assertEqual([l[0] for l in look(port)], [b"zebra 1", b"b", b"c"])

    def test_looking_too_often(self):
        """The list has a limit of its own, and looking does not use up the tries for joining."""
        port = self.serve("--lists-per-minute", 20, "--tries-per-minute", 5)
        host = Client(port, OPEN, A, source="127.0.0.2")
        said = [look(port) for _ in range(25)]
        self.assertEqual(said[:20], [[]] * 20)
        self.assertEqual(said[-1], relay.TOO_MANY)
        self.assertEqual(look(port, source="127.0.0.3"), [])        # others still see it
        self.assertEqual(host.answer, relay.YES)

    def test_longest_list(self):
        port = self.serve("--lobbies", 200, "--connections", 300)
        many = [Client(port, OPEN, b"%016d" % i, more=shown(b"%024d" % i)) for i in range(80)]
        self.assertTrue(all(c.answer == relay.YES for c in many))
        c = Client(port, relay.LIST)
        kind, said = c.recv()
        self.assertEqual((kind, len(said)), (relay.S_LIST, 64 * 28))
        self.assertEqual(len(look(port)), 64)

    def test_list_that_nobody_reads(self):
        """Hundreds ask and take nothing, or go at once. The relay forgets them all."""
        port = self.serve("--lobbies", 100, "--connections", 200, "--slow", 2)
        many = [Client(port, OPEN, b"%016d" % i, more=shown(b"%024d" % i)) for i in range(64)]
        ask = relay.HELLO.pack(relay.MAGIC, relay.VERSION, relay.LIST, 0, b"")
        held = []
        for i in range(400):
            c = Client(port, hello=False, source="127.0.0.%d" % (3 + i % 5))
            try:
                c.raw(ask + b"x" * (i % 3 * 1000))
            except OSError:
                pass
            if i % 2:
                c.cut()
            elif i % 5:
                c.close()
            else:
                held.append(c)
        time.sleep(2.5)
        self.assertEqual(len(look(port)), 64)
        many[0].send(relay.C_PING, b"there?")
        self.assertEqual(many[0].recv(), (relay.S_PONG, b"there?"))

    def test_old_words_arrive(self):
        """Somebody who is still talking when the relay ends the connection hears why all the same."""
        port = self.serve("--wait", 1)
        host = Client(port, OPEN, A)
        end = time.time() + 2.5
        while time.time() < end:
            try:
                host.send(relay.C_DATA, b"x" * 500)
            except OSError:
                break
            time.sleep(0.02)
            if time.time() > end - 1.2:                 # it has ended by now, and this kept coming
                break
        self.assertTrue(host.gone(3))
        self.assertEqual(host.last, [(relay.S_END, bytes([relay.END_OLD]))])

    def test_joining_too_often(self):
        port = self.serve("--join-every", 1, "--join-burst", 3, "--misses-per-minute", 100000)
        host = Client(port, OPEN, A)
        answers = []
        for _ in range(6):
            guest = Client(port, JOIN, A)
            answers.append(guest.answer)
            if guest.answer == relay.YES:
                self.assertEqual(host.recv(), (relay.S_CAME, b""))
                host.send(relay.C_SEND_AWAY)
            guest.gone(2)
        self.assertEqual(answers, [relay.YES] * 3 + [relay.TOO_MANY] * 3)
        time.sleep(1.1)
        self.assertEqual(Client(port, JOIN, A).answer, relay.YES)

    def test_saying_nothing(self):
        port = self.serve("--hello-timeout", 1, "--silence", 2)
        quiet, half = Client(port, hello=False), Client(port, hello=False)
        half.raw(relay.HELLO.pack(relay.MAGIC, relay.VERSION, OPEN, 7, A) + b"\1\0zeb")
        host, guest = pair(port)
        start = time.time()
        self.assertTrue(quiet.gone(4) and half.gone(4))
        self.assertLess(time.time() - start, 3.5)
        kinds = []
        try:
            while time.time() - start < 10:             # the guest keeps talking and reading, the host does not
                guest.send(relay.C_PING)
                try:                                    # reads all the time, as the mod does
                    while True:
                        kinds.append(guest.recv(0.3)[0])
                except TimeoutError:
                    pass
        except (Gone, OSError):
            pass
        self.assertGreater(time.time() - start, 1.9)
        self.assertTrue(host.gone(3))
        self.assertEqual(host.last[-1], (relay.S_END, bytes([relay.END_SILENT])))
        self.assertEqual([k for k, _ in host.last if k != relay.S_END], [])
        self.assertEqual(kinds[-1], relay.S_LEFT)

    def test_slow_reader(self):
        """A client that takes nothing: the sender is held back, the relay keeps little, then lets go."""
        port = self.serve("--slow", 3, "--buffer", 65536, "--rate", 10 ** 9, "--burst", 10 ** 9, "--daily-bytes", 10 ** 12)
        host, guest = pair(port)
        guest.s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 8192)
        host.s.setblocking(False)
        frame = relay.FRAME.pack(8192, relay.C_DATA) + b"z" * 8192
        sent, start = 0, time.time()
        while time.time() - start < 2.0:
            try:
                sent += host.s.send(frame[sent % len(frame):])
            except BlockingIOError:
                time.sleep(0.05)
        # What went in sits in the buffers of this PC and in the relay's small one, no more
        self.assertLess(sent, 16 * 1024 * 1024)
        before = sent
        time.sleep(0.5)
        try:
            sent += host.s.send(frame[sent % len(frame):])
        except BlockingIOError:
            pass
        self.assertLess(sent - before, 200000)          # nearly standing still
        print("a reader that takes nothing held back its sender after %d KiB" % (sent // 1024), end=" ... ", flush=True)
        host.s.setblocking(True)
        host.buf = b""
        kinds = []
        try:
            while True:
                kinds.append(host.recv(8)[0])
        except (Gone, TimeoutError):
            pass
        self.assertIn(relay.S_LEFT, kinds)              # the slow one was let go, the lobby lives on
        guest = Client(port, JOIN, A)
        self.assertEqual(guest.answer, relay.YES)

    def test_speed(self):
        port = self.serve("--rate", 200000, "--burst", 100000, "--daily-bytes", 10 ** 12)
        host, guest = pair(port)
        block = os.urandom(8000)
        start = time.time()
        import threading
        got = []

        def take():
            for _ in range(150):
                got.append(guest.data(20))
        t = threading.Thread(target=take)
        t.start()
        for _ in range(150):                             # 1,200,000 bytes: 100,000 at once, and the last 256 KiB when they are read
            host.send(relay.C_DATA, block)
        t.join(30)
        took = time.time() - start
        self.assertEqual(got, [block] * 150)             # slowed down, never dropped
        self.assertGreater(took, 3.8)
        self.assertLess(took, 10)
        guest.send(relay.C_PING, b"me")                 # the other direction is not held up
        self.assertEqual(guest.recv(2), (relay.S_PONG, b"me"))

    def test_daily_amount(self):
        port = self.serve("--daily-bytes", 50000)
        host, guest = pair(port)
        other = Client(port, OPEN, B)
        for _ in range(7):
            host.send(relay.C_DATA, b"x" * 8000)
        for c in (host, guest, other):
            self.assertTrue(c.gone(3))
            self.assertEqual(c.last[-1], (relay.S_END, bytes([relay.END_BUDGET])))
        self.assertEqual(Client(port, OPEN, C).answer, relay.RELAY_FULL)

    def test_daily_amount_of_one(self):
        """One address has used up its share: its lobby ends, the others play on."""
        port = self.serve("--daily-bytes-per-address", 50000)
        host, guest = pair(port)
        others = pair(port, B, source="127.0.0.2")
        for _ in range(7):
            host.send(relay.C_DATA, b"x" * 8000)
        for c in (host, guest):
            self.assertTrue(c.gone(3))
            self.assertEqual(c.last[-1], (relay.S_END, bytes([relay.END_BUDGET])))
        self.assertEqual(Client(port, OPEN, C).answer, relay.RELAY_FULL)
        others[0].send(relay.C_DATA, b"we play on")
        self.assertEqual(others[1].recv(), (relay.S_DATA, b"we play on"))

    def test_daily_amount_of_little_ones(self):
        """Frames with nothing in them, and pings, use the line as well."""
        for kind in (relay.C_DATA, relay.C_PING):
            port = self.serve("--daily-bytes-per-address", 50000)
            host, guest = pair(port)
            host.raw(relay.FRAME.pack(0, kind) * 1500)
            self.assertTrue(host.gone(3))
            self.assertEqual(host.last[-1], (relay.S_END, bytes([relay.END_BUDGET])))
            self.server.stop()

    def test_nobody_uses_up_the_day_for_all(self):
        cfg = relay.arguments([])
        self.assertGreaterEqual(cfg.daily_bytes, 100 * cfg.daily_bytes_per_address)
        self.assertLess(cfg.daily_bytes * 31, 10 * 10 ** 12 / 2)    # Oracle gives 10 TB a month away

    def test_takes_no_pongs(self):
        """Asks and asks and never reads the answers: they must not pile up in the relay."""
        port = self.serve("--slow", 2, "--buffer", 65536, "--rate", 10 ** 9, "--burst", 10 ** 9, "--frames", 10 ** 9)
        host = Client(port, OPEN, A)
        host.s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 8192)
        host.s.setblocking(False)
        pings = (relay.FRAME.pack(16, relay.C_PING) + b"p" * 16) * 1000
        sent, at, start = 0, 0, time.time()
        try:
            while time.time() - start < 6:
                try:
                    n = host.s.send(pings[at:])
                    sent, at = sent + n, (at + n) % len(pings)
                except BlockingIOError:
                    time.sleep(0.02)
        except OSError:
            pass                                        # let go
        self.assertLess(time.time() - start, 5.5)
        self.assertLess(sent, 16 * 1024 * 1024)

    def test_many_small_ones_that_nobody_takes(self):
        """The guest takes nothing, and once the way to it is full, the host sends very many tiny frames. Everybody
        else must not notice. (They once stopped the relay for 24 seconds.)"""
        port = self.serve("--rate", 10 ** 9, "--burst", 10 ** 9, "--frames", 10 ** 9)
        host, guest = pair(port)
        guest.s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 8192)
        for _ in range(330):                            # about 2.7 MB. Windows takes 2.5 of them, Linux less
            host.send(relay.C_DATA, b"x" * 8192)
        time.sleep(0.3)
        host.raw(relay.FRAME.pack(0, relay.C_DATA) * 80000)
        time.sleep(0.05)
        start = time.time()
        other = Client(port, hello=False)
        other.raw(relay.HELLO.pack(relay.MAGIC, relay.VERSION, JOIN, 0, B))
        self.assertEqual(other.read_answer(60), relay.NO_LOBBY)
        self.assertLess(time.time() - start, 5)

    def test_very_many_frames(self):
        """One address, six connections, as many tiny frames as they can send: everybody else must not notice."""
        import threading
        port = self.serve("--per-address", 6)
        mine = [c for key in (A, B, C) for c in pair(port, key, source="127.0.0.3")]
        end = time.time() + 6

        def shout(c):
            try:
                while time.time() < end:
                    c.raw(relay.FRAME.pack(0, relay.C_PING) * 20000)
            except OSError:                             # held back for so long that sending gave up
                pass

        def listen(c):
            try:
                while time.time() < end:
                    c.s.recv(65536)
            except OSError:
                pass
        threads = [threading.Thread(target=f, args=(c,), daemon=True) for c in mine for f in (shout, listen)]
        for t in threads:
            t.start()
        waits = []
        while time.time() < end:
            start = time.time()
            other = Client(port, hello=False)
            other.raw(relay.HELLO.pack(relay.MAGIC, relay.VERSION, JOIN, 0, bytes(16)))
            other.read_answer(60)
            waits.append(time.time() - start)
            time.sleep(0.2)
        for c in mine:
            c.close()
        for t in threads:
            t.join(12)
        self.assertLess(max(waits), 1)
        self.assertGreater(len(waits), 10)

    def test_frames_that_had_to_wait_arrive(self):
        """More at once than an address may send: later, but all of them and in order."""
        port = self.serve("--frames", 200)
        host, guest = pair(port)
        blocks = [struct.pack("<H", i) for i in range(1200)]
        start = time.time()
        host.raw(b"".join(relay.FRAME.pack(2, relay.C_DATA) + b for b in blocks))
        self.assertEqual([guest.data(10) for _ in blocks], blocks)
        self.assertGreater(time.time() - start, 1.5)
        guest.send(relay.C_DATA, b"done")
        self.assertEqual(host.data(10), b"done")

    def test_log_stays_short(self):
        """Something wrong with thousands of pings behind it, and frames for a guest whose line was just cut."""
        port = self.serve("--frames", 10 ** 9)
        for _ in range(3):
            c = Client(port, OPEN, A)
            c.raw(relay.FRAME.pack(0, 99) + relay.FRAME.pack(0, relay.C_PING) * 20000)
            self.assertTrue(c.gone(5))
        for _ in range(10):
            host, guest = pair(port)
            guest.cut()
            host.raw(relay.FRAME.pack(0, relay.C_DATA) * 20000)
            self.assertEqual(host.recv(), (relay.S_LEFT, b""))
            host.close()
            time.sleep(0.1)
        self.assertLess(len(self.server.lines), 5)

    def test_old_lobbies(self):
        port = self.serve("--wait", 1.5, "--session", 3)
        alone = Client(port, OPEN, B)
        host, guest = pair(port)
        start = time.time()
        self.assertTrue(alone.gone(4))
        self.assertEqual(alone.last, [(relay.S_END, bytes([relay.END_OLD]))])
        self.assertLess(time.time() - start, 3)
        host.send(relay.C_PING)                         # the pair may stay longer
        self.assertEqual(host.recv(), (relay.S_PONG, b""))
        self.assertTrue(host.gone(4) and guest.gone(1))
        self.assertEqual(host.last[-1], (relay.S_END, bytes([relay.END_OLD])))

    def test_flood(self):
        """Hundreds of connections that want nothing good, while two friends play."""
        port = self.serve("--connections", 40, "--per-address", 30, "--tries-per-minute", 600, "--hello-timeout", 2)
        host, guest = pair(port, source="127.0.0.9")
        stuck = []
        refused = 0
        for i in range(600):
            try:
                c = Client(port, hello=False, source="127.0.0.%d" % (10 + i % 3))
            except OSError:
                refused += 1
                continue
            c.raw([b"", b"PG", relay.HELLO.pack(relay.MAGIC, relay.VERSION, JOIN, 0, os.urandom(16)), os.urandom(64),
                   relay.HELLO.pack(relay.MAGIC, relay.VERSION, relay.LIST, 0, b"")][i % 5])
            stuck.append(c)
            if i % 50 == 0:
                host.send(relay.C_DATA, b"shot %d" % i)
                self.assertEqual(guest.data(3), b"shot %d" % i)
        guest.send(relay.C_DATA, b"through")
        self.assertEqual(host.data(3), b"through")
        for c in stuck:
            c.close()
        time.sleep(0.5)
        self.assertEqual(Client(port, OPEN, B, source="127.0.0.9").answer, relay.YES)


class Restart(unittest.TestCase):
    def test_stopped_and_started(self):
        server = Server()
        host, guest = pair(server.port)
        alone = Client(server.port, OPEN, B)
        self.assertEqual(server.stop(), 0)                          # as systemd stops it
        for c in (host, guest, alone):
            self.assertTrue(c.gone(3))
            self.assertEqual(c.last, [(relay.S_END, bytes([relay.END_STOP]))])
        self.assertIn("stopped", server.log())
        with self.assertRaises(OSError):
            Client(server.port, OPEN, A)
        server.start()
        self.addCleanup(server.stop)
        self.assertEqual(Client(server.port, JOIN, A).answer, relay.NO_LOBBY)     # it remembers nothing
        host, guest = pair(server.port)
        host.send(relay.C_DATA, b"again")
        self.assertEqual(guest.recv(), (relay.S_DATA, b"again"))

    def test_fallen_over(self):
        server = Server()
        host, guest = pair(server.port)
        server.kill()
        for c in (host, guest):
            self.assertTrue(c.gone(3))
            self.assertEqual(c.last, [])
        server.start()
        self.addCleanup(server.stop)
        host, guest = pair(server.port)
        guest.send(relay.C_DATA, b"again")
        self.assertEqual(host.recv(), (relay.S_DATA, b"again"))

    def test_port_in_use(self):
        server = Server()
        self.addCleanup(server.stop)
        with self.assertRaises(RuntimeError):
            Server(port=server.port)

    def test_bad_settings(self):
        import subprocess
        from relay_client import SERVER
        for args in (["--port", "0"], ["--port", "70000"], ["--frame", "5"], ["--connections", "0"], ["--nonsense"], ["--bind", "::"]):
            p = subprocess.run([sys.executable, "-I", SERVER] + args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=20)
            self.assertEqual(p.returncode, 2, args)


if __name__ == "__main__":
    import warnings
    warnings.simplefilter("ignore", ResourceWarning)    # sockets left to the end of a test on purpose
    unittest.main(verbosity=2, warnings="ignore")

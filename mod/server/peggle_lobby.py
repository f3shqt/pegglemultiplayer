#!/usr/bin/env python3
"""Lobby relay for the Peggle multiplayer mod.

Two players connect to this program from their own PCs. One opens a lobby, the
other one joins it, and from then on the relay passes the bytes of each to the
other. What it carries is encrypted between the two mods, and a lobby's
password never gets here. A lobby is known by a 16-byte number that the mods
work out from its name. Of a lobby that its owner wants to have in the public
list the relay also gets the name, the game and whether it needs a password,
and tells them to anyone who asks. Of a hidden one it knows only the number.

One file, Python 3.6 or newer, standard library only. Nothing is written to
disk. The log has counts only, never a lobby's name or number, or anybody's
address.

    python3 peggle_lobby.py --port 27600

The connection, version 2. All numbers are little-endian.

  client -> relay, once, 24 bytes and what belongs to them:
      "PGLR"  version  what  size (2)  lobby[16]  size bytes
      what: 1 open a lobby, 2 join one, 3 only the list (lobby is all zeros)
      The size is 0, except for a lobby that shall be in the list:
          password (1: 0 no, 1 yes)  game (1)  name (1 to 24)
          game: 0 not chosen yet, 1 Duel, 2 8-ball pool
          name: only NAME below, no spaces around it or two in a row
  relay -> client, once, 8 bytes:
      "PGLR"  version  answer  0 0
      answer: 0 yes, 1 no such lobby, 2 name taken, 3 lobby full, 4 relay full,
              5 too many tries, 6 other version, 7 not understood,
              8 too many lobbies from this address, 9 sent away from it before
      Anything but 0 is followed by the end of the connection.
  then frames in both directions:  length (2)  kind (1)  length bytes
      from a client:  0 for the other player, 1 ping, 2 the one who opened the
                      lobby sends the other one away: nothing in it after a
                      wrong password, a 1 if they shall not come back,
                      3 the game (1) of a lobby in the list is another one now
      from the relay: 0 from the other player, 1 answer to a ping,
                      16 the other one came, 17 has left,
                      18 the list, then the end of the connection:
                         for each lobby  password (1)  game (1)
                         players (1: 1 or 2)  length of the name (1)  name
                      20 the relay ends this connection, with the reason (1):
                         1 it stops, 2 lobby too old, 3 silent, 4 the other
                         player sent this one away, 5 carried enough for today
  A lobby lives as long as the connection of the one who opened it.
"""
import argparse
import asyncio
import collections
import re
import signal
import socket
import struct
import sys
import time

MAGIC = b"PGLR"
VERSION = 2
HELLO = struct.Struct("<4sBBH16s")
REPLY = struct.Struct("<4sBBH")
FRAME = struct.Struct("<HB")

OPEN, JOIN, LIST = 1, 2, 3
YES, NO_LOBBY, TAKEN, FULL, RELAY_FULL, TOO_MANY, OTHER_VERSION, NOT_UNDERSTOOD, TOO_MANY_LOBBIES, SENT_AWAY = range(10)
C_DATA, C_PING, C_SEND_AWAY, C_GAME = 0, 1, 2, 3
S_DATA, S_PONG, S_CAME, S_LEFT, S_LIST, S_END = 0, 1, 16, 17, 18, 20
END_STOP, END_OLD, END_SILENT, END_SENT_AWAY, END_BUDGET = 1, 2, 3, 4, 5

# Letters that every player's game can show and that mean nothing to any program. The mod checks it again.
NAME = re.compile(rb"[a-z0-9_.,!?'&+()-]+( [a-z0-9_.,!?'&+()-]+)*")
MAX_NAME = 24
GAMES = 3
MAX_LISTED = 64         # lobbies in one answer, so at most 1792 bytes

HOST, GUEST = 0, 1
MAX_PING = 16           # bytes in a ping
MAX_ADDRESSES = 4096    # addresses remembered for the limits
MAX_AWAY = 64           # addresses that one lobby remembers as sent away
MAX_VISITORS = 256      # addresses of which one lobby knows how often they came
DAY = 86400.0
AROUND = 64             # bytes that a frame costs on the line besides what is in it, about
LINGER = 1.0            # seconds a connection stays after our last word to it, so that this arrives


def now():
    return time.monotonic()


class Bucket:
    """So many per second, with some saved up for a burst."""
    __slots__ = ("rate", "most", "have", "at")

    def __init__(self, rate, most):
        self.rate = float(rate)
        self.most = float(most)
        self.have = float(most)
        self.at = now()

    def fill(self):
        t = now()
        self.have = min(self.most, self.have + (t - self.at) * self.rate)
        self.at = t

    def take(self, n=1.0):
        """True if there was enough."""
        self.fill()
        if self.have < n:
            return False
        self.have -= n
        return True

    def give(self):
        """One back that should not have counted."""
        self.have = min(self.most, self.have + 1)

    def empty(self):
        self.fill()
        return self.have < 1

    def spend(self, n):
        """Takes it anyway. Returns the seconds to wait until it is paid back."""
        self.fill()
        self.have -= n
        return -self.have / self.rate if self.have < 0 else 0.0


class Address:
    __slots__ = ("connections", "lobbies", "listed", "tries", "lists", "misses", "frames", "day", "carried")

    def __init__(self, cfg):
        self.connections = 0
        self.lobbies = 0
        self.listed = 0                 # of those, the ones in the list
        self.tries = Bucket(cfg.tries_per_minute / 60.0, cfg.tries_per_minute)
        self.lists = Bucket(cfg.lists_per_minute / 60.0, cfg.lists_per_minute)
        self.misses = Bucket(cfg.misses_per_minute / 60.0, cfg.misses_per_minute)
        self.frames = Bucket(cfg.frames, 4 * cfg.frames)
        self.day = 0
        self.carried = 0


class Visitor:
    """One address at one lobby. The ten wrong passwords after which the mod closes a lobby are for all
    together, so nobody may use them up alone, and nobody may keep the second place busy alone."""
    __slots__ = ("joins", "wrong")

    def __init__(self, cfg):
        self.joins = Bucket(1.0 / cfg.join_again, 4)
        self.wrong = Bucket(1.0 / cfg.wrong_again, cfg.wrong)


class Lobby:
    __slots__ = ("key", "conns", "made", "joins", "away", "visitors", "last", "name", "password", "game")

    def __init__(self, key, cfg, shown=None):
        self.key = key
        self.password, self.game, self.name = shown or (0, 0, None)     # no name: not in the list
        self.away = []                  # addresses that may not come back
        self.visitors = collections.OrderedDict()   # address -> Visitor
        self.last = None                # who joined last, until they are sent away
        self.conns = [None, None]       # the one who opened it, and the one who joined
        self.made = now()
        self.joins = Bucket(1.0 / cfg.join_every, cfg.join_burst)

    def visitor(self, address, cfg):
        v = self.visitors.get(address)
        if v is None:
            if len(self.visitors) >= MAX_VISITORS:
                self.visitors.popitem(last=False)
            v = self.visitors[address] = Visitor(cfg)
        return v


class Relay:
    def __init__(self, cfg, loop):
        self.cfg = cfg
        self.loop = loop
        self.conns = set()
        self.lingering = 0
        self.lobbies = {}
        self.addresses = collections.OrderedDict()
        self.stopping = False
        self.counts = collections.Counter()
        self.told = None
        self.told_at = now()
        self.started = now()
        self.day = 0
        self.carried = 0

    def log(self, text):
        print(text, flush=True)

    # ---------------------------------------------------------------- addresses
    def address(self, key):
        a = self.addresses.get(key)
        if a is None:
            if len(self.addresses) >= MAX_ADDRESSES:    # forget the oldest that has no connection
                for old in list(self.addresses)[:64]:
                    if self.addresses[old].connections == 0:
                        del self.addresses[old]
                        break
                else:
                    return None
            a = self.addresses[key] = Address(self.cfg)
        else:
            self.addresses.move_to_end(key)
        return a

    # ---------------------------------------------------------------- lobbies
    def spent(self, who):
        """What was carried today, for everybody or for one address, is all there may be."""
        day = int((now() - self.started) / DAY)
        if who.day != day:
            who.day, who.carried = day, 0
        return who.carried >= (self.cfg.daily_bytes if who is self else self.cfg.daily_bytes_per_address)

    def listing(self):
        """What anyone may know of the lobbies in the list, the oldest first."""
        shown = [l for l in self.lobbies.values() if l.name is not None][:MAX_LISTED]
        return b"".join(bytes([l.password, l.game, 1 if l.conns[GUEST] is None else 2, len(l.name)]) + l.name for l in shown)

    def close_lobby(self, lobby, reason):
        """Everybody out, and they are told that the relay ended it."""
        for conn in lobby.conns:
            if conn is not None:
                conn.leave_lobby()
                conn.send(S_END, bytes([reason]))
                conn.end()

    def lost(self, conn):
        """A connection with a place in a lobby has ended."""
        lobby, which = conn.lobby, conn.seat
        other = lobby.conns[1 - which]
        conn.leave_lobby()
        if other is None:
            return
        other.send(S_LEFT)
        if which == HOST:               # without the one who opened it there is no lobby
            other.leave_lobby()
            other.end()
        else:
            other.steer()

    def tick(self):
        t = now()
        cfg = self.cfg
        for conn in list(self.conns):
            if conn.state == "hello" and t - conn.since > cfg.hello_timeout:
                self.counts["said nothing"] += 1
                conn.drop()
            elif conn.state == "open" and t - conn.heard > cfg.silence:
                self.counts["went silent"] += 1
                conn.send(S_END, bytes([END_SILENT]))
                conn.end()
            elif conn.state == "open" and conn.full_since and t - conn.full_since > cfg.slow:
                self.counts["too slow"] += 1
                conn.drop()
        for lobby in list(self.lobbies.values()):
            if t - lobby.made > (cfg.wait if lobby.conns[GUEST] is None else cfg.session):
                self.counts["lobbies too old"] += 1
                self.close_lobby(lobby, END_OLD)
        if t - self.told_at >= cfg.report:
            self.report()

    def report(self):
        self.told_at = now()
        line = "now: %d connections, %d lobbies. since the start: %s" % (
            len(self.conns), len(self.lobbies),
            ", ".join("%s %d" % kv for kv in sorted(self.counts.items())) or "nothing")
        if line != self.told:
            self.told = line
            self.log(line)

    def stop(self):
        self.stopping = True
        for conn in list(self.conns):
            if conn.state == "open":
                conn.leave_lobby()
                conn.send(S_END, bytes([END_STOP]))
            conn.end()
        self.report()


class Conn(asyncio.Protocol):
    def __init__(self, relay):
        self.relay = relay
        self.cfg = relay.cfg
        self.transport = None
        self.state = "new"          # hello, open, ending, closed
        self.buf = bytearray()
        self.since = self.heard = now()
        self.addr = None
        self.opener = None          # the address that this lobby counts for
        self.lobby = None
        self.seat = GUEST
        self.out = bytearray()      # waits here while the system takes nothing more for the other end
        self.blocked = False
        self.full_since = 0.0       # the other end does not take what we send, and enough of it waits
        self.paused = False
        self.resting = False        # sent more than allowed: not listened to for a moment
        self.rate = Bucket(self.cfg.rate, self.cfg.burst)

    # ---------------------------------------------------------------- beginning and end
    def connection_made(self, transport):
        relay, cfg = self.relay, self.cfg
        self.transport = transport
        transport.set_write_buffer_limits(high=0)       # tells us at once when the system takes no more
        relay.counts["connections"] += 1
        peer = transport.get_extra_info("peername")     # nothing if it is gone again already
        self.addr = relay.address(peer[0] if peer else "")
        why = None
        if relay.stopping or len(relay.conns) >= cfg.connections:
            why = RELAY_FULL
        elif self.addr is None or self.addr.connections >= cfg.per_address:
            why = RELAY_FULL
        elif not self.addr.tries.take():
            why = TOO_MANY
        if why is not None:
            relay.counts["refused at the door"] += 1
            self.addr = None
            self.refuse(why)
            return
        self.addr.connections += 1
        relay.conns.add(self)
        self.state = "hello"

    def connection_lost(self, exc):
        relay = self.relay
        was, self.state = self.state, "closed"
        if was == "lingering":
            relay.lingering -= 1
        relay.conns.discard(self)
        if self.addr is not None:
            self.addr.connections -= 1
            self.addr = None
        if self.lobby is not None:
            relay.lost(self)

    def leave_lobby(self):
        """Gives up the place in it. The one who opened it takes the lobby along."""
        lobby, self.lobby = self.lobby, None
        if lobby is None:
            return
        lobby.conns[self.seat] = None
        if self.seat == HOST:
            self.opener.lobbies -= 1
            self.opener.listed -= lobby.name is not None
            self.relay.lobbies.pop(lobby.key, None)

    def answer(self, what):
        self.transport.write(REPLY.pack(MAGIC, VERSION, what, 0))

    def refuse(self, what):
        """Says why and ends. The answer needs a moment to get there, but only while few wait for that."""
        relay = self.relay
        relay.conns.discard(self)
        if self.addr is not None:
            self.addr.connections -= 1
            self.addr = None
        if relay.lingering >= self.cfg.connections:
            self.state = "ending"
            self.transport.abort()
            return
        self.answer(what)
        self.state = "lingering"
        relay.lingering += 1
        relay.loop.call_later(LINGER, self.drop)
        try:
            self.transport.write_eof()
        except (OSError, NotImplementedError, RuntimeError):
            pass

    def miss(self, what):
        """A refusal that counts against the address: a guess, or something that is not a mod."""
        self.addr.misses.take()
        self.refuse(what)

    def end(self):
        """Sends what is waiting, then closes. Closed at once, something of theirs that is still on its way
        would make their system forget our last words, so for a moment we go on taking it, unread."""
        if self.state in ("closed", "ending", "lingering"):
            return
        self.state = "ending"
        self.buf.clear()
        if self.paused:
            self.paused = False
            self.transport.resume_reading()
        self.write_rest()
        try:
            self.transport.write_eof()
        except (OSError, NotImplementedError, RuntimeError):
            pass
        self.relay.loop.call_later(LINGER, self.transport.close)
        self.relay.loop.call_later(self.cfg.slow, self.drop)    # if it never takes the rest

    def drop(self):
        """At once, without a last word. Nothing more that it said counts."""
        if self.state in ("hello", "open"):
            self.state = "ending"
        if self.state != "closed":
            self.transport.abort()

    # ---------------------------------------------------------------- flow
    def other(self):
        if self.lobby is None:
            return None
        return self.lobby.conns[1 - self.seat]

    def steer(self):
        """Listens to this client only while it keeps to its speed, takes what it gets, and the other one
        takes what it sends. So the relay never has to keep much for anyone."""
        if self.state not in ("hello", "open"):
            return
        other = self.other()
        want = self.resting or self.full_since > 0 or (other is not None and other.full_since > 0)
        if want and not self.paused:
            self.paused = True
            self.transport.pause_reading()
        elif not want and self.paused:
            self.paused = False
            self.transport.resume_reading()

    def pause_writing(self):
        self.blocked = True

    def resume_writing(self):
        """All of it is gone. What came meanwhile follows in one piece: asyncio keeps each piece on its own and
        counts all of them again at every new one, so many small ones would stop the whole relay for minutes."""
        self.blocked = False
        self.write_rest()
        if self.full_since:
            self.full_since = 0.0
            self.steer_both()

    def write_rest(self):
        if self.out:
            rest = bytes(self.out)
            self.out.clear()
            self.transport.write(rest)

    def steer_both(self):
        self.steer()
        other = self.other()
        if other is not None:
            other.steer()

    def rest(self, wait):
        if not self.resting:
            self.resting = True
            self.relay.loop.call_later(min(wait, 5.0), self.rested)
            self.steer()

    def rested(self):
        self.resting = False
        self.work()
        self.steer()

    def send(self, kind, payload=b""):
        if self.state != "open" or self.transport.is_closing():     # asyncio would write a line into the log for each
            return
        frame = FRAME.pack(len(payload), kind) + payload
        if not self.blocked:
            self.transport.write(frame)
            return
        self.out += frame
        if len(self.out) > self.cfg.buffer and not self.full_since:
            self.full_since = now()
            self.steer_both()

    # ---------------------------------------------------------------- what the client says
    def data_received(self, data):
        if self.state not in ("hello", "open"):
            return
        self.heard = now()
        wait = self.rate.spend(len(data))
        if wait > 0:
            self.rest(wait)
        buf = self.buf
        buf += data
        if self.state == "hello":
            if len(buf) < HELLO.size:
                if not MAGIC.startswith(bytes(buf[:4])):
                    self.relay.counts["not a mod"] += 1
                    self.miss_quietly()
                return
            at = HELLO.size + HELLO.unpack_from(buf)[3]
            if not self.hello(bytes(buf[:HELLO.size]), bytes(buf[HELLO.size:at]) if len(buf) >= at else None):
                return
            del buf[:at]
        self.work()

    def work(self):
        """The frames that are here. Each costs time however short it is, so an address has only so many a second,
        and the rest of them waits until it has some again."""
        buf, at, most = self.buf, 0, self.cfg.frame
        while self.state == "open" and len(buf) - at >= FRAME.size:
            size, kind = FRAME.unpack_from(buf, at)
            if size > most:
                self.relay.counts["frames too long"] += 1
                self.drop()
                return
            if len(buf) - at < FRAME.size + size:
                break
            wait = self.addr.frames.spend(1)
            self.frame(kind, bytes(buf[at + FRAME.size:at + FRAME.size + size]))
            at += FRAME.size + size
            if wait > 0:
                self.rest(wait)
                break
        del buf[:at]

    def miss_quietly(self):
        """No answer for what does not speak our language."""
        self.addr.misses.take()
        self.state = "ending"
        self.transport.abort()

    def hello(self, raw, more):
        """`more` is what belongs to it, None while that is not all there."""
        relay, cfg = self.relay, self.cfg
        magic, version, what, size, key = HELLO.unpack(raw)
        if magic != MAGIC:
            relay.counts["not a mod"] += 1
            self.miss_quietly()
            return False
        if version != VERSION:
            relay.counts["other versions"] += 1
            self.refuse(OTHER_VERSION)
            return False
        if what not in (OPEN, JOIN, LIST) or (size and (what != OPEN or not 3 <= size <= 2 + MAX_NAME)) or (what == LIST and any(key)):
            self.miss(NOT_UNDERSTOOD)
            return False
        if more is None:
            return False
        shown = (more[0], more[1], more[2:]) if more else None
        if shown and (shown[0] > 1 or shown[1] >= GAMES or not NAME.fullmatch(shown[2])):
            self.miss(NOT_UNDERSTOOD)
            return False
        if relay.spent(relay) or relay.spent(self.addr):
            self.refuse(RELAY_FULL)
            return False
        if what == LIST:
            self.tell_list()
            return False
        lobby = relay.lobbies.get(key)
        if what == OPEN:
            if lobby is not None or (shown and any(l.name == shown[2] for l in relay.lobbies.values())):
                self.refuse(TAKEN)
                return False
            many = self.addr.lobbies >= cfg.lobbies_per_address or (shown and self.addr.listed >= cfg.listed_per_address)
            if many or len(relay.lobbies) >= cfg.lobbies:
                relay.counts["lobbies refused, too many"] += 1
                self.refuse(TOO_MANY_LOBBIES if many else RELAY_FULL)
                return False
            lobby = relay.lobbies[key] = Lobby(key, cfg, shown)
            self.seat = HOST
            self.opener = self.addr
            self.opener.lobbies += 1
            self.opener.listed += shown is not None
            relay.counts["lobbies opened"] += 1
        else:
            if self.addr.misses.empty():    # no more looking for lobbies or passwords from there for now
                relay.counts["addresses that tried too much"] += 1
                self.refuse(TOO_MANY)
                return False
            if lobby is None:
                relay.counts["joins without a lobby"] += 1
                self.miss(NO_LOBBY)
                return False
            if self.addr in lobby.away:
                relay.counts["came back after being sent away"] += 1
                self.miss(SENT_AWAY)
                return False
            if lobby.conns[GUEST] is not None:
                self.refuse(FULL)
                return False
            visitor = lobby.visitor(self.addr, cfg)
            if visitor.wrong.empty() or not visitor.joins.take() or not lobby.joins.take():
                relay.counts["joins too fast"] += 1
                self.refuse(TOO_MANY)
                return False
            self.seat = GUEST
            lobby.last = self.addr
            relay.counts["joins"] += 1
        lobby.conns[self.seat] = self
        self.lobby = lobby
        self.state = "open"
        self.answer(YES)
        other = self.other()
        if other is not None:
            other.send(S_CAME)
            other.steer()
        self.steer()
        return True

    def tell_list(self):
        """The list goes out in one piece and the connection ends. Looking at it has a limit of its own, so that
        it does not use up the tries for joining."""
        relay = self.relay
        if not self.addr.lists.take():
            relay.counts["lists refused, too many"] += 1
            self.refuse(TOO_MANY)
            return
        self.addr.tries.give()
        relay.counts["lists"] += 1
        said = relay.listing()
        relay.carried += len(said)
        self.addr.carried += len(said)
        self.answer(YES)
        self.state = "open"
        self.send(S_LIST, said)
        self.end()

    def charge(self, size):
        """Counts what a frame sent out, and ends it when that was all there may be today."""
        relay = self.relay
        for who in (relay, self.addr):
            spent = relay.spent(who)        # first: it may be a new day
            who.carried += size + AROUND
            if spent or relay.spent(who):
                relay.counts["stopped for today"] += 1
                lobbies = [self.lobby] if who is not relay else list(relay.lobbies.values())
                for lobby in lobbies:
                    if lobby is not None:
                        relay.close_lobby(lobby, END_BUDGET)
                return

    def frame(self, kind, payload):
        relay = self.relay
        if kind == C_DATA:
            other = self.other()
            if other is None:
                return                      # nobody there yet, or no more
            other.send(S_DATA, payload)
            relay.counts["bytes carried"] += len(payload)
            self.charge(len(payload))
        elif kind == C_PING:
            if len(payload) > MAX_PING:
                self.drop()
            else:
                self.send(S_PONG, payload)
                self.charge(len(payload))
        elif kind == C_GAME and self.seat == HOST and self.lobby is not None and self.lobby.name is not None \
                and len(payload) == 1 and payload[0] < GAMES:
            self.lobby.game = payload[0]
        elif kind == C_SEND_AWAY and self.seat == HOST and payload in (b"", b"\1"):
            other, last = self.other(), self.lobby.last if self.lobby is not None else None
            if not payload and last is not None:    # also when it has left already: that must not make a guess free
                self.lobby.visitor(last, self.cfg).wrong.take()
                self.lobby.last = None
            if other is not None:           # it may just have left
                relay.counts["sent away"] += 1
                other.addr.misses.take()
                if payload:
                    if len(self.lobby.away) < MAX_AWAY:
                        self.lobby.away.append(other.addr)
                    other.send(S_END, bytes([END_SENT_AWAY]))
                other.leave_lobby()
                other.end()
                self.steer()
        else:
            relay.counts["frames not understood"] += 1
            self.drop()


def arguments(argv=None):
    p = argparse.ArgumentParser(description="Lobby relay for the Peggle multiplayer mod.")
    p.add_argument("--port", type=int, default=27600)
    p.add_argument("--bind", default="0.0.0.0", help="IPv4 address to listen on; normally all of this machine's")
    p.add_argument("--connections", type=int, default=160, help="at most so many at once")
    p.add_argument("--per-address", type=int, default=6, help="at most so many from one address")
    p.add_argument("--lobbies", type=int, default=72)
    p.add_argument("--lobbies-per-address", type=int, default=3)
    p.add_argument("--listed-per-address", type=int, default=2, help="of those, at most so many in the list")
    p.add_argument("--frame", type=int, default=8192, help="longest frame, in bytes")
    p.add_argument("--rate", type=int, default=64 * 1024, help="bytes a second from one connection")
    p.add_argument("--burst", type=int, default=1024 * 1024, help="bytes one connection may send at once")
    p.add_argument("--frames", type=float, default=1000, help="frames a second from one address; four times as many at once")
    p.add_argument("--buffer", type=int, default=128 * 1024, help="bytes kept for a connection that takes them slowly")
    p.add_argument("--daily-bytes", type=int, default=100 * 1024 ** 3, help="bytes carried in a day, then no more")
    p.add_argument("--daily-bytes-per-address", type=int, default=512 * 1024 ** 2)
    p.add_argument("--hello-timeout", type=float, default=10, help="seconds a new connection has to say what it wants")
    p.add_argument("--silence", type=float, default=45, help="seconds without a word before a connection is ended")
    p.add_argument("--slow", type=float, default=20, help="seconds a connection may leave its bytes waiting")
    p.add_argument("--wait", type=float, default=2 * 3600, help="seconds a lobby may wait for the second player")
    p.add_argument("--session", type=float, default=12 * 3600, help="seconds a lobby may last")
    p.add_argument("--tries-per-minute", type=float, default=30, help="connections from one address")
    p.add_argument("--lists-per-minute", type=float, default=60, help="looks at the list from one address")
    p.add_argument("--misses-per-minute", type=float, default=10, help="wrong names, wrong passwords or nonsense from one address")
    p.add_argument("--join-every", type=float, default=4, help="seconds between two joins of one lobby")
    p.add_argument("--join-burst", type=float, default=4, help="joins of one lobby without waiting")
    p.add_argument("--join-again", type=float, default=20, help="the same for one address, after four without waiting")
    p.add_argument("--wrong", type=float, default=4, help="wrong passwords of one address for one lobby")
    p.add_argument("--wrong-again", type=float, default=1800, help="seconds until it has another one")
    p.add_argument("--report", type=float, default=900, help="seconds between two lines of numbers in the log")
    p.add_argument("--stop-with-input", action="store_true", help="stop when standard input ends (for tests)")
    cfg = p.parse_args(argv)
    if not 1 <= cfg.port <= 65535:
        p.error("the port must be 1 to 65535")
    if cfg.frame < 64 or cfg.frame > 65535:
        p.error("the frame must be 64 to 65535 bytes")
    for name in ("connections", "per_address", "lobbies", "lobbies_per_address", "rate", "burst", "frames", "buffer"):
        if getattr(cfg, name) < 1:
            p.error("--%s must be at least 1" % name.replace("_", "-"))
    try:
        socket.inet_pton(socket.AF_INET, cfg.bind)      # an IPv6 user has millions of addresses, and the limits count them
    except OSError:
        p.error("--bind must be an IPv4 address")
    return cfg


def main(argv=None):
    cfg = arguments(argv)
    loop = asyncio.SelectorEventLoop()
    # asyncio would write whole sockets into the log, with the addresses in them.
    loop.set_exception_handler(lambda _, what: print("problem: %s, %s" % (
        what.get("message"), type(what.get("exception")).__name__), flush=True))
    asyncio.set_event_loop(loop)
    relay = Relay(cfg, loop)
    try:
        server = loop.run_until_complete(loop.create_server(
            lambda: Conn(relay), cfg.bind, cfg.port, backlog=64, reuse_address=sys.platform != "win32"))
    except OSError as e:
        print("Could not open port %d: %s" % (cfg.port, e.strerror or e), flush=True)
        return 1
    relay.log("lobby relay, version %d, port %d, at most %d connections and %d lobbies" % (
        VERSION, cfg.port, cfg.connections, cfg.lobbies))

    def ticking():
        if relay.stopping:
            return
        try:
            relay.tick()
        finally:
            loop.call_later(1.0, ticking)

    def stop():
        if relay.stopping:
            return
        relay.log("stopping")
        server.close()
        relay.stop()
        loop.call_later(0.5, loop.stop)

    for name in ("SIGTERM", "SIGINT"):
        try:
            loop.add_signal_handler(getattr(signal, name), stop)
        except (NotImplementedError, AttributeError, ValueError, RuntimeError):
            pass
    if cfg.stop_with_input:
        import threading

        def watch():
            try:
                while sys.stdin.buffer.read(1):
                    pass
            except (OSError, ValueError):
                pass
            loop.call_soon_threadsafe(stop)
        threading.Thread(target=watch, daemon=True).start()
    loop.call_later(1.0, ticking)
    try:
        loop.run_forever()
    except KeyboardInterrupt:
        stop()
        loop.run_until_complete(asyncio.sleep(0.5))
    for conn in list(relay.conns):
        conn.drop()
    loop.run_until_complete(asyncio.sleep(0))
    loop.close()
    relay.log("stopped")
    return 0


if __name__ == "__main__":
    sys.exit(main())

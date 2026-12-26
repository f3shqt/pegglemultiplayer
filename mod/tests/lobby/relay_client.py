"""A plain client of the lobby relay, and a relay to try it on. For the tests only."""
import os
import socket
import struct
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
SERVER = os.path.join(HERE, "..", "..", "server", "peggle_lobby.py")
sys.path.insert(0, os.path.dirname(SERVER))
import peggle_lobby as relay  # noqa: E402

OPEN, JOIN = relay.OPEN, relay.JOIN


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


class Server:
    """The real program in a process of its own, on 127.0.0.1 only."""

    def __init__(self, *args, port=None):
        self.port = port or free_port()
        self.args = [sys.executable, "-I", SERVER, "--bind", "127.0.0.1", "--port", str(self.port), "--stop-with-input",
                     "--tries-per-minute", "100000", "--per-address", "1000", "--lobbies-per-address", "1000",
                     "--listed-per-address", "1000", "--lists-per-minute", "100000",
                     "--join-again", "0.001", "--wrong", "100000"] + [str(a) for a in args]
        self.lines = []
        self.start()

    def start(self):
        self.lines.clear()
        self.p = subprocess.Popen(self.args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.reader = threading.Thread(target=self.read, daemon=True)
        self.reader.start()
        end = time.time() + 10
        while time.time() < end:
            if any("lobby relay" in l for l in self.lines):
                return
            if self.p.poll() is not None:
                break
            time.sleep(0.02)
        raise RuntimeError("the relay did not start: %r" % self.lines)

    def read(self):
        for line in self.p.stdout:
            self.lines.append(line.decode("utf-8", "replace").rstrip())

    def stop(self):
        """Asks it to stop, as systemd does."""
        if self.p.poll() is None:
            try:
                self.p.stdin.close()
            except OSError:
                pass
            try:
                self.p.wait(5)
            except subprocess.TimeoutExpired:
                self.p.kill()
                self.p.wait(5)
        self.reader.join(2)
        return self.p.returncode

    def kill(self):
        """The machine falls over."""
        self.p.kill()
        self.p.wait(5)
        self.reader.join(2)

    def log(self):
        return "\n".join(self.lines)


class Gone(Exception):
    pass


def shown(name, password=1, game=0):
    """What a lobby in the list says of itself."""
    return bytes([password, game]) + name


def look(port, **more):
    """The list, as [(name, password, game, players)], or the relay's refusal."""
    c = Client(port, relay.LIST, **more)
    if c.answer != relay.YES:
        return c.answer
    kind, said = c.recv()
    assert kind == relay.S_LIST and c.gone(3) and c.last == [], (kind, c.last)
    c.close()
    out = []
    while said:
        password, game, players, n = said[:4]
        assert n and len(said) >= 4 + n
        out.append((said[4:4 + n], password, game, players))
        said = said[4 + n:]
    return out


class Client:
    def __init__(self, port, what=None, key=b"", version=relay.VERSION, source=None, hello=True, more=b"", size=None):
        self.s = socket.socket()
        self.s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        if source:
            self.s.bind((source, 0))
        self.s.settimeout(5)
        self.s.connect(("127.0.0.1", port))
        self.buf = b""
        self.answer = None
        if hello and what is not None:
            self.s.sendall(relay.HELLO.pack(relay.MAGIC, version, what, len(more) if size is None else size, key.ljust(16, b"\0")) + more)
            self.read_answer()

    def read_answer(self, timeout=5):
        raw = self.exactly(relay.REPLY.size, timeout)
        magic, self.version, self.answer, _ = relay.REPLY.unpack(raw)
        assert magic == relay.MAGIC
        return self.answer

    def exactly(self, n, timeout=5):
        end = time.time() + timeout
        while len(self.buf) < n:
            left = end - time.time()
            if left <= 0:
                raise TimeoutError("nothing came")
            self.s.settimeout(left)
            try:
                got = self.s.recv(65536)
            except socket.timeout:
                raise TimeoutError("nothing came")
            except OSError:
                raise Gone()
            if not got:
                raise Gone()
            self.buf += got
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def send(self, kind, payload=b""):
        self.s.settimeout(10)
        self.s.sendall(relay.FRAME.pack(len(payload), kind) + payload)

    def raw(self, data):
        self.s.settimeout(10)
        self.s.sendall(data)

    def recv(self, timeout=5):
        size, kind = relay.FRAME.unpack(self.exactly(relay.FRAME.size, timeout))
        return kind, self.exactly(size, timeout)

    def data(self, timeout=5):
        """The next bytes from the other player; pongs and news are passed over."""
        while True:
            kind, payload = self.recv(timeout)
            if kind == relay.S_DATA:
                return payload

    def gone(self, timeout=5):
        """True if the relay ends the connection in that time. What it still sends is kept in .last."""
        self.last = []
        try:
            while True:
                self.last.append(self.recv(timeout))
        except Gone:
            return True
        except TimeoutError:
            return False

    def silent(self, timeout=0.3):
        try:
            self.recv(timeout)
        except TimeoutError:
            return True
        except Gone:
            return False
        return False

    def close(self):
        try:
            self.s.close()
        except OSError:
            pass

    def cut(self):
        """The line dies: no goodbye."""
        try:
            self.s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("hh", 1, 0))
        except OSError:
            pass
        self.close()

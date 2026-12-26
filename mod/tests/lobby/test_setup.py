"""setup.sh and undo.sh in a folder that plays the server, with stand-ins for its commands.

It needs bash only and changes nothing outside its own folder; the relay listens on 127.0.0.1. The
stand-ins know the firewall's list and which services run. What it can't show: whether the real
systemd accepts and enforces every line of the units, and what a real restart does.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SERVER = os.path.join(HERE, "..", "..", "server")
sys.path.insert(0, HERE)
from relay_client import free_port  # noqa: E402

BASH = next((p for p in (r"C:\Program Files\Git\bin\bash.exe", "/bin/bash") if os.path.exists(p)), "bash")
ORACLE = ["-m state --state RELATED,ESTABLISHED -j ACCEPT", "-p icmp -j ACCEPT", "-i lo -j ACCEPT",
          "-p tcp -m state --state NEW -m tcp --dport 22 -j ACCEPT", "-j REJECT --reject-with icmp-host-prohibited"]

FIRST = "aa56231"       # what runs on servers that were set up before there was a list

STANDINS = {
    "id": 'echo "${FAKE_ID:-0}"\n',
    "install": '''dir=0
while [ $# -gt 0 ]; do case "$1" in -d) dir=1; shift;; -o|-g|-m) shift 2;; *) break;; esac; done
if [ $dir = 1 ]; then mkdir -p "$1"; else cp "$1" "$2"; fi
''',
    "journalctl": "echo JOURNAL\n",
    "cloud-init": 'cat "$ROOT/cloud" 2>/dev/null || echo "status: done"; case "$*" in *--wait*) echo "status: done" > "$ROOT/cloud";; esac\n',
    "sleep": 'echo sleep >> "$ROOT/slept"; rm -f "$ROOT/locked"; command -p sleep 0.2\n',
    # The dpkg lock is asked in Python with fcntl, which Windows lacks; the file "locked" stands for it
    "python3": '''if [ "$2" = - ]; then
    code="$(cat)"; shift 2
    case "$code" in *fcntl*) [ ! -e "$ROOT/locked" ]; exit;; esac
    printf '%s\\n' "$code" | sed 's/"0.0.0.0"/"127.0.0.1"/; s/^s.setsockopt.*//' | "$PYTHON" -I - "$@"; exit
fi
exec "$PYTHON" "$@"
''',
    "iptables": '''f="$ROOT/rules"; [ "$1" != -w ] || shift 2
verb=$1; shift; [ "$verb" = -L ] || shift
case "$verb" in
    -I) shift; { echo "$*"; cat "$f"; } > "$f.new"; mv "$f.new" "$f";;
    -D) case "$1" in
            [0-9]*) sed -i "$1d" "$f";;
            *) grep -qxF -e "$*" "$f" || exit 1; n=$(grep -nxF -e "$*" "$f" | head -1 | cut -d: -f1); sed -i "${n}d" "$f";;
        esac;;
    -S) sed 's/^/-A INPUT /' "$f";;
    -L) echo "Chain INPUT (policy ACCEPT)"; grep -n '' "$f" | sed 's/:/    /';;
esac
''',
    "iptables-restore": "cat > /dev/null\n",
    "systemctl": '''units="$ROOT/etc/systemd/system"; verb=$1; shift
now=0; names=""
for a in "$@"; do case "$a" in --now) now=1;; -*) ;; *) names="$names $a";; esac; done
begin() {
    [ -f "$units/$1" ] || exit 5
    echo "start $1" >> "$ROOT/did"; touch "$ROOT/active.$1"
    case "$1" in
        *port*) /bin/bash "$ROOT/opt/peggle-lobby/port.sh" open || exit 1;;
        *) [ ! -e "$ROOT/broken" ] || return 0
           port=$(sed -n 's/^ExecStart=.*--port //p' "$units/$1")
           "$PYTHON" -I -B "$ROOT/opt/peggle-lobby/peggle_lobby.py" --bind 127.0.0.1 --port "$port" > "$ROOT/log" 2>&1 < /dev/null &
           echo "$!" > "$ROOT/pid";;
    esac
}
end() {
    [ -e "$ROOT/active.$1" ] || return 0
    echo "stop $1" >> "$ROOT/did"; rm "$ROOT/active.$1"
    case "$1" in
        *port*) /bin/bash "$ROOT/opt/peggle-lobby/port.sh" close;;
        *) [ ! -e "$ROOT/pid" ] || { kill "$(cat "$ROOT/pid")"; rm "$ROOT/pid"; };;
    esac
}
for u in $names; do case "$verb" in
    enable) [ -f "$units/$u" ] || exit 1; touch "$ROOT/enabled.$u";;
    start) begin "$u";;
    stop) end "$u";;
    disable) rm -f "$ROOT/enabled.$u"; [ $now = 0 ] || end "$u";;
    is-active) [ -e "$ROOT/active.$u" ] || exit 3;;
esac; done
exit 0
''',
}


class Setup(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="peggle_lobby_").replace("\\", "/")
        for d in ("bin", "opt", "etc/systemd/system", "etc/iptables", "copied"):
            os.makedirs(self.root + "/" + d)
        self.write("etc/os-release", 'VERSION_ID="24.04"\n')
        self.write("rules", "".join(r + "\n" for r in ORACLE))
        self.write("etc/iptables/rules.v4", "".join("-A INPUT %s\n" % r for r in ORACLE))
        for name, text in STANDINS.items():
            self.write("bin/" + name, "#!/bin/bash\n" + text)
            os.chmod(self.root + "/bin/" + name, 0o755)
        shutil.copy(os.path.join(SERVER, "peggle_lobby.py"), self.root + "/copied")
        for name in ("setup.sh", "undo.sh"):
            with open(os.path.join(SERVER, name), encoding="utf-8", newline="") as f:
                text = f.read()
            self.assertNotIn("\r", text)
            for path in ("/opt/", "/etc/"):
                text = text.replace(path, "$ROOT" + path)
            # In what setup.sh writes with <<'EOF' nothing is filled in; port.sh gets ROOT from the environment
            self.write("copied/" + name, text)
        self.port = free_port()

    def tearDown(self):
        self.do("bash", "-c", '[ ! -e "$ROOT/pid" ] || kill "$(cat "$ROOT/pid")"')
        for _ in range(20):
            shutil.rmtree(self.root, ignore_errors=True)
            if not os.path.exists(self.root):
                break
            time.sleep(0.1)

    def write(self, name, text):
        with open(self.root + "/" + name, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)

    def read(self, name):
        try:
            with open(self.root + "/" + name, encoding="utf-8") as f:
                return f.read()
        except OSError:
            return ""

    def do(self, *command, **env):
        shell = 'export ROOT="$(cd "$1" && pwd)"; export PATH="$ROOT/bin:$PATH"; shift; exec "$@"'
        e = dict(os.environ, PYTHON=sys.executable.replace("\\", "/"), **env)
        # A file and not a pipe: the relay that keeps running would hold a pipe open
        with open(self.root + "/said", "w+b") as out:
            p = subprocess.run([BASH, "-c", shell, "x", self.root] + list(command), stdin=subprocess.DEVNULL, stdout=out, stderr=out, env=e, timeout=60)
            out.seek(0)
            return p.returncode, out.read().decode("utf-8", "replace")

    def setup_sh(self, *args, **env):
        return self.do("bash", self.root + "/copied/setup.sh", *(args or (str(self.port),)), **env)

    def undo(self):
        return self.do("bash", self.root + "/copied/undo.sh")

    def rule(self, port=None):
        return "-p tcp --dport %d -m comment --comment peggle-lobby -j ACCEPT" % (port or self.port)

    def rules(self):
        return self.read("rules").splitlines()

    def files(self):
        return sorted(os.listdir(self.root + "/opt") + os.listdir(self.root + "/etc/systemd/system"))

    def test_there_and_back(self):
        code, said = self.setup_sh()
        self.assertEqual(code, 0, said)
        self.assertIn("DONE.", said)
        self.assertEqual(self.rules(), [self.rule()] + ORACLE)          # one rule, in front, and none changed
        self.assertTrue(os.path.exists(self.root + "/enabled.peggle-lobby.service") and os.path.exists(self.root + "/enabled.peggle-lobby-port.service"))
        self.assertIn("SocketBindAllow=ipv4:tcp:%d\n" % self.port, self.read("etc/systemd/system/peggle-lobby.service"))

        # Again, with another port: the old one is closed
        old, self.port = self.port, free_port()
        code, said = self.setup_sh()
        self.assertEqual(code, 0, said)
        self.assertEqual(self.rules(), [self.rule()] + ORACLE, old)

        # The machine restarts: Oracle's rules come from their file, then the two services start
        self.do("systemctl", "stop", "peggle-lobby.service")
        self.write("rules", "".join(r + "\n" for r in ORACLE))
        code, said = self.do("systemctl", "start", "peggle-lobby-port.service", "peggle-lobby.service")
        self.assertEqual((code, self.rules()), (0, [self.rule()] + ORACLE), said)

        # Somebody saved all rules meanwhile, and there is a second copy of ours
        self.write("etc/iptables/rules.v4", "".join("-A INPUT %s\n" % r for r in [self.rule()] + ORACLE))
        self.write("rules", "".join(r + "\n" for r in [self.rule(), self.rule(old)] + ORACLE))
        code, said = self.undo()
        self.assertEqual(code, 0, said)
        self.assertIn("DONE.", said)
        self.assertEqual((self.rules(), self.files()), (ORACLE, []))
        self.assertEqual(self.read("etc/iptables/rules.v4").splitlines(), ["-A INPUT " + r for r in ORACLE])
        self.assertFalse(os.path.exists(self.root + "/pid") or os.path.exists(self.root + "/enabled.peggle-lobby.service"))
        self.assertEqual(self.undo()[0], 0)                             # nothing there: also fine

    def test_update(self):
        """The server runs the first version. The folder is copied again and setup.sh started again, as the
        guide says: the new program runs on the port that it had, and the firewall is as before."""
        import socket
        new = {}
        for name in ("peggle_lobby.py", "setup.sh"):
            new[name] = self.read("copied/" + name)
            old = subprocess.run(["git", "-C", SERVER, "show", FIRST + ":server/" + name], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            if old.returncode:
                self.skipTest("the first version is not in this copy of the project")
            text = old.stdout.decode("utf-8")
            self.write("copied/" + name, text if name.endswith(".py") else text.replace("/opt/", "$ROOT/opt/").replace("/etc/", "$ROOT/etc/"))

        def asks(version):
            with socket.create_connection(("127.0.0.1", self.port), 5) as s:
                s.sendall(b"PGLR" + bytes([version, 2, 0, 0]) + os.urandom(16))
                return tuple(s.recv(8)[4:6])
        code, said = self.setup_sh()
        self.assertEqual(code, 0, said)
        self.assertEqual((asks(1), asks(2)), ((1, 1), (1, 6)))          # an old server tells a new mod
        before = self.rules(), self.files(), self.read("etc/systemd/system/peggle-lobby.service")
        for name, text in new.items():
            self.write("copied/" + name, text)
        code, said = self.do("bash", self.root + "/copied/setup.sh")    # without the port
        self.assertEqual(code, 0, said)
        self.assertIn("runs on port %d" % self.port, said)
        self.assertEqual((asks(1), asks(2)), ((2, 6), (2, 1)))          # and a new server an old mod
        self.assertEqual((self.rules(), self.files(), self.read("etc/systemd/system/peggle-lobby.service")), before)
        self.assertEqual(self.undo()[0], 0)
        self.assertEqual((self.rules(), self.files()), (ORACLE, []))

    def test_new_machine(self):
        """It is still installing updates: setup.sh waits and says so."""
        self.write("cloud", "status: running\n")
        self.write("locked", "")
        code, said = self.setup_sh()
        self.assertEqual(code, 0, said)
        self.assertIn("for the first time. Waiting", said)
        self.assertIn("Updates are being installed right now", said)
        self.assertIn("sleep", self.read("slept"))
        self.assertEqual(self.undo()[0], 0)

    def test_refused(self):
        """Nothing may be changed when it can't go on."""
        for args, env, why in ((("80",), {}, "from 1024"), (("70000",), {}, "from 1024"), (("27600;ls",), {}, "from 1024"),
                               ((), {"FAKE_ID": "1000"}, "with sudo")):
            code, said = self.setup_sh(*args, **env)
            self.assertEqual(code, 1, said)
            self.assertIn(why, said)
            self.assertEqual((self.rules(), self.files()), (ORACLE, []))
        os.remove(self.root + "/copied/peggle_lobby.py")
        self.assertIn("Copy the whole folder", self.setup_sh()[1])

    def test_port_in_use(self):
        import socket
        with socket.socket() as s:
            s.bind(("127.0.0.1", self.port))
            s.listen(1)
            code, said = self.setup_sh()
        self.assertEqual(code, 1, said)
        self.assertIn("another program already uses port", said)
        self.assertEqual((self.rules(), self.files()), (ORACLE, []))

    def test_program_does_not_start(self):
        self.write("broken", "")
        code, said = self.setup_sh()
        self.assertEqual(code, 1, said)
        self.assertIn("JOURNAL", said)
        self.assertIn("NOT DONE: the program does not answer", said)
        self.assertEqual(self.undo()[0], 0)
        self.assertEqual((self.rules(), self.files()), (ORACLE, []))

    def test_leaves_ssh_alone(self):
        for name in ("setup.sh", "undo.sh"):
            with open(os.path.join(SERVER, name), encoding="utf-8") as f:
                code = [line for line in f if not line.lstrip().startswith("#")]
            for line in code:
                for word in ("sshd", "ssh.service", "authorized_keys", "ufw ", "apt ", "apt-get", "-F", "-P INPUT"):
                    self.assertNotIn(word, line)


if __name__ == "__main__":
    unittest.main(verbosity=2)

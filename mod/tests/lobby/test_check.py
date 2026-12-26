"""check.py's judgement, with what Ubuntu's own commands would say. It runs anywhere; the commands
themselves were not run: their output here is written from their documentation."""
import contextlib
import io
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "server"))
import check  # noqa: E402

# Oracle's Ubuntu image, and our rule in front
ORACLE = """-P INPUT ACCEPT
-P FORWARD ACCEPT
-A INPUT -m state --state RELATED,ESTABLISHED -j ACCEPT
-A INPUT -p icmp -j ACCEPT
-A INPUT -i lo -j ACCEPT
-A INPUT -p udp -m udp --sport 123 -j ACCEPT
-A INPUT -p tcp -m state --state NEW -m tcp --dport 22 -j ACCEPT
-A INPUT -j REJECT --reject-with icmp-host-prohibited
"""
OURS = '-A INPUT -p tcp -m tcp --dport 27600 -m comment --comment peggle-lobby -j ACCEPT\n'
RULES = ORACLE.replace("-A INPUT -m state", OURS + "-A INPUT -m state", 1)
V6 = "-P INPUT ACCEPT\n-P FORWARD ACCEPT\n"
SS = """udp   UNCONN 0      0         127.0.0.53%lo:53         0.0.0.0:*    users:(("systemd-resolve",pid=500,fd=13))
udp   UNCONN 0      0      10.0.0.5%ens3:68         0.0.0.0:*    users:(("systemd-network",pid=498,fd=22))
udp   UNCONN 0      0           127.0.0.1:323        0.0.0.0:*    users:(("chronyd",pid=700,fd=5))
tcp   LISTEN 0      4096    127.0.0.53%lo:53         0.0.0.0:*    users:(("systemd-resolve",pid=500,fd=14))
tcp   LISTEN 0      4096          0.0.0.0:22         0.0.0.0:*    users:(("sshd",pid=900,fd=3),("systemd",pid=1,fd=95))
tcp   LISTEN 0      4096             [::]:22            [::]:*    users:(("sshd",pid=900,fd=4),("systemd",pid=1,fd=96))
tcp   LISTEN 0      64            0.0.0.0:27600      0.0.0.0:*    users:(("python3",pid=1200,fd=6))
"""
PORTMAP = """tcp   LISTEN 0      4096          0.0.0.0:111        0.0.0.0:*    users:(("rpcbind",pid=460,fd=4),("systemd",pid=1,fd=90))
"""
SSHD = "port 22\npermitrootlogin without-password\npasswordauthentication no\nkbdinteractiveauthentication no\npermitemptypasswords no\n"
APT = '''APT::Periodic::Update-Package-Lists "1";
APT::Periodic::Unattended-Upgrade "1";
Unattended-Upgrade::Automatic-Reboot "true";
Unattended-Upgrade::Automatic-Reboot-Time "05:00";
'''


class Machine:
    def __init__(self, **changed):
        self.says = dict(ss=SS, iptables=RULES, ip6tables=V6, v6="", sshd=SSHD, apt=APT, installed="install ok installed",
                         active=True, enabled=True, answers=True, files=("52", ), unit="ExecStart=x --port 27600\n")
        self.says.update(changed)
        self.ran = []

    def run(self, *c):
        self.ran.append(c)
        s = self.says
        text = {"ss": s["ss"], "iptables": s["iptables"], "ip6tables": s["ip6tables"], "sshd": s["sshd"],
                "apt-config": s["apt"], "dpkg-query": s["installed"], "ip": s["v6"], "ps": "peggle-lobby\n"}.get(c[0], "")
        if c[0] == "systemctl":
            return (s["active"] if c[1] == "is-active" else s["enabled"]), ""
        return bool(text) or c[0] == "ip", text

    def look(self):
        """(how it ended, everything it wrote)"""
        old = check.run, check.read, check.answers, check.os
        fake = type("os", (), {"name": "posix", "geteuid": staticmethod(lambda: 0), "urandom": os.urandom,
                               "path": type("path", (), {"exists": staticmethod(lambda p: any(f in p for f in self.says["files"]))})})
        check.run, check.read, check.answers, check.os = self.run, lambda p: self.says["unit"], lambda p: self.says["answers"], fake
        out = io.StringIO()
        try:
            with contextlib.redirect_stdout(out):
                code = check.main()
        finally:
            check.run, check.read, check.answers, check.os = old
        return code, out.getvalue()


class Check(unittest.TestCase):
    def good(self, *parts, **changed):
        code, text = Machine(**changed).look()
        self.assertEqual(code, 0, text)
        self.assertIn("OK. Nothing to fix", text)
        for p in parts:
            self.assertIn(p, text)

    def bad(self, *parts, **changed):
        code, text = Machine(**changed).look()
        self.assertEqual(code, 1, text)
        self.assertNotIn("OK.", text)
        for p in parts:
            self.assertIn(p, text)

    def test_as_it_should_be(self):
        self.good("at 05:00", "tcp 27600 (python3): the lobby server", "tcp 22 (sshd)", "52-automatic-updates",
                  "udp 68 (systemd-network): refused by this machine's firewall")

    def test_before_the_setup(self):
        self.good("is not installed", unit="", iptables=ORACLE, ss=SS.replace("27600", "27600x"))

    def test_an_update_waits(self):
        self.good("sudo reboot", files=("52", "reboot-required"))

    def test_without_the_startup_script(self):
        code, text = Machine(files=(), apt=APT.replace('"true"', '"false"')).look()
        self.assertEqual(code, 0, text)
        self.assertNotIn("52-automatic", text)
        self.assertIn("does not restart itself", text)

    def test_lobby(self):
        self.bad("does not answer", answers=False)
        self.bad("another version", "sudo bash setup.sh", answers="old")
        self.bad("would not start by itself", enabled=False)
        self.bad("firewall refuses it", iptables=ORACLE)
        self.bad("firewall refuses it", iptables=ORACLE + OURS)     # behind the rule that refuses everything

    def test_asking_it(self):
        """The real question, to the real program and to one of the other version."""
        import socket
        import threading
        from relay_client import Server, free_port
        server = Server()
        self.addCleanup(server.stop)
        self.assertIs(check.answers(server.port), True)
        self.assertIs(check.answers(free_port()), False)
        for says, is_ in ((b"PGLR\1\6\0\0", "old"), (b"HTTP/1.1", False), (b"", False)):
            s = socket.socket()
            s.bind(("127.0.0.1", 0))
            s.listen(1)

            def one():
                c = s.accept()[0]
                c.recv(100)
                c.sendall(says)
                c.close()
            t = threading.Thread(target=one)
            t.start()
            self.assertEqual(check.answers(s.getsockname()[1]), is_)
            t.join(5)
            s.close()

    def test_other_ports(self):
        self.good("tcp 111 (rpcbind, systemd): refused", ss=SS + PORTMAP)
        self.bad("tcp 111 (rpcbind, systemd): open", ss=SS + PORTMAP, iptables="-P INPUT ACCEPT\n")
        self.bad("tcp 8080 (nginx, systemd): open", ss=SS + PORTMAP.replace("0.0.0.0:111 ", "[::]:8080 ").replace("rpcbind", "nginx"), v6="2: ens3 inet6 2001:db8::5/128 scope global\n")
        self.bad("tcp 8080 (nginx, systemd): open", ss=SS + PORTMAP.replace("0.0.0.0:111 ", "*:8080 ").replace("rpcbind", "nginx"), v6="2: ens3 inet6 2001:db8::5/128\n")
        # The same without an IPv6 address: nobody can come that way
        self.good("tcp 111 (rpcbind, systemd): refused", ss=SS + PORTMAP + PORTMAP.replace("0.0.0.0:111 ", "[::]:111 "))
        self.bad("tcp 22 (nc, systemd): open", ss=SS.replace("sshd", "nc"))
        self.bad("may be open", ss=SS + PORTMAP, iptables="-P INPUT DROP\n-A INPUT -j ufw-before-input\n")
        self.bad("could not be read", ss="")

    def test_ssh(self):
        self.bad("SSH takes passwords", sshd=SSHD.replace("passwordauthentication no", "passwordauthentication yes"))
        self.bad("root may log in directly", sshd=SSHD.replace("without-password", "yes"))
        self.bad("could not be read", sshd="")

    def test_updates(self):
        self.bad("do not install themselves", apt=APT.replace('Unattended-Upgrade "1"', 'Unattended-Upgrade "0"'))
        self.bad("do not install themselves", installed="")

    def test_changes_nothing(self):
        m = Machine()
        m.look()
        for c in m.ran:
            self.assertTrue(c[0] in ("ss", "apt-config", "ip", "dpkg-query", "ps") or c == ("sshd", "-T") or
                            c[0] == "systemctl" and c[1].startswith("is-") or c[0] in ("iptables", "ip6tables") and c[1:] == ("-w", "5", "-S", "INPUT"), c)

    def test_rules(self):
        for rules, port, want in ((RULES, 22, True), (RULES, 27600, True), (RULES, 80, False), ("-P INPUT DROP\n", 80, False), ("-P INPUT ACCEPT\n", 80, True),
                                  ("-P INPUT DROP\n-A INPUT -p tcp -m tcp --dport 80:90 -j ACCEPT\n", 85, True),
                                  ("-P INPUT DROP\n-A INPUT -p tcp -m multiport --dports 80,443 -j ACCEPT\n", 443, True),
                                  ("-P INPUT DROP\n-A INPUT -s 198.51.100.4/32 -p tcp -m tcp --dport 80 -j ACCEPT\n", 80, None),
                                  ("-P INPUT ACCEPT\n-A INPUT ! -i lo -j DROP\n", 80, None)):
            self.assertEqual(check.passes(rules, "tcp", port), want, (rules, port))


if __name__ == "__main__":
    unittest.main(verbosity=1)

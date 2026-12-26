#!/usr/bin/env python3
"""Looks at the server and changes nothing:   sudo python3 -I check.py

Which ports can be reached from outside and by which program, how SSH lets people in, whether
updates install themselves, and whether the lobby server works. Ends with OK or with what to fix.
For Ubuntu 24.04 as Oracle delivers it. It can't see the rules in Oracle's console: for those there
is the command for your own PC in docs/LOBBY_SERVER.md.
"""
import os
import re
import shlex
import socket
import subprocess
import sys

UNIT = "/etc/systemd/system/peggle-lobby.service"


def run(*command):
    """(worked, what it wrote)"""
    try:
        p = subprocess.run(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=30,
                           env={"PATH": "/usr/sbin:/usr/bin:/sbin:/bin", "LC_ALL": "C"})
        return p.returncode == 0, p.stdout.decode("utf-8", "replace")
    except (OSError, subprocess.TimeoutExpired):
        return False, ""


def read(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def listening(text, has_v6):
    """From `ss -Hltunp`: (tcp or udp, port, program, over IPv6) for everything that others may reach.
    Oracle's machines have no IPv6 address unless somebody gives them one; then nobody can come that way."""
    found = set()
    for line in text.splitlines():
        part = line.split()
        if len(part) < 5:
            continue
        address, _, port = part[4].rpartition(":")
        address = address.strip("[]").split("%")[0]
        if address.startswith(("127.", "fe80:")) or address in ("::1", "::ffff:127.0.0.1") or not port.isdigit():
            continue
        names = re.findall(r'\("([^"]+)"', line)
        # Since 22.10 systemd itself waits for SSH and starts it when somebody comes
        name = "sshd" if "sshd" in names or (port == "22" and names and set(names) <= {"systemd", "init"}) else ", ".join(sorted(set(names))) or "?"
        for v6 in (False, True) if address == "*" else (":" in address,):     # * is both
            if has_v6 or not v6:
                found.add((part[0], int(port), name, v6))
    return found


def passes(rules, protocol, port):
    """Whether this machine's own firewall lets a new connection in: True, False, or None if the rules
    are too special to tell. `rules` is what `iptables -S INPUT` says. One rule of Oracle's image is left
    out: it takes UDP from anybody's port 123, meant for answers of time servers. Oracle's console
    refuses that from outside, as long as nobody opens UDP there."""
    may_pass = may_stop = False
    policy = True
    for line in rules.splitlines():
        words = shlex.split(line)
        if words[:2] == ["-P", "INPUT"]:
            policy = words[2] == "ACCEPT"
            continue
        if words[:2] != ["-A", "INPUT"]:
            continue
        if "--sport 123 -j ACCEPT" in line and "-p udp" in line:
            continue
        target, matches, special = "", True, False
        i = 2
        while i < len(words):
            word, value = words[i], words[i + 1] if i + 1 < len(words) else ""
            i += 2
            if word == "!":                     # not what follows
                special = True
                i += 1
            elif word in ("-j", "-g"):
                target = value
            elif word == "-p":
                matches = matches and value in (protocol, "all")
            elif word in ("-m", "--comment", "--reject-with"):
                pass
            elif word == "--dport":
                low, _, high = value.partition(":")
                matches = matches and int(low or 0) <= port <= int(high or (65535 if ":" in value else low))
            elif word == "--dports":
                matches = matches and str(port) in value.split(",")
                special = special or ":" in value
            elif word in ("--state", "--ctstate"):
                matches = matches and "NEW" in value.split(",")
            elif word == "-i":
                matches = matches and value != "lo"
                special = special or value != "lo"
            else:
                special = True
                i -= 0 if value and not value.startswith("-") else 1
        if not matches:
            continue
        if target in ("ACCEPT", "DROP", "REJECT"):
            if special:
                may_pass, may_stop = may_pass or target == "ACCEPT", may_stop or target != "ACCEPT"
                continue
            return True if target == "ACCEPT" else None if may_pass else False
        if target not in ("LOG", ""):
            may_pass = may_stop = True          # another list of rules, such as that of ufw
    return (None if may_stop else True) if policy else None if may_pass else False


def answers(port):
    """The lobby server on this machine, asked for a lobby that does not exist. "old": it runs, but it is
    not the program that came with this script."""
    try:
        with socket.create_connection(("127.0.0.1", port), 3) as s:
            s.sendall(b"PGLR\2\2\0\0" + os.urandom(16))
            said = s.recv(8)
            return said[:6] == b"PGLR\2\1" or (said[:4] == b"PGLR" and "old")
    except OSError:
        return False


class Report:
    def __init__(self):
        self.problems = []

    def good(self, text):
        print("  ok    " + text)

    def note(self, text):
        print("  note  " + text)

    def bad(self, text, fix):
        print("  FIX   " + text)
        self.problems.append(fix)


def look_at_lobby(r):
    print("The lobby server")
    unit = read(UNIT)
    m = re.search(r"--port (\d+)", unit)
    if not m:
        r.note("is not installed on this machine")
        return 0
    port = int(m.group(1))
    said = run("systemctl", "is-active", "--quiet", "peggle-lobby.service")[0] and answers(port)
    if said is True:
        r.good("runs and answers on port %d" % port)
    elif said == "old":
        r.bad("runs, but it is another version than the one in this folder", "Run setup.sh from this folder again:  sudo bash setup.sh")
    else:
        r.bad("does not answer on port %d" % port, "Run setup.sh again. If that doesn't help:  sudo journalctl -u peggle-lobby -n 30")
    if all(run("systemctl", "is-enabled", "--quiet", u)[0] for u in ("peggle-lobby.service", "peggle-lobby-port.service")):
        r.good("starts by itself after a restart, and so does the rule for its port")
    else:
        r.bad("would not start by itself after a restart", "Run setup.sh again.")
    user = run("ps", "-o", "user=", "-C", "python3")[1].split()
    if "root" in user:
        r.note("a Python program runs as root. The lobby server itself should not; Ubuntu's own services may")
    return port


def look_at_ports(r, lobby):
    print("Ports of this machine that others may be able to reach")
    ok, text = run("ss", "-Hltunp")
    if not ok:
        r.bad("could not be read", "Run this with sudo on Ubuntu 24.04.")
        return
    rules = {False: run("iptables", "-w", "5", "-S", "INPUT"), True: run("ip6tables", "-w", "5", "-S", "INPUT")}
    seen = {}
    asked, addresses = run("ip", "-6", "-o", "addr", "show", "scope", "global")
    for protocol, port, name, v6 in sorted(listening(text, bool(addresses.strip()) or not asked)):
        ok, chain = rules[v6]
        let = passes(chain, protocol, port) if ok else None
        old = seen.get((protocol, port, name), False)
        seen[(protocol, port, name)] = True if True in (let, old) else None if None in (let, old) else False
    if lobby and ("tcp", lobby) not in [k[:2] for k in seen]:
        r.note("%d is not among them: the lobby server is not running" % lobby)
    for (protocol, port, name), let in sorted(seen.items()):
        what = "%s %d (%s)" % (protocol, port, name)
        if protocol == "tcp" and port == 22 and name == "sshd":
            r.good(what + ": how you log in")
        elif protocol == "tcp" and port == lobby:
            if let is False:
                r.bad(what + ": the lobby server, but this machine's firewall refuses it", "Run setup.sh again: the rule for port %d is missing in this machine's firewall." % port)
            else:
                r.good(what + ": the lobby server")
        elif let is False:
            r.good(what + ": refused by this machine's firewall")
        else:
            r.bad(what + (": open" if let else ": may be open, the firewall's rules are too special to tell"),
                  "Something listens on %s. If you don't know it, search for the name, and don't open port %d in Oracle's console." % (what, port))


def look_at_ssh(r):
    print("How people can log in")
    ok, text = run("sshd", "-T")
    if not ok:
        r.bad("the settings of SSH could not be read", "Run this with sudo.")
        return
    said = dict(line.lower().split(" ", 1) for line in text.splitlines() if " " in line)
    warn = "SSH settings were changed on this machine. This script never touches them. Surest is a new machine: Oracle's image has this right."
    for key, bad, good in (("passwordauthentication", "SSH takes passwords, which strangers guess all day", "no passwords, only keys"),
                           ("kbdinteractiveauthentication", "SSH may ask for passwords (keyboard-interactive)", "no other questions either"),
                           ("permitemptypasswords", "SSH takes empty passwords", "")):
        if said.get(key, "yes") != "no":
            r.bad(bad, warn)
        elif good:
            r.good(good)
    root = said.get("permitrootlogin", "yes")
    if root == "yes":
        r.bad("root may log in directly", warn)
    else:
        r.good("root may not log in with a password" if root != "no" else "root may not log in")


def look_at_updates(r):
    print("Updates")
    text = run("apt-config", "dump")[1]
    said = dict(re.findall(r'^(\S+) "(.*)";$', text, re.M))
    fix = ("Turn on automatic updates:  sudo apt install unattended-upgrades  and then  sudo dpkg-reconfigure -plow unattended-upgrades  (answer Yes).")
    installed = "install ok installed" in run("dpkg-query", "-W", "-f=${Status}", "unattended-upgrades")[1]
    if installed and said.get("APT::Periodic::Unattended-Upgrade", "0") != "0" and said.get("APT::Periodic::Update-Package-Lists", "0") != "0":
        r.good("security updates install themselves")
    else:
        r.bad("security updates do not install themselves", fix)
    if said.get("Unattended-Upgrade::Automatic-Reboot", "false").lower() in ("true", "1", "yes"):
        r.good("and the machine restarts itself when one needs that, at %s (UTC, unless you changed the clock)" % said.get("Unattended-Upgrade::Automatic-Reboot-Time", "once"))
    else:
        r.note("the machine does not restart itself for updates. Every few weeks:  sudo reboot")
    if os.path.exists("/etc/apt/apt.conf.d/52-automatic-updates"):
        r.note("set by the startup script (52-automatic-updates)")
    if os.path.exists("/run/reboot-required"):
        r.note("an update waits for a restart now. When nobody plays:  sudo reboot")


def main():
    if os.name != "posix" or os.geteuid() != 0:
        print("Run it on the server with sudo:  sudo python3 -I check.py")
        return 2
    r = Report()
    lobby = look_at_lobby(r)
    look_at_ports(r, lobby)
    look_at_ssh(r)
    look_at_updates(r)
    print()
    if not r.problems:
        print("OK. Nothing to fix on this machine. Now look at it from your own PC, see the guide.")
        return 0
    print("TO FIX:")
    for n, text in enumerate(dict.fromkeys(r.problems), 1):
        print("  %d. %s" % (n, text))
    return 1


if __name__ == "__main__":
    sys.exit(main())

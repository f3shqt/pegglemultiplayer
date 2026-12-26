#!/bin/bash
# Installs the lobby server on Ubuntu 24.04, starts it, and starts it again after every restart.
#
#     sudo bash setup.sh            port 27600, or the one it already has
#     sudo bash setup.sh 27700      another port
#
# What it changes, all of it taken back by undo.sh:
#   /opt/peggle-lobby/                               the program and the helper for the port
#   /etc/systemd/system/peggle-lobby.service         runs the program, as a user without any rights
#   /etc/systemd/system/peggle-lobby-port.service    opens its one port in this machine's own firewall
# It does not touch SSH, installs no packages, and changes no other rule of the firewall.
# It can be run again at any time, also to change the port or to bring a newer program.
set -eu
export LC_ALL=C

say()  { printf '%s\n' "$*"; }
stop() { printf '\nNOT DONE: %s\n' "$*" >&2; exit 1; }
trap 'printf "\nNOT DONE: line %s of setup.sh did not work; the reason should be above. It can be started again.\n" "$LINENO" >&2' ERR
umask 022

port="${1:-$(cat /opt/peggle-lobby/port 2>/dev/null || echo 27600)}"
here="$(cd "$(dirname "$0")" && pwd)"

[ "$(id -u)" = 0 ] || stop "start it with sudo:  sudo bash setup.sh"
case "$port" in ''|*[!0-9]*|0*|??????*) stop "the port must be a number from 1024 to 65535";; esac
{ [ "$port" -ge 1024 ] && [ "$port" -le 65535 ]; } || stop "the port must be a number from 1024 to 65535"
[ -f "$here/peggle_lobby.py" ] || stop "peggle_lobby.py is not in the same folder as setup.sh. Copy the whole folder."
for tool in systemctl python3 iptables; do
    command -v "$tool" >/dev/null || stop "this machine has no $tool. This script is made for Oracle's Ubuntu 24.04 image."
done
if ! grep -q '^VERSION_ID="24.04"' /etc/os-release 2>/dev/null; then
    say "Note: this is not Ubuntu 24.04. The script was only made for that; it goes on anyway."
fi

# A new machine updates itself right after its first start, and may then restart. Nothing is
# installed here, but the program should not start while Python is being replaced.
if command -v cloud-init >/dev/null && cloud-init status 2>/dev/null | grep -q 'running'; then
    say "This machine is still setting itself up for the first time. Waiting until it is done, up to 20 minutes."
    say "If the connection ends, it has restarted: log in again after a minute and start this script again."
    timeout 1200 cloud-init status --wait >/dev/null 2>&1 || true
fi
waited=0
while ! python3 -I - <<'EOF'
import fcntl, sys
for name in ("/var/lib/dpkg/lock-frontend", "/var/lib/dpkg/lock"):
    try:
        with open(name, "r+b") as f:
            fcntl.lockf(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except FileNotFoundError:
        pass
    except OSError:
        sys.exit(1)
EOF
do
    [ "$waited" != 0 ] || say "Updates are being installed right now. Waiting until they are done, up to 20 minutes."
    [ "$waited" -lt 1200 ] || stop "the updates are still not done. Try again later."
    sleep 5
    waited=$((waited + 5))
done

# Somebody else on that port? Our own program, from an earlier run, is stopped first.
systemctl stop peggle-lobby.service peggle-lobby-port.service 2>/dev/null || true
if ! python3 -I - "$port" <<'EOF'
import socket, sys
s = socket.socket()
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
try:
    s.bind(("0.0.0.0", int(sys.argv[1])))
except OSError:
    sys.exit(1)
EOF
then
    stop "another program already uses port $port. Choose another one:  sudo bash setup.sh 27700"
fi

say "Installing the lobby server for port $port"
install -d -o root -g root -m 755 /opt/peggle-lobby
install -o root -g root -m 644 "$here/peggle_lobby.py" /opt/peggle-lobby/peggle_lobby.py
printf '%s\n' "$port" > /opt/peggle-lobby/port
chmod 644 /opt/peggle-lobby/port

cat > /opt/peggle-lobby/port.sh <<'EOF'
#!/bin/sh
# port.sh open|close: one rule in this machine's firewall, for the port in the file next to this one.
# Oracle's Ubuntu refuses everything but SSH here, whatever the rules in Oracle's console say.
port="$(cat /opt/peggle-lobby/port)" || exit 1
while iptables -w 10 -D INPUT -p tcp --dport "$port" -m comment --comment peggle-lobby -j ACCEPT 2>/dev/null; do :; done
[ "$1" = open ] || exit 0
exec iptables -w 10 -I INPUT 1 -p tcp --dport "$port" -m comment --comment peggle-lobby -j ACCEPT
EOF
chmod 755 /opt/peggle-lobby/port.sh

# A unit of its own, so that the program itself never has to have any rights. The rule is not
# written into Oracle's file of rules: it is set at every start, after that file has been read.
cat > /etc/systemd/system/peggle-lobby-port.service <<'EOF'
[Unit]
Description=Firewall rule for the Peggle lobby server
After=netfilter-persistent.service ufw.service
PartOf=netfilter-persistent.service

[Service]
Type=oneshot
RemainAfterExit=yes
ExecStart=/opt/peggle-lobby/port.sh open
ExecStop=/opt/peggle-lobby/port.sh close

[Install]
WantedBy=multi-user.target
EOF

cat > /etc/systemd/system/peggle-lobby.service <<EOF
[Unit]
Description=Lobby server for the Peggle multiplayer mod
After=network-online.target peggle-lobby-port.service
Wants=network-online.target peggle-lobby-port.service
StartLimitIntervalSec=0

[Service]
ExecStart=/usr/bin/python3 -I -B /opt/peggle-lobby/peggle_lobby.py --port $port
Restart=always
RestartSec=5

# A user that exists only while the program runs, owns nothing and can become nobody else
DynamicUser=yes
User=peggle-lobby
NoNewPrivileges=yes
CapabilityBoundingSet=
AmbientCapabilities=
PrivateUsers=yes

# It sees no files but the system's own, and can write none
ProtectSystem=strict
ProtectHome=yes
PrivateTmp=yes
PrivateDevices=yes
ProtectProc=invisible
ProcSubset=pid
UMask=0077
ProtectKernelTunables=yes
ProtectKernelModules=yes
ProtectKernelLogs=yes
ProtectControlGroups=yes
ProtectClock=yes
ProtectHostname=yes
RestrictNamespaces=yes
RestrictRealtime=yes
RestrictSUIDSGID=yes
LockPersonality=yes
MemoryDenyWriteExecute=yes
KeyringMode=private

# It can take connections on its port, and make none itself
RestrictAddressFamilies=AF_INET AF_UNIX
SocketBindDeny=any
SocketBindAllow=ipv4:tcp:$port
SystemCallArchitectures=native
SystemCallFilter=@system-service
SystemCallFilter=~@privileged @resources connect
SystemCallErrorNumber=EPERM

# However it is attacked, the machine keeps enough for you to log in
MemoryMax=160M
CPUQuota=50%
TasksMax=16
LimitNOFILE=512

[Install]
WantedBy=multi-user.target
EOF

systemctl daemon-reload
systemctl enable --quiet peggle-lobby-port.service peggle-lobby.service
systemctl start peggle-lobby-port.service || stop "the rule for port $port could not be set in this machine's firewall. See:  systemctl status peggle-lobby-port"
systemctl start peggle-lobby.service || true

# Asks it for a lobby that does not exist, as the game would
tries=0
until python3 -I - "$port" <<'EOF'
import os, socket, sys
try:
    with socket.create_connection(("127.0.0.1", int(sys.argv[1])), 3) as s:
        s.sendall(b"PGLR\2\2\0\0" + os.urandom(16))
        sys.exit(0 if s.recv(8)[:6] == b"PGLR\2\1" else 1)
except OSError:
    sys.exit(1)
EOF
do
    tries=$((tries + 1))
    if [ "$tries" -ge 10 ]; then
        journalctl -u peggle-lobby.service -n 15 --no-pager -o cat 2>/dev/null || true
        stop "the program does not answer. The lines above say why. undo.sh takes everything back."
    fi
    sleep 1
done

say ""
say "DONE. The lobby server runs on port $port and comes back by itself after a restart."
say "What is left:"
say "  1. The one rule in Oracle's console: TCP, destination port $port. See docs/LOBBY_SERVER.md."
say "  2. sudo python3 -I check.py       looks at this machine and changes nothing."
say "To take everything back:  sudo bash undo.sh"

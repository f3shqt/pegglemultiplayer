#!/bin/bash
# Takes back everything that setup.sh did:   sudo bash undo.sh
# SSH, the other rules of the firewall and the automatic updates stay as they are.
set -u
export LC_ALL=C
[ "$(id -u)" = 0 ] || { echo "Start it with sudo:  sudo bash undo.sh"; exit 1; }

# One by one: a unit that is missing must not keep the other one running.
for unit in peggle-lobby.service peggle-lobby-port.service; do systemctl disable --now "$unit" 2>/dev/null; done
rm -f /etc/systemd/system/peggle-lobby.service /etc/systemd/system/peggle-lobby-port.service
systemctl daemon-reload
systemctl reset-failed peggle-lobby.service peggle-lobby-port.service 2>/dev/null

# Every rule with our name, whatever the port was. The stop above has normally taken it out already.
for n in $(iptables -w 10 -L INPUT --line-numbers -n | grep 'peggle-lobby' | cut -d' ' -f1 | sort -rn); do
    iptables -w 10 -D INPUT "$n"
done

# Only there if somebody saved all rules while the server ran.
saved=/etc/iptables/rules.v4
if [ -f "$saved" ] && grep -q 'peggle-lobby' "$saved"; then
    new="$(mktemp)"
    grep -v 'peggle-lobby' "$saved" > "$new"
    if iptables-restore --test < "$new"; then cat "$new" > "$saved"; else echo "Could not take our line out of $saved. Remove the line with peggle-lobby by hand."; fi
    rm -f "$new"
fi
rm -rf /opt/peggle-lobby

left=0
if systemctl is-active --quiet peggle-lobby.service; then echo "The program is still running."; left=1; fi
if iptables -w 10 -S INPUT | grep -q 'peggle-lobby'; then echo "The rule in the firewall is still there."; left=1; fi
if [ -e /opt/peggle-lobby ] || ls /etc/systemd/system/peggle-lobby* >/dev/null 2>&1; then echo "Some files are still there."; left=1; fi
[ "$left" = 0 ] || exit 1
echo "DONE. The lobby server is gone from this machine, and its port is closed here."
echo "Now also remove the rule for its port in Oracle's console."

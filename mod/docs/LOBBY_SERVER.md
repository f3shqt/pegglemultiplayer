# Your own lobby server

With a small server of your own, one player clicks **Create lobby**, the other **Join lobby**, both type
the same name and password, and you play Duel or pool. Nobody needs ngrok or opens anything on a router,
and neither of you sees the other's internet address. Hosting with ngrok or directly works as before.

This guide is for Oracle's free cloud with **Ubuntu 24.04**. You run every command yourself. Nobody needs
your key, your password or your server's address except the friend you play with, who needs the address.

In short: 1. create the machine, 2. copy the files and run one script, 3. add one rule in Oracle's
console, 4. look at it from outside, 5. play.

## The worry: leaving something open

What there is to get wrong is small:

- There are exactly two doors: SSH (port 22), through which you log in with your key, and the lobby
  server (port 27600). Oracle opens the first one by itself. You add the second one, once, in step 3.
- The scripts never touch SSH. They can't lock you out, and they can't weaken it.
- Steps 2 and 4 end with checks that say OK or what to fix.
- The machine is empty. If anything looks odd, delete it (last chapter) and nothing is left. Keep nothing
  private on it.

## 1. Create the machine

Sign in at cloud.oracle.com. Menu (three lines, top left) > **Compute** > **Instances** > **Create instance**.
The pages come in this order; whatever is not named here stays as it is.

1. **Basic information**
   - *Name*: anything.
   - *Image*: **Change image** > Ubuntu > **Canonical Ubuntu 24.04**, not the one with "Minimal" in its name.
   - *Shape*: **Change shape** > the smallest one marked **Always Free-eligible**. VM.Standard.E2.1.Micro is
     plenty. With VM.Standard.A1.Flex choose 1 OCPU and 6 GB. If it says "Out of capacity", choose
     another availability domain, the other shape, or try again later.
   - Optional: *Advanced options* > *Management* > *Initialization script*. If you were given
     `cloud-init.yaml`, it goes here. It installs all updates at the first start and keeps installing them,
     with a restart at 05:00 server time when one is needed. It opens nothing.
2. **Security**: leave everything as it is.
3. **Networking**
   - *Create new virtual cloud network* and *Create new public subnet*, and
     *Automatically assign public IPv4 address* **on**.
   - *Add SSH keys*: **Generate a key pair for me**, then **Save private key**. This file is the key to your
     server. It can't be downloaded again. Never send it to anyone, and don't put it into a shared folder.
4. **Storage**: leave everything as it is.
5. **Review** > **Create**. After a minute or two the machine is *Running*, and its page shows
   *Public IP address*. That is the address of your server.

If the page shows costs, the shape or the disk is not the free one: go back.

## 2. Copy the files and run the script

Open PowerShell in the folder that contains the folder `server` (in Explorer, Shift + right click >
"Open PowerShell window here"). Put in your own key file and address, without the `< >`:

    scp -i "<your key file>" -r server ubuntu@<address>:
    ssh -i "<your key file>" ubuntu@<address>

The first time it asks whether you trust this computer: type `yes`. If it says **UNPROTECTED PRIVATE KEY
FILE**, others on your PC could read the key. This lets only you read it, then try again:

    icacls "<your key file>" /inheritance:r /grant:r "$($env:USERNAME):R"

Now you are on the server. Start the script:

    cd server
    sudo bash setup.sh

It says **DONE** at the end. On a brand-new machine it may first wait some minutes for updates; if the
connection ends meanwhile, the machine has restarted: log in again and start the script again. Running it
twice does no harm. Then let the server be checked, as often as you like. This only looks:

    sudo python3 -I check.py

It lists every port that others may reach and the program behind it, how SSH lets people in, and whether
updates install themselves. It ends with **OK** or with **TO FIX**. `exit` brings you back to your PC.

What the script did: it put one program into `/opt/peggle-lobby`, made two services that also start after
a restart, and opened one port in the machine's own firewall. Oracle's Ubuntu refuses everything but SSH
there, even when the console's rule is right. Don't use `ufw` on Oracle's Ubuntu: Oracle
[warns](https://docs.oracle.com/en-us/iaas/Content/Compute/known-issues.htm) that the machine may not start again.

## 3. The one rule in Oracle's console

Menu > **Networking** > **Virtual cloud networks** > your network > tab **Security** > the list named
**Default Security List for ...** > tab **Security rules** > **Add Ingress Rules**. (In the older console the
lists are under *Resources* on the left.)

| Field | Type this |
| --- | --- |
| Stateless | off |
| Source type | CIDR |
| Source CIDR | `0.0.0.0/0` |
| IP protocol | TCP |
| Source port range | leave empty |
| **Destination port range** | **`27600`** |
| Description | Peggle lobby |

`0.0.0.0/0` means "from anywhere". Your friend's address changes, so that is right here, for this one port.

**What a wrong rule looks like.** In the list of ingress rules there should be one for TCP 22, one or two
for ICMP (types 3), and yours for TCP 27600. Remove any other one that you added, above all:

- *IP protocol* **All Protocols**, or *Destination port range* **All**: this opens everything. It happens when
  the destination port is left empty, or typed into *Source port range* by mistake.
- A range such as `1-65535` or `27000-28000`.

To remove: tick the rule > **Actions** > **Remove**.

## 4. Look at it from your own PC

Paste this into PowerShell on your PC and type your server's address. It only knocks at some usual ports of
your own server. Expected: 22 and 27600 open, all others closed.

```powershell
& {
    $server = (Read-Host 'Address of your server').Trim()
    $wrong = 0
    foreach ($port in 22, 27600, 21, 23, 80, 111, 443, 445, 3306, 3389, 5432, 5900, 6379, 8080, 27601) {
        $c = New-Object Net.Sockets.TcpClient
        $open = $false
        try { $open = $c.ConnectAsync($server, $port).Wait(2500) -and $c.Connected } catch { }
        $good = $open -eq ($port -in 22, 27600)
        $what = if ($open) { 'open' } else { 'closed' }
        if ($open -and $port -eq 27600) {
            $good = $false; $what = 'open, but the lobby server does not answer'
            try {
                $s = $c.GetStream(); $s.ReadTimeout = 5000
                $hello = [byte[]](80,71,76,82,2,2,0,0) + [guid]::NewGuid().ToByteArray()
                $s.Write($hello, 0, 24)
                $b = New-Object byte[] 8
                if ($s.Read($b, 0, 8) -ge 4 -and [Text.Encoding]::ASCII.GetString($b, 0, 4) -eq 'PGLR') { $good = $true; $what = 'open, and the lobby server answers' }
            } catch { }
        }
        $c.Close()
        if (-not $good) { $wrong++ }
        '{0,-6} {1,6}  {2}' -f $(if ($good) { 'ok' } else { 'WRONG' }), $port, $what
    }
    if ($wrong) { 'Not as it should be. See "What the look from outside says" in the guide.' } else { 'OK. Only SSH and the lobby server can be reached.' }
}
```

**What the look from outside says**

- *27600 closed*: the rule in Oracle's console is missing or wrong (step 3), or `check.py` has something to fix.
- *Any other port open*: remove the rule that opens it in the console, then look again.
- *All closed*: the address is wrong, or the machine is stopped.

It knocks at 15 ports, not at all of them. The full picture is `check.py` for the machine and the list of
rules in the console.

## 5. Play

In Peggle press F8. One clicks **Create lobby**, types a name, a password (or clicks *New*) and the server's
address; the other clicks **Join lobby** and types the same three. The PC remembers only the address.
Tell your friend the password the way you talk anyway, by chat or phone.

## What can go wrong, and what can't

**A stranger can** find the port, as every address on the internet is tried all day. All they reach is a
program that waits for the name of a lobby. They can try to be a nuisance: use up connections, or, if they
know your lobby's name, take the second seat for some seconds, or type wrong passwords: after ten your lobby
closes and you make a new one, but one address has only four of them. Limits per address and in total keep the machine usable. Someone
determined could still keep you from playing for a while. They can't join or read your game by that.

**The lobby program can't** read or write your files, start other programs, or open connections of its own. It
runs as a user without rights, and Ubuntu holds it to its one port and a little memory. It is about 600 lines
of Python without anything from elsewhere. It keeps nothing on disk. Its log has numbers only: no names,
no passwords, no addresses. Should it have a mistake that lets someone in all the same, they are in
an empty box, not on your PC.

**Your friend and you** connect only outwards. Nothing on your PCs or routers is opened. You don't see each
other's addresses; whoever runs the server could.

**Oracle may take the machine back.** It [calls](https://docs.oracle.com/en-us/iaas/Content/FreeTier/freetier_topic-Always_Free_Resources.htm)
an Always Free machine idle when for 7 days processor (95th percentile) and network, and for A1 also memory,
stay under 20 %, and may then reclaim it. A lobby server will nearly always count as idle, so this can happen. Oracle's
[FAQ](https://www.oracle.com/cloud/free/faq/) also says that accounts nobody uses for 30 days may be suspended. You lose
nothing: look into the console now and then, start the machine again if it is stopped, or make a new one and repeat
steps 1 to 4. Please don't run something only to look busy.

**Costs.** Free at the time of writing (December 2026, same page): two E2.1.Micro machines, or A1 up to
1,500 OCPU hours and 9,000 GB hours a month; 200 GB of disk altogether; 10 TB sent a month. The lobby server
stops carrying at 100 GB a day, 3 TB a month, and at 512 MB a day for one address. An evening of play is a few MB.

**A restart** of the server (updates, 05:00 with the startup script) ends a running game. The lobby server
comes back by itself; create the lobby again.

## How the password is protected

The password never leaves your PC, also not in disguise. The server gets a number made from the lobby's
*name*, only to bring the two of you together.

Both PCs turn the password into a secret starting value (PBKDF2, 600,000 rounds) and do a Diffie-Hellman
exchange from there. This is SPEKE, a method standardised in IEEE 1363.2 and ISO/IEC 11770-4, over the
3072-bit group 15 of RFC 3526. Both come to the same key only if the passwords are the same. Then each
proves to the other that it has the key, and everything after that is encrypted and protected against changes
(AES-256-GCM). The calculations are done by Windows' own library (bcrypt.dll), except one: the square of the
starting value, which the mod does itself and which a second program written in Python checks in the tests.

Why not simply send a hash of the password? Whoever sees a hash can try millions of passwords at home. With this
exchange nobody who listens, the server included, gets anything to try passwords on. The only way is to
knock at your lobby with one guess at a time, and your PC counts: after ten wrong ones it closes the lobby. So even
six characters hold, as long as it isn't your friend's name or `123456`. The button *New* makes one that
nobody guesses. Fewer than six are refused, because ten guesses could then be worth trying.

The limits: Whoever has the password can join as your friend. Whoever runs the server, or watches its line, still
sees when you play, from which addresses, and how much data flows. Small and capital letters count as the same,
because Peggle's font shows them alike. The method was put together from known parts and tested
here, but no expert from outside has examined it. Don't reuse a password that protects something else.

## Update

The mod and the server must speak the same version. To update, copy the new folder over the old one and run the
script again, exactly as in step 2. The port, the rule in Oracle's console and SSH stay as they are. A running game ends.

## Undo

Only the lobby server, on the server in the folder `server`:

    sudo bash undo.sh

It removes the program, its services and its port. SSH and the automatic updates stay. Then remove the rule
of step 3 in the console as well.

**Everything.** Menu > **Compute** > **Instances** > the three dots at your machine > **Terminate**. Tick
**Permanently delete the attached boot volume**, else the disk stays and counts towards the free space. Then
**Terminate instance**. It is still listed as *Terminated* for some hours; that is normal. The network with
its rule is empty then and costs nothing. To remove it too: Menu > **Networking** > **Virtual cloud networks** >
the three dots > **Delete**.

## What was tested, and what wasn't

Tested on one Windows PC, only with itself (`tests/lobby`): the server program under attack, slow and silent
clients, stopped and started again; whole games of Duel and pool through it in both roles, lost lines, wrong
passwords; a server that lies, listens and changes bytes. The three scripts ran with stand-ins for Ubuntu's commands.

Not tested without a real server: that Ubuntu's systemd accepts and enforces every line of the service, the real
firewall, a real restart, Oracle's console as described (written from Oracle's documentation), and the game
over a real distance. `setup.sh`, `check.py` and the look from outside are there to show the first three: after
the first evening, type `sudo reboot`, wait two minutes, and look again.

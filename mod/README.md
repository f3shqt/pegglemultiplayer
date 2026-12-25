# Peggle Deluxe 1v1

Two players race to clear the same level, each in their own game. Big shots turn some of the
other player's blue pegs orange.

## You need

- Windows, and your own copy of **Peggle Deluxe 1.01** on Steam. Both players need this version.
- `PeggleLauncher.exe` and `PegglePvP.dll`, in the same folder
- Optional: `PeggleDisplay.dll` in that folder too, for a larger borderless view

## Play

1. Start Peggle Deluxe from Steam.
2. Run `PeggleLauncher.exe`. It loads the mods that are next to it and says when they are ready.
3. In Peggle, press **F8** to open the 1v1 menu.
4. One player chooses **Host**. The other enters the host's address and chooses **Join**.
5. The host opens the level to play, then chooses **Start** in the F8 menu.

The host is player 1, shown in yellow. The player who joins is player 2, shown in pink.

| Key | What it does |
|---|---|
| F8 | Opens or closes the 1v1 menu |
| F9 | Hides or shows your opponent's board during a match |

**Play in a window or in the borderless view, not in full screen.** Switching away from full screen
minimizes Peggle, and your board stops while it is minimized.

The mods are only in memory. No game files are changed, and closing Peggle removes them, so run the
launcher again each time you start the game. Matches do not count towards your scores or progress.

## Rules

- The first player to clear all orange pegs wins.
- If both run out of balls, fewer orange pegs left wins, then the higher score.
- Restarting or leaving the level during a match loses it.
- If both clear the board at the same moment, the higher score at that moment wins.
- Attacks land after your next shot. A green peg blocks everything that is waiting, and a big shot
  cancels waiting pegs before it sends any.

| Pegs hit in one shot | Pegs sent |
|---|---|
| 0-7 | 0 |
| 8-13 | 1 |
| 14-19 | 2 |
| 20-27 | 3 |
| 28 or more | 4 |

Hitting 5 or more orange pegs in one shot sends 1 extra, up to 4 in total.

## Connecting

The game uses TCP port **27500** unless you change it.

**Same home network:** join with the host's local address, such as `192.168.1.20`.

**Different places:** use [Tailscale](https://tailscale.com/download), a private network between
your PCs. Nothing has to be opened on your router.

1. Both players install Tailscale and sign in, each with their own account.
2. The host opens **Machines** in the Tailscale admin page, finds their PC, chooses **Share**, and
   sends the invite link to the other player. Only that PC is shared.
3. When the invite is accepted, the host sends their PC's Tailscale address, which starts with `100.`.
4. The other player enters that address in the F8 menu and chooses **Join**.

The person you share with may also reach other things your PC offers on the network, such as shared
folders. Share only with someone you trust. You can stop sharing on the same page.

If Windows asks the host about the firewall, allow private networks. Forwarding TCP port 27500 on
the router also works, but then anyone who finds the port can try to join: the mod has no password
and no encryption.

## Antivirus

The launcher puts the mod into a running game, which is also something malware does, so antivirus
software may warn about it or block it. Leave your antivirus on. If you are not sure about the files
you were sent, read the source and build them yourself.

## Problems

| Message | What to do |
|---|---|
| Not Peggle Deluxe 1.01 | Only the Steam version 1.01 works, not Peggle Nights |
| The game's code is different | Restart Peggle without other mods |
| Already loaded | Restart Peggle before loading the mods again or adding another one |
| Windows blocked access | If Peggle runs as administrator, run the launcher as administrator too |
| A mod could not start | Look in `PegglePvP.log` or `PeggleDisplay.log`, next to the launcher |
| Could not connect | Check the address and port, that the host chose Host, and the host's firewall |

`PegglePvP.log` does not contain names or addresses. `PeggleLauncher.exe --check` tests your copy of
Peggle without loading anything.

## Build

Needs Visual Studio 2022 with C++, CMake, and the [MinHook](https://github.com/TsudaKageyu/minhook) source.

```powershell
.\build.ps1 -MinHookDir C:\src\minhook -Test
```

The results go to `dist`.

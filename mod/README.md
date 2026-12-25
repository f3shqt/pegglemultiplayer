# Peggle Deluxe 1v1

Two players race to clear the same level, each in their own game. Big shots turn some of the
other player's blue pegs orange.

## You need

- Windows, and your own copy of **Peggle Deluxe 1.01** on Steam (both players)
- `PeggleLauncher.exe` and `PegglePvP.dll`, in the same folder

## Play

1. Start Peggle Deluxe from Steam.
2. Run `PeggleLauncher.exe`. It says when the mod is loaded.
3. In Peggle, press **F8** to open the 1v1 menu.
4. One player hosts. The other enters the host's address and joins.
5. The host opens the level to play, then starts the match from the F8 menu.

The mod is only in memory. No game files are changed, and closing Peggle removes it, so run the
launcher again each time you start the game.

## Connecting

The game uses TCP port **27500** unless you change it.

- **Same home network:** join with the host's local address, such as `192.168.1.20`. If Windows
  asks the host about the firewall, allow private networks.
- **Over the internet:** either the host forwards TCP port 27500 on their router and shares their
  public address, or both players use a VPN such as Tailscale and join with the host's VPN address.
  The VPN is usually easier, and keeps the port closed to everyone else.

The connection is not encrypted. Only play with people you trust, and close the port afterwards.

## Problems

| Message | What to do |
|---|---|
| Not Peggle Deluxe 1.01 | Only the Steam version 1.01 works, not Peggle Nights |
| The game's code is different | Restart Peggle without other mods |
| Windows blocked access | If Peggle runs as administrator, run the launcher as administrator too |
| The mod could not start | Look in `PegglePvP.log`, next to the launcher |

The log does not contain names or addresses. `PeggleLauncher.exe --check` tests your copy of
Peggle without loading anything.

## Build

Needs Visual Studio 2022 with C++, CMake, and the [MinHook](https://github.com/TsudaKageyu/minhook) source.

```powershell
.\build.ps1 -MinHookDir C:\src\minhook -Test
```

The results go to `dist`.

# Hosting, safety and building

How to install the mod, join a match and play is on the [main page](../README.md). This page is for the
player who hosts, and for anyone who wants to know how the mod works or build it.

## Safety

- `PeggleLauncher.exe` is not signed, and it adds code to a game that is running. Malware does that
  too, so Windows or your antivirus may warn about it or block it.
- If you are not sure about the files, don't run them. You can read the source and
  [build them yourself](#build). Leave your antivirus on, whatever it says about this mod.
- The match is not encrypted. A tunnel service such as ngrok carries it and could read or change it.
- The join code only keeps strangers out of the match. Make a new one each time you play.
- While ngrok runs, anyone on the internet can reach the mod's port on the host's PC. Close ngrok
  when you finish playing.

## Hosting

The other player's PC has to be able to reach yours. These steps use ngrok, which gives your PC a
temporary public address. Only the host needs it.

### Set up ngrok once

1. Make a free account at [ngrok.com](https://ngrok.com), install ngrok, and run the
   `ngrok config add-authtoken` command that its setup page shows. Keep that token to yourself.
2. Add a card to the account. ngrok requires one for TCP tunnels, also on the free plan. Its site
   lists what the free plan includes.

### Each time you play

1. Open a command window and run `ngrok tcp 127.0.0.1:27500`. Leave it open. The address is on the
   **Forwarding** line, before the arrow, such as `tcp://0.tcp.example.com:12345`.
2. Start Peggle with `PeggleLauncher.exe` and click **Multiplayer**, or press F8.
3. Turn on **Hosting through ngrok or another tunnel**. The mod then only accepts connections that
   come through a program on your own PC.
4. Leave **Address** empty and **Port** at 27500. The ngrok address is for your friend, not for you.
5. Click **New code**, then **Host**.
6. Send your friend the address from the ngrok window and the 5-character code. The address usually
   changes each time you start ngrok.
7. When your friend has joined, press F8 to close the menu and open the level you want to play. Press
   F8 again, choose **1v1** or **Co-op**, then **Start**. If no level is open, 1-1 starts.
8. When you finish, choose **Leave** and close the ngrok window.

**Rematch** plays the same level with new peg colors once you both choose it. For another level or
mode, choose **Leave**, then **Host** again, and let your friend join again. The address and code stay
the same while ngrok and Peggle stay open.

### Without ngrok

Leave the tunnel option off, choose **New code** and **Host**, and allow private networks if Windows
asks about the firewall.

- **Same home network:** your friend joins with your PC's local address, such as `192.168.1.20`.
- **[Tailscale](https://tailscale.com/download):** a private network between your PCs. Share only
  your PC with your friend, who then joins with its address, which starts with `100.`. They may also
  reach other things your PC shares, such as folders.

## Error messages

| Message | What to do |
|---|---|
| No mod found | Extract the whole zip, and keep the launcher and `PegglePvP.dll` together |
| This is not Peggle Deluxe 1.01 | Only the Steam version 1.01 works, not Peggle Nights |
| The game's code is different | Restart Peggle without other mods |
| Already loaded | The mod is running: press F8 in Peggle |
| Windows blocked access | If Peggle runs as administrator, the launcher has to as well. It is better to run neither that way |
| The 1v1 mod could not start | Look in `PegglePvP.log`, next to the launcher |
| No match is being hosted, or No answer | The host checks that ngrok is running and that they clicked Host, then sends the current address |
| The host didn't answer | The host checks that they clicked Host, and that ngrok and the menu use the same port |
| That join code isn't right | Check the code. To change it, the host clicks **New code** and hosts again |
| Different version | Both players use the same `PegglePvP.zip` |
| Port is already in use | Close other copies of Peggle, or use another port in the menu and in `ngrok tcp` |

`PegglePvP.log` does not contain names, addresses or join codes. `PeggleLauncher.exe --check` tests
your copy of Peggle without loading anything.

## How it works

The launcher finds the running game, checks that it is version 1.01 and loads `PegglePvP.dll` into it.
The DLL compares the game functions it needs with the ones it knows, and does nothing if they differ.
Then it hooks them with MinHook. Peggle's own files are not changed.

Each PC runs its own Peggle, and the two talk over one TCP connection, on port 27500 unless you change
it. The host sends the level and a random seed, so both games pick the same orange and green pegs.
After each shot a player's board is sent to the other PC. In 1v1, attacks go with it. In co-op, both
PCs add up the shots and free balls to get the same number of shared balls. Your partner's ball is
only drawn on your screen and can't hit your pegs.

| File in `src` | What it does |
|---|---|
| `main.cpp` | Connects the other parts |
| `game.cpp`, `coop.cpp` | Everything that touches Peggle itself |
| `match.cpp` | The rules of both modes |
| `net.cpp`, `protocol.cpp` | The connection, join codes and messages |
| `ui.cpp` | The menu and what is drawn during a match |

## Build

You need Visual Studio 2022 with C++, CMake, and the [MinHook](https://github.com/TsudaKageyu/minhook)
source. Run this in the `mod` folder:

```powershell
.\build.ps1 -MinHookDir C:\src\minhook -Test
.\package.ps1
```

`build.ps1` puts the programs in `dist`. `package.ps1` checks them and makes `dist\PegglePvP.zip`, with
short instructions and the MinHook licence inside. It also prints the zip's SHA-256, which you can
compare with `Get-FileHash PegglePvP.zip` on another PC to check that it has the same file.

### Check a download

[GitHub builds the mod](../.github/workflows/build.yml) from the source in this repository and signs a
statement that says which commit each file came from. If a release was built that way, the
[GitHub CLI](https://cli.github.com) confirms it:

```powershell
gh attestation verify PegglePvP.zip --repo f3shqt/pegglemultiplayer
```

Releases up to v0.3.0 were built on a PC and have no such statement. This shows where a file comes from,
not that it is safe: for that, read the source.

The same source, MinHook commit, compiler and Windows SDK give the same programs, byte for byte. The
workflow file has the MinHook commit, and its log has the versions and the SHA-256 of each file.

### Practice bot

The build also makes `dist\PeggleBot.exe`, which plays against you or with you on your own PC. In the
Multiplayer menu, leave **Code** empty and the tunnel option off, and click **Host**. Run the bot, then
open a level and click **Start**. `PeggleBot.exe --help` lists its options, such as skill and speed.

The bot has no Peggle of its own. In co-op its ball is a simple simulation and doesn't bounce like a
real one. `package.ps1 -WithBot` adds the bot to the zip.

### Larger view

`PeggleBorderless.zip`, on the [same page](https://github.com/f3shqt/pegglemultiplayer/releases/latest)
as the mod, shows Peggle in a borderless window that fills the screen. Peggle keeps its 4:3 shape, with
black bars at the sides. Extract it, put `PeggleDisplay.dll` next to `PeggleLauncher.exe` and start the
launcher as usual. **F11** switches it off and on. Only the player who wants it needs it. So far it has
been tried on one PC, with a 1920x1080 screen. The source is in [`display`](display).

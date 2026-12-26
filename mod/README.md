# Hosting, settings and building

What the mod is and how to start it is on the [main page](../README.md). This page has the details.

## Safety

- `PeggleLauncher.exe` is not signed, and it adds code to a game that is running. Malware does that
  too, so Windows or your antivirus may warn about it or block it.
- If you are not sure about the files, don't run them. You can read the source and
  [build them yourself](#build). Leave your antivirus on, whatever it says about this mod.
- The match is not encrypted, except in a lobby (see below). A tunnel service such as ngrok carries it
  and could read or change it.
- The join code only keeps strangers out of the match. Make a new one each time you play.
- While ngrok runs, anyone on the internet can reach the mod's port on the host's PC. Close ngrok
  when you finish playing.

The mod changes no game files, and games don't count towards your scores or progress.

## Play the bot

No friend online? Choose **Multiplayer**, **Play the bot**, how strong it should be, and **Start**. It plays
Duel and 8-ball pool inside the mod, without a code or a connection. In Duel it aims with Peggle's own
computer player.

## Join a friend

1. Right-click `PeggleMultiplayer.zip` and choose **Extract All**. Don't run anything from inside the zip.
2. Double-click `PeggleLauncher.exe`. It starts Peggle through Steam, waits for the main menu and
   loads the mod. Keep `PegglePvP.dll` in the same folder.
3. Choose **Multiplayer**, where the Duel button used to be, or press **F8**.
4. Enter the **Address** and **Code** your friend sent. An address with a port, such as
   `0.tcp.example.com:12345`, is all you need: paste it with Ctrl+V and leave the port alone.
5. Choose **Join**, then **Ready to play**. The game starts when both of you have chosen that.

To remove the mod, close Peggle and delete the folder and the zip.

## Host a friend

The friend's PC has to be able to reach yours. These steps use ngrok, which gives your PC a
temporary public address.

**Once:**

1. Make a free account at [ngrok.com](https://ngrok.com), install ngrok, and run the
   `ngrok config add-authtoken` command that its setup page shows. Keep that token to yourself.
2. Add a card to the account. ngrok requires one for TCP tunnels, also on the free plan. Its site
   lists what the free plan includes.

**Each time you play:**

1. Open a command window and run `ngrok tcp 127.0.0.1:27500`. Leave it open. The address is on the
   **Forwarding** line, before the arrow, such as `tcp://0.tcp.example.com:12345`.
2. Start Peggle with `PeggleLauncher.exe` and choose **Multiplayer**, or press F8.
3. Leave **Use ngrok** on. The mod then always uses a code, and only accepts connections
   that come through a program on your own PC.
4. Choose **Host**. If you have no code yet, one is made for you. Leave **Address** empty: only the
   friend who joins needs it.
5. Send your friend the address from the ngrok window and the 5-character code. The address
   usually changes each time you start ngrok.
6. When your friend has joined, choose **Duel** or **8-ball pool**. For a Duel also pick
   your character and the level. Both players choose **Ready to play**.
7. When you finish, choose **Leave** and close the ngrok window.

After a game you can play again, or change the game, the level and the settings without disconnecting.

### With a lobby server of your own

With a small server that one of you runs, for example Oracle's free one, online games need no
ngrok and no open router: one player chooses **Create lobby**, the other **Join lobby**, with the same name
and password. [docs/LOBBY_SERVER.md](docs/LOBBY_SERVER.md) says how to set it up, step by step, and how the
password is protected.

### Without ngrok

Turn **Use ngrok** off and choose **Host**, and allow private networks if Windows asks about
the firewall. There is always a code; send it to your friend with the address.

- **Same home network:** your friend joins with your PC's local address, such as `192.168.1.20`.
- **[Tailscale](https://tailscale.com/download):** a private network between your PCs. Share only
  your PC with your friend, who then joins with its address, which starts with `100.`. They may also
  reach other things your PC shares, such as folders.

## Playing

F8 opens and closes the multiplayer menu. The host is yellow and the friend who joins is pink.

Start Peggle with the launcher every time, because the mod is gone once Peggle closes. Peggle's own
Duel on one PC is still there: choose **Peggle's Duel** in the multiplayer menu.

### Duel

- Peggle's rules, 6 balls each. When it is your friend's turn, your clicks do nothing.
- A ball that hits a peg and falls into the bucket comes back, and the same player shoots again.
- The host can change this and more under **Duel rules** in the lobby. After a change you both choose **Ready to play** again.

### 8-ball pool

- Aim with the mouse. For a finer shot, tap the Left or Right arrow or scroll the wheel before you pull back.
- Hold the left button, pull back for power and let go. A right click cancels.
- The first ball you pot after the break gives you orange or blue. Pot all of yours, then the 8-ball.
- After a foul the other player may put the cue ball anywhere. There are 30 seconds for each shot.

## Problems

| Message | What to do |
|---|---|
| No mod found | Extract the whole zip, and keep the launcher and `PegglePvP.dll` together |
| Not Peggle Deluxe 1.01 | Only the Steam version 1.01 works, not Peggle Nights |
| The game's code is different | Restart Peggle without other mods |
| Already loaded | The mod is running: press F8 in Peggle |
| Windows blocked access | If Peggle runs as administrator, the launcher has to as well. It is better to run neither that way |
| A mod could not start | Look in `PegglePvP.log`, next to the launcher |
| No match is being hosted, or No answer | The host checks that ngrok is running and that they chose Host, then sends the current address |
| The host didn't answer | The host checks that they chose Host, and that ngrok and the menu use the same port |
| That join code isn't right | Check the code. Host again with **New code** to change it |
| Different version | Both players use the same `PeggleMultiplayer.zip` |
| Port is already in use | Close other copies of Peggle, or use another port in the menu and in `ngrok tcp` |

`PegglePvP.log` does not contain names, addresses or join codes. The log of the time before is kept as
`PegglePvP.old.log`, and `PegglePvP.ini` only holds settings, such as the host's last level. The mod also ends Peggle's
loading screen as soon as everything is loaded, instead of after at least 12.5 seconds. These two lines in
`PegglePvP.ini` turn that off: `[Loading]` and `Fast=0`. `PeggleLauncher.exe --check` tests
your copy of Peggle without loading anything.

### Switches

The mod adds six switches to Peggle's own Options, in the main menu and in the menu of a level. Should that window
not be the one the mod knows, they are in the mod's menu instead, under "Settings".

| Switch | What it does | Key |
|---|---|---|
| Borderless | Fullscreen is a window as large as the screen, with the 4:3 picture and black beside it. Off, it is Peggle's original full screen. Fullscreen itself is Peggle's own switch | F11 turns Fullscreen on and off |
| Sharp Pictures | Larger pictures, if their files are there | F9 |
| Uncap Framerate | As many pictures a second as your monitor shows | Ctrl+F8 |
| Turn Signal | Peggle's taskbar button flashes and Windows plays a sound when it is your turn | |
| Widescreen | The picture in 16:9 instead of 4:3 with black beside it | |
| Classic Frame | Widescreen with a starry sky around Peggle's normal picture, instead of wide paintings. The balls and the Fevermeter stay beside the board | |

Borderless, Sharp Pictures, Uncap Framerate and Turn Signal are on at first, the others are off. In `PegglePvP.ini` they are
`OwnFullscreen=1` (Borderless off), `Widescreen=1`, `Surface=off` and `PerSecond=0` under `[Picture]`, and `Turn=0` under `[Signal]`. If Peggle does not get to its menu with Borderless,
Sharp Pictures or Widescreen, the next start is without them.

### More than 100 pictures a second

Peggle draws 100 pictures a second. The mod can draw as many as your display shows, with balls, pegs and
the bucket shown between two steps of the game, in the levels and at the pool table. It is on unless you turn off Uncap Framerate. Shots stay exactly
the same, and it does not matter whether your friend uses it. The switch writes this to `PegglePvP.ini`, next to the mod:

```ini
[Picture]
PerSecond=screen
Show=copy
```

`Show=copy` copies each picture straight to the full screen instead of waiting for the display, which on some PCs
holds the game back to about 120. The picture may tear; if that disturbs you, delete the `Show` line. If the
display refuses the copy, the mod goes back to the game's way by itself. `PerSecond=0` turns everything off.
Menus keep the game's own 100 pictures, and so does a display of 100 Hz or less.

For tests, `PerSecond` also takes a number from 101 to 500, `max` (up to 1000, keeps a processor core busy), `timer`
(the game's own pictures, with more exact pauses) and `100` (only measures); `Show` also takes `game`, `nolock` (no
lock before the flip, no tearing) and `auto` (`nolock`, then `copy` if that is too slow). While it is on, the log
gets the lines "smoothness" and "extra pictures" every 5 seconds in a level and at the pool table.

### Sharp Pictures

Peggle draws in 800x600 and then enlarges the finished picture. With Sharp Pictures it draws in the size that your
screen shows, 1440x1080 on a 1920x1080 screen. It works in full screen and borderless with 3D only, and changes neither the shots nor the mouse. If the graphics card refuses, the game draws as always.

```ini
[Picture]
Surface=screen
```

`Surface` also takes a size such as `1440x1080`, for tests. The larger pictures are not part of the mod. They go in a folder `sharp` next to the mod, as PNG files of twice the size (`sharp/2x/`, also `3x`
and `4x`) under the names of Peggle's own files: `sharp/2x/images/game/ball.png`. `Pictures=` names another folder.
A file that is missing, has a wrong size or shows something else is left out, and the log says so.

### Widescreen

In a level the tube with the balls and the Fevermeter move to the edges of the screen, and the picture behind the board goes
on beside it. The board stays as it is, and so do the shots and the mouse; it does not matter whether your friend uses it.
The main menu, the loading screen (from the moment it is loaded), the help and the pool table are wide too. The choice of
levels, the adventure and the trophies stay in 4:3 in the middle, with a plain color beside them. It works in full screen
and borderless with 3D, on displays wider than 4:3, and is never wider than 16:9.

The wide pictures are not part of the mod. They go in a folder `wide` next to the mod, as PNG files with the game's picture at
twice its size in the middle, named after Peggle's own: `wide/01-1_level1.png` (what is before the `_` does not matter).
Without one, the level's own picture is there, blurred. `WidePictures=` under `[Picture]` names another folder.

### Turn signal

While Peggle is minimized or behind another window, the Duel mod makes its taskbar button flash and Windows play a
quiet sound when it is your turn, when a friend joins the lobby you host, and when they want another game. It never brings
the window to the front.

## Build

Needs Visual Studio 2022 with C++, CMake, and the [MinHook](https://github.com/TsudaKageyu/minhook)
source.

```powershell
.\build.ps1 -MinHookDir C:\src\minhook -Test
.\package.ps1
```

`build.ps1` puts the programs in `dist`. `package.ps1` checks them and makes `dist\PeggleMultiplayer.zip`,
the same file for both players, with instructions and the MinHook licence inside. It also prints
the zip's SHA-256. Your friend can compare it with `Get-FileHash PeggleMultiplayer.zip` in PowerShell to
check that they got the same file.

| Option | Adds |
|---|---|
| `-WithBot` | `PeggleBot.exe`, the same bot as a program that joins over the network, for tests. Players don't need it |

### Check a download

[GitHub builds the mod](../.github/workflows/build.yml) from the source in this repository and signs a
statement that says which commit each file came from. The [GitHub CLI](https://cli.github.com) confirms it:

```powershell
gh attestation verify PeggleMultiplayer.zip --repo f3shqt/pegglemultiplayer
```

This shows where a file comes from, not that it is safe: for that, read the source. The same source, MinHook
commit, compiler and Windows SDK give the same programs, byte for byte. The workflow file has the MinHook
commit, and its log has the SHA-256 of each file.

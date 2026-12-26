# Peggle Multiplayer

This is a mod for Peggle Deluxe that lets two people play Peggle's Duel against each other online, each on
their own PC. There is also a pool table in it, because why not. I made it for fun.

<img src="docs/screenshots/duel.png" width="640" alt="A Duel on level 1-1 in Peggle. Bjorn has 11,510 points and 5 balls left, Splork has 0 points and 6 balls and is about to shoot.">

**Duel** is the one that is already in Peggle, with its rules: 6 balls each, one shot after the other, on the
same board. When it is your friend's turn you see their cannon move and their ball fall. One thing is
different: if your ball hits a peg and then lands in the bucket, you go again. The host can switch that off,
and can change other things too, such as the number of balls or a time limit.

**Chaos Mode** is a switch for Duel, off unless you want it. Peggle's Lucky Spin wheel turns before the game
and picks one of 21 effects, such as Lights Out, Bumper Cars or Twin Cannons. With **Setup** it can also spin
every round, every turn or every ball, with up to 8 wheels at once, and the effects can stack. 8 wheels are
not meant to be fair.

<img src="docs/screenshots/lobby.png" width="420" alt="The Duel lobby: the two players, the game, the switch for Chaos Mode, the characters, the level and the Ready to play button.">

**8-ball pool** is on a table inside Peggle, with orange and blue balls. The first ball you pot after the
break gives you your color. Pot all of yours, then the 8-ball.

<img src="docs/screenshots/pool.png" width="640" alt="The pool table. It is the player's turn, with 30 seconds on the clock. The player has blue and the opponent has orange.">

## What you need

- Two Windows PCs. The mod was made on Windows 10.
- Peggle Deluxe 1.01 from Steam on both. Peggle Nights doesn't work.
- The same version of the mod on both.

## Install

1. Download `PeggleMultiplayer.zip` from the [releases](https://github.com/f3shqt/pegglemultiplayer/releases/latest).
2. Right-click it, choose **Extract All** and keep the files together.
3. Run `PeggleLauncher.exe`. It starts Peggle through Steam and loads the mod once you are in the main menu.
4. Click **Multiplayer**, where Duel used to be, or press **F8**.

Do that every time you want to play: when Peggle closes, the mod is gone. Peggle's own Duel on one PC is still
there, at the bottom of the Multiplayer menu. To get rid of the mod, close Peggle and delete the folder and
the zip.

## Windows or your antivirus complains

That can happen. The launcher isn't signed, and it puts code into a game that is running, which is also what
a lot of malware does. I can't prove to you from here that this one is harmless. So:

- Don't switch your antivirus off for this mod, and don't make an exception for it. If it blocks or removes a
  file, leave it at that.
- Some scanners flagged the launcher of an older version, v0.3.1:
  [14 of 70 on VirusTotal](https://www.virustotal.com/gui/file/bb476138d843ff429ca44306afcd464e9f4692fd23827d11eed9ad23c3ba984f),
  including Microsoft. Expect the same of this one.
- If you aren't sure about the files, don't run them. The source is all here: look through it yourself, or
  [build it yourself](mod/README.md#build). You can also
  [check that your download was built from it](mod/README.md#check-a-download).

## Play

### Without a friend

Click **Play the bot**, choose how good it should be and click **Start**. It plays Duel, with or without
Chaos Mode, and pool. It needs no internet.

### With ngrok

ngrok gives the host's PC an address on the internet for as long as it runs. Only the host needs it. You need
an account there, and they ask for a card, also on the free plan.

1. The host runs `ngrok tcp 27500` in a command window and leaves it open.
2. In the Multiplayer menu the host leaves **Use ngrok** on, clicks **Host**, and sends the friend the address
   on ngrok's **Forwarding** line and the code that Peggle shows.
3. The friend pastes the address under **Friend's address**, with the number at the end, types the code and
   clicks **Join**.
4. The host picks the game, you both click **Ready to play**, and it starts.
5. The host closes the ngrok window afterwards. While it is open, anyone on the internet can knock on that one
   port. Without the code they don't get in.

[More about hosting](mod/README.md#host-a-friend), also at home or with Tailscale.

### Through a lobby

If one of you runs a [small lobby server](mod/docs/LOBBY_SERVER.md), neither needs ngrok, and you don't see each
other's IP address. Type the server's address under **Server**. One of you clicks **Create lobby**, the other
clicks **Join lobby**, picks it from the list and types the password.

With a password, only someone who knows it gets in, and the server can't read the game. Without one, anyone who
can reach the server can join. You can **Kick** someone in your lobby, and they can't come back into it.

## Picture

The mod adds switches to Peggle's own Options. **Sharp Pictures** draws the game in the size of your screen,
**Uncap Framerate** matches your monitor's refresh rate, and **Borderless** makes Fullscreen a window that fills
the screen. Those three are on at first. **Widescreen** fills a 16:9 screen without stretching the board.
Shots stay the same with all of them. [All switches](mod/README.md#switches)

## What it doesn't do

- More than two players.
- Carry on after the connection is lost. That game is over, and you start again.
- All ten characters. Claude, Warren and Master Hu are missing: I haven't checked that their powers come out the
  same on both PCs.
- The race and the co-op of the first versions (up to v0.3.1). They are gone; the mod is about Duel and pool now.
- Encrypt a game over ngrok. ngrok, or whoever else carries it, could read or change it, so don't write anything
  private in the name box. Games in a lobby are encrypted.
- Touch your save or the game's files. Online games don't count for your scores or progress.

## Build it

You need Visual Studio 2022 with C++, CMake, and the source of [MinHook](https://github.com/TsudaKageyu/minhook).
In the folder `mod`:

```powershell
.\build.ps1 -MinHookDir C:\src\minhook -Test
.\package.ps1
```

The first command builds the mod and runs its tests, which takes a while. The second one makes the zip in
`mod\dist`. There are no game files in here. The mod uses the pictures of the Peggle on your PC while it runs.

## Licence

[MIT](LICENSE): do what you like with the code, as long as you keep my copyright notice and the licence with it.
That goes for my code, not for Peggle or its pictures, which aren't mine. MinHook has its own licence, which is
in the zip.

## Thanks

- [Haggle](https://github.com/PeggleCommunity/haggle), whose research into Peggle's code this builds on
- [MinHook](https://github.com/TsudaKageyu/minhook), which the mod uses to hook into the game

The pictures are from test runs on one PC. This has nothing to do with PopCap or Electronic Arts.

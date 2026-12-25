# Peggle Multiplayer

A mod for Peggle Deluxe 1.01 on Steam that lets two people play together online. Each of you needs a
Windows PC and your own copy of the game.

<img src="docs/screenshots/1v1.png" width="800" alt="A 1v1 match in Peggle. Sam's ball is falling and several pegs are lit. A small copy of Alex's board is shown next to the ball launcher, and a message says Incoming: 5.">

*1v1 on Sam's screen. The small board at the top is Alex's. Five of Sam's blue pegs are waiting to
turn orange because of Alex's shots.*

- **1v1:** you both play the same board, each in your own game. The first to clear the orange pegs
  wins. Big shots turn some of the other player's blue pegs orange.
- **Co-op:** you both shoot at the same time on one board, with 12 balls to share. You can see your
  partner's ball.

It has been played between two PCs over the internet in both modes. It is still an early version, so
look at the [known problems](#known-problems) before you start.

**[Download PegglePvP.zip](https://github.com/f3shqt/pegglemultiplayer/releases/latest)**

## How to play

1. Both of you download the same version of `PegglePvP.zip`, right-click it and choose
   **Extract All**.
2. Run `PeggleLauncher.exe` from the extracted folder. It starts Peggle through Steam and loads the
   mod when you reach the main menu.
3. Click **Multiplayer** on the main menu, where Duel used to be, or press **F8**.
4. One of you hosts and sends the other an address and a 5-character code. Hosting takes some setup
   the first time: [follow these steps](mod/README.md#hosting).
5. The other player fills in **Address** and **Code** and clicks **Join**.
6. The host opens a level, presses F8, picks **1v1** or **Co-op** and clicks **Start**. The level
   opens on both PCs.

<img src="docs/screenshots/menu.png" width="514" alt="The Multiplayer menu, with boxes for name, code, address and port, buttons for 1v1, Co-op, Attacks, Host and Join, and a button for Peggle's own Duel.">

Play in a window, not in Peggle's full screen. If you want it bigger, there is a
[borderless add-on](mod/README.md#larger-view). Use the launcher every time, because the mod is gone
once Peggle closes. Peggle's own Duel is still there, at the bottom of the Multiplayer menu.

The mod changes no game files, and matches don't count towards your scores or progress. To remove it,
close Peggle and delete the folder and the zip.

### 1v1 rules

- A shot that hits 8 pegs sends 1 orange peg to the other player. 14 pegs send 2, 20 send 3 and 28
  send 4. Hitting 5 or more orange pegs in one shot adds 1, but a shot never sends more than 4.
- Pegs sent to you turn orange after your next shot, up to 4 at a time. Hit a green peg with that shot
  to block all that are waiting. A big shot of your own cancels some of them first.
- If you both run out of balls, the player with fewer orange pegs left wins, then the higher score.
- Leaving or restarting the level loses the match.
- The host can turn attacks off for a plain race.
- **F9** changes when the small board is shown.

### Co-op rules

<img src="docs/screenshots/co-op.png" width="800" alt="A co-op match in Peggle. Sam is aiming while Alex's ball, tinted and with a short trail, is near the left edge of the board. Sam's badge shows 13 orange pegs and 9 shared balls left.">

*Co-op on Sam's screen. The tinted ball with a trail on the left is Alex's.*

- Every shot takes a ball from the shared 12, and free balls go back in.
- You win together when all the orange pegs are gone, and lose when the balls run out.
- If your partner leaves, you can finish the level alone.

In both modes you play as Bjorn with Super Guide, and there is no coin flip to win back the ball after
a shot that hits nothing.

## Known problems

- If you host, leave **Address** empty. Pasting the ngrok address there also changes the port you host
  on, and your friend can't connect. If it happened, set **Port** back to 27500.
- The option for hosting through ngrok is off each time you start Peggle. Turn it on before you click
  Host.
- In co-op, the pegs your partner hits only disappear between your own shots, so you may both aim at
  the same ones.
- If the other player leaves after a finished match, you may see "Disconnected" instead of the result.

For anything else, see the [error messages](mod/README.md#error-messages).

## Safety

The launcher is not signed, and it adds code to a running game. Malware does that too, so Windows or
your antivirus may warn about it or block it. Leave your antivirus on. If you are not sure about the
files, don't run them, or [build them yourself](mod/README.md#build). Matches are not encrypted. See
[Safety](mod/README.md#safety) for the details.

VirusTotal results for v0.3.1 on 25 December 2026:

| File | Flagged by |
|---|---|
| [PegglePvP.zip](https://www.virustotal.com/gui/file/194359c22c4056f1d864e2441959d9c61842bcce24d37d24830954b990189fe8) | 10 of 67 |
| [PeggleLauncher.exe](https://www.virustotal.com/gui/file/bb476138d843ff429ca44306afcd464e9f4692fd23827d11eed9ad23c3ba984f) (in the zip) | 14 of 70, including Microsoft |
| [PegglePvP.dll](https://www.virustotal.com/gui/file/241ea24337863b7873d387a6b995f85da0db9b08c4c50bef94af3682c165e65d) (the mod, in the zip) | 0 of 69 |
| [PeggleBorderless.zip](https://www.virustotal.com/gui/file/925ab2762403a91d44552d301d6971252a7a1cfc6d327f9e0bfe73a99ae95d11) | 0 of 66 |

The launcher puts the mod into the running game, which malware also does. We think these are false alarms.
GitHub builds the zip from the source here, and you can [check that yours is that file](mod/README.md#check-a-download).

## What comes next

The plan is to make Peggle's own turn-based Duel playable online and use that as the main mode. A map
builder may come later.

## Source and credits

The code is in [`mod`](mod), with [how it works](mod/README.md#how-it-works) and
[how to build it](mod/README.md#build). There are no game files in this repository. The pictures on
this page were taken against the practice bot that comes with the source.

- [Haggle](https://github.com/PeggleCommunity/haggle), whose research into Peggle's code this builds on
- [MinHook](https://github.com/TsudaKageyu/minhook), used for hooking

Not affiliated with PopCap Games or Electronic Arts.

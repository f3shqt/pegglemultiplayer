# Which Peggle features could break or unbalance multiplayer

Analysis only, for Peggle Deluxe 1.01. Nothing here has been tried in a running match.

## Where this comes from

The Peggle wiki page could not be read. It answered with a bot check, so I did not try to get around it. I used these instead:

| Tag | Source |
|---|---|
| **Live** | Your recorded 11-shot winning game, or your open board |
| **Code** | The game's disassembly |
| **Game text** | The game's own help pages and character descriptions |
| **Level files** | Peg layouts inside your `main.pak`, read only |
| **Web** | Search results, not checked against the original page |

Severity: **Breaks** (match stuck, wrong or exploitable), **Unfair**, **Cosmetic**, **Fine**.

"Co-op" below means either *shared board* (taking turns on the same pegs) or *team* (separate boards, one shared goal). A row says which when it matters.

## Fix before the first match between two people

1. **Total-miss coin flip.** With the mod's profile protection on, a player with a new profile would win every flip, so missing on purpose never costs a ball. Make the flip always lose in match mode.
2. **Green and purple pegs.** Left alone, the two boards would differ, and a new profile gets none at all. Place them from the shared seed.
3. **One shared Master.** Lock both players to Bjorn for now.
4. **Undo, Instant Replay, restarting and leaving.** Disable the first two; count the others as a forfeit.
5. **Profile and high scores.** Block the known writes and back up `userdata` first.
6. **Slow win reporting.** The game took about 14 seconds from your last orange peg to the end of the level. Record the clear when Fever starts, or the opponent can catch up during your celebration.
7. **Losing focus.** Peggle pauses the board when you click away. Keep it running, and advise against exclusive fullscreen.

## Extra balls

| Feature | What it does | 1v1 | Co-op | Severity | Fix |
|---|---|---|---|---|---|
| Free ball bucket | +1 ball. **Live**: you caught it three times | Ball counts drift apart, but through skill | Fine | Fine | Keep |
| Score balls | +1 at 25,000, 75,000 and 125,000 in one shot. **Code** | Rewards strong shots twice, as they also send attacks | Fine | Fine for now | Keep, watch in playtests |
| Total-miss coin flip | If a shot hits nothing, a flip can return the ball | See below | Same loophole | **Breaks** | Always lose in match mode |

**The coin flip in detail (Code).** The function at `4373F0` normally wins about 61% of the time, or 81% on the last ball, assuming an even roll. But if profile flag 2 is not set, it always wins. That flag is set by `46A370`, the tutorial function our notes say to switch off during a match. So on a new profile it would never get set, and every flip would win. The smallest fix is to return false from `4373F0` in match mode.

"Same number of balls" should mean the same *starting* number. If you want it strict, the bucket and score balls would need turning off too, which removes a lot of what makes Peggle fun.

## The Masters' powers

Turn counts are from **Code** and **Game text**. All powers come from the two green pegs.

| Master | Power | Main risk in 1v1 | Severity |
|---|---|---|---|
| Bjorn | Super Guide, 3 turns | None found | Fine |
| Jimmy Lightning | Multiball, at once | More pegs per shot, so bigger attacks | Unfair if mixed |
| Kat Tut | Pyramid, 5 turns | More free balls over a long match | Unfair if mixed |
| Splork | Space Blast, at once | Clears nearby pegs in a burst; these count toward attacks | Unfair if mixed |
| Claude | Flippers, 3 turns | Changes the board, see below | **Breaks** assumptions |
| Renfield | Spooky Ball, at once | Extra passes, so longer shots and bigger attacks | Unfair if mixed |
| Tula | Flower Power, at once | Clears 20% of remaining orange pegs, so it is strongest for whoever is being attacked. At 25 orange that is about 5, enough for the attack bonus | Unfair |
| Warren | Lucky Spin | Random reward, and opens a slot-machine dialog mid-match | Unfair |
| Lord Cinderbottom | Fireball, next turn | Passes through pegs; likely the biggest attacks. Covers the bucket | Unfair if mixed |
| Master Hu | Zen Ball, next turn | Aims for the player; the search runs in one go and could freeze the screen briefly | Unfair |

**Recommendation:** same Master for both. Free choice can come later as an option, once attacks have been tuned per Master. In co-op, free choice is good: different powers are part of the fun, and nobody is disadvantaged.

**Flippers (Code, `4582F0`).** The first time they activate on a level, the game:
- permanently removes any peg the flippers would overlap
- turns that many other pegs orange, to keep the orange total the same
- can bring back an already cleared peg as blue, if few pegs are left

So a cleared peg can return, and orange pegs can appear without an attack. The mod must always reread the whole board after a shot and never assume "cleared" is final. Until that is tested, leave Claude out.

**Zen Ball.** It uses its own game state (10) between aiming and firing. The shot must count as started when the ball fires, not when the player clicks. Networking has its own thread, so a short freeze should not disconnect anyone. I did not measure how long the search takes.

## Peg colors

| Feature | What it does | 1v1 | Co-op | Severity | Fix |
|---|---|---|---|---|---|
| Orange | 25 chosen at random when the level starts | Same on both PCs with a shared seed. **Live**: replaying the random generator gave your exact 25 | Same | Fine once seeded | Seed both sides |
| Green | 2 per level, only after some Adventure progress | The game picks in memory order, so boards differ. New profiles get none | Shared boards would disagree | **Breaks** | Choose from the seed in level-file order; ignore progress |
| Purple | Moves every shot, worth 50 times a blue peg | Different position means different luck | Shared boards would disagree | Unfair in 1v1, **Breaks** a shared board | Seed each turn's position; on a shared board the host decides |
| Adding orange by attack | Not a normal game feature | Must update the game's orange list as well as the color, or the level can be won with that peg still up | Not needed | **Breaks** if done wrong | Use the three-step conversion in `pegs.md` |

## Attacks and the Fever meter

| Case | What happens | Severity | Fix |
|---|---|---|---|
| Board goes above 25 orange | The meter is built for 25 and just draws empty; at exactly 26 it stops animating for a shot. Winning still works (**Code**) | Cosmetic | Leave |
| Attack lowers the score multiplier | Steps are 2x at 15 orange left, 3x at 10, 5x at 6, 10x at 3 (**Code**). Extra orange can drop you a step, so free balls from score get harder | Unfair, mildly | Intended pressure; the attack cap limits it |
| Attack lands after Fever starts | The level would be marked won with orange pegs left | **Breaks** | Already covered: only convert while waiting to shoot |
| Few blue pegs left | Attacks may convert fewer pegs than sent | Fine | Report the real board afterwards |

## Fever, slow motion and timing

| Feature | What it does | 1v1 | Co-op | Severity | Fix |
|---|---|---|---|---|---|
| Extreme Fever | Starts on the last orange peg; the ball keeps falling and bonus holes appear | **Live**: 14 seconds from last orange to level end. If the win is only sent then, a slower opponent can still "tie" | Team: the other board should keep going or be told | Unfair | Record the clear at `StartFever` (`458AE0`), send the final score later |
| Fever score | **Live**: your score went from 64,620 to 133,620 on the last shot | Makes score a noisy tiebreaker | Fine | Unfair, rarely | Compare clear time before score if possible |
| Ultra Extreme Fever | Bonus for clearing every peg | No effect on who clears first | Good shared goal | Fine | Leave |
| Slow motion and fast-forward | Holding the left mouse button slows time; the right speeds it up (**Game text**) | Both players have it. It only affects their own board | Shared board: both screens must follow the shooter | Fine in 1v1, **Breaks** a shared board | Leave in 1v1; send speed changes in shared co-op |
| No shot timer | Players can think as long as they like | A losing player can stall forever | Annoying | Unfair | Add a generous shot timer after the first tests |
| Style shots | Extra points for trick shots | Points only; they don't count toward free balls | Fine | Fine | Leave |

## Levels

I counted pegs in the level files. The Amoeban is a special case: my counter did not recognize every object, so its figure is a minimum.

| Concern | Result |
|---|---|
| Too few blue pegs for attacks? | No. Subtracting 25 orange, 2 green and 1 purple, the tightest levels are Don't Panic (57 left), When Pigs Fly (59) and Workin from Home (62). The Amoeban has at least 50 |
| All-brick levels | Workin from Home, Tula's Ride, 9 Luft Balloons, Paw Reader, End of Time. Changing a brick's color needs an extra picture refresh that has not been tested |
| Moving pegs | 20 of the 55 levels, from Mr. Peepers and Infinite Cheese up to The Dude Abides, Zen Frog and Beyond Reason |

- **Moving pegs in 1v1:** fine. The two boards won't move in step, but each player only plays their own. The opponent mini board will show old positions between updates. Cosmetic.
- **Moving pegs in shared co-op:** breaks unless both boards move in step, because the same shot would hit different pegs.
- **Start with:** Peggleland, Bjorn's Gazebo or Snow Day. They have only round, still pegs. Slip and Slide or Das Bucket is the next step, to test bricks.

## Game features to switch off or guard

| Feature | Risk | Severity | Fix |
|---|---|---|---|
| Undo | Takes back a bad shot, or replays a shot that already sent an attack | **Breaks** | Disable in matches |
| Instant Replay | Replays run through the same shot code | **Breaks** if counted | Disable the button; ignore events during replays |
| Restarting the level | Gives a fresh board | **Breaks** | Forfeit |
| In-game menu | Pauses only your own board | Fine | Leave available; leaving the level is a forfeit |
| Quick Play, high scores, stats | A match would write to the player's profile | **Breaks** saves | Block the known writes; back up `userdata` |
| Tutorial popups | Can appear mid-match on newer profiles | Unfair | Disable, but see the coin flip problem above |
| Locked levels | Nothing in the level-start code checks unlocks | Fine | Leave |
| Duel mode | Own rules: turns, a 25% score penalty for missing orange, no free balls | Would clash with ours | Never start matches in Duel mode |
| Challenge mode | Some challenges change the goal or orange count | Would clash | Start matches in Quick Play mode only |
| Colorblind mode | I found nothing suggesting it changes play | Cosmetic | Leave. The mini board relies on color alone, so give it shapes too |

## Co-op: which kind to build first

**Team co-op on separate boards is far safer.** It reuses the 1v1 code, and every row above marked as breaking a shared board goes away. For example, both players try to clear their boards, and a strong shot helps the partner by turning one of their orange pegs blue or giving them a ball.

**A shared board** means both PCs must agree on every bounce, or one PC runs the game and sends the result to the other. Purple pegs, moving pegs, slow motion and power effects would all have to match.

According to **web** reviews, Peggle on Xbox 360 made the same split: simultaneous online play used separate boards, and the shared board was turn-based.

## Not confirmed

- Anything from the wiki itself.
- The coin flip exploit has not been reproduced; it is read from the code.
- How long Zen Ball's search takes, and whether Lucky Spin waits for a click.
- Flower Power's exact rounding.
- Green and purple pegs, bricks, moving pegs and Flippers have not been seen in a live board yet.
- Whether the leftover-ball bonus still gets added when the normal end-of-level code is skipped.

## Web sources

- [Purple Peg, Peggle Wiki](https://peggle.fandom.com/wiki/Purple_Peg) (search summary only)
- [Peggle, Wikipedia](https://en.wikipedia.org/wiki/Peggle)
- [Peggle for Xbox 360 review, Den of Geek](https://www.denofgeek.com/?p=152961)
- [Peggle multiplayer column, Game People](https://gamepeople.co.uk/multi_360_peggle.htm)

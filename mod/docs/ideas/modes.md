# New two-player modes for the Peggle mod

> Written while the mod was a race ("1v1") and co-op, with both players on boards of their own. Those are gone; the mod
> is Peggle's own Duel and 8-ball pool now. Kept for the ideas only: what this says about the code is out of date.

Ideas only. None of this has been built or played.

**Build first: First to 13.** It is co-op's shared board turned into a race, so most of the code exists.

| Best six | Type | In one line | Effort |
|---|---|---|---|
| 1. First to 13 | Versus | Same 25 orange pegs, first to grab 13 | Small |
| 2. Steal the Fever | Versus, turns | Only the last orange peg counts | Small |
| 3. Pick Your Poison | Versus | You choose which pegs your friend has to clear | Medium |
| 4. Over the Fence | Versus | Split board: clear your side, and pegs land on theirs | Medium |
| 5. I Spy | Co-op, talking | You can't see your orange pegs. Your friend can | Medium |
| 6. Orange Alert | Co-op, survival | Pegs keep turning orange. Don't let the board fill up | Medium |

## Where the numbers come from

- **Known from play:** your recorded solo win took 11 shots. Two logged 1v1 games against the bot lasted about 2 minutes and just under 4.
- **Estimated:** I ran each ruleset a few thousand times in a very simple dice model, without real Peggle physics. It needs about 17 shots to clear a normal board, so it is a weaker player than you. Use its results to compare rules, not to predict real games.
- Every number marked *(tune)* needs playtesting.

**What the technical labels mean**

- **Possible now:** the mod already does it, or does it in another mode.
- **Small addition:** the game code involved is known from the notes, but this use has not been run.
- **New research:** nobody has found that part of the game yet.

Two rules apply to every shared-board mode:

- A peg can only be removed or recolored **between your own shots**. While your ball is moving, a peg your friend already took is still solid for you. It should be marked in their color and not count.
- Peggle starts Extreme Fever when **your** copy runs out of orange. If your friend removes the last one, the mod has to announce the result itself, as co-op already does.

---

## 1. First to 13

**One board, 25 orange pegs, no turns. Grab 13 before your friend does.**

**Rules**
- Both play the same linked board at the same time, as in co-op. A peg either of you hits is gone for both.
- Each orange peg belongs to whoever hit it first. The host's PC settles close calls.
- You each have your own 8 balls *(tune)* and keep any free balls you earn.
- **Catch-up rule:** if you are behind and land in the free-ball bucket, you also steal one orange from your friend.

**Winning:** first to 13. There are 25, so it can't end in a tie at 13. If you both run out of balls first, the most orange wins, then the higher score. Best of 3.

**A round:** an opening rush for the big clusters, then a fight over the awkward leftovers. About 7 shots each, likely around 2 minutes.

**Why it's fun:** your friend can take the peg you are lining up. Shooting fast wins pegs, but rushed shots waste balls.

| What could go wrong | Fix |
|---|---|
| The early leader always wins | The bucket steal. In the model it raised comebacks from 20% to 29% of rounds |
| Both hit the same peg | First hit counts. The other player sees it marked as taken |
| One is out of balls and the other takes forever | 20-second shot clock for the player who is left |
| Too few balls to finish | In the model nobody reached 13 in 5% of rounds with 8 balls, and 33% with 6 |

**Technically**
- *Possible now:* linked boards, removing your friend's pegs, seeing their ball, locking shots.
- *Small addition:* separate ball counts instead of one pool, a message for each orange hit as it happens, the 13-point tally, and telling a bucket catch from a high-score ball. The game passes a flag that may tell them apart, but its meaning needs checking.
- *Not needed:* new research.

**Effort: small.** The practice bot can play it with a changed goal.

---

## 2. Steal the Fever

**Take turns on one board. Nothing counts except who hits the last orange peg.**

**Rules**
- One linked board with 12 orange pegs *(tune)*. You take turns and watch each other's shots.
- You each start with 3 balls, which work as lives. If your shot hits at least one orange, you get the ball back. If it hits none, you lose it.
- The free-ball bucket gives a life, up to 3.
- 20 seconds to shoot, or you lose a life.

**Winning:** hit the last orange peg, or be the last one with a ball. Best of 5, and the loser goes first.

**A round:** the first few turns thin the board. At about 4 left, every shot becomes a question: if I take two here, do I leave an easy last one? About 10 turns in the model, or 2 to 3 minutes.

**Why it's fun:** it uses Peggle's best moment, the drumroll and Extreme Fever, as the prize. The shooter gets the real Fever while the other one watches.

| What could go wrong | Fix |
|---|---|
| Early turns feel pointless | Only 12 orange. Go down to 8 if it still drags |
| Missing on purpose to avoid setting up your friend | It costs a life, and you only have 3 |
| Waiting | Short clock, short rounds, and the friend's ball is visible |

**Technically**
- *Possible now:* linked boards, seeing the ball, locking the player who is waiting, and showing lives on Peggle's own ball counter.
- *Small addition:* turn order, the clock, and starting with 12 orange. The game has a setting for the orange count (logic+0x130), but we have never used it.
- *Unknown:* making the game fire by itself when time runs out. Losing a life avoids needing that.

**Effort: small.** Seeing your friend's ball has to work well first, because half the mode is watching.

---

## 3. Pick Your Poison

**Choose the 10 pegs your friend has to clear, while they do the same to you.**

**Rules**
- You both see the same board with no orange pegs. In 45 seconds, each of you clicks 10 pegs *(tune)*.
- No more than 4 may be in the same third of the board: left, middle or right.
- When both are ready, you see what you were given. Each of you may swap **one** peg for a random one.
- Then you both play your own copy at the same time with 10 balls *(tune)*. No attacks.

**Winning:** first to clear all 10. If you both run out, the fewest left wins. A tie means you each play **the board you made**.

**A round:** 45 seconds of plotting, the reveal, then about 2 to 3 minutes of play.

**Why it's fun:** the reveal. You know your friend chose that peg behind the brick on purpose.

| What could go wrong | Fix |
|---|---|
| Everyone picks the same impossible corner | The limit per third, the one swap, and the tie-break on your own board |
| Picking takes too long | 45-second clock. Unpicked pegs are filled in at random |
| Some levels have pegs that are nearly unreachable | Start with easy, still levels and list the ones that work |

**Technically**
- *Possible now:* turning blue pegs orange, holding shots until both are ready, and Peggle's own win and Fever.
- *Small addition:* clicking a peg on the board, starting with no orange, recoloring chosen pegs instead of random ones, and a message with the 10 choices.
- *Needs a test:* a board with no orange at all before the first shot. The notes say the game doesn't check for a win at that point.

**Effort: medium,** mostly the picking screen. The map builder needs the same "click a spot on the board" part, so this is a good step towards it.

---

## 4. Over the Fence

**A split board where every second orange peg you clear lands on your friend's side.**

This is your first idea with Tetris-style garbage added. MODES.md called a plain split "close to playing alone", and the thrown pegs are meant to fix that.

**Rules**
- A line down the board gives each player the same number of pegs. You each get 10 orange on your side *(tune)*.
- You play at the same time on one linked board, with 10 balls each *(tune)*. Balls may bounce anywhere.
- For every 2 of your own orange pegs you clear, 1 blue peg on your friend's side turns orange.
- Clearing your own also cancels pegs on their way to you, as in 1v1 now.
- If you hit one of **their** orange pegs, you have cleared it for them.

**Winning:** first to have no orange on your own side, even if your friend knocks out the last one. If you both run out of balls, the fewest left wins. Swap sides each round, best of 3.

**A round:** steady throwing back and forth, then a scramble when one side is nearly clean. About 17 shots in total in the model, or 2 to 3 minutes.

**Why it's fun:** it feels like a pillow fight, and a wild bounce into the wrong yard helps the wrong person.

| What could go wrong | Fix |
|---|---|
| It never ends | Throw 1 for every 2, not 1 for 1. In the model, someone cleared their side in 96% of rounds, against 62% |
| One half is easier | Swap sides each round |
| The leader buries the other | Cancelling, and at most 4 landing at once, as now |

**Technically**
- *Possible now:* linked boards, turning blue pegs orange, the attack queue and cancelling.
- *Small addition:* deciding which side a peg is on, sending *which* peg to turn, and drawing your friend's orange pegs over blue ones so that Fever starts when only your side is clear.
- *Avoid at first:* levels with moving pegs or bricks. Our drawing can only imitate round pegs.

**Effort: medium.**

---

## 5. I Spy

**Your orange pegs look blue to you. Only your friend can see them, so they have to talk you in.**

**Rules**
- One linked board and 14 shared balls *(tune)*. Each of you has 6 secret orange pegs *(tune)*.
- You see your friend's pegs, not your own. Only you can clear yours.
- If you hit one of your friend's pegs, it stays on their board but disappears from **yours**, so you can no longer point it out.
- Plain blue pegs disappear for both.
- No clock. Shoot whenever you like.

**Winning:** clear all 12 before the balls run out. Whoever finishes first becomes a full-time spotter.

**A round:** "Left. No, your other left. The one under the curvy bit." About 3 to 5 minutes, with a lot of talking.

**Why it's fun:** you can't win without talking, and bad directions are half the joke. No other mode here does that.

| What could go wrong | Fix |
|---|---|
| Just shooting wildly | In the model, blind shooting won 2% of games, half-useful directions 56% and good ones 94% |
| Too hard to describe a peg | An "easy" switch that shows grid letters and numbers |
| No voice call | Doesn't work. Later, a key could drop a marker |

**Technically**
- *Possible now:* linked boards, the shared ball pool, and drawing Peggle's own peg pictures.
- *Small addition:* choosing two sets of pegs, drawing the disguises, and not removing a peg your friend still needs. The co-op check that both boards have the same orange pegs also has to change.
- *Avoid at first:* bricks, for the same reason as above.
- *Gives itself away:* Peggle highlights the last orange peg. That is fine as a finish.

**Effort: medium.** The bot can't describe pegs, so it can only test the rules.

---

## 6. Orange Alert

**Co-op survival. Blue pegs keep turning orange. If 25 are orange at once, you lose.**

**Rules**
- One linked board, starting with 15 orange *(tune)*. **No ball limit.** Both shoot as fast as you like.
- One blue peg turns orange every 4 seconds on level 1, a bit faster on each level *(tune)*.
- The peg blinks for a moment before it turns.
- The clock stops at 2 orange left, so you can always finish.

**Winning:** clear every orange peg to move on to the next level. There is no final win. You play for how many levels you survive, and the mod remembers your best run.

**A round:** about 3 minutes per level. Early levels are a warm-up, later ones are panic.

**Why it's fun:** it's the closest to Tetris: it speeds up until you lose, and you want one more go. Peggle's Fever meter is made for 25 pegs, so it works as the danger bar without changes: empty means you lose.

| What could go wrong | Fix |
|---|---|
| Too easy, then suddenly impossible | Small steps. In the model, teams cleared 99% of boards at one peg every 4 seconds, 74% at 3, and 12% at 2 |
| Early levels are slow | Let the host start at a faster level |
| One friend is much better | Fine in co-op, since the team shares the result |

**Technically**
- *Possible now:* linked boards and turning blue pegs orange.
- *Small addition:* the host's timer and sending which peg turns, refilling the ball counter, and a set number of orange at the start.
- *Depends on:* going through levels in order, which is already planned.
- *Watch out:* pegs can only turn between your shots, so changes wait until your ball is done. The host has to stop the clock the moment either player reports Fever.

**Effort: medium.** It becomes small to medium once playing levels in order works.

---

## All the ideas

| Idea | Type | Pitch | Verdict |
|---|---|---|---|
| First to 13 | Versus | Race for 13 of 25 orange pegs | **Best six** |
| Steal the Fever | Tense | Only the last orange counts | **Best six** |
| Pick Your Poison | Sneaky | Choose your friend's orange pegs | **Best six** |
| Over the Fence | Versus | Split board with thrown pegs | **Best six** |
| I Spy | Co-op | Describe the pegs your friend can't see | **Best six** |
| Orange Alert | Co-op | Survive the rising orange | **Best six** |
| Dirty Tricks | Versus | Green pegs and bucket catches give you tricks: black out part of their board for a shot, take a ball, move 3 orange pegs | **Next in line.** Lots of fun, but each trick needs its own drawing, rules and balancing. Large in full, medium with two tricks |
| P-E-G | Quick | Like H-O-R-S-E: call a peg, both shoot at once, and whoever misses gets a letter. It must bounce off another peg first | **Next in line.** Medium. If both hit or both miss, the next round counts double, or it drags |
| Hot Potato | Silly | A bomb peg with a hidden fuse. Hit it and it jumps to your friend's board. When it blows, the holder gets 4 more orange | **Keep as an extra** for 1v1. Small to medium |
| Tic-Tac-Peg | Versus | Nine small tasks, such as "10 pegs in one shot" or "catch the bucket". First to do one claims that square | **Later.** Easy to detect, but the tasks need testing. Medium |
| Minefield | Silly | Each hides 3 mines on the board. Hitting one costs a ball | **Later.** Shares the picking screen with Pick Your Poison |
| High Five | Co-op | If you both hit the same peg with both balls in the air, the team gets a ball | **Keep as a co-op extra.** Small |
| Random Master | Both | Both get the same random power each round | **Keep as a setting.** Small. Leave out Claude, Warren and Master Hu, whose powers can upset a match |
| Build and Break | Versus | Each builds a board, then plays the other's. You must beat your own board first | **With the map builder** |
| Bucket Bandits | Silly | Most bucket catches in 10 balls wins | **Drop as a mode.** The bucket steal in First to 13 does this better |
| Showdown | Quick | One ball each on the same board, most pegs wins, 5 rounds | **Drop.** Mostly luck. P-E-G is the better version |
| Peg Golf | Relaxed | Fewest balls over several levels | **Drop.** Two people playing alone |
| Style-Off | Versus | Only style shots score | **Drop.** We don't know how to read style shots |
| Pass the Ball | Co-op | Your ball drops out of your board and into the top of your friend's | **Drop for now.** We'd have to find out how to launch a ball anywhere |
| Moon Rules | Silly | Low gravity, giant balls | **Drop for now.** Needs new research into the physics |

## Together with a map builder

- **Pick Your Poison** fits best. After building a map together, each secretly picks the other's orange pegs. It also shares the clicking part, so build it first and reuse it.
- **Build and Break** is the obvious builder mode, once maps can be sent between PCs.
- **Over the Fence:** each player builds the half the **other** has to clear.
- **First to 13** should work on any map with at least 25 pegs that may turn orange.
- **I Spy** gets funnier on maps with shapes you drew yourselves.
- **Weakest fit: Orange Alert.** It needs many blue pegs and levels of rising difficulty.

The builder must give both PCs the same pegs in the same order. Every shared-board mode depends on that.

## Suggested order

1. **First to 13.** It reuses co-op, needs no new research, and has no waiting. It also adds separate scores and ball counts on a shared board, which Over the Fence needs too.
2. **Steal the Fever,** once seeing your friend's ball works well.
3. **Orange Alert,** once levels can be played in order.
4. **Pick Your Poison,** just before or together with the map builder.
5. **I Spy** and **Over the Fence.** Both need the same drawn-over pegs, so do them one after the other.

## Also noticed

In the second logged 1v1 game, the bot ran out of balls and the game went on for another 2 minutes 11 seconds. MODES.md already suggests a 30-second clock for that. Between two people, that wait would be dull, so it is worth adding to 1v1 as well.

## Only you can decide

- **Do you and your friend talk on a call while playing?** I Spy depends on it.
- **More versus or more co-op?** If co-op matters most, build Orange Alert first instead.
- **Is taking turns okay?** If you never want to wait, skip Steal the Fever.

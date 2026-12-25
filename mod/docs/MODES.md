# Game modes

Two modes to start with: **1v1** and **co-op**. The host picks the mode in the F8 menu, and both players get the same level with the same pegs.

Both modes have been played between two PCs in version 3; what this branch adds has not. Numbers marked *(tune)* are starting guesses.

**Decided:** 1v1 attacks are on by default. The first co-op version is linked boards, with both players shooting at the same time.

## 1v1

Same board, same 10 balls, your own copy each. The first to clear all the orange pegs wins the round.

| Rule | Choice | Why |
|---|---|---|
| Attacks | A switch: **on** (the default) or **off** | Off is a pure race on identical boards. On, big shots turn some of the other player's blue pegs orange. |
| Balls | Both start with 10 and keep any free balls they earn | The bucket and high-score balls are a skill both players have equal access to. |
| Total misses | Peggle's coin flip stays | It is luck, but the odds are the same for both. |
| Shot clock | None | In a race, being slow already costs you. |
| Power | The same one for both | Otherwise the choice of character decides games. |

**Winning a round**
1. The first to clear every orange peg wins.
2. If both clear at almost the same moment, the higher score wins.
3. If you run out of balls, the other player can keep going. If they run out too, fewer orange pegs left wins, then higher score, then it's a draw.
4. Restarting or leaving the level loses the round.

**Winning the match:** best of 3 by default, or 1 or 5. The host picks the first level, and each round moves on to the next one with new peg colors. The next round starts by itself after a few seconds. A drawn round is played again.

**Known weak spot:** once your opponent is out of balls, you can take as long as you like. If that gets annoying, add a 30-second clock for that situation only.

## Co-op

### Options compared

| Option | Fun | Cost and risk |
|---|---|---|
| **A. Linked boards:** you both shoot whenever you like, and a peg one of you clears disappears for both | Lively, no waiting. You share out the board and the balls | **Lowest.** Only results are sent, so the two PCs never have to agree on ball physics |
| **B. One board, taking turns:** you watch each other's shots | Best for drama, but half the time is spent waiting | **Medium to high.** The shot has to play out identically on both PCs |
| **C. Split board:** each player clears a half | Weakest. Close to playing alone | Medium. Balls bounce across the middle, so the halves need extra rules |

**Build A first.** It reuses most of the 1v1 code and avoids the biggest unknown.

**B looks more possible than expected.** Peggle saves the whole board at the start of each shot, and Instant Replay reloads that save. The game's own text also suggests sending replays to friends, so its makers expected a shot to repeat on another PC. We haven't tested that.

You and your friend can test it without the mod: save a replay of a long, bouncy shot, send them the file, and compare the final score and the pegs left.

### How linked co-op plays

**Goal:** clear all 25 orange pegs together before the shared balls run out.

- **Balls:** one pool for the team, starting at 12 *(tune)*, the number the recorded solo win took. Either player's shot takes one ball from it, and any free ball either of you earns goes back in. Peggle's own ball counter shows the pool, so it also goes down when your partner shoots.
- **Turns:** none. You both shoot at your own pace.
- **Taken pegs:** a peg your partner's ball hits turns their color on your board at once, so you know not to aim at it. It stays solid for now: if they leave before the shot ends, that shot doesn't count.
- **Clearing pegs:** when your partner's shot ends, the pegs they hit vanish from your board too. If your ball is still moving, they vanish once your shot is over.
- **No balls left:** shooting is locked, but the level goes on while a ball is still moving, because it may earn a free one.
- **The last ball:** if you both shoot it at almost the same moment, both shots count. The pool shows 0, and the next free ball pays for the extra shot.
- **A partner who leaves:** you play on alone with every ball that is left, including the one they had in play.
- **Green pegs:** whoever hits one gets the power, and it's gone for both. Decide who should take it.
- **Score:** one team score, both players added together.

**What you see:** your own board with your partner's pegs disappearing from it, their moving balls in their color, plus a small panel with the shared balls, the orange pegs left, whether your partner is shooting and how many pegs their last shot cleared. The mod also counts how many shots each of you took. A notice appears when they clear pegs or win a free ball.

**Telling players apart (both modes):** the host is player 1 and the joiner is player 2. Each has a name and a fixed color, yellow for player 1 and pink for player 2, so neither is mistaken for a peg color. The color is used for the name, panel border and notices. In co-op, pegs your partner cleared flash in their color before they vanish, and their moving balls are drawn on your board in it. Their aim line uses it too once that is added.

**Win:** the last orange peg is gone, whoever hit it. Whoever hits it gets the Fever finish, and both see the team result.

**Lose:** the pool is empty, no ball is in play and orange pegs are left.

**If someone disconnects:** the other player keeps the board as it is, receives their partner's remaining balls, and can finish alone.

**Why it isn't just two people playing alone:** there is one set of pegs, so every shot changes what your partner should aim at. With one small pool of balls, you have to share out the board, avoid wasting shots on the same pegs, and decide who takes the last one.

## Later ideas

- **Partner's aim:** a faint line on your board showing where they are aiming. This is the best first addition to co-op.
- **Turn-based co-op:** option B, if the replay test works.
- **Harder co-op:** more than 25 orange pegs, or fewer balls.
- **Different powers in co-op:** each player picks their own character.
- **Same shots, best score:** 1v1 where both use all their balls and the higher score wins.
- **Co-op run:** several levels in a row with leftover balls carried over.

---

## Technical part

### Shared changes

`pvp.h`:
```cpp
enum class Mode : uint8_t { Versus = 0, Coop = 1 };
struct Rules { Mode mode = Mode::Versus; bool attacks = true; uint8_t bestOf = 1; uint8_t balls = 10; };
```
- `Message` and `MatchActions` gain `Rules rules`. `MatchView` gains `rules`, `round`, `myWins` and `theirWins`.
- `HostStart(const LevelRef&, const Rules&)`.
- `Start` also carries the rules. `kProtocolVersion` is 5. `Next` (host to joiner) and `Rematch` have the same body as `Start`: the level, the rules, a number for this choice, and whether the score starts again. Unknown modes, a `bestOf` other than 1 and ball counts outside 1 to 25 (what Peggle's ball tube holds) are rejected. Best of 3 and 5 will add the round number and both win counts.
- F8 menu, host only, in the lobby: Mode, Attacks (1v1 only) and Best of (1v1 only). `ui::Commands` gains `Rules rules`.

**Reused as is:** networking, the load/Ready handshake, seeding, save protection, the end-screen hold, shot counting, the mini board and forfeits.

### 1v1

- **Match:** skip all attack code when `rules.attacks` is false. After a result, the host waits about 5 s, then sends the next `Start`. Only the host counts wins, and only when sending that `Start`, because a near-simultaneous finish can correct the result first.
- **Messages and game.cpp:** nothing beyond the shared changes.

### Co-op

- **Cleared pegs need no new message.** `Board` already lists every peg by id with a `cleared` flag. Each side applies the ids that are cleared on the partner's board and not on its own. Cleared pegs never come back, so both boards end up the same whatever order messages arrive in.
- **Check at load:** both boards must have the same number of pegs, with the same orange and green pegs by id. Otherwise both return to the lobby. Positions aren't compared, because some levels have moving pegs.
- **The pool is counted, not assigned.** `Tally = 13` carries the sender's running totals: shots started, shots finished, free balls earned, and how many of the partner's shots it has counted. Pool = starting balls − all shots started + all free balls. Totals only go up, so repeated or late messages change nothing. The shot total is sent when the shot starts.
- **Won:** no orange peg is left on the two boards combined.
- **Lost:** the pool is at 0 or below, neither player has a ball in play, and the partner has confirmed counting all our shots. Without that last part, one side could give up while the partner's ball is already in the air. Each side answers every new shot, so the confirmation always arrives.
- **Order inside a frame:** the mod reports our own shots before it reads the partner's messages. Otherwise its answer could say that no ball is in play here when one is.

`coop.cpp`, main thread only:

| Function | How | Status |
|---|---|---|
| `ClearPegs(ids)` | Between shots only. For each peg not yet hit: mark it with `0x476650`, erase it from the set for its type (`0x448E60` on logic+0x358 or +0x364), light it with `0x476670`, turn off its collision at once, and let the game's own countdown (peg+0xC8) hide it | Peg sets tested offline with the game's code. How it looks has never been seen |
| `SetSharedBalls(n)` | Writes the counter (logic+0x17C) and matches the ball tube: added balls fall in (`0x45C860`), otherwise the tube is set at once (`0x457870`) | Tested offline with the game's code for 0 to 25 balls. How it looks has never been seen |
| Free balls | Hook on `IncNumBalls` (`0x45D880`): anything added is a free ball | Tested offline |
| No ending without balls | Hook on `FinishTurn` (`0x46E880`), the only place that ends a level for lack of balls. It sees 4 balls when there are none, so the next turn starts as usual and shooting stays locked until the pool has a ball | Tested offline |

- **Win on the partner's shot:** Peggle doesn't check for a win while waiting to shoot. The mod keeps shooting locked and shows the result over the level. If your ball is still moving at that moment, you don't get the Fever finish.
- **Purple pegs:** each PC moves its own purple peg every turn, so they won't match. That only affects score.

### What option B would need

- Send the board save made at the start of the shot (`0x4249C0` writes it and `0x424A70` loads it) and play it on the other PC. Then correct any difference with the shooter's final `Board`.
- **Unproven:** that a shot repeats exactly on two PCs, whether input during a shot such as Flippers is stored, and whether a save fits in the 32 KB network frame limit.

### Testing with the practice bot

- **1v1:** run the bot with attacks on and off. Check that the win count agrees on both sides, that drawn rounds replay, and that the match ends at the right number of wins.
- **Co-op:** the bot follows the mode the host picks. It adds your cleared pegs to its board and shoots at what is left. Its ball is a simple simulation, and the pegs that ball touches are the ones that disappear. It stays at most one shot ahead of you (`--lead`), shoots about every 12 seconds (`--speed`), and leaves you the last ball unless you wait a long time. When the bot hosts, `--coop` and `--balls` choose the mode and the pool.
- **Simulation:** extend `test_match.cpp` with random delays. Both sides must end with the same cleared pegs and the same result, no ball may be lost or made up, and no game may get stuck. That includes both players shooting the last ball, and a free ball earned on the final shot.
- **The bot can't show** whether co-op is fun, whether 12 balls is right, or whether two real PCs load the same board.

### Build order

1. Get the current 1v1 working in the real game.
2. Rules in `Start`, the attack switch and best of 3.
3. Co-op rules and simulation, then the bot, then the mode choice in the F8 menu.
4. Try co-op with the bot in the real game.
5. The partner's aim line.
6. The replay test, then decide on turn-based co-op.

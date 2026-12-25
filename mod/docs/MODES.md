# Game modes

Two modes to start with: **1v1** and **co-op**. The host picks the mode in the F8 menu, and both players get the same level with the same pegs.

Nothing here has been played yet. Numbers marked *(tune)* are starting guesses.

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
| **A. Linked boards:** you both shoot whenever you like, and a peg one of you clears disappears for both | Lively, no waiting. You share out the board and rescue each other | **Lowest.** Only results are sent, so the two PCs never have to agree on ball physics |
| **B. One board, taking turns:** you watch each other's shots | Best for drama, but half the time is spent waiting | **Medium to high.** The shot has to play out identically on both PCs |
| **C. Split board:** each player clears a half | Weakest. Close to playing alone | Medium. Balls bounce across the middle, so the halves need extra rules |

**Build A first.** It reuses most of the 1v1 code and avoids the biggest unknown.

**B looks more possible than expected.** Peggle saves the whole board at the start of each shot, and Instant Replay reloads that save. The game's own text also suggests sending replays to friends, so its makers expected a shot to repeat on another PC. We haven't tested that.

You and your friend can test it without the mod: save a replay of a long, bouncy shot, send them the file, and compare the final score and the pegs left.

### How linked co-op plays

**Goal:** clear all 25 orange pegs together before you both run out of balls.

- **Balls:** 6 each *(tune)*. That makes 12 shots between you, the same number the recorded solo win took.
- **Turns:** none. You both shoot at your own pace.
- **Clearing pegs:** when your partner's shot ends, the pegs they hit vanish from your board too. If your ball is still moving, they vanish once your shot is over.
- **Passing a ball:** press **F7** between shots to give your partner one of yours. You must keep at least one.
- **Rescue:** a player with no balls isn't out. One passed ball puts them back in.
- **Green pegs:** whoever hits one gets the power, and it's gone for both. Decide who should take it.
- **Score:** one team score, both players added together.

**What you see:** your own board with your partner's pegs disappearing from it, plus a small panel with their name, balls left, last shot and the team score. A notice appears when they clear pegs, pass a ball or run out.

**Telling players apart (both modes):** the host is player 1 and the joiner is player 2. Each has a name and a fixed color, yellow for player 1 and pink for player 2, so neither is mistaken for a peg color. The color is used for the name, panel border and notices. In co-op, pegs your partner cleared flash in their color before they vanish, and their aim line uses it too once that is added.

**Win:** the last orange peg is gone, whoever hit it. Whoever hits it gets the Fever finish, and both see the team result.

**Lose:** both players are out of balls with orange pegs left.

**If someone disconnects:** the other player keeps the board as it is, receives their partner's remaining balls, and can finish alone.

**Why it isn't just two people playing alone:** there is one set of pegs, so every shot changes what your partner should aim at. With only 6 balls each, you have to share out the board, avoid wasting shots on the same pegs, and decide when to give a ball away.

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
struct Rules { Mode mode = Mode::Versus; bool attacks = true; uint8_t bestOf = 3; uint8_t balls = 10; };
```
- `Message` and `MatchActions` gain `Rules rules`. `MatchView` gains `rules`, `round`, `myWins` and `theirWins`.
- `HostStart(const LevelRef&, const Rules&)`.
- `Start` also carries the rules, round number and both win counts. Raise `kProtocolVersion` to 2, and reject unknown modes, a `bestOf` other than 1, 3 or 5, and ball counts outside 1 to 10.
- F8 menu, host only, in the lobby: Mode, Attacks (1v1 only) and Best of (1v1 only). `ui::Commands` gains `Rules rules`.

**Reused as is:** networking, the load/Ready handshake, seeding, save protection, the end-screen hold, shot counting, the mini board and forfeits.

### 1v1

- **Match:** skip all attack code when `rules.attacks` is false. After a result, the host waits about 5 s, then sends the next `Start`. Only the host counts wins, and only when sending that `Start`, because a near-simultaneous finish can correct the result first.
- **Messages and game.cpp:** nothing beyond the shared changes.

### Co-op

- **Cleared pegs need no new message.** `Board` already lists every peg by id with a `cleared` flag. Each side applies the ids that are cleared on the partner's board and not on its own. Cleared pegs never come back, so both boards end up the same whatever order messages arrive in.
- **Check at load:** both boards must have the same number of pegs, with positions and orange pegs matching by id. Otherwise return to the lobby.
- **New message:** `GiveBall = 13`, using `count` and `seq`.
- **Match:** `GiveBall()`, plus `MatchActions::clearPegs` (ids) and `MatchActions::addBalls` (signed). Co-op needs its own result function: won when the combined orange count is 0, lost when both are out.
- **Crossing messages:** a passed ball can cross with the partner's `OutOfBalls`. `OutOfBalls` should carry the number of gifts received so far in `seq`, and the giver ignores it if that is lower than the number sent.
- **F7:** `ui::Commands::giveBall`.

New `game.cpp` functions, main thread only and behind `CanModifyBoard()` unless noted:

| Function | How | Status |
|---|---|---|
| `ClearPegs(ids)` | For each peg not yet hit: set `PegInfo+0x14` to 1, erase it from the set for its type (`0x448E60` on logic+0x358 or +0x364), then hide it with `0x4769F0(peg, 0)`, which also turns off its collision | From disassembly, never run |
| `AddBalls(n)` | `IncNumBalls` (`0x45D880`); also used to bring 10 starting balls down to 6 | The game uses it for free balls. Whether the ball tube redraws correctly when lowering is unknown |
| Rescue, inside `AddBalls` | From the held end state (5): add the ball, then call `BeginTurn2` (`0x44B5B0`) | A guess. **Test this first**; the co-op rules depend on it |

- **Win on the partner's shot:** Peggle doesn't check for a win while waiting to shoot, so the mod must end the level when `ClearPegs` removes the last orange.
- **Purple pegs:** each PC moves its own purple peg every turn, so they won't match. That only affects score.

### What option B would need

- Send the board save made at the start of the shot (`0x4249C0` writes it and `0x424A70` loads it) and play it on the other PC. Then correct any difference with the shooter's final `Board`.
- **Unproven:** that a shot repeats exactly on two PCs, whether input during a shot such as Flippers is stored, and whether a save fits in the 32 KB network frame limit.

### Testing with the practice bot

- **1v1:** run the bot with attacks on and off. Check that the win count agrees on both sides, that drawn rounds replay, and that the match ends at the right number of wins.
- **Co-op:** add `--coop`. The bot adds your cleared pegs to its board, shoots at what is left, passes a ball when you run out, and sometimes runs out itself so you can rescue it.
- **Simulation:** extend `test_match.cpp` with random delays. Both sides must end with the same cleared pegs and the same result, passed balls must never be lost or duplicated, and no game may get stuck.
- **The bot can't show** whether co-op is fun, whether 6 balls is right, or whether two real PCs load the same board.

### Build order

1. Get the current 1v1 working in the real game.
2. Rules in `Start`, the attack switch and best of 3.
3. Try `ClearPegs`, `AddBalls` and the rescue in a solo game.
4. Co-op rules and simulation, then the bot, then the F8 and F7 controls.
5. The partner's aim line.
6. The replay test, then decide on turn-based co-op.

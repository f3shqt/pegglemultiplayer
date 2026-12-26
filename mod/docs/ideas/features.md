# Feature ideas for the Peggle multiplayer mod

> Written while the mod was a race ("1v1") and co-op, with both players on boards of their own. Those are gone; the mod
> is Peggle's own Duel and 8-ball pool now. Kept for the ideas only: what this says about the code is out of date.

Leaves out game modes and the map builder, which others are covering. Based on reading the source as it was around
17:55 on 25 December; other agents were still editing it, so check a finding before acting on it. Nothing here was run.

**How to read the labels**

- **Ready**: the mod already has what it needs. **Small addition**: known parts, plus a message, file or a little drawing.
  **Research**: something about the game or an outside service is still unknown.
- **Effort**: S, M or L, compared with the other ideas here.
- "Sam" stands for the other player.

---

## 1. Fix or add before the friend's first try

Ordered by how badly it would spoil the first evening. "Seen" means I found it in the code.

| # | Problem | What to do | Effort |
|---|---|---|---|
| 1 | **Two real PCs have never played each other.** The root README says so. | Do a short test first: one 1v1 and one co-op on Level 1-1, a rematch, then one player leaving. Don't plan the evening around it yet. | S |
| 2 | **You can't change level or mode after a match without hanging up.** Seen: Start only works in the lobby, a finished match never returns there, and Leave closes the connection. Rematch always reopens the same level. | Add "Next / choose level" to the result screen that keeps the connection. The planned level picker should cover this case, not just the first match. | S-M |
| 3 | **A version mismatch explains itself for about 3 seconds.** Seen: a notice says "Opponent has a different mod version", next to a large "Disconnected" box. Both go away within seconds and the menu returns to its normal help text. | Keep the reason in the menu until the player acts, and say who has the older version (idea 5). | S |
| 4 | **The friend's saves have no automatic backup.** The project's notes say the known save writers are blocked, but that this doesn't prove there are no others. The friend may have years of progress. | Have the launcher copy Peggle's `userdata` folder before the first load, and never overwrite an older copy. If that isn't ready, ask the friend to copy it by hand. | S |
| 5 | **Full screen.** Switching to a chat app to copy the code or address minimizes Peggle, and the board then stops. The README warns about this, the game doesn't. | When the menu opens in full screen, show: "Switch to a window in Peggle's Options first." The notes already have the field that tells (app+0x344). | S |
| 6 | **A brand new Peggle has no player profile.** Seen: the level can't open without one. After about 6 seconds the message is "Peggle could not open that level. Try another one", which is misleading. | Say "Create a player in Peggle first", and put it in the friend's instructions. | S |
| 7 | **Leaving politely looks like a fault.** Seen: when someone chooses Leave, the other player reads "Connection lost" and a red "Disconnected". | Say "Sam left" for a normal goodbye. Keep "Connection lost" for real drops. | S |
| 8 | **The friend's instructions are out of date.** `mod/README.md` doesn't mention co-op, the join code, the ngrok option or the Multiplayer button, and says the mod has no password. | Put a one-page "Read me first" in the zip: start the launcher, choose Multiplayer, paste, Join. | S |
| 9 | **Nothing in the game explains attacks.** Notices such as "Incoming: 3", "+3 orange" and "Blocked!" mean little to a newcomer. | Idea 9 (rules card) and clearer wording: "Sam sent 3 orange pegs. They land after your next shot." | S |
| 10 | **The log is erased at every start.** After a crash, reopening the game destroys the evidence, and the friend can't debug it. | Keep the previous log as a second file. It already leaves out names and addresses. | S |

**What to put in the zip**

- Leave out the practice bot and any log.
- Build the zip and the host's copy together. The network version recently went from 2 to 3, so an older copy will be refused.
- Windows may warn about an unsigned program. Say so honestly in the instructions. Never tell the friend to turn off antivirus.

**Check the hosting plan now.** ngrok's own site says free accounts must add a credit or debit card before they can use TCP
tunnels, that it isn't charged, and that prepaid cards don't work. The free address is also assigned at random, so it can change between
evenings. Only the host is affected. Tailscale, already described in the README, is the alternative, but both players must
install it. Sources: [TCP endpoints and cards](https://ngrok.com/blog/tcp-endpoints-require-verification),
[TCP endpoints](https://ngrok.mintlify.dev/docs/universal-gateway/tcp).

**One rule to settle:** `MODES.md` says Peggle's coin flip for a total miss stays. The code always takes the ball, which is the fix
`FEATURE_RISKS.md` asked for. Players will notice the missing coin, so mention it on the rules card and correct the document.

---

## 2. Top 8

| Rank | Idea | Why it earns its place | Effort | Needs |
|---|---|---|---|---|
| 1 | **One-paste invite** (1) | Joining is the step most likely to fail for a newcomer, and it happens every evening | S | Ready |
| 2 | **Remember my settings** (2) | Name, address, port and options are all retyped today | S | Small addition |
| 3 | **Quick emotes with Peggle's own sounds** (14) | The most fun per hour of work. Makes the other player feel present | S | Small addition |
| 4 | **Countdown and big-moment messages** (10, 11) | Makes a race feel like a race; mostly uses data already sent | S | Small addition |
| 5 | **Watch Sam's board when you're out** (12) | Turns the dullest wait in 1v1 into the most exciting moment | S-M | Ready for the board, small addition for the ball |
| 6 | **Point at a peg in co-op** (15) | Co-op is about sharing out the board, and today you can't say "I'll take that one" | S | Small addition |
| 7 | **Reconnect and carry on** (19) | One short Wi-Fi drop currently ends a 1v1. The bigger investment | L | Small addition, but many cases to test |
| 8 | **Our history: tonight's score, then records** (21, 22) | The reason to come back another day | S, then M | Small addition |

**Just missed:** pause for both (17), handicaps (23), choosing Masters in co-op (24).

**Suggested order:** section 1, then 1 to 4 and 6 together, because they can share one network version. Then 5 and 8, then 7.

---

## 3. The evening, from both sides

| Moment | Host | Friend | Gap |
|---|---|---|---|
| Setting up | Starts a tunnel, makes a code, sends address, port and code separately | Unzips, maybe gets a Windows warning, sees a black text window | Too many separate pieces to copy (1, 3, 4) |
| Joining | Waits, probably in a chat app | Fills in up to three fields | Host isn't alerted (6). Friend sees raw errors (4) |
| Lobby | Must know to open a level first | Sees "Waiting for the host to start", without level or rules | Friend can't say "ready", and is pulled out of whatever they were playing (7, 8) |
| Start | Sees "Go!" in a small notice | Same, with no idea what attacks are | Countdown and rules card (9, 10) |
| Playing | Sees two numbers and sometimes a small board | Same | Little sense of the other person (11, 14, 15) |
| Out of balls | Waits | Waits | Nothing to do (12) |
| Something comes up | Peggle's menu pauses only your own board | Doesn't know why nothing happens | Pause and "away" (17, 18) |
| End | Rematch or hang up | Same | No choice of level, no tally (section 1, 21) |
| Another day | Retypes everything | Retypes everything, may have an old version | Settings, versions, history (2, 5, 22) |

---

## 4. Ideas worth keeping

### Setting up and joining

**1. One-paste invite** - Effort S, Ready
- *Player sees:* "Copy invite" gives one line with address, port and code. The friend copies it, opens the menu and finds everything
  filled in after one paste.
- *Why:* today Copy gives only the code, and the address and port go separately. The menu already splits a pasted
  `tcp://host:port`, so this extends something that works.
- *Next step (M):* with ngrok, read the address from its local status page on the host's own PC, so the host doesn't have to look it up.
  Check ngrok's current documentation for this first.
- *Risk:* the line contains an address and a code, so anyone who has it can take the seat while you're hosting. Read the clipboard only
  when the player pastes, never silently.

**2. Remember my settings** - S, Small addition
- *Player sees:* name, last address, port, mode and F9 choice are still there next time. The first time, the menu asks for a name, because
  both players otherwise start as "Player".
- *Why:* nothing is saved today. This is the most repeated annoyance after joining.
- *Risk:* low. Use a small file next to the mod, never Peggle's profile. The address is the friend's, so keep it out of the log. Don't
  save the join code unless asked.

**3. Tunnel helper** - M, Small addition
- *Player sees:* choosing "Host over the internet" starts the ngrok program the host already installed, and shows "Tunnel ready".
- *Why:* removes the command line from every evening.
- *Risk:* the mod must never ask for, store or show the ngrok account key, and shouldn't ship ngrok. Close the tunnel with the match, or
  the port stays reachable. Do idea 1 first; it gives most of the benefit.

**4. Friendlier first contact** - S, Small addition
- *Player sees:* the launcher window says what to do next in one sentence, and failed joins suggest one fix at a time.
- *Why:* the friend's first impression is a black text window. Most connection messages are already good, so this is polish.
- *Risk:* none.

**5. Clear version check** - S, Small addition
- *Player sees:* "Sam has an older version. Send them your zip." It stays until dismissed.
- *Why:* only the network version is compared today, and only if someone remembered to raise it. Two builds with the same number can
  behave differently.
- *How:* send a build number in the first message, and warn without blocking when only that differs. The first message must stay readable
  by older versions, or the check can't explain itself.
- *Risk:* none. See "Not worth it" for automatic updates.

### Waiting

**6. "Sam joined" alert** - S, Small addition
- *Player sees:* a Peggle sound and a flashing taskbar button when the friend joins, asks for a rematch, or the match starts.
- *Why:* the host will be in a chat app. Today there is only a notice inside the game. The host can already play normal Peggle meanwhile.
- *Risk:* Peggle mutes itself in the background, so rely on the taskbar. Never steal focus.

**7. Lobby that shows what's coming** - S, Small addition
- *Player sees:* both see level name, mode and attack setting before the start.
- *Why:* the friend currently sees "The host picks the mode". Best done with the planned level picker.
- *Risk:* none.

**8. Ready button** - S, Small addition
- *Player sees:* the friend chooses Ready, and the host's Start lights up.
- *Why:* Start pulls the friend out of a level they may be playing. Peggle should save that level as it does when you leave, but that
  hasn't been tested. It also prevents starting while someone is away.
- *Risk:* could be an extra click every round. Ask only for the first match and after a long pause.

### During a match

**9. Rules card** - S, Ready
- *Player sees:* before the first match only: "Clear all orange pegs first. Hit 8 or more pegs to attack. A green peg blocks. Restarting
  loses." Co-op gets its own version. Any click closes it.
- *Why:* the friend has never read the README, and Peggle's own tutorials are off in matches.
- *Risk:* none. Don't delay the round for the player who already knows it: show it during loading or in the lobby.

**10. Countdown** - S, Small addition
- *Player sees:* a large 3, 2, 1, Go with rising tones.
- *Why:* "Go!" is a small notice at the moment both players are looking elsewhere. A fair start matters in a race.
- *How:* shooting is already locked until both are ready, so keep it locked slightly longer. The game has several tone sounds, which the mod
  can play the same way as its button click.
- *Risk:* very low. The two PCs start a fraction of a second apart, as now.

**11. Big-moment messages** - S, mostly Ready
- *Player sees:* a short centered line: "Sam has 3 orange left!", "Huge shot: 24 pegs!", "Sam's last ball", "Sam cleared it!", each at most
  once per event.
- *Why:* tension comes from knowing how close the other player is. The badge has the numbers, but nobody watches it while aiming.
- *Risk:* clutter. Show one at a time, never during your own shot's last bounces, and allow turning it off. Use the game's own sounds; don't
  record a new announcer. I only know the sounds by name, so listen before choosing.

**12. Watch Sam's board when you're out** - S-M, Ready for the board, small addition for the ball
- *Player sees:* once you have no balls left in 1v1, Sam's board fills your playfield, with the moving ball if that data is sent.
- *Why:* today you get "Out of balls, waiting for Sam" and nothing else, and Sam may take as long as they like. The mod already has every peg
  position and color, and the boards match in size.
- *Risk:* it needs a clear "Watching Sam" title so nobody tries to shoot. Moving pegs look jumpy. The live ball is being built for co-op
  only, so 1v1 would need it switched on.

**13. Opponent's board in the side bars** - M, Ready on paper
- *Player sees:* in the borderless view, a large board, balls and orange count beside the game, instead of the small board on top of it.
- *Why:* by the design notes' own count, both small-board spots cover pegs in 16 of the 55 levels, so it hides there.
- *Risk:* depends on Borderless, which is untested in the real game, and does nothing on 4:3 screens. The panel is a picture meant for
  occasional updates, so keep a fast-moving ball off it at first. Do it after Borderless has been proven.

**14. Quick emotes** - S, Small addition
- *Player sees:* keys 1 to 6 show a bubble at your badge on both screens with a matching sound: "Nice!", "Lucky!", "Oops", "Hurry up!", "So close!",
  "Good game". They also work in the lobby and on the result.
- *Why:* taunting is half the fun of 1v1, and praise is half the fun of co-op. It works even without a voice call.
- *How:* one tiny message with the emote's number, never free text. Typed keys are already kept from the game during matches. The game has
  sounds named applause, aah, sigh and gong.
- *Risk:* spam. Allow about one every two seconds and add a mute switch. Don't let number keys trigger emotes while a menu field is
  being typed in.

**15. Point at a peg (co-op)** - S, Small addition
- *Player sees:* middle-click a peg and it gets a ring in your color on both screens for a few seconds: "I'll take this one."
- *Why:* the co-op design says the point is to share out the board, but there is no way to do it. It's also cheaper than an aiming line.
- *How:* both boards use the same peg numbers, so only the number is sent. That also works on levels with moving pegs. The mod already sees
  the middle button.
- *Risk:* check that Peggle doesn't use the middle button for something itself.

**16. Partner's aim (co-op)** - M, partly Research
- *Player sees:* a faint pointer or line in the partner's color.
- *Why:* `MODES.md` calls this the best first addition to co-op. It stops you both shooting at the same cluster.
- *How:* a cheap version sends the mouse position, which shows roughly where they're looking. The exact line needs the launcher's angle, which
  isn't in the notes yet.
- *Risk:* a cheap version that looks like an exact path would mislead, so draw it as a pointer. Try 15 first, then see if you still want it.

**17. Pause for both** - S-M, Small addition
- *Player sees:* either player presses a key. After the balls in play finish, both screens say "Paused by Sam", and either can resume.
- *Why:* an evening has doorbells and drinks. Peggle's own menu and the Space key pause only your board, so in 1v1 the other player keeps
  racing.
- *How:* the shooting lock already exists; this adds a message.
- *Risk:* pausing to study the board in 1v1. Between friends that's fine. The pause must end by itself if the connection drops.

**18. "Away" sign** - S, Small addition
- *Player sees:* the badge says "in menu" or "away" when the other player has Peggle's menu open or the game minimized.
- *Why:* explains silence, which otherwise looks like a broken connection.
- *Risk:* none worth noting. It tells the other player only about Peggle, not what else is on the screen.

**19. Reconnect and carry on** - L, Small addition with many cases
- *Player sees:* "Sam lost connection. Waiting 60 seconds..." Then both continue the same round. "Stop waiting" is always available.
- *Why:* today 10 seconds of silence ends a 1v1 for good, and the level closes a few seconds later. In co-op you can only finish alone.
- *Why it's possible:* each player has their own board, so nothing needs to be simulated again. Each side resends its board and totals. The
  co-op totals are already designed so repeats do no harm; attacks carry a number that catches duplicates.
- *Risk:* the hardest item here to get right: attacks that were on their way, a result reached during the gap, a player who restarted Peggle
  (that one should not resume), and making sure the same player returns, not a stranger. The rules can be tested without the game, which helps.

### End of a match

**20. Round summary** - S, Small addition
- *Player sees:* under each name: best shot, attacks sent and blocked, free balls. Maybe one title, such as "Sharpshooter" or "Most stubborn pegs".
- *Why:* gives something to talk about, and a loser something to be proud of. Your own numbers are already counted; the friend's need to be sent.
- *Risk:* the result box is nearly full, so pick two or three facts.

**21. Tonight's score** - S, Small addition
- *Player sees:* "Tonight: you 4, Sam 3" on the result and in the lobby, plus "3 in a row!" for streaks.
- *Why:* turns single matches into an evening. Unlike best of 3, it needs no decision beforehand. No file needed.
- *Risk:* should survive a reconnect, but start again when someone else joins.

### Coming back another day

**22. History and co-op records** - M, Small addition
- *Player sees:* "You 12, Sam 9 overall", and for co-op "Your team record here: 9 shots". A run through the levels continues at "You and Sam reached 4-3".
- *Why:* the strongest reason to open the mod again, especially with the planned level-by-level run.
- *Risk:* keep it in the mod's own file, never in Peggle's saves. It would hold the friend's chosen name, so keep it on this PC and add
  "Clear history". Names can change, so give each installation a random number to recognize it by. A damaged file must be ignored, never crash.

**23. Handicap** - S-M, Small addition
- *Player sees:* the host sets "Sam: +2 balls", or half-strength attacks. An option gives the loser +1 ball next round.
- *Why:* one experienced player and one newcomer is exactly this situation, and lopsided matches end evenings early.
- *How:* extra balls are the cleanest, and co-op already sets Peggle's ball counter. Avoid giving players different orange counts, because the
  boards would no longer match.
- *Risk:* embarrassing if hidden or automatic. Show it to both and leave it off by default.

**24. Choose your Master in co-op** - M, partly Research
- *Player sees:* each player picks a Master before the level, so "who takes the green peg" becomes a real choice.
- *Why:* powers are the personality of Peggle, and the design notes already say free choice suits co-op.
- *How:* everyone is locked to Bjorn now, and the game's character setting is already understood. Start with a short list, for example Bjorn,
  Splork, Jimmy and Renfield, and test each one.
- *Risk:* leave out Claude (can bring cleared pegs back), Warren (opens a dialog) and Master Hu (own aiming state, may freeze briefly) until tested.
  In 1v1 both should share the host's choice, and attacks need tuning for each Master.

**25. Path of the best shot** - M, builds on the partner's ball
- *Player sees:* on the result, the best shot's path drawn as a glowing line over the board: "Shot of the match: Sam, 24 pegs".
- *Why:* gives the replay feeling without replaying the physics. The new ball data already contains positions over time; the mod would keep them.
- *Risk:* memory for very long shots, so cap it. It's a drawing, not a video. Do it once seeing the partner's ball works well.

**26. Copy result** - S, Small addition
- *Player sees:* a button that copies "Peggle: me 3, Sam 2. Best shot 24 pegs" for pasting into a chat.
- *Why:* cheap bragging. The clipboard code exists.
- *Risk:* contains only the names typed into the menu.

---

## 5. Sounds good, isn't worth it

| Idea | Why not |
|---|---|
| **Text chat** | Typing while aiming is awkward, Peggle's fonts lack many characters, and friends will already be in a voice call or chat app. Emotes cover the rest. |
| **Real replays of the friend's shot** | It's unproven that a shot repeats exactly on two PCs, and replays are switched off in matches for good reasons. Idea 25 gives most of the fun. |
| **Unlockable colors** | Grinding makes little sense for two friends, and player colors were chosen so they can't be mistaken for pegs. A free choice of 4 safe colors would be the most I'd do. |
| **Spectators** | The connection is built for one other player. Sharing your screen in a chat app does this today. |
| **Automatic updates** | Downloading and running new program files is the riskiest thing the mod could do, and would alarm antivirus further. A clear "send them your zip" is enough. |
| **Our own server for short codes or matchmaking** | Best joining experience, but someone has to run, pay for and secure it forever. Not for two people. |
| **Steam invites and Steam's network** | Would solve hosting elegantly, but needs research into using Steam's tools inside someone else's game, and may conflict with Steam's terms. Look only if tunnels keep failing. |
| **Opening the router automatically** | Was built, never used over the internet, and taken out again for the lobby server. Exposes the host's PC to the internet, and many routers and providers block it anyway. |
| **Online leaderboards** | Needs a server, and scores can be faked. |
| **Recorded announcer voice** | Gets old within an evening and makes the zip larger. Use the game's sounds. |

---

## 6. Notes for whoever builds these

- **Group the network changes.** A copy of the mod treats an unknown message type as invalid data and disconnects. Emotes, pointing, pause, away
  and extra statistics each need a message, so add them in one version and send one new zip.
- **Keep extras optional in the rules.** Emotes, pointing and away signs shouldn't touch the match result, so a fault in them can't decide a game.
- **Give everything decorative an off switch:** emotes, sounds and big messages. The style guide's "never flash or shake" still applies.
- **Limit every number from the other PC,** as the existing messages do: emote number, peg number, name length, and how often they arrive.

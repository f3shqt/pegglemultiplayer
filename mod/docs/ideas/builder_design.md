# Two-player map builder: design

> Written while the mod was a race ("1v1") and co-op, with both players on boards of their own. Those are gone; the mod
> is Peggle's own Duel and 8-ball pool now. Kept for the ideas only: what this says about the code is out of date.

Design only. Nothing here has been built or tried in the game.

How sure each part is:
- **[known]**: read in the mod's source or our notes.
- **[measured]**: taken from Peggle's own level files.
- **[tune]**: a starting guess, to adjust by playing.
- **[engine]**: only if the game engine allows it. Another agent is finding out.

## The short version

- The editor is our own full-screen drawing on top of Peggle. The game only gets involved when you press Play.
- **The host's PC decides the order of all edits.** Your own edits show at once on your screen, and the host's answer settles any clash.
- There is one kind of edit: "this piece now looks like this" or "this piece is gone". Placing, moving, rotating, recoloring and undoing all use it.
- Anyone can change anything. While your friend holds a piece you can't pick it up, but there are no real locks that could get stuck.
- Any change cancels both Readys. When both are ready, a 3-second countdown starts and the map is frozen.
- First version: pegs, orange pegs, green pegs, bricks and straight walls. Click to place, drag to move, right-click to delete, wheel to rotate, plus undo and a snap grid. It ends in co-op or 1v1 on that map, then "Edit map" or "Play again".

---

## 1. The full flow

```
Multiplayer menu -> connect -> lobby -> host picks "Build a map" -> EDITOR (both)
                                                                      |  both Ready, 3-2-1
      Leave <- RESULT <----------------- PLAY (co-op or 1v1) <--------+
                 |  Play again: same map, colors dealt again
                 +- Edit map: back to the editor, map unchanged
```

1. **Lobby.** The host chooses the mode (1v1 or co-op, as now) and the map. The map row should be shared with the other wish, picking a level or playing them in order: `Pick a level | Levels in order | Build a map`. With the last one, the Start button reads **Build**.
2. **How to begin.** The host sees `New map` and `Continue last map`. Later also `Open a saved map`, `Paste a map code` and a few starter patterns.
3. **Editor.** Both arrive together. The joiner sees "Getting the map..." until it is there.
4. **Ready.** The button is gray while the map has problems and says what is missing. After your click it reads "Ready! Waiting for Alex". Click again to take it back.
5. **Countdown.** 3-2-1 with the map frozen. Either player can still cancel.
6. **Play.** The usual match rules. Both PCs build the level from the same list with the same seed.
7. **Result.** The current panel gets a third button: `Play again`, `Edit map`, `Leave`.
   - Play again needs both players, like Rematch now.
   - Edit map needs only one. Both go back, and the other sees "Alex went back to editing".
8. **Stopping a round early.** You often see after two shots that a map doesn't work. During a round on a built map, F8 offers `Back to the editor`. It ends the round for both with no winner.
9. **Leaving the editor.** "Leave the editor? The map is saved on this PC." Both return to the lobby and stay connected.

## 2. The editor screen (800x600)

The playfield stays where the game has it, at full size: board position (x, y) is screen (x + 75, y + 40) [known]. What you build is exactly what you play. The game's side columns and top bar are free, so the tools go there.

```
+--------------------------------------------------------------------------------------------------+
| Sam (you)                    "Our first map"   Co-op   Pegs 31 of 200              Alex  READY   |
| building                       Enough for 25 orange pegs                                         |
+---------+-------------------------------------------------------------------------------+--------+
|         |                              .-----------------.                              |        |
|  ( )    |                              |  launcher area  |                              |   <-   |
| 1 Peg   |                              |  keep it clear  |                              | Undo   |
|         |                              '-----------------'                              |        |
|         |                                                                               |        |
|> (O)    |                                                                               |   ->   |
| 2 Orange|                                                                               | Redo   |
|         |         ( )      (O)      ( )      ( )      (G)      ( )      ( )             |        |
|         |                                                                               |        |
|  (G)    |                                                                               |   (/)  |
| 3 Green |              ( )      (O)      ( )      ( )      ( )      ( )      ( )        | Rotate |
|         |                                                                               |        |
|         |                                                                               |        |
|  [==]   |         \\                                                        //          |   ::   |
| 4 Brick |           \\                                                    //            | Snap on|
|         |             \\          [==]      [==]      [==]              //              |        |
|         |               \\                                            //                |        |
|  ////   |                 \\                                        //                  |   ?    |
| 5 Wall  |                   \\         {( )}     {(O)}            //                    | Help   |
|         |                                              ^ Alex                           |        |
|         |                                                                               |        |
|   X     |                      (O)  <- your next piece, see-through                     |   =    |
| 6 Erase |                                                                               | Menu   |
|         |                                                                               |        |
|         |                                                                               |        |
|         |...............................................................................|        |
|         | Click to place. Drag a piece to move it.                    +---------------+ |        |
|         | Right-click deletes. Wheel rotates.                         |    READY      | |        |
|         |                                                             +---------------+ |        |
+--------------------------------------------------------------------------------------------------+
```
`{( )}` has a pink ring: your friend placed it. `^ Alex` is your friend's cursor with their name.

| Area | Position (x, y, w, h) | Contents |
|---|---|---|
| Top bar | 0, 0, 800, 40 | Both names with their state, map name, mode, peg count |
| Palette | 0, 40, 75, 560 | Six tiles, each 65x50 |
| Playfield | 75, 40, 650, 510 | The map, and an outline where the launcher is |
| Bottom bar | 75, 554, 650, 46 | One line of help or the current problem, and the Ready button (150x34) |
| Actions | 725, 40, 75, 560 | Undo, Redo, Rotate, Snap, Help, Menu |

The side columns are too narrow for Peggle's own small button, which needs at least 80 pixels [known]. The tiles use the frame and plate pictures instead, with Peggle's peg pictures on them.

### The pieces

| Piece | What it means | Version |
|---|---|---|
| **Peg** | Color dealt at the start: blue, or one of the 25 orange | 1 |
| **Orange** | Always orange, at most 25 | 1 |
| **Green** | Always green (power), at most 2 | 1 |
| **Brick** | Same color choices; `1`, `2` or `3` recolors it | 1 |
| **Wall** | Straight, never disappears | 1 |
| **Always blue** | Never chosen as orange | 2 |
| Curved brick, round bumper | | 3 [engine] |
| Moving pieces, teleporters | | 4 [engine] |

- **The mix is simple:** painted orange pegs count first, and the rest of the 25 are dealt at random among the plain pegs. So a map can be fully painted, fully random or anything between.
- **No purple tile.** The game moves the purple peg every shot, so a placed one wouldn't stay. The help text says so.

### Controls

| Action | How | Version |
|---|---|---|
| Place | Choose a tile (or `1` to `5`), click an empty spot | 1 |
| Place a row | Hold the left button and move: pegs appear one by one, evenly spaced | 1 |
| Draw a wall | Press at one end, release at the other. Sets length and angle at once | 1 |
| Move | Drag any piece, whichever tile is chosen | 1 |
| Delete | Right-click it, press `Delete` over it, or use Erase | 1 |
| Rotate | Wheel, or `Q` and `E`: 15 degrees a step | 1 |
| Fine control | Hold `Shift`: no snapping, and 1 degree a step | 1 |
| Undo, redo | Buttons, `Ctrl+Z`, `Ctrl+Y`. 100 steps | 1 |
| Snap on or off | Button or `G` | 1 |
| Copy one piece | `C` over it: your next piece has its type, color, angle and size | 1 |
| Mirror mode | `M`: everything you do also happens on the other side | 2 |
| Select several | Drag a box from an empty spot with the Select tile, then move, rotate, copy (`Ctrl+C`, `Ctrl+V`) or delete | 2 |
| Fill up | Adds the missing pegs in free spots | 2 |
| Point at something | Middle-click: a ring in your color for 2 seconds, on both screens | 2 |

**Easy for a first-timer**
- You can start at once: Peg is already chosen, and a see-through piece follows the mouse.
- No separate Move tool. A click on empty space places, and a drag on a piece moves it.
- Where a piece can't go, it turns red with a small cross, and the bottom line says why. The click then does nothing.
- Bottom-line tips change with what the mouse is over. No tutorial windows.
- Every shortcut also has something to click, except fine control.

**Grid.** Steps of 18 pixels, counted from the middle of the board (x = 325). Level 1 spaces its pegs 36 apart [measured], so two steps give Peggle's own look, and a half-shifted next row works by itself. Faint dots show the grid only while you hold or place something.

**Mirror mode.** The mirror line is the middle of the board. Placing makes two pieces. Moving, recoloring or deleting also affects the twin, which is simply the same kind of piece at the mirrored spot. Nothing links them permanently, so there is nothing to break.

**Seeing your friend**
- Their cursor has their color and name, and moves smoothly between updates.
- What they are dragging moves on your screen too, see-through.
- Their pieces have a thin ring; yours have none. So it doesn't rely on telling yellow from pink. `O` hides the rings.

### What the mod needs for this [known]

- **A separate file for the editor.** `ui.cpp` handles the menu. The editor gets its own drawing and input, called first while it is open.
- **All input stays with the editor.** Today mouse movement and clicks outside our panels reach the game, which would aim and shoot.
- **The wheel is a trap:** Windows gives its position in screen coordinates, while the current mouse code expects window coordinates.
- **Dragging outside the window** needs mouse capture, or a release is missed.
- **Rotated pictures:** the drawing helpers only do upright ones. The notes list a game function for rotated images (`0x4D7C80`), not yet tried. Without it, version 1 can draw bricks and walls as rows of small rectangles.
- **Peggle's mouse pointer** could end up under our drawing. If so, the editor draws its own.

---

## 3. Building together

### Recommended: the host decides the order

1. Each PC has the map as a numbered list of pieces. The host's copy is the real one, and its **revision** goes up by 1 with every accepted edit.
2. The joiner's edit shows on their screen at once and goes to the host as a request.
3. The host checks it, applies it, and sends it back with its revision number. Host edits go out the same way.
4. The joiner keeps two things: the map as confirmed by the host, and their own edits still waiting. The screen shows both combined. When an answer arrives, the edit leaves the waiting list.
5. If the host refuses an edit, the answer simply contains the piece as it really is. The joiner's screen then corrects itself, with a short notice.

This always ends with the same map on both PCs, because both apply the same edits in the same order. TCP already delivers them in order. Peer-to-peer merging would gain nothing for two people and is much harder to get right.

### Who owns a piece

- Each piece remembers who **placed** it. That is only for the ring, and for later modes such as "your half".
- By default both may change everything. Asking permission would kill the fun.
- Piece numbers never need asking for: the host uses 0 to 32767 and the joiner 32768 to 65535. The number therefore also says who placed it. Numbers are never reused while the editor is open.

### Both grab the same piece

- While you drag, your friend sees you holding it and can't pick it up: "Alex is moving this one".
- That is a courtesy, not a lock. Within the network delay, both can still grab it. Then **the last drop to reach the host wins**, and the other piece jumps there.
- Nothing can stay locked if someone disconnects mid-drag.
- If your friend deletes what you are dragging, the piece disappears from your hand: "Alex deleted that piece". Delete wins.

### Undo with two people

- **Undo only affects your own edits**, newest first.
- Undo is a new edit that puts the piece back as it was. It never rewinds the shared history.
- If your friend has changed the piece since, undo skips it: "Alex changed that one, so it stays". The edit carries the revision it expects, and the host checks it.
- A row of pegs from one drag, or a pasted group, is one undo step.

### Ready

- **Any accepted edit by anyone cancels both Readys.** Notice: "Alex changed the map. Have a look and press Ready again."
- The Ready message names the revision you were looking at. The host accepts it only if there has been no newer edit from the other player. So you can never be ready for a map you haven't seen.
- During the countdown edits are refused. Un-Ready cancels it.
- The countdown message contains a checksum of the map. If the joiner's differs, they ask for the whole map again and Ready is cancelled, so you never start on two different maps.
- Notices at most every few seconds, so a busy friend doesn't flood the screen.

### Delay

| Delay both ways | What you notice |
|---|---|
| Up to 100 ms | Nothing. Your own edits are always instant |
| 100 to 400 ms | Your friend's cursor trails a little. Clashes are rare |
| Over 2 s without news | Their cursor fades, and the top bar says "Slow connection" |

### Disconnecting and reconnecting

Today a lost connection ends the session, and the mod has no reconnect [known].

- **Nothing is lost:** both PCs hold the whole map and save it automatically, 2 seconds after the last change and when the connection drops.
- **Version 1:** the host keeps building and starts listening again with the same address and code. The joiner's editor becomes view-only with a `Rejoin` button. After rejoining, they get the whole map again.
- **Later:** rejoin by itself for a minute.
- An edit still waiting for its answer at that moment is dropped: "Your last change didn't arrive".
- If the host's PC is gone for good, the joiner chooses Host and `Continue last map`.
- If it happens while playing, the current rules apply: finish alone in co-op.

### Messages

Every message has the usual 5 bytes in front (length and type). Sizes below include them. Type numbers are given when this is built, since others may add messages too. The protocol version goes up by one.

**One piece, 12 bytes:** number 2, kind 1, color 1, x 2, y 2, angle 2, size 2. Positions are whole numbers of half pixels and angles of half degrees. Using whole numbers keeps both PCs exactly equal.

| Message | From | Contents | Bytes |
|---|---|---|---|
| BuildOpen | Host | Session number, building rules | 17 |
| BuildMap | Host | Revision, checksum, name, all pieces | up to 3,160 with 260 pieces |
| BuildEdit | Both | Revision, author, sender's counter, reason, then per change: put or delete, the piece, expected revision | 32 for one piece, 4,435 for 260 |
| BuildCursor | Both | x, y, tile, color, angle, size, flags, piece being held | 18 |
| BuildReady | Both | On or off, revision seen | 10 |
| BuildState | Host | Revision, checksum, who is ready, countdown | 15 |
| BuildAsk | Joiner | "Send me the whole map" | 5 |
| BuildClose | Both | Back to the lobby | 6 |
| Start (longer) | Host | As now, plus: Peggle level or built map, revision, checksum | 30 instead of 21 |

- The cursor is sent up to 12 times a second and only when it moves: about 220 bytes a second, or roughly 700 with internet overhead. Any tunnel can carry that.
- A full map is far below the 32 KB frame limit and the 1 MB send limit [known].
- With the editor a separate, pure class like `Match`, it can be tested without the game.

---

## 4. Checks before play

They run after every change on both PCs. The host's result counts. The offending pieces blink red, and clicking the message jumps to the next one.

### Must be fixed

| Check | Rule | Message |
|---|---|---|
| Enough pegs | At least 25 that are orange or can become orange | "Add 7 more pegs. A map needs 25 that can turn orange." |
| Too much orange or green | At most 25 painted orange, 2 green | "That's 25 orange pegs already. Use plain pegs for the rest." |
| Overlap | Round pegs: centers less than 20 apart. Bricks and walls: the shapes touch | "These two are on top of each other." with `Fix it`, which removes the newer one |
| Outside | Peg centers within x 14 to 638 and y 29 to 511 | "That's outside the board." |
| Launcher area | Nothing in the space around the launcher | "Leave some room for the launcher." |
| Sealed in | No path for the ball from the launcher to the peg, looking at walls only | "The ball can't reach this peg. Open a gap in the wall." |
| Ball trap | A spot from which the ball could only leave upward | "The ball could get stuck here. Make a hole, or tilt the wall." |
| Too many | 200 pegs and bricks, 60 walls [tune] | "The map is full: 200 pegs." |

### Only a warning, playing is allowed

| Check | Message |
|---|---|
| Fewer than 28 pegs in all | "Few pegs: there may be no green or purple ones." |
| Fewer than 2 possible green pegs in the upper part (y below 370, where the game puts them [known]) | "Add pegs higher up to get power pegs." |
| 1v1 with attacks, fewer than 55 pegs [tune] | "Few blue pegs: attacks may run out of targets." |
| Wall tilted less than 8 degrees [tune] | "The ball may stop on this flat wall." |
| Pegs less than 34 apart | No message. The gap is just too small for the ball, which is often wanted |

**Where the numbers come from [measured]:** in 22 of Peggle's own levels whose round pegs are easy to read, pegs have a radius of 10, lie within x 14 to 638 and y 29 to 511, and the closest pair is 22.6 apart. The fullest levels have 134 pegs. The ball picture is 14 wide [known]. The launcher area still has to be measured in the game.

### How to find sealed pegs and traps

Lay an 8-pixel grid over the board, about 5,700 squares, and mark where the ball's center can't be because of walls. Pegs don't count as obstacles, because they disappear.

- **Sealed in:** flood outward from the launcher. A peg that no flooded square touches is sealed in.
- **Trap:** from the bottom, flood backward along moves that go down or sideways, never up. A reachable square left dry is a bowl. This is like asking where rainwater would collect.

Both take a moment too short to notice. They ignore speed and bounces, so they can't tell that a peg is reachable but very hard to hit. Step 4 of the plan has test shots for that.

### Safety net while playing

No check is perfect, so a stuck ball must never freeze a match. If the ball has hardly moved for 8 seconds [tune], the mod should give it a nudge, and end the shot if that fails [engine]. Once that works, bowls can become a warning, which allows more playful maps.

---

## 5. Saving, loading and sharing

**Where:** `Documents\Peggle Multiplayer Maps`, one small file per map, so it is easy to find and send. Peggle's own files and profiles stay untouched.

- **Version 1:** automatic saving only, with `Continue last map`. The last 5 automatic saves are kept.
- **Version 2:** names, a list with small previews (the mini board drawing already exists), rename, delete to the recycle bin, and "Save as".
- **Both players keep a copy.** It belongs to both, and the file has both names in it.
- Files are written under a temporary name and then renamed, so a crash can't leave half a map.

**Sharing**
1. **With the friend you are connected to:** automatic. Opening a map in the lobby sends it.
2. **As a map code:** `Copy map code` puts text on the clipboard for a chat. A peg packs into 4 bytes and a wall or brick into 7, so 100 pegs take about 600 characters, and a map with 200 pegs and 60 walls about 1,700. The current paste function stops at 256 characters and needs a bigger limit for this.
3. **As a file:** send it any way you like. Dropping it in the folder is enough.

### Received maps are untrusted

A map from the network, a file or a code goes through **one** reader, with these rules:

- Check the size first (64 KB at most) and the piece count against the bytes that are really there, before reserving memory. The mod's current reader already works this way.
- Every number has a range. Unknown kinds or colors refuse the whole map: "This map needs a newer version of the mod."
- No duplicate piece numbers, and no leftover bytes.
- Names: at most 24 printable characters, only ever shown as text.
- A map contains **only pieces and names**: no file paths, links, scripts, pictures or settings.
- The mod makes up the file name itself. A received map never replaces one of yours; it gets "(2)" added.
- Peggle's own level format is never accepted from outside. The mod writes the level for the engine from the checked pieces. This matters because the game's old loader was never meant for hostile files.
- All checks of section 4 run again on both PCs just before the level loads.
- The checksum only finds accidents. It doesn't prove who made a map.
- More than 50 edits or 30 cursor messages a second are ignored.

---

## 6. Fun twists

| Twist | How it plays | Work | Needs |
|---|---|---|---|
| **1. Growing board** | Co-op. Beat the map, then each adds 5 pieces, and you play again with one ball fewer. How many rounds do you last? | Small | Version 1 |
| **2. Beat my map** | Each builds alone and in secret, then you swap: you play theirs while they play yours. Most orange cleared wins | Medium | Each PC loading a different map |
| **3. Beat the clock** | 3 minutes to build, then it starts, ready or not | Small | `Fill up` and `Fix it` to repair an unfinished map |
| **4. Peg budget** | 100 points together: peg 1, brick 2, wall 4 [tune]. Every wall is a decision | Small | Version 1 |
| **5. Half each** | Left is yours, right is your friend's. Optionally you can't see the other half until Ready | Small | Version 1. Pieces must stay clear of the middle |
| **6. Sabotage** | After both are ready, each secretly changes 3 things: add a short wall, move a peg, or turn an orange one blue | Medium | Beat my map |
| **7. One at a time** | Take turns, one piece each, 60 pieces. No undo after your friend has placed | Small | Version 1 |
| **8. Finish the drawing** | The mod gives a starter shape, and you complete it together | Small | Starter patterns |

**Best first pick: Growing board.** It turns building and playing into one loop, needs hardly any new code, and gives a number to beat next time.

**Second: Beat my map.** It's the natural 1v1 version. Two rules keep it fair: the checks of section 4 apply, and each builder can spend one test ball first. Attacks still work, because they send a number of pegs and not particular ones [known]. Your friend's map must not be sent before the swap, only "Alex: 34 pegs".

Rules like budget, clock and halves are checked by the host, like every other edit.

---

## 7. Plan

| Step | What you get | Depends on |
|---|---|---|
| **0. Proof** | One hand-made map with pegs, bricks and walls loads on both sides, in the same order, with the same orange and green pegs | The engine research. **Everything else waits for this** |
| **1. Smallest fun version** | Section 1's flow, the version 1 pieces and controls, friend's cursor and rings, Ready, must-fix checks, automatic saving, Rejoin | Step 0, co-op or 1v1 working, stuck-ball safety net |
| **2. Comfortable** | Mirror, select several, Fill up, Fix it, starter patterns, saved maps, map codes, always blue, pointing | Step 1 |
| **3. Twists** | Growing board, budget, clock, halves. Then Beat my map and sabotage | Step 1. The clock needs Fill up. Beat my map needs two different maps at once |
| **4. Toys** | Curved bricks, bumpers, moving pieces, test shots, trying the map alone while your friend keeps building | The engine, for each piece |

**If step 1 has to shrink:** leave out bricks and green first, then rotating. Round pegs, orange pegs, walls, move, delete, undo and Ready are already fun. Don't leave out undo, automatic saving or the overlap check.

**Can be built in parallel with step 0**, because it needs no engine: the shared-map class, the messages and the checks.

### Suggested pieces of code

| Part | Job |
|---|---|
| `builder.cpp` | The map, edits, undo, Ready, countdown. No Windows, network or game calls |
| `mapcheck.cpp` | The checks of section 4 |
| `mapfile.cpp` | The one reader and writer, for files, codes and messages |
| `editor.cpp` | Drawing and input |
| `game.cpp` | One new call: load this checked map with this seed |

Match needs a "building" phase and the longer Start message. Everything after loading stays as it is.

### Testing

- Random edits from both sides with random delays: both maps must always end up equal, and Ready must never count for an unseen map.
- Random and damaged bytes into the map reader: it must refuse them cleanly.
- Peggle's own layouts through the checks. If real levels fail, the checks are too strict.
- Teach the practice bot to join a build, place and move a few pieces, and press Ready. Then you can try it alone.

### Questions for the engine research

1. Can a level be built from our own list, in the normal match mode, so that save protection and seeding still work? The notes say the raw file loader switches the game to another mode and shouldn't be used.
2. Do pegs come out in the order we list them? Co-op matches pegs by that order.
3. Can each peg say whether it may turn orange, and can we fix exact orange and green pegs?
4. How is a straight wall described, and how thick must it be so the ball never passes through?
5. What does the game do when a ball lies still on a wall? On a peg?
6. How many pegs and walls can it handle?
7. Which background can a built map use?

### The hardest parts

1. **Loading our own map.** Nothing works without it, and it's unproven.
2. **The editor's look and feel** in an old game: rotated pieces, the mouse pointer, and keeping all input away from Peggle.
3. **Balls getting stuck** on walls. Checks catch most cases, and the safety net has to catch the rest.
4. **Reconnecting,** because the mod can't do that yet.

Editing together is less risky than it sounds: one PC decides, and maps are tiny.

### Questions for you

1. Which twist should come first after the basic builder: Growing board (co-op) or Beat my map (1v1)?
2. May your friend move and delete your pieces? The design says yes, with undo.

# Map builder: what Peggle's engine can do

Peggle Deluxe 1.01, `popcapgame1.exe`, base 0x400000. Research only: **no custom map has been loaded yet, and nothing here was tried in the running game for this report.**

Evidence labels:
- **[asm]** I read it in the disassembly
- **[files]** checked by parsing the 55 extracted shipped levels plus `_base.dat`
- **[live]** seen in the running game by earlier work (`re\pegs.md`, `re\levels.md`, `re\shots.md`)
- **[web]** read on a web page
- **[inferred]** my conclusion, not directly shown

## 1. Conclusion

It looks feasible. The game has a route for playing a level by name outside the normal level list, and it paints a plain background for such a level by itself [asm]. The mod only has to supply the bytes of a level in the game's own format, from memory.

**Recommended:** both PCs build the same level bytes from the checked piece list. The mod hooks the game's file read, answers one private level name with those bytes, and starts that name through the game's own custom-level route.

## 2. How a level is loaded

| Step | Address | Evidence |
|---|---|---|
| Create the board, optionally reset it | `App::ShowBoard 0x42F860 (bool, bool reset)`, ret 8 | [asm], used by the mod |
| Reset | `Board::Reset 0x42DA00` | [asm] |
| Build file name into board+0x1D4 | `0x40F980` | [asm] |
| Load by name | `Board::LoadLevel 0x42AAE0(std::string*)`, ret 4, then `0x429D10` | [asm] |
| Read one level file into an object list | `0x4227C0(name, list, isBase)` | [asm] |
| Read a file into a Buffer | `SexyApp::ReadBufferFromFile 0x52FA70(std::string*, Buffer*, bool)`, thiscall on the app, ret 0xC, returns bool | [asm] |
| Create an object from its class id | factory `0x404CA0` | [asm] |
| Add an object to the board | `Board::Add 0x422A90` | [asm] |
| Build peg lists, choose colors | `0x41EA50`, then `LogicMgr::InitLevel 0x45DDA0` | [asm], InitLevel [live] |

- **Correction to `levels.md`:** 0x42AAE0 is the normal loader, which Reset itself calls. It switches the game to mode 0 only when the name is empty (the editor's file dialog). [asm]
- After the level, `levels\_base.dat` is loaded the same way. It supplies side walls, ceiling, bucket, fever holes and flippers, so a custom map holds only its own objects. [asm][files]
- A missing file returns false silently. Bad data shows a "Load Error" dialog, clears the board and returns false. [asm]
- The reader checks its bounds and rejects bad back-references [asm]. I did not examine what it does with an unknown class id.

### File format

I derived this from the code. A parser written from it consumed all 56 files to the exact last byte (versions 0x4 to 0x42). [asm][files]

- **Header:** int32 version (at most 0x42, otherwise rejected), one byte (1), int32 object count. Little-endian.
- **Each object:** int32 1 (new object), int32 class id, base part, class part.

| Id | Class | Contents |
|---|---|---|
| 1 | PhysObj | base class |
| 2 | Line | two end points: a wall or rod |
| 3 | Poly | position, rotation, scale, corner points |
| 5 | Ball | position, radius: round pegs and round bumpers |
| 6 | Brick | position, rotation, length or curve radius, angle, thickness, type |
| 8 | Hole | width, height, optional linked exit: teleporter [inferred] |
| 4, 7 | not identified | |

- **Base part:** flag bits, then the optional values they announce, then peg info, then movement. Flags include collidable, visible, color, image and maximum bounce speed. Base reader 0x480750, Ball 0x483410, Brick 0x488030, Poly 0x487D00, Line 0x4814F0, Hole 0x481210, PegInfo 0x479560, Mover 0x47A9F0.
- **Peg info** makes an object a peg. It holds a type (1 blue, 2 orange, 3 purple, 4 green) and a "variable" flag.
- **Curves** are bricks with a radius and an angle. **Circles** are Ball objects without peg info.
- **Collision** comes from each object's own shape. The file has no separate collision map.
- **Size:** a plain round peg takes 27 bytes; shipped levels are about 2.5 to 8 KB. One map fits the mod's 32 KB frame.

### Colors are chosen at runtime [asm]

- `0x457960` turns every "variable" peg blue, then makes 25 of them orange. If there are too few it simply stops; it does not fail.
- A non-variable peg stored as orange stays orange. How this counts toward the 25 needs a test.
- Purple and green are picked afterwards. The mod already replaces those picks with seeded ones.
- Pegs keep the order of the file [live: list order; asm: file order], so co-op's "same number = same peg" should also hold for custom maps. It has not been tested on two PCs.

## 3. Ways to start a custom map

### A. Own bytes through the file-read hook (recommended)

The game's own custom-level route [asm]:

`0x42DB70 void __thiscall(Board*, std::string* name, int backgroundKind)`, ret 8, mode 2 or 3 only. It sets board+0x1D4 to `levels/<name>.dat`, board+0x123 to 1 (Reset then keeps the name), board+0x124 to the background kind, and calls Reset. The game uses it for four typed secret codes.

1. Build the bytes from the checked piece list.
2. Hook 0x52FA70. For the mod's private name only, fill the Buffer as the function itself does: `0x501F90` (clear), then `0x50D3A0(ptr, len)`, ret 8. Return true.
3. Start with `ShowBoard(app, 0, 0)` and then 0x42DB70. Or set +0x123, +0x124 and +0x1D4 in the mod's existing Reset hook.
4. Skip the thumbnail writer `0x4101A0` (its only caller is 0x41EC64). Otherwise the game writes `levels/cached_thumbnails/<name>.png` to disk.
5. Clear the custom name when going back to a normal level.

app+0x764 and +0x768 must still point to a real stage and level, because 0x40F980 looks one up.

| Address | How sure |
|---|---|
| 0x52FA70, 0x4227C0, 0x429D10, 0x42AAE0 | High: call chain and arguments read end to end |
| 0x42DB70 and board+0x123, +0x124, +0x1D4 | High for what it does; it has never been called from the mod |
| 0x4101A0 as thumbnail writer | High; skipping it safely is [inferred] |
| Buffer functions 0x501F90, 0x50D3A0 | Medium to high: copied from the game's own use |
| 0x457760 (get image), 0x45C560 (register image) | Medium |

### B. A level file on disk

The game looks in `main.pak` first and then on disk [asm]. This needs no read hook, but it leaves files behind, and the game folder is under Program Files, where writing may be refused. Useful at most for a developer test.

### C. Load a stock level, then add and remove objects

Not recommended. `Board::Add` exists, but the peg lists (logic+0x340, +0x358, +0x364) are built only in InitLevel. The mod would have to maintain lists, reference counts and collision state itself. This is the most fragile way.

## 4. What can be placed

| Piece | Verdict | Notes |
|---|---|---|
| Round pegs | First version | 3392 in shipped levels, all radius 10 [files] |
| Straight bricks | First version | thickness 20 almost always; most common length 35, then 30 and 40 [files] |
| Straight walls | First version | Line object; a Line has its own draw function, but how it looks was not checked |
| Curved bricks | First version or soon after | most common shapes: radius 35 with 30 degrees, 150 with 10, 70 with 20 [files] |
| Round bumpers | Soon after | 6 in shipped levels, radius 40 or 80 [files] |
| Moving pegs | Later | common in shipped levels (up to 94 in one), but the movement types are not decoded, and the two PCs do not move in step. `FEATURE_RISKS.md` calls that cosmetic in 1v1 and a break in shared-board co-op |
| Teleporters, flippers, free polygons | Last | few examples; every shipped polygon has 5 corners |

### Limits

| Limit | Shipped levels [files] | Suggested rule (my recommendation) |
|---|---|---|
| Number of pegs | 85 to 134 | cap at about 150 at first. I found no fixed maximum, but did not search exhaustively |
| Variable pegs | 64 to 134 | at least 28: 25 orange, 1 purple, 2 green |
| Playable area, still pegs | x 9 to 641.5, y 29 to 514 | x 10 to 640, y 60 to 510, clear of launcher and bucket. Launcher position not measured |
| Distance between round peg centers | closest 13.6 in one level, then 22.6; mostly 28 and up | at least 24 |

The game's editor allows ball radius 2 to 200, brick radius 10 to 10000 and brick thickness 5 to 10000 [asm]. The mod should allow far less.

### Trapped balls: the game has its own cleanup [asm]

- Each ball has a counter (ball+0xE4). It restarts whenever the ball has moved 2 pixels or more from its recently stored positions.
- When every ball in play has reached 50 ticks, `0x466DF0` starts removing pegs that were already hit. **If there are none, it calls `0x410120`, which removes the balls**, so the shot can end.
- A ball that keeps bouncing is covered by a shot timer (logic+0x38). At 1500 ticks the same cleanup is forced (logic+0xF7), and it repeats later.

So a bowl of walls should cost time rather than freeze a match [inferred; test it]. Contact with an object whose byte +0x2B is set restarts the counter. That byte is probably the file's "ballstopreset" flag [inferred], so the mod should never set that flag. The mod should still warn about closed shapes.

### What the mod must reject before loading

NaN or huge numbers, zero-size shapes, self-crossing polygons, unknown piece types, more pieces than the cap, and too few pegs. An empty board or one without orange pegs is unusable, and the mod's own board read fails at 0 pegs. Send the piece list between players, never raw level bytes, and let each PC build its own bytes.

## 5. Editor and community tools

- **Built-in editor:** `Sexy::LevelEditor` is compiled into 1.01 (constructor 0x422AB0, show/hide 0x42E620, keys 0x42EEE0, save 0x4280A0), and its three .cfg files are in `main.pak` [asm][files]. The only direct call I found to show/hide is the editor hiding itself, so I found no way for a player to open it. A mod might open it by calling that function (untested). It is a single-user, hotkey-driven tool that saves files to disk, so it is useful as a reference, not as this feature.
- **PeggleEdit** (github.com/IntelOrca/PeggleEdit): a C# editor made for Peggle Nights, **GPL-3.0** [web]. Its FAQ says it can open Deluxe's `main.pak` and export for Deluxe. Its format page lists the same class ids I found. Using it as a separate tool and using format facts is fine; copying its code would require the mod to be GPL-3.0 too. I did not reuse any.
- **Haggle:** MIT licence (LICENSE file read). It only offers a few of the addresses above.

## 6. Background without PopCap art [asm]

If no picture named after the level exists and board+0x123 is 1, the game paints a 646x543 color gradient itself. board+0x124 picks it: 0 blue, 1 dark red, 2 teal, 3 grey (color names inferred from the constants). An original picture could probably be registered the same way through 0x45C560 [inferred]. Only piece data would travel between players; walls, bucket and peg pictures come from each player's own copy.

## 7. Answers to the questions in `builder_design.md`

1. **Own list in normal match mode?** Yes by the code, in mode 2 or 3, through route A. Save protection and seeding hook later steps that still run [inferred].
2. **Pegs in listed order?** Yes, see section 2.
3. **Variable pegs, fixed orange and green?** The file supports a variable flag and a fixed type per peg. The mod's seeded green pick must be told to respect painted greens.
4. **Straight wall?** A Line with two end points. Whether a fast ball can pass through one is untested; a brick without peg info, thickness 20, is the alternative.
5. **Ball lying still?** See "Trapped balls". On pegs, the hit pegs are removed. On a bare wall, the ball is removed.
6. **How many?** Up to 134 pegs is proven by shipped levels; more is unknown.
7. **Background?** One of four plain gradients.

## 8. Smallest first experiment

1. **Without the game:** write a level of about 40 round pegs and a few bricks, then read it back with a separately written parser.
2. **One PC, when the user is not playing, with saves backed up:** private name, read hook, thumbnail skip, 0x42DB70 with background 0, seeded colors.
3. **Check:** 25 orange, 1 purple, 2 green; walls and bucket present; a shot plays to the end; a ball in a closed bowl is cleared; rematch works; a normal level loads afterwards; no new files in the game folder; saves unchanged.
4. **Two PCs:** same bytes, then compare the peg lists.

What could go wrong:
- A load error leaves the match waiting, because InitLevel never runs and no "level loaded" event comes.
- board+0x123 stays set, and the custom map returns instead of the next level.
- The Buffer is filled wrongly, which could crash the game.
- Bricks behave differently from round pegs in the mod's recoloring, which was never tested on bricks.
- A thumbnail file is written after all.

## 9. Amount of work, compared with the mod's parts

- **Engine part:** level writer and checks, one read hook, thumbnail skip, a second form of `StartLevel` (today it accepts only stage 0-10 and level 0-4), and one or two messages. My estimate: about the size of `coop.cpp` (231 lines) plus a small addition to `protocol.cpp`.
- That is clearly smaller than `net.cpp` (1039 lines) or `ui.cpp` (1126 lines).
- **The shared editor screen** is the larger part of the feature.

## 10. Not checked

- Anything in the running game
- Class ids 4 and 7, the exact meaning of brick types, and the movement types
- Launcher position, and the look of Line walls
- Behavior above 134 pegs
- Two web pages (TCRF) contained text aimed at AI agents instead of usable content. I ignored it and used nothing from them

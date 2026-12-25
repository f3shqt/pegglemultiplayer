# PeggleDisplay.dll

Borderless, scaled-up view for Peggle Deluxe 1.01. Works alone or together with `PegglePvP.dll`.

- The window fills the monitor it is on. The 800x600 picture keeps its 4:3 shape and is centered
  (1440x1080 on a 1920x1080 screen, with 240-pixel black bars).
- **F11** switches between borderless and the normal window.
- Settings are in `PeggleDisplay.ini`, created next to the DLL on first use. Pressing F11 twice reloads it.
- Messages go to `PeggleDisplay.log` next to the DLL.

| Setting | Values |
|---|---|
| `StartBorderless` | `1` right away, `0` wait for F11 |
| `Filter` | `smooth` or `sharp` |
| `Renderer` | `auto` (Direct3D 11) or `game` (the game's own scaling, no filter choice) |
| `KeepRunning` | `1` keeps the game running when you click away, `0` pauses as usual |

It does nothing while the game is in its own full screen. It starts once the game is back in a window.

## How it works

The game draws into an 800x600 surface and copies that to the window. The mod leaves the drawing alone.

| Address | Function | Use |
|---|---|---|
| `0x4DED10` | `DDInterface::Redraw` | Hook: scale the finished frame, or let the game stretch it |
| `0x52B360` | `SexyAppBase::InitDDInterface` | Hook: set the picture position again after the game resets it, or for a new window |
| `0x534490` | window procedure | Hook: F11, focus, moves, display changes |
| `0x4DCAD0` | `D3DInterface::Flush` | Called before reading a frame in hardware mode |
| `0x53E5A0` | `WidgetManager::Resize` | Called to set the mouse mapping |
| `0x541F50` | `WidgetManager::MarkAllDirty` | Called to redraw everything |

The first 12 bytes of each of these, and of `0x53E3F0` and `0x4EAFD0`, are checked first. If any differs,
nothing is hooked. Another mod must not hook these eight functions before this one loads. After that it may,
as long as neither mod is unloaded.

`SexyAppBase+0x36C` is the display object. In it: `+0x68` the 800x600 surface, `+0x9C` always draw the full
frame, `+0xA0/A4` window size (also decides whether the mouse is over the window), `+0xB0` picture
x, y, w, h. The game's own full screen uses the same fields.

## Drawing in the side bars

The multiplayer mod's normal drawing cannot reach the bars, because it ends at the 800x600 picture.
`peggle_display.h` has two functions for that: `PeggleDisplay_GetLayout` tells how wide the bars are, and
`PeggleDisplay_SetPanel` shows a bitmap in one of them.

## Build and test

    build.bat <minhook folder> <output folder>
    unit_test.exe [memory image of the game]
    dummy_game.exe

`dummy_game.exe` is a stand-in with the real game's first bytes at the real addresses. Its window stays
behind the others. It cannot run while another program is in exclusive full screen.

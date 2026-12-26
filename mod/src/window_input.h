// Each overlay must retire its own held controls on these messages,
// even if another screen now covers it. Still pass the message to the game.
#pragma once
#include <windows.h>

namespace pvp::input {
inline bool Interrupted(UINT message, WPARAM w) {
    return message == WM_KILLFOCUS || message == WM_CANCELMODE || message == WM_NCDESTROY ||
           (message == WM_ACTIVATEAPP && !w) || (message == WM_ACTIVATE && LOWORD(w) == WA_INACTIVE);
}
}

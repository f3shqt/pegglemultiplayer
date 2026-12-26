// Calls the player back to Peggle: its button in the taskbar flashes and Windows plays a quiet sound. Only while
// Peggle is in the background or minimized, once for each thing that happens, and over as soon as Peggle is in
// front or there is nothing to come back for. Part of duel_main.cpp, which includes it once.
//
// It only looks at the match. Nothing here is sent, changes the game, or touches the window or the focus:
// FlashWindowEx leaves both alone, and MessageBeep only queues the sound. That one belongs to Windows' own sounds,
// with the player's choice and volume for them, and doesn't care which window is in front.
#pragma once
#include <windows.h>
#include "duel.h"

namespace pvp {
namespace duel {
namespace signal {

constexpr UINT kFlashes = 7;            // then the button stays lit

struct Calls {                          // the test has its own
    HWND (*game)();                     // Peggle's window. It can be another one after a change of the display
    HWND (WINAPI* foreground)() = GetForegroundWindow;
    DWORD (WINAPI* owner)(HWND, LPDWORD) = GetWindowThreadProcessId;
    BOOL (WINAPI* minimized)(HWND) = IsIconic;
    BOOL (WINAPI* flash)(PFLASHWINFO) = FlashWindowEx;
    BOOL (WINAPI* sound)(UINT) = MessageBeep;
};

enum Reason { None = -1, Turn, Joined, Again, Reasons };

class Signal {
public:
    // Once a frame. tableTurn means this player can act in pool.
    Reason Step(const Calls& c, bool on, const View& v, bool tableTurn) {
        const bool now[Reasons] = {
            (v.phase == Phase::MyTurn && !v.shooting) || (v.phase == Phase::Pool && tableTurn),
            v.phase == Phase::Lobby && v.me == 0 && (m_phase == Phase::Waiting || m_was[Joined]),
            v.phase == Phase::Over && !v.iAgreed && (v.theyAgreed || m_was[Again]),     // a change of the level takes it back for a moment
        };
        m_phase = v.phase;
        Reason begun = None;
        for (int r = 0; r < Reasons; ++r) {
            if (now[r] && !m_was[r]) begun = static_cast<Reason>(r);
            m_was[r] = now[r];
        }
        if (m_lit != None && (!on || !now[m_lit] || InFront(c))) Stop(c);
        if (begun == None || !on || InFront(c)) return None;    // whoever saw it begin doesn't need to be told
        m_window = c.game();
        if (!m_window) return None;
        m_lit = begun;
        Flash(c, FLASHW_TRAY, kFlashes);
        c.sound(MB_ICONASTERISK);
        return begun;
    }
    void Stop(const Calls& c) {
        if (m_lit == None) return;
        m_lit = None;
        Flash(c, FLASHW_STOP, 0);
    }

private:
    Phase m_phase = Phase::Offline;
    bool m_was[Reasons] = {};
    Reason m_lit = None;
    HWND m_window = nullptr;

    // Any window of this process counts: a message box of Peggle's is Peggle too.
    static bool InFront(const Calls& c) {
        const HWND w = c.foreground();
        DWORD process = 0;
        if (w) c.owner(w, &process);
        return process == GetCurrentProcessId() && !c.minimized(w);
    }
    void Flash(const Calls& c, DWORD how, UINT times) const {
        FLASHWINFO f{sizeof f, m_window, how, times, 0};
        c.flash(&f);
    }
};

} // namespace signal
} // namespace duel
} // namespace pvp

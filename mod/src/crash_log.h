// Writes down where Peggle crashed, and then lets the crash go on as it would have without us.
// Only addresses, register values and names of modules without their folder: nothing personal.
#pragma once
#include <windows.h>
#include <cstdint>

namespace pvp {
namespace crash {

struct Code { uint32_t from = 0, to = 0; };         // the part of a module that holds its code
struct State {
    Code game, own;
    uint32_t ownBase = 0;
    HANDLE file = INVALID_HANDLE_VALUE;
    LPTOP_LEVEL_EXCEPTION_FILTER before = nullptr;  // the game's own, which was there first
    volatile LONG told = 0;
};
inline State& Now() { static State s; return s; }

inline Code CodeOf(HMODULE module) {
    Code c;
    const uint32_t base = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(module));
    if (!base) return c;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(module);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    const IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) if (s[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) {
        const uint32_t a = base + s[i].VirtualAddress, b = a + s[i].Misc.VirtualSize;
        if (!c.from) c.from = a;
        c.to = b;
        break;
    }
    return c;
}
inline bool In(const Code& c, uint32_t a) { return a >= c.from + 8 && a < c.to; }

inline void Line(const char* text) {
    DWORD done;
    WriteFile(Now().file, text, static_cast<DWORD>(lstrlenA(text)), &done, nullptr);
}
// "4E9C9A" in the game, which always loads at the same place; "mod+4434C" in our DLL.
inline void Name(char* out, uint32_t a) {
    const State& s = Now();
    if (In(s.own, a)) wsprintfA(out, "mod+%X", a - s.ownBase);
    else wsprintfA(out, In(s.game, a) ? "%X" : "%X (elsewhere)", a);
}
// Does a call end right before this address? Tells most return addresses from chance values.
inline bool AfterCall(uint32_t a) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(a);
    if (p[-5] == 0xE8) return true;
    for (int n = 2; n <= 7; ++n) if (p[-n] == 0xFF && (p[-n + 1] >> 3 & 7) == 2) return true;
    return false;
}

// Static memory and the simplest functions only: whatever broke may be needed by anything better.
inline LONG WINAPI Tell(EXCEPTION_POINTERS* e) {
    State& s = Now();
    if (s.file != INVALID_HANDLE_VALUE && InterlockedExchange(&s.told, 1) == 0) {
        static char text[1100], where[64];
        const EXCEPTION_RECORD& r = *e->ExceptionRecord;
        const CONTEXT& c = *e->ContextRecord;
        Name(where, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(r.ExceptionAddress)));
        wsprintfA(text, "CRASH %08lX at %s, thread %lu\r\n", r.ExceptionCode, where, GetCurrentThreadId());
        Line(text);
        if (r.NumberParameters >= 2 && r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION) {
            wsprintfA(text, "  %s %08lX\r\n", r.ExceptionInformation[0] == 0 ? "reading" : r.ExceptionInformation[0] == 1 ? "writing" : "running",
                      static_cast<DWORD>(r.ExceptionInformation[1]));
            Line(text);
        }
        wsprintfA(text, "  eax %08lX ebx %08lX ecx %08lX edx %08lX esi %08lX edi %08lX ebp %08lX esp %08lX eip %08lX\r\n",
                  c.Eax, c.Ebx, c.Ecx, c.Edx, c.Esi, c.Edi, c.Ebp, c.Esp, c.Eip);
        Line(text);
        Line("  called from (nearest first):");
        // Up to the end of this thread's stack, which is readable from its pointer on.
        const uint32_t end = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(reinterpret_cast<NT_TIB*>(NtCurrentTeb())->StackBase));
        const uint32_t here = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&end));
        int found = 0;
        if (c.Esp >= here && c.Esp < end) for (uint32_t at = c.Esp & ~3u; at + 4 <= end && at < c.Esp + 0x8000 && found < 60; at += 4) {
            const uint32_t v = *reinterpret_cast<const uint32_t*>(at);
            if (!(In(s.game, v) || In(s.own, v)) || !AfterCall(v)) continue;
            Name(where, v);
            wsprintfA(text, " %s", where);
            Line(text);
            ++found;
        }
        Line(found ? "\r\n" : " nothing found\r\n");
        FlushFileBuffers(s.file);
    }
    return s.before && s.before != Tell ? s.before(e) : EXCEPTION_CONTINUE_SEARCH;
}

// May be called again: if the game has put its own function in place since, ours goes before it.
inline void Watch(HMODULE own, HANDLE file) {
    State& s = Now();
    s.game = CodeOf(GetModuleHandleW(nullptr));
    s.own = CodeOf(own);
    s.ownBase = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(own));
    s.file = file;
    const LPTOP_LEVEL_EXCEPTION_FILTER was = SetUnhandledExceptionFilter(Tell);
    if (was != Tell) s.before = was;
}

} // namespace crash
} // namespace pvp

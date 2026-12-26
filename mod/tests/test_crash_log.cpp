// Tests crash_log.h with the crash that made it necessary: a virtual function past the end of a
// table, where the game has the text "RESULT_...". Windows' own function for a crash that nobody
// handles is called, so this also shows that ours is in its place.
#include "../src/crash_log.h"
#include <cstdio>
#include <share.h>
#include <string>

static int g_failed = 0, g_earlier = 0;
#define CHECK(c) ((c) ? void() : (++g_failed, void(printf("FAILED line %d: %s\n", __LINE__, #c))))

static LONG WINAPI Earlier(EXCEPTION_POINTERS*) { ++g_earlier; return EXCEPTION_EXECUTE_HANDLER; }   // as the game's own

static volatile uint32_t g_table[2] = {0, 0x55534552};
__declspec(noinline) static int CallPastTheEnd(int x) { return reinterpret_cast<int (*)(int)>(static_cast<uintptr_t>(g_table[1]))(x) + 1; }
__declspec(noinline) static int WriteToNull(int x) { *reinterpret_cast<volatile int*>(static_cast<uintptr_t>(g_table[0])) = x; return x; }

static bool Crashes(int (*f)(int)) {
    __try { f(3); }
    __except (UnhandledExceptionFilter(GetExceptionInformation())) { return true; }
    return false;
}

static std::string Read(const char* name) {
    std::string s;
    FILE* f = _fsopen(name, "rb", _SH_DENYNO);                     // it is still open for writing
    if (!f) return s;
    for (int c; (c = fgetc(f)) != EOF;) s += static_cast<char>(c);
    fclose(f);
    return s;
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);   // never open a window
    const char* const name = "test_crash_log.txt";
    HANDLE file = CreateFileA(name, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
    CHECK(file != INVALID_HANDLE_VALUE);
    SetUnhandledExceptionFilter(Earlier);
    pvp::crash::Watch(GetModuleHandleW(nullptr), file);
    pvp::crash::Watch(GetModuleHandleW(nullptr), file);             // again: must not call itself for ever
    const pvp::crash::Code code = pvp::crash::Now().own;
    CHECK(code.from && code.to > code.from && pvp::crash::Now().before == Earlier);

    CHECK(Crashes(CallPastTheEnd) && g_earlier == 1);               // written down and passed on
    std::string log = Read(name);
    CHECK(log.find("CRASH C0000005 at 55534552 (elsewhere)") == 0);
    CHECK(log.find("  running 55534552") != std::string::npos && log.find("eip 55534552") != std::string::npos);
    const size_t from = log.find("called from (nearest first): mod+");
    CHECK(from != std::string::npos);
    if (from != std::string::npos) {                                // the first one is in the function that called
        const uint32_t at = pvp::crash::Now().ownBase + std::stoul(log.substr(from + 33), nullptr, 16);
        const uint32_t f = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&CallPastTheEnd));
        CHECK(at > f && at < f + 64);
    }
    CHECK(log.find('\\') == std::string::npos && log.find(":\\") == std::string::npos);     // no folders
    CHECK(Crashes(CallPastTheEnd) && g_earlier == 2 && Read(name) == log);      // only the first one counts

    pvp::crash::Now().told = 0;
    CHECK(Crashes(WriteToNull) && g_earlier == 3);
    log = Read(name).substr(log.size());
    CHECK(log.find("CRASH C0000005 at mod+") == 0 && log.find("  writing 00000000") != std::string::npos);
    pvp::crash::Now().told = 0; pvp::crash::Now().file = INVALID_HANDLE_VALUE;  // without a log
    CHECK(Crashes(WriteToNull) && g_earlier == 4);
    CloseHandle(file);
    printf("%s%d failed\n", log.c_str(), g_failed);
    return g_failed ? 1 : 0;
}

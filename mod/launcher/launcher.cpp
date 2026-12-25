// Loads the mods that sit next to it (PegglePvP.dll, PeggleDisplay.dll or both)
// into a copy of Peggle Deluxe 1.01 that the player has already started. It
// never opens or changes any game file.
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

static_assert(sizeof(void*) == 4, "The launcher must be 32-bit, like the game.");

namespace {

constexpr wchar_t kGameExe[] = L"popcapgame1.exe";

// Loaded in this order. The display mod goes first, because it can recreate or
// resize the window that the 1v1 mod then attaches to.
// Each DLL signals the event Local\\<tag>-<pid>-ready or -failed when it has started.
struct Mod {
    const wchar_t* dll;
    const wchar_t* tag;
    const char* name;
    const char* hint;
    const char* log;
};
const Mod kMods[] = {
    {L"PeggleDisplay.dll", L"PeggleDisplay", "Borderless display mod", "Press F11 to switch it off or on.", "PeggleDisplay.log"},
    {L"PegglePvP.dll", L"PegglePvP", "1v1 mod", "Press F8 in Peggle to open its menu.", "PegglePvP.log"},
};
constexpr wchar_t kTitle[] = L"Peggle Deluxe 1.01";

struct Signature { DWORD address; BYTE bytes[12]; };
const Signature kSignatures[] = {
    {0x0042AAE0, {0x55,0x8B,0xEC,0x8B,0x45,0x08,0x50,0xC6,0x05,0x7C,0x9D,0x64}}, // Board::LoadLevel
    {0x0044B5B0, {0x53,0x56,0x8B,0xF1,0x33,0xDB,0x38,0x9E,0xF5,0x00,0x00,0x00}}, // LogicMgr::BeginTurn2
    {0x004610D0, {0x55,0x8B,0xEC,0x6A,0xFF,0x68,0x43,0x25,0x5C,0x00,0x64,0xA1}}, // LogicMgr::LogicMgr
    {0x0046AC70, {0x55,0x8B,0xEC,0x83,0xEC,0x24,0x53,0x56,0x8B,0xF1,0x57,0x6A}}, // LogicMgr::BeginShot
    {0x0046F480, {0x55,0x8B,0xEC,0x6A,0xFF,0x68,0x58,0x33,0x5C,0x00,0x64,0xA1}}, // LogicMgr::PegHit
    {0x0052A5F0, {0x56,0x8B,0xF1,0x80,0xBE,0x41,0x03,0x00,0x00,0x00,0x75,0x29}}, // main loop
};

struct Handle {
    HANDLE h = nullptr;
    explicit Handle(HANDLE v = nullptr) : h(v == INVALID_HANDLE_VALUE ? nullptr : v) {}
    ~Handle() { if (h) CloseHandle(h); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    explicit operator bool() const { return h != nullptr; }
};

std::vector<DWORD> FindGames() {
    std::vector<DWORD> found;
    Handle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W e{};
    e.dwSize = sizeof(e);
    if (snap && Process32FirstW(snap.h, &e)) {
        do {
            if (_wcsicmp(e.szExeFile, kGameExe) == 0) found.push_back(e.th32ProcessID);
        } while (Process32NextW(snap.h, &e));
    }
    return found;
}

struct TitleSearch { DWORD pid; bool anyPeggle; bool match; };

BOOL CALLBACK CheckWindow(HWND w, LPARAM p) {
    auto& s = *reinterpret_cast<TitleSearch*>(p);
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid != s.pid || !IsWindowVisible(w)) return TRUE;
    wchar_t title[128] = L"";
    GetWindowTextW(w, title, 128);
    if (wcsncmp(title, L"Peggle", 6) == 0) s.anyPeggle = true;
    if (wcsncmp(title, kTitle, wcslen(kTitle)) == 0) s.match = true;
    return !s.match;
}

// Returns 1 loaded, 0 not loaded, -1 could not tell.
int IsLoaded(DWORD pid, const wchar_t* dll) {
    for (int attempt = 0; attempt < 20; ++attempt) {
        HANDLE raw = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
        if (raw == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_BAD_LENGTH) { Sleep(50); continue; }
            return -1;
        }
        Handle snap(raw);
        MODULEENTRY32W m{};
        m.dwSize = sizeof(m);
        if (!Module32FirstW(snap.h, &m)) return -1;
        do {
            if (_wcsicmp(m.szModule, dll) == 0) return 1;
        } while (Module32NextW(snap.h, &m));
        return 0;
    }
    return -1;
}

bool SignaturesMatch(HANDLE process) {
    for (const auto& s : kSignatures) {
        BYTE got[sizeof(s.bytes)];
        SIZE_T n = 0;
        if (!ReadProcessMemory(process, reinterpret_cast<const void*>(static_cast<ULONG_PTR>(s.address)),
                               got, sizeof(got), &n) || n != sizeof(got) ||
            memcmp(got, s.bytes, sizeof(got)) != 0)
            return false;
    }
    return true;
}

// True once the main menu, a level or the level list is open. Loading the mod
// while Peggle is still starting up has not been tested.
bool PastLoadingScreen(HANDLE process) {
    auto read = [process](DWORD address) {
        DWORD value = 0;
        SIZE_T n = 0;
        return ReadProcessMemory(process, reinterpret_cast<const void*>(static_cast<ULONG_PTR>(address)),
                                 &value, sizeof(value), &n) && n == sizeof(value) ? value : 0;
    };
    const DWORD app = read(0x687394);
    return app && (read(app + 0x7CC) || read(app + 0x7B8) || read(app + 0x7C8));
}

bool IsX86Dll(const std::wstring& path) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;
    IMAGE_DOS_HEADER dos{};
    DWORD sig = 0;
    IMAGE_FILE_HEADER hdr{};
    const bool ok = fread(&dos, sizeof(dos), 1, f) == 1 && dos.e_magic == IMAGE_DOS_SIGNATURE &&
                    fseek(f, dos.e_lfanew, SEEK_SET) == 0 && fread(&sig, sizeof(sig), 1, f) == 1 &&
                    sig == IMAGE_NT_SIGNATURE && fread(&hdr, sizeof(hdr), 1, f) == 1 &&
                    hdr.Machine == IMAGE_FILE_MACHINE_I386 && (hdr.Characteristics & IMAGE_FILE_DLL);
    fclose(f);
    return ok;
}

std::wstring OwnFolder() {
    std::vector<wchar_t> buf(32768);
    const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    std::wstring p(buf.data(), n);
    return p.substr(0, p.find_last_of(L"\\/") + 1);
}

int Fail(const char* text) {
    printf("\n%s\n", text);
    return 1;
}

// Looking at Peggle only takes read access. The rights to change it are asked for
// once every check has passed, so a game that isn't supported is never opened with them.
constexpr DWORD kLookAccess = PROCESS_VM_READ | SYNCHRONIZE;
constexpr DWORD kLoadAccess = kLookAccess | PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                              PROCESS_VM_OPERATION | PROCESS_VM_WRITE; // what CreateRemoteThread needs

int FailToOpen() {
    return Fail(GetLastError() == ERROR_ACCESS_DENIED
        ? "Windows blocked access to Peggle. If Peggle runs as administrator, run this launcher as administrator too."
        : "Peggle closed, or that process does not exist.");
}

int LoadMod(HANDLE game, DWORD pid, const Mod& mod, const std::wstring& dll);

int Run(DWORD pid, bool checkOnly) {
    const bool picked = pid != 0;
    const std::wstring folder = OwnFolder();
    std::vector<const Mod*> mods;
    for (const Mod& m : kMods) {
        if (GetFileAttributesW((folder + m.dll).c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        if (!checkOnly && !IsX86Dll(folder + m.dll)) {
            printf("\n%ls is damaged. Copy it here again. Nothing was loaded.\n", m.dll);
            return 1;
        }
        mods.push_back(&m);
    }
    if (!checkOnly && mods.empty())
        return Fail("No mod found. Keep PegglePvP.dll, PeggleDisplay.dll or both in the same folder as this launcher.");

    if (!pid) {
        auto games = FindGames();
        if (games.empty()) {
            // Steam starts its own copy; the launcher never runs a game file itself.
            const auto opened = reinterpret_cast<INT_PTR>(
                checkOnly ? nullptr : ShellExecuteW(nullptr, L"open", L"steam://rungameid/3480", nullptr, nullptr, SW_SHOWNORMAL));
            printf(opened > 32 ? "Starting Peggle Deluxe through Steam. This can take a moment...\n"
                               : "Start Peggle Deluxe from Steam. Waiting for it (Ctrl+C to cancel)...\n");
            for (int i = 0; games.empty(); ++i) {
                if (i == 60 && opened > 32)
                    printf("Still waiting. If Steam is asking something, answer it, or start Peggle yourself.\n");
                Sleep(500);
                games = FindGames();
            }
        }
        if (games.size() > 1) {
            printf("\nMore than one copy of Peggle is running. Close the extras, or pick one:\n");
            for (DWORD g : games) printf("  PeggleLauncher.exe --pid %lu\n", g);
            return 1;
        }
        pid = games[0];
    }

    Handle game(OpenProcess(kLookAccess, FALSE, pid));
    if (!game) return FailToOpen();

    // The window can take a moment to appear after the process starts.
    printf("Found Peggle. Checking its version...\n");
    TitleSearch search{pid, false, false};
    for (int i = 0; i < 120; ++i) {
        search = {pid, false, false};
        EnumWindows(CheckWindow, reinterpret_cast<LPARAM>(&search));
        if (search.match || search.anyPeggle) break;
        if (WaitForSingleObject(game.h, 500) == WAIT_OBJECT_0) return Fail("Peggle closed before the mod was loaded.");
    }
    if (!search.match)
        return Fail(search.anyPeggle
            ? "This is not Peggle Deluxe 1.01, the only version the mod supports. Nothing was changed."
            : "Peggle's window did not appear. Nothing was changed.");

    for (const Mod& m : kMods) {
        const int loaded = IsLoaded(pid, m.dll);
        if (loaded < 0) return Fail("Could not check whether a mod is already loaded. Nothing was changed.");
        if (loaded == 1) {
            printf("\nThe %s is already loaded in this game. %s\n"
                   "To load the mods again or add another one, restart Peggle first.\n", m.name, m.hint);
            return 1;
        }
    }

    if (!SignaturesMatch(game.h))
        return Fail("The game's code is different from what the mod expects. It may be another version, or another\n"
                    "mod may be loaded. Restart Peggle without other mods and try again. Nothing was changed.");
    if (checkOnly) {
        printf("This copy of Peggle is supported. Check only: nothing was loaded.\n");
        return 0;
    }

    if (!picked && !PastLoadingScreen(game.h)) {
        printf("Waiting for Peggle's main menu. Click through the loading screen if it asks...\n");
        while (!PastLoadingScreen(game.h))
            if (WaitForSingleObject(game.h, 500) == WAIT_OBJECT_0) return Fail("Peggle closed before the mod was loaded.");
        Sleep(1000);
    }

    // While `game` is open, Windows doesn't give its process number to another program.
    Handle target(OpenProcess(kLoadAccess, FALSE, pid));
    if (!target) return FailToOpen();

    // The version was checked before anything was loaded: the first mod changes the
    // code that the signatures look at.
    int result = 0;
    for (const Mod* m : mods) {
        printf("Loading the %s...\n", m->name);
        if (LoadMod(target.h, pid, *m, folder + m->dll) != 0) result = 1;
        if (WaitForSingleObject(game.h, 0) == WAIT_OBJECT_0) return 1;
    }
    return result;
}

int LoadMod(HANDLE game, DWORD pid, const Mod& mod, const std::wstring& dll) {
    // The DLL sets one of these when it has finished starting up.
    const std::wstring tag = std::wstring(L"Local\\") + mod.tag + L"-" + std::to_wstring(pid);
    Handle ready(CreateEventW(nullptr, TRUE, FALSE, (tag + L"-ready").c_str()));
    Handle failed(CreateEventW(nullptr, TRUE, FALSE, (tag + L"-failed").c_str()));
    if (!ready || !failed) return Fail("Could not prepare the mod. It was not loaded.");

    // kernel32 has the same address in every 32-bit process until Windows restarts.
    auto load = reinterpret_cast<LPTHREAD_START_ROUTINE>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW")));
    const SIZE_T bytes = (dll.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(game, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!load || !remote) return Fail("Could not reserve memory in Peggle. The mod was not loaded.");
    if (!WriteProcessMemory(game, remote, dll.c_str(), bytes, nullptr)) {
        VirtualFreeEx(game, remote, 0, MEM_RELEASE);
        return Fail("Could not write to Peggle's memory. The mod was not loaded.");
    }
    Handle thread(CreateRemoteThread(game, nullptr, 0, load, remote, 0, nullptr));
    if (!thread) {
        VirtualFreeEx(game, remote, 0, MEM_RELEASE);
        return Fail("Windows or your antivirus blocked loading the mod.");
    }
    if (WaitForSingleObject(thread.h, 20000) != WAIT_OBJECT_0)
        return Fail("Peggle did not respond in time. Restart Peggle before trying again.");
    DWORD module = 0;
    GetExitCodeThread(thread.h, &module);
    VirtualFreeEx(game, remote, 0, MEM_RELEASE);
    if (WaitForSingleObject(game, 0) == WAIT_OBJECT_0) return Fail("Peggle closed while the mod was loading.");
    if (!module) {
        printf("\nPeggle could not load %ls. Your antivirus may have blocked it.\n", mod.dll);
        return 1;
    }

    HANDLE waits[] = {ready.h, failed.h, game};
    switch (WaitForMultipleObjects(3, waits, FALSE, 15000)) {
    case WAIT_OBJECT_0:
        printf("The %s is loaded. %s\n", mod.name, mod.hint);
        return 0;
    case WAIT_OBJECT_0 + 1:
        printf("\nThe %s could not start, so it turned itself off. Peggle still works normally.\n"
               "The reason is in %s, next to this launcher.\n", mod.name, mod.log);
        return 1;
    case WAIT_OBJECT_0 + 2:
        printf("\nPeggle closed while the %s was starting. See %s, next to this launcher.\n", mod.name, mod.log);
        return 1;
    default:
        printf("\nThe %s was loaded but did not report back. See %s, next to this launcher.\n", mod.name, mod.log);
        return 1;
    }
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    DWORD pid = 0;
    bool checkOnly = false, bad = false;
    for (int i = 1; i < argc; ++i) {
        if (wcscmp(argv[i], L"--check") == 0) checkOnly = true;
        else if (wcscmp(argv[i], L"--pid") == 0 && i + 1 < argc) {
            wchar_t* end = nullptr;
            pid = wcstoul(argv[++i], &end, 10);
            if (!pid || *end) bad = true;
        } else bad = true;
    }
    int result;
    if (bad) {
        printf("Usage: PeggleLauncher.exe [--check] [--pid NUMBER]\n"
               "  --check  only test whether this copy of Peggle is supported\n"
               "  --pid    use this copy when several are running\n");
        result = 2;
    } else {
        result = Run(pid, checkOnly);
    }
    // Keep the window open when started by double-click.
    DWORD owners[2];
    if (GetConsoleProcessList(owners, 2) == 1) {
        if (result == 0) { printf("\nThis window closes by itself.\n"); Sleep(5000); }
        else { printf("\nPress Enter to close."); (void)getchar(); }
    }
    return result;
}

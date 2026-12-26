// Loads the mod that sits next to it (PegglePvP.dll) into a copy of Peggle Deluxe 1.01 that the player has already started. It
// never opens or changes any game file.
// What it says goes into PeggleLauncher.log next to it as well, with a few facts about
// Windows, the screen and the game, so that a player far away can send the reason of a
// failure. Never a path, a name or an address: those could identify the player.
// It asks Windows for nothing more than it needs to load the mod, and never for
// administrator rights.
#include "../src/pvp.h" // the version

#include <windows.h>
#include <shellapi.h>
#include <sddl.h>
#include <tlhelp32.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <share.h>
#include <string>
#include <vector>

static_assert(sizeof(void*) == 4, "The launcher must be 32-bit, like the game.");

namespace {

constexpr wchar_t kGameExe[] = L"popcapgame1.exe";

// The DLL signals the event Local\\<tag>-<pid>-ready or -failed when it has started.
struct Mod {
    const wchar_t* dll;
    const wchar_t* tag;
    const char* name;
    const char* hint;
    const char* log;
};
const Mod kMods[] = {
    {L"PegglePvP.dll", L"PegglePvP", "multiplayer mod", "Press F8 in Peggle to open its menu.", "PegglePvP.log"},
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

struct TitleSearch { DWORD pid; bool anyPeggle; bool match; HWND window; };

BOOL CALLBACK CheckWindow(HWND w, LPARAM p) {
    auto& s = *reinterpret_cast<TitleSearch*>(p);
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid != s.pid || !IsWindowVisible(w)) return TRUE;
    wchar_t title[128] = L"";
    GetWindowTextW(w, title, 128);
    if (wcsncmp(title, L"Peggle", 6) == 0) s.anyPeggle = true;
    if (wcsncmp(title, kTitle, wcslen(kTitle)) == 0) { s.match = true; s.window = w; }
    return !s.match;
}

// Returns 1 loaded, 0 not loaded, -1 could not tell. `from` gets the file it was loaded from.
int IsLoaded(DWORD pid, const wchar_t* dll, std::wstring* from = nullptr) {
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
            if (_wcsicmp(m.szModule, dll) != 0) continue;
            if (from) *from = m.szExePath;
            return 1;
        } while (Module32NextW(snap.h, &m));
        return 0;
    }
    return -1;
}

// Are these two names for one file? Windows may spell a path in several ways, so the files
// themselves are compared where both can be opened.
bool SameFile(const std::wstring& a, const std::wstring& b) {
    if (_wcsicmp(a.c_str(), b.c_str()) == 0) return true;
    BY_HANDLE_FILE_INFORMATION ia{}, ib{};
    const auto look = [](const std::wstring& path, BY_HANDLE_FILE_INFORMATION& info) {
        Handle file(CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        return file && GetFileInformationByHandle(file.h, &info);
    };
    return look(a, ia) && look(b, ib) && ia.dwVolumeSerialNumber == ib.dwVolumeSerialNumber &&
           ia.nFileIndexHigh == ib.nFileIndexHigh && ia.nFileIndexLow == ib.nFileIndexLow;
}

// A mod of that name is in the game already. Ours, or one from another folder: mostly an older zip
// whose Peggle is still open. The player would not know.
std::string LoadedText(const char* name, const char* hint, bool ours, unsigned version) {
    if (ours)
        return std::string("The ") + name + " is already loaded in this game. " + hint +
               "\nTo load the mods again or add another one, restart Peggle first.";
    return std::string("This Peggle already has a ") + name + " from ANOTHER folder in it, probably an older version.\n"
           "This folder has version " + std::to_string(version) + ". Close Peggle, then start this PeggleLauncher again.\n"
           "The version in use is written at the bottom of the menu that F8 opens.";
}

// The first place where the game's code is not that of version 1.01, or 0 if it all is.
DWORD FirstDifference(HANDLE process) {
    for (const auto& s : kSignatures) {
        BYTE got[sizeof(s.bytes)];
        SIZE_T n = 0;
        if (!ReadProcessMemory(process, reinterpret_cast<const void*>(static_cast<ULONG_PTR>(s.address)),
                               got, sizeof(got), &n) || n != sizeof(got) ||
            memcmp(got, s.bytes, sizeof(got)) != 0)
            return s.address;
    }
    return 0;
}

// A program of the game's name runs and shows no Peggle. After a crash it can stay behind unseen,
// and then Peggle cannot be started again either: it allows one copy only.
constexpr char kNoWindow[] =
    "Peggle is running, but its window did not appear. If you cannot see Peggle anywhere, it is stuck\n"
    "from an earlier time: restart your PC, then start PeggleLauncher again. Nothing was changed.";

// True once Peggle shows its loading screen (0x7C8), the main menu or a level. Loading the mod
// before that has not been tested. The mod shortens the loading screen, so every second counts.
bool ScreenIsOpen(HANDLE process) {
    auto read = [process](DWORD address) {
        DWORD value = 0;
        SIZE_T n = 0;
        return ReadProcessMemory(process, reinterpret_cast<const void*>(static_cast<ULONG_PTR>(address)),
                                 &value, sizeof(value), &n) && n == sizeof(value) ? value : 0;
    };
    const DWORD app = read(0x687394);
    return app && (read(app + 0x7CC) || read(app + 0x7B8) || read(app + 0x7C8));
}

// ------------------------------------------------------------- the mod's file
enum class Dll {
    Good,
    Missing,
    Blocked,    // it is there, but Windows does not let us read it: mostly a security program
    Damaged,    // not a whole 32-bit DLL: cut off while downloading or extracting
    TooLong,    // Windows loads no DLL from a path of 260 letters or more
};
struct DllCheck { Dll is; DWORD error; };

// All of a 32-bit DLL is there, to the end of its last section.
bool WholeX86Dll(const std::vector<BYTE>& bytes) {
    const size_t size = bytes.size();
    IMAGE_DOS_HEADER dos;
    if (size < sizeof dos) return false;
    memcpy(&dos, bytes.data(), sizeof dos);
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0) return false;
    const size_t pe = static_cast<size_t>(dos.e_lfanew);
    DWORD signature;
    IMAGE_FILE_HEADER file;
    if (pe > size || size - pe < sizeof signature + sizeof file) return false;
    memcpy(&signature, bytes.data() + pe, sizeof signature);
    memcpy(&file, bytes.data() + pe + sizeof signature, sizeof file);
    if (signature != IMAGE_NT_SIGNATURE || file.Machine != IMAGE_FILE_MACHINE_I386 ||
        !(file.Characteristics & IMAGE_FILE_DLL) || !file.NumberOfSections) return false;
    const size_t table = pe + sizeof signature + sizeof file + file.SizeOfOptionalHeader;
    if (table > size || (size - table) / sizeof(IMAGE_SECTION_HEADER) < file.NumberOfSections) return false;
    for (WORD i = 0; i < file.NumberOfSections; ++i) {
        IMAGE_SECTION_HEADER section;
        memcpy(&section, bytes.data() + table + i * sizeof section, sizeof section);
        if (static_cast<unsigned long long>(section.PointerToRawData) + section.SizeOfRawData > size) return false;
    }
    return true;
}

// Reads the whole file, as Peggle will have to: a security program may let us see that it is
// there and still refuse to hand it out.
DllCheck CheckDll(const std::wstring& path) {
    if (path.size() >= MAX_PATH) return {Dll::TooLong, 0};
    Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) {
        const DWORD error = GetLastError();
        return {error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? Dll::Missing : Dll::Blocked, error};
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.h, &size)) return {Dll::Blocked, GetLastError()};
    if (size.QuadPart > 64 * 1024 * 1024) return {Dll::Damaged, 0};
    std::vector<BYTE> bytes(static_cast<size_t>(size.QuadPart));
    for (size_t at = 0; at < bytes.size();) {
        DWORD got = 0;
        if (!ReadFile(file.h, bytes.data() + at, static_cast<DWORD>(bytes.size() - at), &got, nullptr))
            return {Dll::Blocked, GetLastError()};
        if (!got) return {Dll::Damaged, 0};
        at += got;
    }
    return {WholeX86Dll(bytes) ? Dll::Good : Dll::Damaged, 0};
}

// What the player can do about it. Never to switch a security program off.
constexpr char kAskFriend[] = "Do not switch your protection off. Look at what it reported and tell your friend.";
std::string DllText(Dll is, const wchar_t* dll) {
    std::string name;                                   // our own file names: plain letters
    for (; *dll; ++dll) name += static_cast<char>(*dll);
    switch (is) {
    case Dll::Missing:
        return name + " is not next to this launcher.\n"
               "If you started the launcher from inside the zip: extract the whole zip first (right-click it,\n"
               "Extract All) and start PeggleLauncher from the new folder.\n"
               "If you did extract it, a security program may have removed the file. " + kAskFriend;
    case Dll::Blocked:
        return "Windows does not let this launcher read " + name + ". A security program may be holding it back.\n" + kAskFriend;
    case Dll::Damaged:
        return name + " is not complete. Download the zip again and extract all of it into a new folder.";
    case Dll::TooLong:
        return "This folder lies too deep: Windows cannot load the mod from such a long path.\n"
               "Move the whole folder, for example straight into Downloads, and start PeggleLauncher from there.";
    case Dll::Good:
        break;
    }
    return "";
}

std::wstring OwnFolder() {
    std::vector<wchar_t> buf(32768);
    const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    std::wstring p(buf.data(), n);
    return p.substr(0, p.find_last_of(L"\\/") + 1);
}

// ------------------------------------------------------------- the log
FILE* g_log = nullptr;          // none if the folder cannot be written to
constexpr long kLogLimit = 64 * 1024;

void Write(bool screen, const char* format, va_list args) {
    char text[1024];
    vsnprintf(text, sizeof text, format, args);
    if (screen) fputs(text, stdout);
    if (!g_log) return;
    fputs(text, g_log);
    fflush(g_log);
}
// On the screen and in the log.
void Say(const char* format, ...) {
    va_list args;
    va_start(args, format);
    Write(true, format, args);
    va_end(args);
}
// Only in the log, one line: what helps to find a fault but would confuse the player.
void Note(const char* format, ...) {
    if (!g_log) return;
    fputs("  [", g_log);
    va_list args;
    va_start(args, format);
    Write(false, format, args);
    va_end(args);
    fputs("]\n", g_log);
    fflush(g_log);
}

// Every start adds to the same file, so that earlier tries are still there. Starts anew when it is long.
bool OpenLog(const std::wstring& folder) {
    const std::wstring path = folder + L"PeggleLauncher.log";
    WIN32_FILE_ATTRIBUTE_DATA is{};
    const bool longOne = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &is) &&
                         (is.nFileSizeHigh || is.nFileSizeLow > static_cast<DWORD>(kLogLimit));
    g_log = _wfsopen(path.c_str(), longOne ? L"w" : L"a", _SH_DENYNO);
    if (!g_log) return false;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(g_log, "---- %02u:%02u:%02u ----\n", t.wHour, t.wMinute, t.wSecond);
    return true;
}
// Without its folder to write in, the mod plays as always but keeps no log, no recordings and no
// settings, and nobody could find out later why something went wrong.
constexpr char kCannotWrite[] =
    "Note: nothing can be written into this folder. The mod works, but it cannot keep its log there,\n"
    "so if something goes wrong nobody can find out why. Better: close Peggle, move the whole folder\n"
    "to another place, for example Downloads, and start PeggleLauncher from there.";

void CloseLog() {
    if (g_log) fclose(g_log);
    g_log = nullptr;
}

DWORD ReadGame(HANDLE process, DWORD address, SIZE_T size = 4) {
    DWORD value = 0;
    SIZE_T n = 0;
    return address && ReadProcessMemory(process, reinterpret_cast<const void*>(static_cast<ULONG_PTR>(address)),
                                        &value, size, &n) && n == size ? value : 0;
}

// Does this launcher run as administrator? 1 yes, 0 no, -1 unknown. Only read, and only about itself.
int Elevated() {
    HANDLE raw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw)) return -1;
    Handle token(raw);
    TOKEN_ELEVATION e{};
    DWORD n = 0;
    return GetTokenInformation(token.h, TokenElevation, &e, sizeof e, &n) ? (e.TokenIsElevated ? 1 : 0) : -1;
}
const char* YesNo(int v) { return v > 0 ? "yes" : v == 0 ? "no" : "unknown"; }

// Windows, and the screens as they really are: without this Windows tells an old program
// like this one made-up sizes on a screen with enlarged text.
void NotePc() {
    if (!g_log) return;
    RTL_OSVERSIONINFOW v{};
    v.dwOSVersionInfoSize = sizeof v;
    using GetVersionFn = LONG(WINAPI*)(RTL_OSVERSIONINFOW*);
    const auto get = reinterpret_cast<GetVersionFn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")));
    if (get && get(&v) == 0) Note("Windows %lu.%lu build %lu", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber);
    SetProcessDPIAware();
    using GetDpiFn = UINT(WINAPI*)();
    const auto dpi = reinterpret_cast<GetDpiFn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForSystem")));
    Note("screens %d, the main one %dx%d, size of text %u%%", GetSystemMetrics(SM_CMONITORS),
         GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), dpi ? dpi() * 100 / 96 : 0);
    Note("launcher as administrator: %s", YesNo(Elevated()));
}

// How Peggle shows its picture. The offsets are those of version 1.01, so only after that was checked.
void NoteGame(HANDLE game, HWND window) {
    if (!g_log) return;
    const DWORD app = ReadGame(game, 0x687394);
    const DWORD display = ReadGame(game, app ? app + 0x36C : 0);
    RECT r{};
    if (window) GetClientRect(window, &r);
    Note("Peggle in a window: %lu, 3D: %s, picture %ldx%ld", ReadGame(game, app ? app + 0x344 : 0, 1),
         display ? (ReadGame(game, display + 0x38, 1) ? "on" : "off") : "unknown", r.right, r.bottom);
}

int Fail(const char* text) {
    Say("\n%s\n", text);
    return 1;
}
// The same, with Windows' number for the reason in the log.
int Fail(const char* text, DWORD error) {
    Note("Windows error %lu", error);
    return Fail(text);
}

int LoadMod(HANDLE game, DWORD pid, const Mod& mod, const std::wstring& dll);

// One of the two signals of a mod. Peggle has to be able to set it, also when it has fewer rights
// than this launcher: of what a program "run as administrator" makes, Windows lets only
// administrators change anything unless told otherwise, and Peggle normally is none. Then the mod
// started and could not say so. So: the system, administrators and the maker may do everything,
// and any program of a signed-in user may set and watch the signal. The name is known in this
// Windows session only.
constexpr wchar_t kSignalRights[] = L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;OW)(A;;0x100003;;;AU)";
HANDLE MakeSignal(const std::wstring& name) {
    SECURITY_ATTRIBUTES rights{sizeof rights, nullptr, FALSE};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(kSignalRights, SDDL_REVISION_1, &rights.lpSecurityDescriptor, nullptr))
        rights.lpSecurityDescriptor = nullptr;      // then as before
    const HANDLE made = CreateEventW(rights.lpSecurityDescriptor ? &rights : nullptr, TRUE, FALSE, name.c_str());
    const DWORD error = GetLastError();
    if (rights.lpSecurityDescriptor) LocalFree(rights.lpSecurityDescriptor);
    SetLastError(error);
    return made;
}

int Run(DWORD pid, bool checkOnly) {
    const bool picked = pid != 0;
    const std::wstring folder = OwnFolder();
    std::vector<const Mod*> mods;
    for (const Mod& m : kMods) {
        const DllCheck file = CheckDll(folder + m.dll);
        if (file.is == Dll::Missing) continue;
        if (!checkOnly && file.is != Dll::Good) {
            Note("%ls: state %d, Windows error %lu", m.dll, static_cast<int>(file.is), file.error);
            Say("\n%s\nNothing was loaded.\n", DllText(file.is, m.dll).c_str());
            return 1;
        }
        mods.push_back(&m);
    }
    if (!checkOnly && mods.empty())
        return Fail((DllText(Dll::Missing, kMods[0].dll) + "\nNothing was loaded.").c_str());

    if (!pid) {
        auto games = FindGames();
        if (games.empty()) {
            // Steam starts its own copy; the launcher never runs a game file itself.
            const auto opened = reinterpret_cast<INT_PTR>(
                checkOnly ? nullptr : ShellExecuteW(nullptr, L"open", L"steam://rungameid/3480", nullptr, nullptr, SW_SHOWNORMAL));
            Note("Peggle was not running; asking Steam gave %d", static_cast<int>(opened));
            Say(opened > 32 ? "Starting Peggle Deluxe through Steam. This can take a moment...\n"
                               : "Start Peggle Deluxe from Steam. Waiting for it (Ctrl+C to cancel)...\n");
            for (int i = 0; games.empty(); ++i) {
                if (i == 300 && opened > 32)
                    Say("Still waiting. If Steam is asking something, answer it, or start Peggle yourself.\n");
                Sleep(100);
                games = FindGames();
            }
        }
        Note("copies of the game's program running: %u", static_cast<unsigned>(games.size()));
        if (games.size() > 1) {
            Say("\nMore than one copy of Peggle is running. Close the extras, or pick one:\n");
            for (DWORD g : games) Say("  PeggleLauncher.exe --pid %lu\n", g);
            return 1;
        }
        pid = games[0];
    }

    const DWORD access = PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE |
        (checkOnly ? 0 : PROCESS_CREATE_THREAD | PROCESS_VM_OPERATION | PROCESS_VM_WRITE);
    Handle game(OpenProcess(access, FALSE, pid));
    if (!game) {
        const DWORD error = GetLastError();
        return Fail(error == ERROR_ACCESS_DENIED
            ? "Windows blocked access to Peggle. If Peggle runs as administrator, run this launcher as administrator too."
            : "Peggle closed, or that process does not exist.", error);
    }

    // The window can take a moment to appear after the process starts.
    Say("Found Peggle. Checking its version...\n");
    TitleSearch search{pid, false, false, nullptr};
    for (int i = 0; i < 600; ++i) {
        search = {pid, false, false, nullptr};
        EnumWindows(CheckWindow, reinterpret_cast<LPARAM>(&search));
        if (search.match || search.anyPeggle) break;
        if (WaitForSingleObject(game.h, 100) == WAIT_OBJECT_0) return Fail("Peggle closed before the mod was loaded.");
    }
    if (!search.match)
        return Fail(search.anyPeggle    // the title is not logged: it could be anything
            ? "This is not Peggle Deluxe 1.01, the only version the mod supports. Nothing was changed."
            : kNoWindow);

    for (const Mod& m : kMods) {
        std::wstring from;
        const int loaded = IsLoaded(pid, m.dll, &from);
        if (loaded < 0) return Fail("Could not check whether a mod is already loaded. Nothing was changed.", GetLastError());
        if (loaded == 1) {
            const bool ours = SameFile(from, folder + m.dll);
            Note("%ls is loaded already, from %s", m.dll, ours ? "this folder" : "another folder");
            Say("\n%s\n", LoadedText(m.name, m.hint, ours, pvp::kModVersion).c_str());
            return 1;
        }
    }

    if (const DWORD different = FirstDifference(game.h)) {
        Note("the game's code differs at %lX", different);
        return Fail("The game's code is different from what the mod expects. It may be another version, or another\n"
                    "mod may be loaded. Restart Peggle without other mods and try again. Nothing was changed.");
    }
    if (checkOnly) {
        NoteGame(game.h, search.window);
        Say("This copy of Peggle is supported. Check only: nothing was loaded.\n");
        return 0;
    }

    if (!picked && !ScreenIsOpen(game.h)) {
        Say("Waiting for Peggle's loading screen...\n");
        while (!ScreenIsOpen(game.h))
            if (WaitForSingleObject(game.h, 100) == WAIT_OBJECT_0) return Fail("Peggle closed before the mod was loaded.");
        Sleep(1000);
    }

    NoteGame(game.h, search.window);    // now, not earlier: Peggle sets its picture up while it starts
    // The version was checked before anything was loaded: the first mod changes the
    // code that the signatures look at.
    int result = 0;
    for (const Mod* m : mods) {
        Say("Loading the %s...\n", m->name);
        if (LoadMod(game.h, pid, *m, folder + m->dll) != 0) result = 1;
        if (WaitForSingleObject(game.h, 0) == WAIT_OBJECT_0) return 1;
    }
    return result;
}

int LoadMod(HANDLE game, DWORD pid, const Mod& mod, const std::wstring& dll) {
    // The DLL sets one of these when it has finished starting up.
    const std::wstring tag = std::wstring(L"Local\\") + mod.tag + L"-" + std::to_wstring(pid);
    Handle ready(MakeSignal(tag + L"-ready"));
    Handle failed(MakeSignal(tag + L"-failed"));
    if (!ready || !failed) return Fail("Could not prepare the mod. It was not loaded.", GetLastError());

    // kernel32 has the same address in every 32-bit process until Windows restarts.
    auto load = reinterpret_cast<LPTHREAD_START_ROUTINE>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW")));
    const SIZE_T bytes = (dll.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(game, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!load || !remote) return Fail("Could not reserve memory in Peggle. The mod was not loaded.", GetLastError());
    if (!WriteProcessMemory(game, remote, dll.c_str(), bytes, nullptr)) {
        const DWORD error = GetLastError();
        VirtualFreeEx(game, remote, 0, MEM_RELEASE);
        return Fail("Could not write to Peggle's memory. The mod was not loaded.", error);
    }
    Handle thread(CreateRemoteThread(game, nullptr, 0, load, remote, 0, nullptr));
    if (!thread) {
        const DWORD error = GetLastError();
        VirtualFreeEx(game, remote, 0, MEM_RELEASE);
        return Fail((std::string("Windows or a security program did not let the launcher add the mod to Peggle.\n") + kAskFriend).c_str(), error);
    }
    if (WaitForSingleObject(thread.h, 20000) != WAIT_OBJECT_0) {
        Note("Peggle had not finished loading the file after 20 seconds");
        return Fail("Peggle did not respond in time. Restart Peggle before trying again.");
    }
    DWORD module = 0;
    GetExitCodeThread(thread.h, &module);
    VirtualFreeEx(game, remote, 0, MEM_RELEASE);
    if (WaitForSingleObject(game, 0) == WAIT_OBJECT_0) return Fail("Peggle closed while the mod was loading.");
    if (!module) {
        // Windows does not tell us why. The file was good a moment ago: look at it again.
        const DllCheck file = CheckDll(dll);
        Note("Peggle loaded nothing; the file now: state %d, Windows error %lu", static_cast<int>(file.is), file.error);
        if (file.is != Dll::Good) Say("\nPeggle could not load the %s.\n%s\n", mod.name, DllText(file.is, mod.dll).c_str());
        else Say("\nPeggle could not load %ls. A security program may have stopped it.\n%s\n", mod.dll, kAskFriend);
        return 1;
    }

    HANDLE waits[] = {ready.h, failed.h, game};
    switch (WaitForMultipleObjects(3, waits, FALSE, 15000)) {
    case WAIT_OBJECT_0:
        Say("The %s is loaded. %s\n", mod.name, mod.hint);
        return 0;
    case WAIT_OBJECT_0 + 1:
        Say("\nThe %s could not start, so it turned itself off. Peggle still works normally.\n"
               "The reason is in %s, next to this launcher.\n", mod.name, mod.log);
        return 1;
    case WAIT_OBJECT_0 + 2:
        Say("\nPeggle closed while the %s was starting. See %s, next to this launcher.\n", mod.name, mod.log);
        return 1;
    default:
        Note("neither answer within 15 seconds");
        Say("\nThe %s was loaded but did not report back. See %s, next to this launcher.\n", mod.name, mod.log);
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
    const bool canWrite = OpenLog(OwnFolder());
    int result;
    if (bad) {
        Say("Usage: PeggleLauncher.exe [--check] [--pid NUMBER]\n"
               "  --check  only test whether this copy of Peggle is supported\n"
               "  --pid    use this copy when several are running\n");
        result = 2;
    } else {
        Say("Peggle multiplayer mod, version %u. Both players need this version.\n", pvp::kModVersion);
        NotePc();
        result = Run(pid, checkOnly);
    }
    Note("ended with %d", result);
    CloseLog();
    const bool warn = !canWrite && !bad && !checkOnly;
    if (warn) printf("\n%s\n", kCannotWrite);
    // Keep the window open when started by double-click.
    DWORD owners[2];
    if (GetConsoleProcessList(owners, 2) == 1) {
        if (result == 0 && !warn) { printf("\nThis window closes by itself.\n"); Sleep(5000); }
        else { printf("\nPress Enter to close."); (void)getchar(); }
    }
    return result;
}

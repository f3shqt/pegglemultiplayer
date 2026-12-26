// Tests the parts of the launcher that need no game. It never looks for Peggle, never starts
// anything and never loads a mod: Run and LoadMod are not called here.
#define wmain LauncherMain
#include "../launcher/launcher.cpp"

static int g_failed = 0;
#define CHECK(c) ((c) ? void() : (++g_failed, void(printf("FAILED line %d: %s\n", __LINE__, #c))))

static std::wstring g_folder;   // made new for this run, with a space and letters that are not English
static std::wstring g_here;     // where the test runs: the folder of the build, if ctest started it

static std::string Read(const std::wstring& path) {
    std::string s;
    FILE* f = _wfsopen(path.c_str(), L"rb", _SH_DENYNO);
    if (!f) return s;
    for (int c; (c = fgetc(f)) != EOF;) if (c != '\r') s += static_cast<char>(c);     // as Notepad shows it
    fclose(f);
    return s;
}
static bool Has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
static size_t Count(const std::string& s, const char* part) {
    size_t n = 0;
    for (size_t at = s.find(part); at != std::string::npos; at = s.find(part, at + 1)) ++n;
    return n;
}
// Nothing that says who the player is or where the folder lies.
static bool Private(const std::string& log) {
    if (Has(log, "\\") || Has(log, ":/") || Has(log, "@") || Has(log, "test launcher") || Has(log, "Users")) return true;
    for (const wchar_t* name : {L"USERNAME", L"COMPUTERNAME"}) {
        wchar_t wide[256];
        const DWORD n = GetEnvironmentVariableW(name, wide, 256);
        std::string value;
        for (DWORD i = 0; i < n && i < 256; ++i) value += static_cast<char>(wide[i]);
        if (value.size() >= 4 && Has(log, value.c_str())) return true;
    }
    return false;
}

static void TestLog() {
    const std::wstring log = g_folder + L"PeggleLauncher.log";
    CHECK(OpenLog(g_folder));
    Say("Found Peggle, version %u.\n", 104u);
    Note("Windows error %lu", 5ul);
    NotePc();
    NoteGame(GetCurrentProcess(), nullptr);         // this program is not Peggle: unknown, and no harm
    CHECK(Fail("Nothing was changed.", 225) == 1);
    CloseLog();
    std::string text = Read(log);
    CHECK(Has(text, "Found Peggle, version 104.\n") && Has(text, "  [Windows error 5]\n") && Has(text, "  [Windows error 225]\n"));
    CHECK(Has(text, "\nNothing was changed.\n"));
    CHECK(Has(text, "  [Windows ") && Has(text, " build ") && Has(text, "  [screens ") && Has(text, "launcher as administrator: "));
    CHECK(Has(text, "3D: unknown") && Has(text, "  [Peggle in a window: 0, "));
    CHECK(text.rfind("---- ", 0) == 0 && Count(text, "---- ") == 1);
    CHECK(!Private(text));
    const int elevated = Elevated();
    CHECK(elevated == 0 || elevated == 1);

    CHECK(OpenLog(g_folder));                       // the next start: the first one is still there
    Say("second\n");
    CloseLog();
    text = Read(log);
    CHECK(Count(text, "---- ") == 2 && Has(text, "Found Peggle") && Has(text, "second\n"));

    FILE* f = _wfsopen(log.c_str(), L"ab", _SH_DENYNO);         // grown long: starts anew
    CHECK(f != nullptr);
    if (f) { for (long i = 0; i <= kLogLimit; ++i) fputc('x', f); fclose(f); }
    CHECK(OpenLog(g_folder));
    Say("third\n");
    CloseLog();
    text = Read(log);
    CHECK(text.size() < 100 && Has(text, "third\n") && !Has(text, "second"));

    CHECK(!OpenLog(g_folder + L"not there\\"));     // a folder that cannot be written to: no log, and no harm
    Say("");
    Note("nothing");
    CHECK(Fail("", 1) == 1);
    CloseLog();
}

static void WriteFileOf(const std::wstring& path, const std::vector<BYTE>& bytes) {
    FILE* f = _wfsopen(path.c_str(), L"wb", _SH_DENYNO);
    CHECK(f != nullptr);
    if (!f) return;
    if (!bytes.empty()) fwrite(bytes.data(), 1, bytes.size(), f);
    fclose(f);
}

// The smallest file that is a whole 32-bit DLL for our check: headers and one section of 512 bytes.
static std::vector<BYTE> SmallDll() {
    std::vector<BYTE> b(0x400);
    IMAGE_DOS_HEADER dos{};
    dos.e_magic = IMAGE_DOS_SIGNATURE;
    dos.e_lfanew = 0x80;
    memcpy(b.data(), &dos, sizeof dos);
    const DWORD signature = IMAGE_NT_SIGNATURE;
    memcpy(b.data() + 0x80, &signature, 4);
    IMAGE_FILE_HEADER file{};
    file.Machine = IMAGE_FILE_MACHINE_I386;
    file.NumberOfSections = 1;
    file.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER32);
    file.Characteristics = IMAGE_FILE_DLL | IMAGE_FILE_EXECUTABLE_IMAGE;
    memcpy(b.data() + 0x84, &file, sizeof file);
    IMAGE_SECTION_HEADER section{};
    section.PointerToRawData = 0x200;
    section.SizeOfRawData = 0x200;
    memcpy(b.data() + 0x84 + sizeof file + sizeof(IMAGE_OPTIONAL_HEADER32), &section, sizeof section);
    return b;
}

static void TestDll() {
    const std::wstring dll = g_folder + L"PegglePvP.dll";
    CHECK(CheckDll(dll).is == Dll::Missing);
    const std::vector<BYTE> good = SmallDll();
    CHECK(WholeX86Dll(good));
    WriteFileOf(dll, good);
    CHECK(CheckDll(dll).is == Dll::Good);           // in a folder with a space and other alphabets

    std::vector<BYTE> bad = good;
    bad.resize(good.size() - 1);                    // the download stopped one byte short
    WriteFileOf(dll, bad);
    CHECK(CheckDll(dll).is == Dll::Damaged);
    for (size_t cut : {size_t(0), size_t(1), size_t(0x40), size_t(0x84), size_t(0x90), size_t(0x180), size_t(0x200)}) {
        bad = good;
        bad.resize(cut);
        CHECK(!WholeX86Dll(bad));
    }
    bad = good; bad[0x84] = 0x64; bad[0x85] = 0x86; CHECK(!WholeX86Dll(bad));      // 64-bit
    bad = good; bad[0x84 + 19] = 0; CHECK(!WholeX86Dll(bad));                      // a program, not a DLL
    bad = good; bad[0x3C] = 0xFF; bad[0x3D] = 0xFF; bad[0x3E] = 0xFF; bad[0x3F] = 0x7F; CHECK(!WholeX86Dll(bad));
    bad = good; bad[0x3F] = 0x80; CHECK(!WholeX86Dll(bad));                        // headers before the file
    WriteFileOf(dll, std::vector<BYTE>{'P', 'K', 3, 4});
    CHECK(CheckDll(dll).is == Dll::Damaged);

    // Someone else holds the file and shares nothing, as a security program may while it looks at it.
    WriteFileOf(dll, good);
    HANDLE held = CreateFileW(dll.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    const DllCheck blocked = CheckDll(dll);
    CHECK(blocked.is == Dll::Blocked && blocked.error == ERROR_SHARING_VIOLATION);
    CloseHandle(held);
    CHECK(CheckDll(dll).is == Dll::Good);
    const DllCheck folder = CheckDll(g_folder.substr(0, g_folder.size() - 1));     // a folder of that name
    CHECK(folder.is == Dll::Blocked && folder.error == ERROR_ACCESS_DENIED);

    CHECK(CheckDll(g_folder + std::wstring(MAX_PATH, L'a') + L".dll").is == Dll::TooLong);
    std::wstring longest = g_folder;                // 259 letters still load, 260 do not
    longest.resize(MAX_PATH - 1, L'b');
    CHECK(CheckDll(longest).is == Dll::Missing && CheckDll(longest + L"b").is == Dll::TooLong);

    // Our own program is whole, but no DLL. The real mod, if it was built next to this test, is good.
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    CHECK(CheckDll(self).is == Dll::Damaged);
    const std::wstring real = g_here + L"\\duel\\Release\\PegglePvP.dll";
    const Dll built = CheckDll(real).is;
    printf("the built mod: %s\n", built == Dll::Missing ? "not there, not checked" : built == Dll::Good ? "good" : "REFUSED");
    CHECK(built == Dll::Missing || built == Dll::Good);

    for (Dll is : {Dll::Missing, Dll::Blocked, Dll::Damaged, Dll::TooLong}) {
        const std::string text = DllText(is, L"PegglePvP.dll");
        CHECK(!text.empty() && text.size() < 500 && !Has(text, "antivirus off") && !Has(text, "disable"));
        CHECK((is == Dll::Missing || is == Dll::Blocked) == Has(text, "Do not switch your protection off"));
    }
    CHECK(Has(DllText(Dll::Missing, L"PegglePvP.dll"), "Extract All") && DllText(Dll::Good, L"PegglePvP.dll").empty());
    DeleteFileW(dll.c_str());
}

// A mod that is in the game already: the one next to us, or another copy, as left by an older zip.
static void TestLoaded() {
    const std::wstring ours = g_folder + L"PegglePvP.dll", old = g_folder + L"old\\", theirs = old + L"PegglePvP.dll";
    CHECK(CreateDirectoryW(old.c_str(), nullptr));
    WriteFileOf(ours, SmallDll());
    WriteFileOf(theirs, SmallDll());                // the same bytes and the same name, and still another file
    std::wstring upper = ours, around = old + L"..\\PegglePvP.dll";
    for (wchar_t& c : upper) c = static_cast<wchar_t>(towupper(c));
    CHECK(SameFile(ours, ours) && SameFile(ours, upper) && SameFile(ours, around));
    CHECK(!SameFile(ours, theirs) && !SameFile(theirs, ours));
    CHECK(!SameFile(ours, g_folder + L"gone.dll") && SameFile(g_folder + L"gone.dll", g_folder + L"GONE.DLL"));
    wchar_t brief[MAX_PATH];                        // the short name that old programs see, where the disk keeps one
    if (GetShortPathNameW(ours.c_str(), brief, MAX_PATH) && _wcsicmp(brief, ours.c_str()) != 0) CHECK(SameFile(ours, brief));
    DeleteFileW(ours.c_str());
    DeleteFileW(theirs.c_str());
    CHECK(RemoveDirectoryW(old.c_str()));

    // What Windows tells of a module that is loaded: this test itself has kernel32.dll, and no mod.
    std::wstring from;
    CHECK(IsLoaded(GetCurrentProcessId(), L"KERNEL32.DLL", &from) == 1 && from.size() > 12);
    wchar_t real[MAX_PATH];
    GetModuleFileNameW(GetModuleHandleW(L"kernel32.dll"), real, MAX_PATH);
    CHECK(SameFile(from, real));
    CHECK(IsLoaded(GetCurrentProcessId(), L"PegglePvP.dll", &from) == 0);

    const std::string same = LoadedText("multiplayer mod", "Press F8 in Peggle to open its menu.", true, 105);
    const std::string other = LoadedText("multiplayer mod", "Press F8 in Peggle to open its menu.", false, 105);
    CHECK(Has(same, "already loaded in this game") && Has(same, "Press F8") && !Has(same, "ANOTHER"));
    CHECK(Has(other, "ANOTHER folder") && Has(other, "older version") && Has(other, "version 105") && Has(other, "Close Peggle"));
    CHECK(!Has(other, "already loaded in this game"));
}

// ------------------------------------------------------------- the mod's signals
constexpr DWORD kQueryState = 1;     // EVENT_QUERY_STATE, which the headers for programs do not have
// May a program with this token set a signal that has these rights and this owner? Windows itself decides.
static bool MaySet(HANDLE token, PSID owner, PACL rights) {
    SECURITY_DESCRIPTOR sd;
    InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorOwner(&sd, owner, FALSE);
    SetSecurityDescriptorGroup(&sd, owner, FALSE);
    SetSecurityDescriptorDacl(&sd, TRUE, rights, FALSE);
    GENERIC_MAPPING map = {STANDARD_RIGHTS_READ | kQueryState, STANDARD_RIGHTS_WRITE | EVENT_MODIFY_STATE,
                           STANDARD_RIGHTS_EXECUTE | SYNCHRONIZE, EVENT_ALL_ACCESS};
    PRIVILEGE_SET used;
    DWORD size = sizeof used, granted = 0;
    BOOL yes = FALSE;
    if (!AccessCheck(&sd, token, EVENT_MODIFY_STATE, &map, &used, &size, &granted, &yes)) {
        CHECK(!"AccessCheck");
        return false;
    }
    return yes != FALSE;
}

// A list of rights as Windows keeps it on a finished object: "everything" and the like spelled out.
static std::vector<BYTE> Spelled(PACL from) {
    std::vector<BYTE> copy(reinterpret_cast<BYTE*>(from), reinterpret_cast<BYTE*>(from) + from->AclSize);
    GENERIC_MAPPING map = {STANDARD_RIGHTS_READ | kQueryState, STANDARD_RIGHTS_WRITE | EVENT_MODIFY_STATE,
                           STANDARD_RIGHTS_EXECUTE | SYNCHRONIZE, EVENT_ALL_ACCESS};
    const PACL acl = reinterpret_cast<PACL>(copy.data());
    for (WORD i = 0; i < acl->AceCount; ++i) {
        void* ace = nullptr;
        if (GetAce(acl, i, &ace) && static_cast<ACE_HEADER*>(ace)->AceType == ACCESS_ALLOWED_ACE_TYPE)
            MapGenericMask(&static_cast<ACCESS_ALLOWED_ACE*>(ace)->Mask, &map);
    }
    return copy;
}

template <class T> static std::vector<BYTE> TokenFact(HANDLE token, TOKEN_INFORMATION_CLASS what, T*& out) {
    DWORD size = 0;
    GetTokenInformation(token, what, nullptr, 0, &size);
    std::vector<BYTE> bytes(size ? size : 1);
    out = GetTokenInformation(token, what, bytes.data(), size, &size) ? reinterpret_cast<T*>(bytes.data()) : nullptr;
    return bytes;
}

static void TestSignals() {
    const std::wstring name = L"Local\\PegglePvP-test-" + std::to_wstring(GetCurrentProcessId()) + L"-ready";
    Handle signal(MakeSignal(name));
    CHECK(static_cast<bool>(signal));
    if (HANDLE again = OpenEventW(EVENT_MODIFY_STATE, FALSE, name.c_str())) {       // as the mod does
        CHECK(SetEvent(again) && WaitForSingleObject(signal.h, 0) == WAIT_OBJECT_0);
        CloseHandle(again);
    } else CHECK(!"the signal cannot be opened");

    // Who we are, as Windows sees a normal program of this player (Peggle is one).
    HANDLE raw = nullptr, mine = nullptr;
    CHECK(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_DUPLICATE, &raw));
    Handle process(raw);
    CHECK(DuplicateToken(process.h, SecurityIdentification, &mine));
    Handle me(mine);

    PSECURITY_DESCRIPTOR ours = nullptr;
    PACL oursRights = nullptr;
    BOOL has = FALSE, byDefault = FALSE;
    CHECK(ConvertStringSecurityDescriptorToSecurityDescriptorW(kSignalRights, SDDL_REVISION_1, &ours, nullptr));
    CHECK(GetSecurityDescriptorDacl(ours, &has, &oursRights, &byDefault) && has && oursRights);

    // The other token of an administrator's account: the one a launcher "run as administrator" has.
    // Windows lets us read it, not use it. Its owner and its rights for new things are what such a
    // launcher's signal used to get.
    TOKEN_ELEVATION_TYPE* kind = nullptr;
    const std::vector<BYTE> kindBytes = TokenFact(process.h, TokenElevationType, kind);
    TOKEN_LINKED_TOKEN* linked = nullptr;
    const std::vector<BYTE> linkedBytes = kind && *kind == TokenElevationTypeLimited ? TokenFact(process.h, TokenLinkedToken, linked) : std::vector<BYTE>();
    if (!linked) {
        printf("signals from a launcher run as administrator: NOT CHECKED, this account has no such second token here\n");
    } else {
        Handle admin(linked->LinkedToken);
        TOKEN_OWNER* owner = nullptr;
        TOKEN_DEFAULT_DACL* usual = nullptr;
        const std::vector<BYTE> ownerBytes = TokenFact(admin.h, TokenOwner, owner);
        const std::vector<BYTE> usualBytes = TokenFact(admin.h, TokenDefaultDacl, usual);
        CHECK(owner && usual && usual->DefaultDacl);
        if (owner && usual && usual->DefaultDacl) {
            std::vector<BYTE> before = Spelled(usual->DefaultDacl), now = Spelled(oursRights);
            const bool couldBefore = MaySet(me.h, owner->Owner, reinterpret_cast<PACL>(before.data()));
            const bool canNow = MaySet(me.h, owner->Owner, reinterpret_cast<PACL>(now.data()));
            printf("signals from a launcher run as administrator: Peggle could %sset them before, and %s now\n",
                   couldBefore ? "" : "NOT ", canNow ? "can" : "CANNOT");
            CHECK(!couldBefore);                    // the fault. If this fails, Windows changed and the fix is not needed
            CHECK(canNow);
        }
    }
    // A launcher started normally: the player owns the signal. Both ways allow it.
    TOKEN_OWNER* self = nullptr;
    const std::vector<BYTE> selfBytes = TokenFact(process.h, TokenOwner, self);
    CHECK(self != nullptr);
    if (self) {
        std::vector<BYTE> now = Spelled(oursRights);
        CHECK(MaySet(me.h, self->Owner, reinterpret_cast<PACL>(now.data())));
    }
    LocalFree(ours);
}

// A folder in which this account may not make files, as under Program Files.
static bool SetRights(const std::wstring& folder, const wchar_t* rights) {
    PSECURITY_DESCRIPTOR sd = nullptr;
    PACL acl = nullptr;
    BOOL has = FALSE, byDefault = FALSE;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(rights, SDDL_REVISION_1, &sd, nullptr)) return false;
    const bool ok = GetSecurityDescriptorDacl(sd, &has, &acl, &byDefault) && has &&
                    SetFileSecurityW(folder.c_str(), DACL_SECURITY_INFORMATION, sd);
    LocalFree(sd);
    return ok;
}

static void TestNoRights() {
    const std::wstring closed = g_folder + L"closed\\";
    CHECK(CreateDirectoryW(closed.c_str(), nullptr));
    CHECK(OpenLog(closed));                         // while it is an ordinary folder
    CloseLog();
    CHECK(DeleteFileW((closed + L"PeggleLauncher.log").c_str()));
    if (!SetRights(closed, L"D:P(D;;0x2;;;WD)(A;;FA;;;WD)")) {      // nobody may add a file
        printf("a folder without the right to write: NOT CHECKED, its rights could not be set\n");
    } else {
        CHECK(!OpenLog(closed) && g_log == nullptr);
        Say("Loading the multiplayer mod...\n");    // goes on without a log
        Note("nothing");
        CloseLog();
        CHECK(CheckDll(closed + L"PegglePvP.dll").is == Dll::Missing);
        CHECK(GetFileAttributesW((closed + L"PeggleLauncher.log").c_str()) == INVALID_FILE_ATTRIBUTES);
        CHECK(SetRights(closed, L"D:(A;;FA;;;WD)"));
    }
    CHECK(RemoveDirectoryW(closed.c_str()));
    CHECK(Has(kCannotWrite, "The mod works") && Has(kCannotWrite, "move the whole folder"));
}

// This test is no Peggle: the first place that is looked at already differs, and the log would name it.
static void TestOtherProgram() {
    CHECK(FirstDifference(GetCurrentProcess()) == kSignatures[0].address);
    CHECK(Has(kNoWindow, "restart your PC") && Has(kNoWindow, "Nothing was changed"));
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);   // never open a window
    wchar_t here[MAX_PATH];
    GetCurrentDirectoryW(MAX_PATH, here);
    g_here = here;
    g_folder = g_here + L"\\test launcher \x00E4\x0436\x4E2D " + std::to_wstring(GetCurrentProcessId()) + L"\\";
    CHECK(CreateDirectoryW(g_folder.c_str(), nullptr));

    TestLog();
    TestDll();
    TestLoaded();
    TestSignals();
    TestNoRights();
    TestOtherProgram();

    for (const wchar_t* file : {L"PeggleLauncher.log"}) DeleteFileW((g_folder + file).c_str());
    CHECK(RemoveDirectoryW(g_folder.c_str()));
    printf(g_failed ? "%d FAILED\n" : "test_launcher: all passed\n", g_failed);
    return g_failed ? 1 : 0;
}

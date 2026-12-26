// Shared by the offline Duel adapter, computer and replay tests. Include
// inside the fixture namespace. No real app, profile or display is used.
template <class T> T& Mem(void* p, size_t offset) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset); }
template <class T> T& Global(uint32_t a) { return *reinterpret_cast<T*>(a); }
template <class R = void, class... A> R Run(uint32_t fn, void* self, A... a) {
    return reinterpret_cast<R(__thiscall*)(void*, A...)>(fn)(self, a...);
}
void Redirect(uint32_t from, void* to) {
    auto* p = reinterpret_cast<uint8_t*>(from);
    p[0] = 0xE9;
    *reinterpret_cast<int32_t*>(p + 1) = static_cast<int32_t>(reinterpret_cast<intptr_t>(to) - (from + 5));
}

// ------------------------------------------------------------- a level, as the game stores it
struct Bytes : std::vector<uint8_t> {
    template <class T> Bytes& operator()(T v) {
        const auto* p = reinterpret_cast<const uint8_t*>(&v);
        insert(end(), p, p + sizeof v);
        return *this;
    }
    Bytes& Base(int bits) { return (*this)(uint8_t(bits))(uint8_t(0))(uint8_t(0))(uint8_t(0)); }
    Bytes& Blue() { return (*this)(uint8_t(1))(uint8_t(2)); }
};
enum { HasPeg = 4, HasMover = 8, Solid = 0x60 };

Bytes Level() {
    Bytes b;
    b(0x42)(uint8_t(1))(11);
    b(1)(2).Base(Solid)(uint8_t(0))(0.f)(0.f)(0.f)(600.f);                      // a wall
    for (int i = 0; i < 8; ++i)                                                 // round pegs
        b(1)(5).Base(Solid | HasPeg).Blue()(uint8_t(2))(100.f + 60 * i)(200.f + 10 * i)(10.f);
    b(1)(5).Base(Solid | HasPeg | HasMover).Blue();                             // one that moves
    b(1)(int8_t(1))(300.f)(300.f)(uint16_t(400))(uint8_t(0))(uint8_t(0));
    b(uint8_t(0))(10.f);
    b(1)(6).Base(Solid | HasPeg).Blue()(uint8_t(0x10))(uint8_t(0))(400.f)(350.f);   // a brick
    b(uint8_t(0))(uint8_t(0))(20.f)(10.f)(0);
    return b;
}

// ------------------------------------------------------------- the game around it
void* __cdecl GameNew(size_t n) { return calloc(1, n + 16); }
void* Zero(size_t n) { return calloc(1, n); }
void EmptyList(void* list) {
    void** head = static_cast<void**>(Zero(0x60));
    head[0] = head[1] = head;
    Mem<void*>(list, 4) = head;
    Mem<int>(list, 8) = 0;
}
void EmptyTree(void* tree) {
    uint8_t* head = static_cast<uint8_t*>(Zero(0x60));
    for (int i = 0; i < 3; ++i) Mem<void*>(head, 4 * i) = head;
    memset(head + 0x10, 1, 0x50);
    Mem<void*>(tree, 4) = head;
    Mem<int>(tree, 8) = 0;
}
void Append(void* list, void* object) {
    void** node = static_cast<void**>(Zero(16));
    void** head = Mem<void**>(list, 4);
    node[0] = head;
    node[1] = head[1];
    node[2] = object;
    static_cast<void**>(head[1])[0] = node;
    head[1] = node;
    ++Mem<int>(list, 8);
}
void Text(void* s, const char* t) {
    Mem<int>(s, 0x18) = 15;
    Run<void*>(0x40CEA0, s, t, strlen(t));
}

uint8_t g_app[0x900], g_player[0x300], g_dialogs[0x20];
void* g_none[0x200];                    // a vtable that does nothing

void* B() { return Mem<void*>(g_app, 0x7B8); }
void* L() { return Mem<void*>(B(), 0x154); }

std::vector<Bytes> g_levels;            // other levels than the one above, for test_duel_computer.cpp
bool (*g_gone)(void* object) = nullptr; // pegs that shall not be there
void* NewBoard() {
    void* b = Zero(0x400);
    void* l = Zero(0x600);
    Mem<void*>(b, 0) = g_none;
    Mem<void*>(b, 0xB0) = g_app;
    Mem<void*>(b, 0x154) = l;
    Mem<void*>(l, 0x104) = b;
    for (int part : {0x138, 0x13C, 0x144, 0x148, 0x14C, 0x150, 0x158, 0x15C, 0x160, 0x164, 0x16C}) Mem<void*>(b, part) = Zero(0x400);
    for (int list : {0x190, 0x19C}) EmptyList(&Mem<char>(b, list));
    for (int i = 0; i < 5; ++i) EmptyList(&Mem<char>(Mem<void*>(b, 0x144), 4 + 12 * i));
    EmptyList(&Mem<char>(Mem<void*>(b, 0x148), 8));
    EmptyTree(&Mem<char>(Mem<void*>(b, 0x158), 4));
    EmptyTree(&Mem<char>(Mem<void*>(b, 0x158), 0x24));
    EmptyList(&Mem<char>(Mem<void*>(b, 0x158), 0x30));       // sounds that may stop
    for (int s : {0x70, 0xA0, 0xBC}) Text(&Mem<char>(Mem<void*>(b, 0x14C), s), "");
    Text(&Mem<char>(b, 0x1D4), "levels/test.dat");
    for (int s : {0x7C, 0x18C, 0x1A8}) Text(&Mem<char>(l, s), "");
    for (int list : {0x340, 0x34C}) EmptyList(&Mem<char>(l, list));
    for (int tree : {0x358, 0x364}) EmptyTree(&Mem<char>(l, tree));

    static std::vector<Bytes> files;
    files = g_levels;
    if (files.empty()) files.push_back(Level());
    void* objects = Zero(16);
    EmptyList(objects);
    for (Bytes& file : files) {
        void* archive = Zero(0x400);
        Run(0x4BB6F0, archive);
        void* reader = Run<void*>(0x4BB6A0, archive, static_cast<void*>(file.data()), static_cast<int>(file.size()), 0);
        Mem<int>(archive, 0x48) = Run<int>(0x4BC190, reader);
        Global<int>(0x650A5C) = Run<bool>(0x4BC1F0, reader);
        reinterpret_cast<void(__cdecl*)(void*, void*, int)>(0x422330)(archive, objects, 0);
    }
    const auto make = reinterpret_cast<void*(__cdecl*)(int)>(0x404CA0);
    void** head = Mem<void**>(objects, 4);
    for (void** n = static_cast<void**>(head[0]); n != head; n = static_cast<void**>(n[0])) {
        if (g_gone && g_gone(n[2])) continue;
        Append(&Mem<char>(b, 0x190), n[2]);
        if (!Mem<void*>(n[2], 0xD0)) continue;
        Append(&Mem<char>(l, 0x340), n[2]);
        void* where[3];
        Run<void*>(0x41D610, &Mem<char>(l, 0x364), static_cast<void*>(where), &n[2]);
    }
    void* gun = make(7);
    void* ball = make(4);
    Mem<LONG>(ball, 4) = 1;
    Mem<void*>(gun, 0x1C0) = ball;
    Mem<void*>(b, 0xBC) = gun;
    return b;
}

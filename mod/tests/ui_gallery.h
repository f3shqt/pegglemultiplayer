// Optional gallery for the lists from test_duel_ui. Set PVP_UI_TRACES to a
// private absolute build path. First run draw to write the width table there,
// then test -Targets test_duel_ui, then draw with PVP_UI_CASES set to the
// space-separated case names. These files all stay outside the source tree.
template <class Save> void UiGallery(Rig& rig, MenuPreview& menu, World& w, const Save& save) {
    char path[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableA("PVP_UI_TRACES", path, MAX_PATH);
    if (!n) return;
    if (n >= MAX_PATH || (!CreateDirectoryA(path, nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)) {
        CHECK(!"cannot open the trace folder");
        return;
    }
    // The outline variant is not separately captured. Reuse the outline
    // and face of the same font, omitting the title's gradient overlay.
    letters::Letters outline = **reinterpret_cast<letters::Letters**>(0x64FFD4);
    outline.layers.resize(2);
    wide::Set<void*> huge(*reinterpret_cast<void**>(0x6501D0), &outline);
    const std::string dir = std::string(path) + "/";
    std::ofstream widths(dir + "widths.txt");
    for (size_t i = 0; i < std::size(pvp::game::kFonts); ++i) {
        const auto size = pvp::game::TextSize(i);
        auto* font = static_cast<letters::Letters*>(pvp::game::FontFor(size));
        for (char c = 32; c < 127; ++c)
            widths << i << ' ' << int(c) << ' ' << font->Wide(c) * pvp::game::Spaced(std::string(1, c), size).size() << '\n';
    }
    widths.close();
    CHECK(widths.good());
    char cases[4096] = {};
    if (GetEnvironmentVariableA("PVP_UI_CASES", cases, DWORD(sizeof cases)) >= sizeof cases) { CHECK(!"case list too long"); return; }
    std::istringstream names(cases);
    for (std::string name; names >> name;) {
        if (name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != std::string::npos) { CHECK(!"invalid case name"); continue; }
        const auto lines = LinesOf((dir + name + ".txt").c_str());
        if (lines.empty()) { printf("No drawing calls for %s\n", name.c_str()); CHECK(!lines.empty()); continue; }
        const bool board = name.find("turn_") == 0 || name.find("again_") == 0 || name.find("ask") == 0 || name.find("result") == 0;
        const auto paint = [&](void* to) {
            if (board) rig.PaintBoard(w, to); else menu.Paint(to, false);
            PaintLines(to, lines);
        };
        CHECK(rig.Picture(paint));
        pics::Wait(); wide::Wait();
        CHECK(rig.Picture(paint));
        save("ui_" + name);
    }
}

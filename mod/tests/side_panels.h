// Draw just the backplates, without the player's progress, thumbnails or buttons.
// The level selector and trophies share one. Adventure draws an unnamed composite
// at widget + 0x98. Use a plain in-memory copy of its base art as that composite.
#pragma once

constexpr uint32_t kSelectScreen = 0x5F9CC4, kTrophyScreen = 0x5FCD8C, kMapScreen = 0x5F2A24;
constexpr uint32_t kSelectorArt = 0x650040, kMapArt = 0x65009C, kMapComposite = 0x371;

struct Backplate {
    alignas(8) uint8_t self[0xA0] = {};
    void* picture = nullptr;
    int x = 0;
    Backplate* child = nullptr;
};
void __fastcall DrawBackplate(void* widget, void*, void*, void* to) {
    auto& plate = *static_cast<Backplate*>(widget);
    if (plate.picture) Call(0x4DBDC0, to, plate.picture, plate.x, 0);  // same whole-image call as all three screens
    if (plate.child) Call(wide::kDrawWidget, plate.child, nullptr, to);
}
void ShowBackplate(Rig& rig, uint32_t screen, uint32_t image, int x = 0, bool nested = false) {
    Backplate plate, child;
    At<uint32_t>(&plate, 0) = screen;
    if (screen == kMapScreen) At<void*>(&plate, 0x98) = scene::art.at(kMapComposite).picture;
    if (nested) { plate.child = &child; At<void*>(&child, 0x14) = &plate; }
    auto& target = nested ? child : plate;
    target.picture = scene::art.at(image).picture;
    target.x = x;
    wide::Set<decltype(wide::oDrawWidget)> draw(wide::oDrawWidget, &DrawBackplate);
    CHECK(rig.Picture([&](void* to) { Call(wide::kDrawWidget, &plate, nullptr, to); }));
}

void SidePanelGallery(Rig& rig, const std::string& folder) {
    if (!scene::art.count(kMapArt) || !scene::art.count(kSelectorArt)) { CHECK(!"missing backplates"); return; }
    auto& map = scene::art.at(kMapArt);
    if (map.w != 800 || map.h != 600 || !At<void*>(map.picture, 0x38)) { CHECK(!"no map pixels"); return; }
    scene::Put(kMapComposite, 800, 600, 1, 1, At<uint32_t*>(map.picture, 0x38));
    const auto capture = [&](uint32_t screen, const std::string& name) {
        const auto draw = [&] { ShowBackplate(rig, screen, screen == kMapScreen ? kMapComposite : kSelectorArt); };
        draw();
        pics::Wait(); wide::Wait();
        draw(); draw();
        const Shot shot = Take(rig);
        scene::Save(folder + "/" + name + ".bmp", shot.at, shot.w, shot.h);
    };
    capture(kSelectScreen, "select_base");
    capture(kTrophyScreen, "trophies_base");
    capture(kMapScreen, "adventure_base");
    if (rig.SetScreen(1680, 1050) && rig.MakeDisplay()) capture(kMapScreen, "adventure_16x10");
    else CHECK(!"16:10 display unavailable");
    if (rig.SetScreen(1440, 1080) && rig.MakeDisplay()) capture(kTrophyScreen, "trophies_4x3");
    else CHECK(!"4:3 display unavailable");
}

void CheckSideMargins(const Shot& plain, const Shot& framed, int width) {
    if (plain.w <= 0 || framed.w != plain.w || framed.h != plain.h || framed.at.size() != plain.at.size() || plain.at.empty()) {
        CHECK(!"different displays"); return;
    }
    int left = 0, center = 0, right = 0;
    for (size_t i = 0; i < plain.at.size(); ++i) if (framed.at[i] != plain.at[i]) {
        const int x = int(i % plain.w);
        if (x < width) ++left; else if (x >= plain.w - width) ++right; else ++center;
    }
    CHECK(left > width * plain.h * 3 / 4 && right > width * plain.h * 3 / 4 && !center);
}

void TestSidePanels(Rig& rig) {
    const Image blank = Plain(800, 600, kGrey);
    scene::Put(kSelectorArt, 800, 600, 1, 1, blank.data(), "images/levelselect/levelscreen");
    scene::Put(kMapComposite, 800, 600, 1, 1, blank.data());
    CHECK(Start(rig, L"nothing here"));
    ShowBackplate(rig, 1, kSelectorArt);
    const Shot plain = Take(rig);
    CHECK(plain.w == 1920 && plain.h == 1080 && !wide::g.frameTried);
    {
        // Simulate an unsuccessful texture allocation without exhausting the device.
        wide::Set<bool> noFrame(wide::g.frameTried, true);
        ShowBackplate(rig, kSelectScreen, kSelectorArt);
        CHECK(Same("fallback", plain, Take(rig)) && wide::g.frame.tiles.empty());
    }
    ShowBackplate(rig, kSelectScreen, kMapComposite);
    CHECK(Same("wrong image", plain, Take(rig)) && !wide::g.frameTried);
    ShowBackplate(rig, kMapScreen, kSelectorArt);
    CHECK(Same("wrong composite", plain, Take(rig)) && !wide::g.frameTried);
    ShowBackplate(rig, kTrophyScreen, kSelectorArt, 1);
    CHECK(!wide::g.frameTried);                 // a transition, placed a pixel away
    ShowBackplate(rig, kSelectScreen, kSelectorArt, 0, true);
    CHECK(Same("child widget", plain, Take(rig)) && !wide::g.frameTried);
    ShowBackplate(rig, kSelectScreen, kSelectorArt);
    const Shot select = Take(rig);
    CHECK(wide::g.frame.tiles.size() == 2 && !wide::g.panelImage);
    CheckSideMargins(plain, select, 240);
    for (uint32_t screen : {kSelectScreen, kTrophyScreen, kMapScreen}) {
        ShowBackplate(rig, screen, screen == kMapScreen ? kMapComposite : kSelectorArt);
        CHECK(Same("same frame", select, Take(rig)) && !wide::g.panelImage);
        ShowBackplate(rig, 1, kSelectorArt);
        CHECK(Same("later unknown widget", plain, Take(rig)));
    }
    CHECK(Start(rig, L"nothing here", false));
    ShowBackplate(rig, kSelectScreen, kSelectorArt);
    CHECK(!wide::g.frameTried && wide::g.frame.tiles.empty());
    CHECK(Start(rig, L"nothing here", true, true));
    ShowBackplate(rig, 1, kSelectorArt);
    const Shot classic = Take(rig);
    ShowBackplate(rig, kSelectScreen, kSelectorArt);
    CHECK(Same("unmodified Classic Frame", classic, Take(rig)) && wide::g.frame.tiles.size() == 2);
    if (rig.SetScreen(1680, 1050)) {
        CHECK(Start(rig, L"nothing here"));
        ShowBackplate(rig, 1, kMapComposite);
        const Shot narrow = Take(rig);
        ShowBackplate(rig, kMapScreen, kMapComposite);
        CheckSideMargins(narrow, Take(rig), 140);
    } else puts("  16:10 backplate skipped: no 1680x1050 surface");
    if (rig.SetScreen(1440, 1080)) {
        CHECK(Start(rig, L"nothing here"));
        ShowBackplate(rig, 1, kSelectorArt);
        const Shot ordinary = Take(rig);
        ShowBackplate(rig, kTrophyScreen, kSelectorArt);
        CHECK(Same("4:3", ordinary, Take(rig)) && !wide::g.frameTried);
    } else puts("  4:3 backplate skipped: no 1440x1080 surface");
    CHECK(rig.SetScreen(1920, 1080));
}

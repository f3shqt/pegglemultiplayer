// PVP_DRAW=readability: compare fixed board panels across both wide styles
// with Sharp Pictures on and off. No ticks elapse during these snapshots.
#pragma once

template<class Save> void ReadabilityGallery(Rig& rig, World& w, Save save) {
    auto* font = *reinterpret_cast<letters::Letters**>(0x64FF20);
    CHECK(font && font->Wide('Q') && font->Wide('q') == font->Wide('Q') && font->Mapped('s') == 'S');
    const auto loaded = [](uint32_t id) {
        const auto it = pics::g.entries.find(At<void*>(scene::art.at(id).picture, 0x40));
        return it != pics::g.entries.end() && it->second.bytes > 0;
    };
    const auto capture = [&](int remaining) {
        wide::Set<int> oranges(At<int>(w.L(), 0x360), remaining);
        CHECK(Draw(rig, w));
        pics::Wait(); wide::Wait();
        CHECK(Draw(rig, w) && Draw(rig, w));
    };
    const auto initial = State(w);
    for (bool classic : {false, true}) {
        wide::Want(true, classic);
        big::ShowLarger(false);
        if (!rig.MakeDisplay()) { CHECK(!"a wide display"); return; }
        Shot plain;
        for (bool sharp : {false, true}) {
            big::ShowLarger(sharp);
            const std::string prefix = std::string("read_") + (classic ? "classic_" : "extended_") + (sharp ? "sharp_" : "plain_");
            for (int remaining : {25, 0}) {
                capture(remaining);
                if (!sharp && remaining) plain = Take(rig);
                save(prefix + (remaining ? "unlit" : "lit"));
            }
            printf("%s loaded: labels %d, multipliers %d, lights %d, left plaque %d, right plaque %d\n",
                   prefix.c_str(), loaded(0x30D), loaded(0x6502F8), loaded(0x650204), loaded(0x65027C), loaded(0x650064));
            CHECK(State(w) == initial && wide::g.classic == classic && !pics::Now().waiting);
        }
        // Still enabled but without a folder. The same full frame as Sharp off.
        wide::Set<std::wstring> missing(pics::g.folder, L"");
        if (!rig.MakeDisplay()) { CHECK(!"display without replacements"); return; }
        capture(25);
        CHECK(!pics::Now().larger && Same("unavailable Sharp art", plain, Take(rig)) && State(w) == initial);
    }
}

// Synthetic samples exercise the image worker without shipping or editing art.
void TestScoreReadability() {
    const int w = 952, h = 32;
    const uint32_t ring = 0xC71E4EF1, cyan = 0xFF65F5F9;
    Image patch = Plain(w, h, ring);
    const int center = 10 * w + 30;
    patch[center] = cyan;
    patch[center - 1] &= 0xFFFFFF;           // a fully transparent edge
    const Image original = patch;
    pics::SoftenLabels("fonts/unrelated", w, h, patch);
    pics::SoftenLabels("fonts/overload11", w / 2, h * 2, patch);
    CHECK(patch == original);
    pics::SoftenLabels("fonts/overload11", w, h, patch);
    CHECK(patch[center] == cyan && patch[center - 1] == original[center - 1]);
    CHECK(patch[center + 1] < ring && patch[center + 1] > patch[center + 2] && patch[center + 2] > patch[center + 3]);
    bool lessInk = true;
    for (size_t i = 0; i < patch.size(); ++i)
        if (((patch[i] ^ original[i]) & 0xFFFFFF) || patch[i] > original[i]) lessInk = false;
    CHECK(lessInk);
    Image other = Plain(104, 200, 0xFF3C0609);
    const Image unchanged = other;
    pics::SoftenLabels("images/interface/feverbars", 104, 200, other);
    pics::SoftenLabels("fonts/overload11", w, h, other); // truncated data
    CHECK(other == unchanged);
}

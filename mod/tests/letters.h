// The game's letters for the offline tests, from files made of the player's own copy (they stay out of the project).
// Include it after bigsurface_scene.h.
#pragma once

namespace letters {

// Optionally inspect the actual strings reaching the off-screen font.
inline std::vector<std::string>* recorded = nullptr;
inline unsigned glyphLayers = 0; // diagnostic count for the off-screen performance lab

// A font of the game as far as the window needs it. The game keeps a list of a font's layers and gives
// the letters of a button their colors there (40B570).
struct Letters {
    struct Glyph { int from[4], x, y; };
    struct Layer { uint32_t sheet; int x, y; uint8_t* node; std::map<int, int> wide; std::map<int, Glyph> glyphs; };
    void** vtable; int ascent, pad, line, high; uint8_t* active; std::vector<Layer> layers;
    static constexpr size_t kMultiply = 0x12048, kAdd = 0x12058, kNode = 0x12070;
    // FONT_SMALL_DISP has an uppercase character map in the game. The
    // recorded sheet stores its glyphs only once, under the capital letters.
    bool capitals = false;
    int Mapped(int c) const { return capitals && c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c; }
    int Wide(int c) const { c = Mapped(c); int w = 0; for (const Layer& l : layers) { const auto i = l.wide.find(c); if (i != l.wide.end()) w = std::max(w, i->second); } return w; }
};
const char* Text(void* s, int& n) { n = At<int>(s, 0x14); return At<uint32_t>(s, 0x18) >= 16 ? At<const char*>(s, 4) : static_cast<const char*>(s) + 4; }
void* __fastcall FontEnd(Letters* f, void*, int) { return f; }
int __fastcall FontAscent(Letters* f, void*) { return f->ascent; }
int __fastcall FontPad(Letters* f, void*) { return f->pad; }
int __fastcall FontDescent(Letters* f, void*) { return f->high - f->ascent; }
int __fastcall FontHeight(Letters* f, void*) { return f->high; }
int __fastcall FontLine(Letters* f, void*) { return f->line; }
int __fastcall FontSpacing(Letters* f, void*) { return f->high + f->line; }
int __fastcall FontWidth(Letters* f, void*, void* s) { int n, w = 0; const char* t = Text(s, n); while (n--) w += f->Wide(uint8_t(*t++)); return w; }
int __fastcall FontChar(Letters* f, void*, int c) { return f->Wide(c & 255); }
int __fastcall FontCharKern(Letters* f, void*, int c, int) { return f->Wide(c & 255); }
void* __fastcall FontCopy(Letters* f, void*) { return f; }
void __fastcall FontDraw(Letters* f, void*, void* graphics, int x, int y, void* s, const int* color, void*) {
    alignas(8) uint8_t own[0x80];
    memcpy(own, graphics, sizeof own);
    int n;
    const char* t = Text(s, n);
    if (recorded) recorded->emplace_back(t, n);
    for (const Letters::Layer& l : f->layers) {
        int c[4], at = x;
        for (int i = 0; i < 4; ++i) c[i] = std::min(255, color[i] * At<int>(l.node, Letters::kMultiply + 4 * i) / 255 + At<int>(l.node, Letters::kAdd + 4 * i));
        Call(0x4CC9E0, own, static_cast<const int*>(c));
        Call(0x4CCA40, own, 1);
        for (int i = 0; i < n; ++i) {
            const auto g = l.glyphs.find(f->Mapped(uint8_t(t[i])));
            if (g != l.glyphs.end()) {
                ++glyphLayers;
                scene::Part(own, scene::art[l.sheet].picture, at + g->second.x + l.x, y - f->ascent + g->second.y + l.y, g->second.from);
            }
            at += f->Wide(uint8_t(t[i]));
        }
    }
}
bool LoadLetters(const char* path) {
    static void* vtable[] = {&FontEnd, &FontAscent, &FontPad, &FontDescent, &FontHeight, &FontLine, &FontSpacing, &FontWidth, &FontChar, &FontCharKern, &FontDraw, &FontCopy};
    std::ifstream f(path);
    Letters* font = nullptr;
    for (std::string line; std::getline(f, line);) {
        uint32_t id; int v[10];
        const char* s = line.c_str() + 1;
        if (line[0] == 'F') {
            sscanf_s(s, "%x %d %d %d %d", &id, &v[0], &v[1], &v[2], &v[3]);
            font = new Letters{vtable, v[0], v[1], v[2], v[3], static_cast<uint8_t*>(calloc(1, 0x200))};
            font->capitals = id == 0x64FF20;
            void** head = static_cast<void**>(calloc(1, Letters::kNode));
            At<void*>(font->active, 0x164) = head[0] = head;
            *reinterpret_cast<void**>(id) = font;
        } else if (line[0] == 'L') {
            sscanf_s(s, "%x %d %d %d %d %d %d %d %d %d %d", &id, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9]);
            uint8_t* node = static_cast<uint8_t*>(calloc(1, Letters::kNode));
            memcpy(node + Letters::kMultiply, &v[2], 32);
            void* const head = At<void*>(font->active, 0x164);
            At<void*>(node, 0) = head;
            At<void*>(font->layers.empty() ? head : font->layers.back().node, 0) = node;
            font->layers.push_back({id, v[0], v[1], node});
        } else if (line[0] == 'W') { sscanf_s(s, "%d %d", &v[0], &v[1]); font->layers.back().wide[v[0]] = v[1]; }
        else if (line[0] == 'G') { sscanf_s(s, "%d %d %d %d %d %d %d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]); font->layers.back().glyphs[v[0]] = {{v[1], v[2], v[3], v[4]}, v[5], v[6]}; }
    }
    return font != nullptr;
}

} // namespace letters

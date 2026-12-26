// What the tests of the picture share: the state of a shot, and screens as lists of what they draw. Include it after bigsurface_scene.h.
#pragma once
#include "../src/game.cpp"
#include "../src/pool/pool_art.cpp"

namespace {

uint16_t X87() { uint16_t w; __asm fnstcw w
    return w; }
uint32_t State(World& w) {              // where everything is and how fast, and the random numbers
    uint32_t h = 0;
    for (void* o : reinterpret_cast<List*>(&w.logic[0x340])->All()) h = Mix(h, Word(At<void*>(o, 0xD0), 0x14));     // lit
    for (void* o : reinterpret_cast<List*>(&w.board[0x19C])->All()) for (size_t f : {0xEC, 0xF0, 0xFC, 0x100, 0x134, 0x138}) h = Mix(h, Word(o, f));
    for (int i = 0; i < 625; ++i) h = Mix(h, reinterpret_cast<uint32_t*>(kRng)[i]);
    return Mix(h, Word(w.B(), 0x1C4));
}

// Lines "I id x y left top width height color": a part of a picture. Everything else is a line of
// the pool test's or the menu test's lists, drawn by the mod's own functions.
void PaintLines(void* to, const std::vector<std::string>& lines) {
    for (const std::string& line : lines) {
        if (line[0] == 'T') {               // "T id x y middle-x middle-y degrees": a picture turned around that point
            uint32_t id; int x, y, cx, cy; float degrees;
            if (sscanf_s(line.c_str(), "T %x %d %d %d %d %f", &id, &x, &y, &cx, &cy, &degrees) != 6 || !scene::art.count(id)) { CHECK(!"a turned line"); continue; }
            Call(0x4DC0F0, to, scene::art[id].picture, x, y, degrees * 3.14159265358979 / 180, cx, cy, 0);
            continue;
        }
        if (line[0] == 'I') {
            uint32_t id, color; int x, y, from[4];
            if (sscanf_s(line.c_str(), "I %x %d %d %d %d %d %d %x", &id, &x, &y, &from[0], &from[1], &from[2], &from[3], &color) != 8 || !scene::art.count(id)) { CHECK(!"a scene line"); continue; }
            const int c[4] = {int(color >> 16 & 255), int(color >> 8 & 255), int(color & 255), int(color >> 24)};
            Call(0x4CC9E0, to, static_cast<const int*>(c));
            Call(0x4CCA40, to, int(color != 0xFFFFFFFF));
            scene::Part(to, scene::art[id].picture, x, y, from);
            Call(0x4CCA40, to, 0);
            continue;
        }
        char kind; int what, row, x, y, w, h, used = 0; uint32_t color;
        if (sscanf_s(line.c_str(), "%c %d %d %d %d %d %d %x %n", &kind, 1, &what, &row, &x, &y, &w, &h, &color, &used) < 8) continue;
        if (kind == 'F') pvp::game::FillRect(to, x, y, w, h, color);
        else if (kind == 'L') {
            if (what < 0 || what > int(pvp::game::TextSize::ToggleOn) || used <= 0) { CHECK(!"invalid label"); continue; }
            pvp::game::DrawText(to, x, y, line.substr(used), color, pvp::game::TextSize(what));
        }
        else if (kind == 'P') CHECK(pvp::game::DrawArt(to, pvp::game::Art(what), row, x, y, w, h, color));
        else if (kind == 'R') CHECK(pool::art::Draw(to, pool::art::Pic(what), row, x, y, color, w != 0, h));
        else if (kind == 'Q') {
            pool::art::Place at; pool::art::Part part; int add = 0;
            float n[5] = {};
            sscanf_s(line.c_str() + used, "%f %f %f %f %f %d %d %d %d %d", &n[0], &n[1], &n[2], &n[3], &n[4], &add, &part.x, &part.y, &part.w, &part.h);
            at.x = n[0]; at.y = n[1]; at.sx = n[2]; at.sy = n[3]; at.angle = n[4]; at.add = add != 0; at.tint = color;
            CHECK(pool::art::DrawAt(to, pool::art::Pic(what), row, at, part));
        }
    }
}
std::vector<std::string> LinesOf(const char* path) {
    std::ifstream f(path);
    std::vector<std::string> all;
    for (std::string line; std::getline(f, line);) all.push_back(line);
    return all;
}
void PaintScene(void* to, const char* path) { PaintLines(to, LinesOf(path)); }

} // namespace

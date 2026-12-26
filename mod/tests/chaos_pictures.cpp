// The pictures of test_chaos_lab: its board, drawn by the game's own code with the graphics card on a surface off the
// screen, as in bigsurface_scene.h, and an effect's `draw` on top. Apart from the bench, as both have helpers of the same names.
#pragma warning(push)
#pragma warning(disable:4459)
#include "bigsurface_scene.h"
#pragma warning(pop)
#include "letters.h"
#include "../src/pool/pool_art.h"
#include "chaos_pictures.h"
#include <wincodec.h>

namespace chaos_pictures {
namespace {
scene::Rig rig;

bool SavePng(const std::wstring& path, std::vector<uint32_t> bits, int w, int h) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWICImagingFactory* wic = nullptr; IWICStream* stream = nullptr; IWICBitmapEncoder* png = nullptr; IWICBitmapFrameEncode* f = nullptr;
    WICPixelFormatGUID kind = GUID_WICPixelFormat32bppBGRA;
    return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) && SUCCEEDED(wic->CreateStream(&stream)) &&
           SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) && SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &png)) &&
           SUCCEEDED(png->Initialize(stream, WICBitmapEncoderNoCache)) && SUCCEEDED(png->CreateNewFrame(&f, nullptr)) && SUCCEEDED(f->Initialize(nullptr)) &&
           SUCCEEDED(f->SetSize(w, h)) && SUCCEEDED(f->SetPixelFormat(&kind)) && SUCCEEDED(f->WritePixels(h, w * 4, w * h * 4, reinterpret_cast<BYTE*>(bits.data()))) &&
           SUCCEEDED(f->Commit()) && SUCCEEDED(png->Commit()) && (f->Release(), png->Release(), stream->Release(), wic->Release(), true);
}
} // namespace

void* LevelPicture(const std::string& name) {
    for (auto& a : scene::art)
        if (a.first >= 0x1000 && a.first < 0x2000 && a.second.name.substr(a.second.name.find_last_of('/') + 1) == name) return a.second.picture;
    return nullptr;
}

bool Start(void* app, const std::string& local, const std::string& sharp) {
    const struct { uint32_t slot; void* to; } imports[] = {
        {0x5D209C, reinterpret_cast<void*>(&EnterCriticalSection)}, {0x5D20A0, reinterpret_cast<void*>(&LeaveCriticalSection)},
        {0x5D22C0, reinterpret_cast<void*>(&GetClientRect)}, {0x5D22BC, reinterpret_cast<void*>(&ClientToScreen)}, {0x5D22D4, reinterpret_cast<void*>(&OffsetRect)}};
    for (const auto& i : imports) *reinterpret_cast<void**>(i.slot) = i.to;
    *reinterpret_cast<uint32_t*>(0x64A58C) = 0;             // the 3D part's last error: none
    *reinterpret_cast<uint32_t*>(0x64A590) = 15;
    *reinterpret_cast<uint8_t*>(0x650A55) = 0;
    if (!rig.Start()) { puts("This PC needs a window for Direct3D 7, so there are no pictures."); return false; }
    // The rig's own application gives way to the bench's.
    At<void*>(app, 0x36C) = rig.dd.data();
    At<uint8_t>(app, 0x368) = 1;
    At<void*>(rig.dd.data(), 0x2C) = app;
    if (!scene::LoadArt((local + "/look/art.bin").c_str()) || !scene::LoadArt((local + "/look/fonts.bin").c_str()) ||
        !letters::LoadLetters((local + "/look/fonts.txt").c_str())) { puts("Missing local art or fonts."); return false; }
    std::string error;
    if (!pvp::bigsurface::Install({pvp::bigsurface::kAsShown, pvp::bigsurface::kAsShown}, std::wstring(sharp.begin(), sharp.end()), error) ||
        !pool::art::Install(error)) { puts(error.c_str()); return false; }
    pool::art::SetLarger(&pvp::bigsurface::Active);
    if (!rig.MakeDisplay()) { puts("The display could not be made."); return false; }
    *reinterpret_cast<void**>(0x687394) = *reinterpret_cast<void**>(0x6873AC) = app;
    for (int i = 0; i < 9; ++i) At<void*>(app, 0x7DC + 4 * i) = scene::Rig::Row(i);
    return true;
}

bool Take(const std::string& file, void* board, void (*over)(void*), int frames) {
    const auto paint = [&](void* to) {
        reinterpret_cast<void(__thiscall*)(void*, void*)>((*static_cast<void***>(board))[0x68 / 4])(board, to);
        over(to);
    };
    for (int i = 0; i < frames; ++i) {                      // what moves by the clock gets going
        if (!rig.Picture(paint)) return false;
        Sleep(15);
    }
    pvp::bigpictures::Wait();
    return rig.Picture(paint) && SavePng(std::wstring(file.begin(), file.end()), rig.Shown(), 1440, 1080);
}
} // namespace chaos_pictures

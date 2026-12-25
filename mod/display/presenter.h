// Scales one 32-bit picture into a window with Direct3D 11.
#pragma once
#include <windows.h>
#include <cstdint>
#include <memory>
#include <vector>
#include "layout.h"

namespace display {

struct Panel {
    int w = 0, h = 0;
    unsigned version = 0;           // changes whenever the pixels do
    std::vector<uint32_t> pixels;   // 0x00RRGGBB
};

class Presenter {
public:
    Presenter();
    ~Presenter();
    // Everything returns S_OK or a failure; after a failure, call Close().
    HRESULT Open(HWND window, int clientW, int clientH);
    void Close();
    bool IsOpen() const;
    HRESULT Upload(const void* pixels, int pitch, int w, int h);
    HRESULT SetPanel(int side, const Panel& p);
    HRESULT Draw(const Box& game, bool sharp);
    HRESULT Show();
    // Reads the drawn picture back. Only for tests, between Draw and Show.
    HRESULT Capture(std::vector<uint32_t>& out);
private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

} // namespace display

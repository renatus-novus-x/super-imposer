// capture_win32.h -- minimal Win32 window capture (Windows prototype).
//
// Finds a window by (part of) its title, reads its pixels, crops a
// rectangle out of it and converts the result to RGBA.
// While converting, the color key is applied: pixels of the front layer
// that match the key color get alpha 0, all others alpha 255.
//
// The pixels are obtained by asking the window to draw itself into a
// memory DC with PrintWindow (PW_RENDERFULLCONTENT | PW_CLIENTONLY)
// and reading the bitmap back with GetDIBits. This works for covered
// windows too, because the window renders its own content on request.
// If PrintWindow hands back an all-black bitmap (Wine 9.0 does not
// implement its render-full-content path), the code falls back to
// BitBlt from the window's own DC.
// The production candidate for this layer is Windows Graphics Capture
// (a live frame stream instead of on-demand redraws); PrintWindow is
// the smallest implementation that needs no extra frameworks.
#pragma once

#ifndef WINVER
#define WINVER 0x0603         // Windows 8.1 or later (PW_RENDERFULLCONTENT)
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0603
#endif
#include <windows.h>
#include <cstdint>
#include <vector>

// One captured frame, already cropped and converted to RGBA.
struct Frame {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;  // width * height * 4 bytes
};

// Crop rectangle in client-area coordinates.
// w / h <= 0 means "up to the edge of the client area".
struct Crop {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

class Win32Capture {
public:
    ~Win32Capture();
    // Search all top-level windows for one whose title contains
    // `titleSubstring` (given in the ANSI code page, like argv).
    bool findWindow(const char* titleSubstring);
    // Capture the window and fill `out` (cropped, RGBA).
    // If keyEnabled, pixels equal to (kr, kg, kb) become transparent.
    bool grab(Frame& out, const Crop& crop,
              bool keyEnabled, uint8_t kr, uint8_t kg, uint8_t kb);
    // Position (screen coordinates) and size of the client area.
    bool geometry(int& x, int& y, int& w, int& h);

    HWND window() const { return hwnd_; }

private:
    // (Re)create the off-screen DC + bitmap at the given size.
    bool ensureSurface(int w, int h);
    void releaseSurface();

    HWND hwnd_ = nullptr;
    HDC memDC_ = nullptr;      // memory DC the window draws into
    HBITMAP bitmap_ = nullptr; // bitmap selected into memDC_
    int surfW_ = 0;
    int surfH_ = 0;
    std::vector<uint8_t> dib_;  // raw BGRA pixels from GetDIBits
};

// capture_win32.h -- minimal Win32 window capture (Windows prototype).
//
// Finds a window by (part of) its title, reads its pixels, crops a
// rectangle out of it and converts the result to RGBA.
// While converting, the color key is applied: pixels of the front layer
// that match the key color get alpha 0, all others alpha 255.
//
// The pixels are obtained by asking the window to draw itself into a
// memory DC with PrintWindow (PW_RENDERFULLCONTENT | PW_CLIENTONLY)
// and reading the bitmap back with GetDIBits. When the window paints
// on request this also works for covered windows, but actively
// rendering windows (emulators) intermittently answer with an
// all-black bitmap instead of their real content; that case is
// reported as a failed grab (see capture_win32.cpp for why there is
// no screen-reading fallback). The default backend is therefore
// Windows Graphics Capture (capture_wgc.cpp), which reads the
// window's Desktop Window Manager surface without asking the window
// to redraw. This PrintWindow backend stays for comparison and as a
// fallback (--capture print).
#pragma once

#ifndef WINVER
#define WINVER 0x0603         // Windows 8.1 or later (PW_RENDERFULLCONTENT)
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0603
#endif
#include <windows.h>
#include <cstdint>
#include <string>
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

// Common interface of the Windows capture backends, so the main loop
// can run on either implementation (PrintWindow or Windows Graphics
// Capture) without knowing which one it got.
class ICapture {
public:
    virtual ~ICapture() = default;
    // Search all top-level windows for one whose title contains
    // `titleSubstring` (given in the ANSI code page, like argv).
    virtual bool findWindow(const char* titleSubstring) = 0;
    // Bind to a specific window (one returned by
    // enumerateWindowsWin32) instead of searching by title.
    virtual bool openWindow(HWND hwnd) = 0;
    // Capture the window and fill `out` (cropped, RGBA).
    // If keyEnabled, pixels equal to (kr, kg, kb) become transparent.
    virtual bool grab(Frame& out, const Crop& crop,
                      bool keyEnabled, uint8_t kr, uint8_t kg, uint8_t kb) = 0;
    // Position (screen coordinates) and size of the client area.
    virtual bool geometry(int& x, int& y, int& w, int& h) = 0;

    virtual HWND window() const = 0;
};

// Find a top-level window whose title contains `titleSubstring`
// (ANSI code page, like argv). Returns nullptr when nothing matches.
// Shared by all backends.
HWND findWindowByTitle(const char* titleSubstring);

// One window found by enumerateWindowsWin32(): its handle, its
// title, the owner process name (executable base name without the
// ".exe" suffix) and the window class name, all converted to UTF-8
// (the GUI works in UTF-8). Process and class feed the GUI's
// per-list search filter; either may be empty when it cannot be
// obtained.
struct WindowInfoWin32 {
    HWND hwnd = nullptr;
    std::string titleUtf8;
    std::string processUtf8;
    std::string classUtf8;
};

// List the pickable top-level windows, front to back (EnumWindows
// order): visible, with a non-empty title, and not owned by this
// process (the settings and output windows must not offer
// themselves as sources). Minimized windows are included.
std::vector<WindowInfoWin32> enumerateWindowsWin32();

class Win32Capture : public ICapture {
public:
    ~Win32Capture() override;
    bool findWindow(const char* titleSubstring) override;
    bool openWindow(HWND hwnd) override;
    bool grab(Frame& out, const Crop& crop,
              bool keyEnabled, uint8_t kr, uint8_t kg, uint8_t kb) override;
    bool geometry(int& x, int& y, int& w, int& h) override;

    HWND window() const override { return hwnd_; }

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

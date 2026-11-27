// capture_x11.h -- minimal X11 window capture (Linux prototype).
//
// Finds a window by (part of) its title, reads its pixels, crops a
// rectangle out of it and converts the result to RGBA.
// While converting, the color key is applied: pixels of the front layer
// that match the key color get alpha 0, all others alpha 255.
//
// The pixels are read from the window's own backing pixmap, obtained
// through the XComposite extension (the same approach as OBS's X11
// capture). Reading the screen instead would capture whatever window
// happens to cover the source -- in overlay mode, the overlay itself.
// If XComposite is unavailable, it falls back to reading the window
// directly with XGetImage.
#pragma once

#include <X11/Xlib.h>
#include <cstdint>
#include <string>
#include <vector>

// One captured frame, already cropped and converted to RGBA.
struct Frame {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;  // width * height * 4 bytes
};

// Crop rectangle in window-local coordinates.
// w / h <= 0 means "up to the edge of the window".
struct Crop {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

// One window found by enumerateWindowsX11(): its X window id, its
// title (UTF-8 when _NET_WM_NAME is available), the owner process
// name (from _NET_WM_PID via /proc) and the WM_CLASS class part.
// Process and class feed the GUI's per-list search filter; either
// may be empty when the window does not provide it.
struct WindowInfoX11 {
    Window id = 0;
    std::string title;
    std::string process;
    std::string className;
};

// List all windows that have a non-empty title, walking the window
// tree from the root window. Used by the GUI mode to let the user
// pick sources by title instead of typing a substring.
std::vector<WindowInfoX11> enumerateWindowsX11(Display* dpy);

class X11Capture {
public:
    bool openDisplay();
    // Search all windows for one whose title contains `titleSubstring`.
    bool findWindow(const char* titleSubstring);
    // Bind to a specific window (one returned by
    // enumerateWindowsX11) instead of searching by title.
    bool openWindow(Window w);
    // Capture the window and fill `out` (cropped, RGBA).
    // If keyEnabled, pixels equal to (kr, kg, kb) become transparent.
    bool grab(Frame& out, const Crop& crop,
              bool keyEnabled, uint8_t kr, uint8_t kg, uint8_t kb);
    // Position and size of the window on the screen (root coordinates).
    bool geometry(int& x, int& y, int& w, int& h);
    // True while the found window still exists. A destroyed window
    // makes X requests fail with BadWindow; alive() traps that error
    // instead of letting the default error handler end the process.
    bool alive();

    Display* display() const { return dpy_; }
    Window window() const { return win_; }

private:
    bool searchChildren(Window parent, const char* needle);

    Display* dpy_ = nullptr;
    Window win_ = 0;
    bool redirected_ = false;  // window redirected via XComposite
};

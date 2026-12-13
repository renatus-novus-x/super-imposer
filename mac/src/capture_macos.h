// capture_macos.h -- minimal macOS window capture.
//
// macOS counterpart of the Linux version's capture_x11.h: the Frame /
// Crop structures and the findWindow / grab / geometry interface are
// kept identical so the compositing code reads the same way. Only the
// OS-specific capture mechanism differs.
//
// How it works:
//   - Windows are enumerated with CGWindowListCopyWindowInfo and
//     matched by title substring (kCGWindowName).
//   - Pixels are read with CGWindowListCreateImage, which captures a
//     single window including its occluded parts.
//
// Honest limitations of this minimal implementation (see REVIEW notes):
//   - CGWindowListCreateImage is DEPRECATED since macOS 14. It still
//     works, but the production path per the specification is
//     ScreenCaptureKit (macOS 12.3+); this file is the stopgap.
//   - Screen Recording permission is required. Without it, macOS
//     withholds other apps' window titles (kCGWindowName comes back
//     missing, so findWindow cannot match) and captured images may
//     not contain the window's content.
//   - kCGWindowName may also be missing for windows whose owner did
//     not set a title; there is no fallback matching by owner name.
//
// Coordinates (the part that differs most from X11):
//   - Window bounds from CGWindowListCopyWindowInfo are in POINTS, in
//     the Quartz global display space: origin at the TOP-LEFT of the
//     main display, y growing DOWNWARD. (AppKit's NSWindow frames use
//     a bottom-left origin instead; this class never uses those.)
//   - Captured images are in PIXELS. On a Retina display the image is
//     larger than the bounds by the backing scale factor (usually 2),
//     so pixel size != point size. The scale is derived per grab from
//     image size / bounds size.
//   - Crop rectangles are given in POINTS (the window's own unit,
//     top-left origin, same as the Linux version's window-local
//     coordinates) and converted to pixels inside grab().
#pragma once

#include <cstdint>
#include <string>
#include <vector>

// One captured frame, already cropped and converted to RGBA.
// (Same layout as the Linux version.)
struct Frame {
    int width = 0;   // in pixels
    int height = 0;  // in pixels
    std::vector<uint8_t> rgba;  // width * height * 4 bytes
};

// Crop rectangle in window-local coordinates, in POINTS,
// measured from the window's top-left corner.
// w / h <= 0 means "up to the edge of the window".
struct Crop {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

// One window found by enumerateWindowsMac(): its CGWindowID, its
// title (UTF-8) and the owner application's name (UTF-8; feeds the
// GUI's per-list search filter as the process name). macOS has no
// window-class equivalent, so the GUI's class field stays empty.
struct WindowInfoMac {
    uint32_t id = 0;
    std::string title;
    std::string ownerName;
};

// List all on-screen application windows that have a non-empty
// title, front to back, excluding this process's own windows. Used
// by the GUI mode to let the user pick sources by title. Without
// the Screen Recording permission, other apps' titles are withheld
// by macOS and the list comes back (nearly) empty.
std::vector<WindowInfoMac> enumerateWindowsMac();

class MacCapture {
public:
    // Search all on-screen windows for one whose title contains
    // `titleSubstring`. Stores the CGWindowID on success.
    bool findWindow(const char* titleSubstring);
    // Bind to a specific window (one returned by
    // enumerateWindowsMac) instead of searching by title.
    bool openWindow(uint32_t id);
    // Capture the window and fill `out` (cropped, RGBA, in pixels).
    // If keyEnabled, pixels equal to (kr, kg, kb) become transparent.
    bool grab(Frame& out, const Crop& crop,
              bool keyEnabled, uint8_t kr, uint8_t kg, uint8_t kb);
    // Position and size of the window, in POINTS, in the Quartz
    // global display space (top-left origin of the main display).
    // Returns false when the window is gone or not on screen
    // (e.g. minimized), which the overlay uses to hide itself.
    bool geometry(int& x, int& y, int& w, int& h);
    // True while the found window still exists, on screen or not
    // (a minimized window exists; a closed one does not).
    bool alive();

    uint32_t windowID() const { return windowID_; }
    // Process ID of the application owning the window (0 if gone).
    // The overlay uses it to hand keyboard focus back to that app.
    int ownerPid();

private:
    // Look up the current bounds of windowID_ by re-enumerating the
    // window list. Bounds are returned as doubles (points).
    bool currentBounds(double& x, double& y, double& w, double& h);

    uint32_t windowID_ = 0;  // CGWindowID; 0 = not found yet
};

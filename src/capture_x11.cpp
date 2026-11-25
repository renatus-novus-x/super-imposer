// capture_x11.cpp -- see capture_x11.h
#include "capture_x11.h"

#include <X11/extensions/Xcomposite.h>
#include <X11/Xutil.h>  // XGetPixel / XDestroyImage macros
#include <cstring>
#include <string>

bool X11Capture::openDisplay() {
    dpy_ = XOpenDisplay(nullptr);  // uses the DISPLAY environment variable
    return dpy_ != nullptr;
}

bool X11Capture::searchChildren(Window parent, const char* needle) {
    Window root, parentOf;
    Window* children = nullptr;
    unsigned int count = 0;
    if (!XQueryTree(dpy_, parent, &root, &parentOf, &children, &count))
        return false;
    bool found = false;
    for (unsigned int i = 0; i < count && !found; ++i) {
        char* name = nullptr;
        if (XFetchName(dpy_, children[i], &name) && name) {
            if (std::string(name).find(needle) != std::string::npos) {
                win_ = children[i];
                found = true;
            }
            XFree(name);
        }
        if (!found)
            found = searchChildren(children[i], needle);
    }
    if (children)
        XFree(children);
    return found;
}

bool X11Capture::findWindow(const char* titleSubstring) {
    win_ = 0;
    redirected_ = false;
    if (!searchChildren(DefaultRootWindow(dpy_), titleSubstring))
        return false;
    // Redirect the window so it gets its own backing pixmap, whose
    // content is the window itself, covered or not. Automatic mode
    // keeps the window visible on screen as usual.
    int eventBase = 0, errorBase = 0;
    if (XCompositeQueryExtension(dpy_, &eventBase, &errorBase)) {
        XCompositeRedirectWindow(dpy_, win_, CompositeRedirectAutomatic);
        redirected_ = true;
    }
    return true;
}

bool X11Capture::grab(Frame& out, const Crop& crop,
                      bool keyEnabled, uint8_t kr, uint8_t kg, uint8_t kb) {
    if (!dpy_ || !win_)
        return false;

    XWindowAttributes attr;
    if (!XGetWindowAttributes(dpy_, win_, &attr))
        return false;  // window is gone

    // Clamp the crop rectangle to the actual window size.
    int cx = crop.x < 0 ? 0 : crop.x;
    int cy = crop.y < 0 ? 0 : crop.y;
    int cw = crop.w <= 0 ? attr.width - cx : crop.w;
    int ch = crop.h <= 0 ? attr.height - cy : crop.h;
    if (cx + cw > attr.width) cw = attr.width - cx;
    if (cy + ch > attr.height) ch = attr.height - cy;
    if (cw <= 0 || ch <= 0)
        return false;

    // Read the pixels of just the cropped area, from the window's own
    // backing pixmap when redirected (never from the screen surface).
    Drawable src = win_;
    Pixmap pixmap = 0;
    if (redirected_) {
        pixmap = XCompositeNameWindowPixmap(dpy_, win_);
        if (pixmap)
            src = pixmap;
    }
    XImage* img = XGetImage(dpy_, src, cx, cy, cw, ch, AllPlanes, ZPixmap);
    if (pixmap)
        XFreePixmap(dpy_, pixmap);
    if (!img)
        return false;

    out.width = cw;
    out.height = ch;
    out.rgba.resize(static_cast<size_t>(cw) * ch * 4);

    // Convert to RGBA, applying the color key on the way.
    // (XGetPixel per pixel is slow but keeps this prototype simple.)
    // The channel masks come from the window's visual: for images read
    // from a pixmap, the XImage's own mask fields can be all zero.
    const unsigned long rm = attr.visual->red_mask;
    const unsigned long gm = attr.visual->green_mask;
    const unsigned long bm = attr.visual->blue_mask;
    auto channel = [](unsigned long px, unsigned long mask) -> uint8_t {
        if (!mask)
            return 0;
        int shift = 0;
        while (((mask >> shift) & 1) == 0) ++shift;
        int bits = 0;
        while ((mask >> (shift + bits)) & 1) ++bits;
        unsigned long v = (px & mask) >> shift;
        if (bits < 8)
            v = v * 255 / ((1ul << bits) - 1);
        else if (bits > 8)
            v >>= (bits - 8);
        return static_cast<uint8_t>(v);
    };
    for (int y = 0; y < ch; ++y) {
        for (int x = 0; x < cw; ++x) {
            unsigned long px = XGetPixel(img, x, y);
            uint8_t r = channel(px, rm);
            uint8_t g = channel(px, gm);
            uint8_t b = channel(px, bm);
            uint8_t* dst = &out.rgba[(static_cast<size_t>(y) * cw + x) * 4];
            dst[0] = r;
            dst[1] = g;
            dst[2] = b;
            dst[3] = (keyEnabled && r == kr && g == kg && b == kb) ? 0 : 255;
        }
    }
    XDestroyImage(img);
    return true;
}

bool X11Capture::geometry(int& x, int& y, int& w, int& h) {
    if (!dpy_ || !win_)
        return false;
    XWindowAttributes attr;
    if (!XGetWindowAttributes(dpy_, win_, &attr))
        return false;
    int rx = 0, ry = 0;
    Window child = 0;
    XTranslateCoordinates(dpy_, win_, attr.root, 0, 0, &rx, &ry, &child);
    x = rx;
    y = ry;
    w = attr.width;
    h = attr.height;
    return true;
}

// test_source.cpp -- fake source windows for the prototype.
//
//   test_source A   a fake "emulator" window (640x480): a 28 px menu bar
//                   on top, and below it a picture whose background is the
//                   key color (magenta) with moving opaque objects.
//                   After about 6 seconds it moves its own window once,
//                   so the overlay's following behavior can be checked.
//   test_source B   a fake "video" window (400x300): color stripes and a
//                   moving filled circle.
//
// Pure X11, no toolkit. Redraws about 30 times per second.
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

namespace {

Display* g_dpy = nullptr;
int g_screen = 0;

// Build an X pixel value from 8-bit RGB using the default visual's masks.
unsigned long rgb(int r, int g, int b) {
    Visual* v = DefaultVisual(g_dpy, g_screen);
    auto place = [](unsigned long mask, int value) -> unsigned long {
        if (!mask) return 0;
        int shift = 0;
        while (((mask >> shift) & 1) == 0) ++shift;
        int bits = 0;
        while ((mask >> (shift + bits)) & 1) ++bits;
        return (static_cast<unsigned long>(value >> (8 - bits)) << shift);
    };
    return place(v->red_mask, r) | place(v->green_mask, g) | place(v->blue_mask, b);
}

GC gcWith(unsigned long color) {
    GC gc = XCreateGC(g_dpy, DefaultRootWindow(g_dpy), 0, nullptr);
    XSetForeground(g_dpy, gc, color);
    return gc;
}

void drawA(Window win, int frame) {
    const int W = 640, H = 480, MENU = 28;
    // Menu bar (outside the picture area; must be cropped away).
    GC bar = gcWith(rgb(200, 200, 200));
    XFillRectangle(g_dpy, win, bar, 0, 0, W, MENU);
    GC item = gcWith(rgb(60, 60, 60));
    for (int i = 0; i < 4; ++i)
        XFillRectangle(g_dpy, win, item, 12 + i * 70, 7, 52, 14);
    // Picture background = key color (magenta).
    GC key = gcWith(rgb(255, 0, 255));
    XFillRectangle(g_dpy, win, key, 0, MENU, W, H - MENU);
    // Opaque objects: dark blue blocks and a moving white "ship".
    GC block = gcWith(rgb(20, 40, 160));
    for (int i = 0; i < 5; ++i)
        XFillRectangle(g_dpy, win, block, 40 + i * 120, MENU + 60, 64, 40);
    GC ship = gcWith(rgb(255, 255, 255));
    int sx = (frame * 4) % (W + 120) - 60;
    XFillRectangle(g_dpy, win, ship, sx, MENU + 300, 56, 24);
    GC nose = gcWith(rgb(255, 200, 0));
    XFillRectangle(g_dpy, win, nose, sx + 56, MENU + 308, 14, 8);
    XFreeGC(g_dpy, bar);
    XFreeGC(g_dpy, item);
    XFreeGC(g_dpy, key);
    XFreeGC(g_dpy, block);
    XFreeGC(g_dpy, ship);
    XFreeGC(g_dpy, nose);
}

void drawB(Window win, int frame) {
    const int W = 400, H = 300;
    // Vertical color stripes (the "video" picture).
    static const int kColors[6][3] = {
        {255, 80, 80}, {80, 255, 80}, {80, 80, 255},
        {255, 255, 80}, {80, 255, 255}, {255, 80, 255}};
    for (int i = 0; i < 6; ++i) {
        GC gc = gcWith(rgb(kColors[i][0], kColors[i][1], kColors[i][2]));
        XFillRectangle(g_dpy, win, gc, i * W / 6, 0, W / 6 + 1, H);
        XFreeGC(g_dpy, gc);
    }
    // A moving filled circle.
    GC sun = gcWith(rgb(255, 220, 60));
    int cx = (frame * 3) % (W + 80) - 40;
    XFillArc(g_dpy, win, sun, cx - 30, 110, 60, 60, 0, 360 * 64);
    XFreeGC(g_dpy, sun);
}

}  // namespace

int main(int argc, char** argv) {
    bool isA = argc > 1 && std::strcmp(argv[1], "A") == 0;
    g_dpy = XOpenDisplay(nullptr);
    if (!g_dpy) {
        std::fprintf(stderr, "cannot open X display\n");
        return 1;
    }
    g_screen = DefaultScreen(g_dpy);
    Window root = DefaultRootWindow(g_dpy);

    const int W = isA ? 640 : 400;
    const int H = isA ? 480 : 300;
    const int X = isA ? 80 : 780;
    const int Y = isA ? 60 : 420;
    Window win = XCreateSimpleWindow(g_dpy, root, X, Y, W, H, 0,
                                     BlackPixel(g_dpy, g_screen),
                                     WhitePixel(g_dpy, g_screen));
    XStoreName(g_dpy, win, isA ? "TEST-A (emulator)" : "TEST-B (video)");
    XSelectInput(g_dpy, win, ExposureMask);
    XMapWindow(g_dpy, win);
    XFlush(g_dpy);

    bool moved = false;
    for (int frame = 0;; ++frame) {
        while (XPending(g_dpy)) {
            XEvent ev;
            XNextEvent(g_dpy, &ev);
        }
        if (isA)
            drawA(win, frame);
        else
            drawB(win, frame);
        XFlush(g_dpy);
        // Source A moves itself once, after about 6 seconds.
        if (isA && !moved && frame > 180) {
            XMoveWindow(g_dpy, win, X + 230, Y + 150);
            XFlush(g_dpy);
            moved = true;
            std::printf("TEST-A moved its window to (%d, %d)\n", X + 230, Y + 150);
            std::fflush(stdout);
        }
        usleep(33333);  // about 30 fps
    }
    return 0;
}

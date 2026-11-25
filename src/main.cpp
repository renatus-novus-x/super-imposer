// super-imposer -- minimal prototype (Linux / X11).
//
// Captures two windows, crops each to its picture area, composites them
// with a color key, and shows the result in one of two display modes:
//
//   --overlay (default): a borderless window placed exactly over source
//                        A's picture area. It never takes keyboard focus
//                        and is transparent to mouse clicks, so the
//                        emulator underneath stays fully usable.
//   --window:            a normal, independent output window.
//
// Rendering uses the OpenGL fixed-function pipeline via GLFW:
// two textured quads drawn in layer order. No shaders.
//
// Usage: super-imposer [--window] [--key RRGGBB]
//                      [--title-a STR] [--title-b STR]
//                      [--crop-a X,Y,W,H] [--crop-b X,Y,W,H]
// Sources are found by window title substring: "TEST-A" (front, keyed)
// and "TEST-B" (back) by default. See tools/test_source.cpp for test
// windows. Example with a real emulator:
//   super-imposer --title-a XEiJ --crop-a 4,52,768,512 --key 000000

#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_X11
#include <GLFW/glfw3native.h>
#include <X11/extensions/shape.h>
#include <X11/Xutil.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "capture_x11.h"

namespace {

// Key color of source A (black by default: emulator screens use
// black backgrounds, which is what gets keyed out in practice).
uint8_t g_keyR = 0, g_keyG = 0, g_keyB = 0;

// Crop for source A: the test emulator draws a 28 px menu bar on top of
// its window; the picture area starts below it. Source B is used whole.
// Both can be overridden with --crop-a / --crop-b.
Crop g_cropA{0, 28, 0, 0};
Crop g_cropB{0, 0, 0, 0};
const char* g_titleA = "TEST-A";
const char* g_titleB = "TEST-B";

bool parseCrop(const char* s, Crop& c) {
    int x = 0, y = 0, w = 0, h = 0;
    if (std::sscanf(s, "%d,%d,%d,%d", &x, &y, &w, &h) != 4)
        return false;
    c.x = x; c.y = y; c.w = w; c.h = h;
    return true;
}

// Upload a frame to a texture (full upload when the size changed,
// sub-image upload otherwise).
void uploadTexture(GLuint tex, const Frame& f, int& texW, int& texH) {
    glBindTexture(GL_TEXTURE_2D, tex);
    if (f.width != texW || f.height != texH) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, f.width, f.height, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, f.rgba.data());
        texW = f.width;
        texH = f.height;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, f.width, f.height,
                        GL_RGBA, GL_UNSIGNED_BYTE, f.rgba.data());
    }
}

// Draw one textured quad covering the whole viewport.
// For "fill", the texture is cropped (via texture coordinates) so the
// picture covers the viewport without distortion.
void drawQuad(GLuint tex, int texW, int texH, int viewW, int viewH, bool fill) {
    float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
    if (fill && texW > 0 && texH > 0) {
        double srcAspect = static_cast<double>(texW) / texH;
        double dstAspect = static_cast<double>(viewW) / viewH;
        if (srcAspect > dstAspect) {        // source wider: crop left/right
            double vis = dstAspect / srcAspect;
            u0 = static_cast<float>((1.0 - vis) / 2);
            u1 = static_cast<float>(1.0 - (1.0 - vis) / 2);
        } else {                            // source taller: crop top/bottom
            double vis = srcAspect / dstAspect;
            v0 = static_cast<float>((1.0 - vis) / 2);
            v1 = static_cast<float>(1.0 - (1.0 - vis) / 2);
        }
    }
    glBindTexture(GL_TEXTURE_2D, tex);
    glBegin(GL_QUADS);
    glTexCoord2f(u0, v1); glVertex2f(-1.0f, -1.0f);
    glTexCoord2f(u1, v1); glVertex2f( 1.0f, -1.0f);
    glTexCoord2f(u1, v0); glVertex2f( 1.0f,  1.0f);
    glTexCoord2f(u0, v0); glVertex2f(-1.0f,  1.0f);
    glEnd();
}

// Make the GLFW window click-through and unwilling to take keyboard
// focus, using the X11 window behind it.
void makePassiveOverlay(Display* dpy, GLFWwindow* win) {
    Window xwin = glfwGetX11Window(win);
    // Click-through: set an empty input shape, so all mouse events
    // fall through to the window below.
    Region empty = XCreateRegion();
    XShapeCombineRegion(dpy, xwin, ShapeInput, 0, 0, empty, ShapeSet);
    XDestroyRegion(empty);
    // Do not take keyboard focus: tell the window manager we do not
    // want input focus (the InputHint of WM_HINTS).
    XWMHints* hints = XGetWMHints(dpy, xwin);
    if (!hints)
        hints = XAllocWMHints();
    if (hints) {
        hints->flags |= InputHint;
        hints->input = False;
        XSetWMHints(dpy, xwin, hints);
        XFree(hints);
    }
    XFlush(dpy);
}

}  // namespace

int main(int argc, char** argv) {
    bool overlayMode = true;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--window") == 0) {
            overlayMode = false;
        } else if (std::strcmp(argv[i], "--key") == 0 && i + 1 < argc) {
            unsigned int v = 0;
            std::sscanf(argv[++i], "%x", &v);
            g_keyR = static_cast<uint8_t>(v >> 16);
            g_keyG = static_cast<uint8_t>(v >> 8);
            g_keyB = static_cast<uint8_t>(v);
        } else if (std::strcmp(argv[i], "--title-a") == 0 && i + 1 < argc) {
            g_titleA = argv[++i];
        } else if (std::strcmp(argv[i], "--title-b") == 0 && i + 1 < argc) {
            g_titleB = argv[++i];
        } else if (std::strcmp(argv[i], "--crop-a") == 0 && i + 1 < argc) {
            parseCrop(argv[++i], g_cropA);
        } else if (std::strcmp(argv[i], "--crop-b") == 0 && i + 1 < argc) {
            parseCrop(argv[++i], g_cropB);
        }
    }

    // --- Find and prepare the two sources -------------------------------
    X11Capture capA, capB;
    if (!capA.openDisplay() || !capB.openDisplay()) {
        std::fprintf(stderr, "cannot open X display\n");
        return 1;
    }
    if (!capA.findWindow(g_titleA)) {
        std::fprintf(stderr, "source A window not found (title: %s)\n", g_titleA);
        return 1;
    }
    if (!capB.findWindow(g_titleB)) {
        std::fprintf(stderr, "source B window not found (title: %s)\n", g_titleB);
        return 1;
    }
    Display* dpy = capA.display();

    // --- Create the display window --------------------------------------
    if (!glfwInit()) {
        std::fprintf(stderr, "glfwInit failed\n");
        return 1;
    }
    glfwWindowHint(GLFW_FOCUSED, GLFW_FALSE);  // do not steal focus
    if (overlayMode) {
        glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);
        glfwWindowHint(GLFW_FLOATING, GLFW_TRUE);
    }
    GLFWwindow* win = glfwCreateWindow(640, 452, "super-imposer (prototype)",
                                       nullptr, nullptr);
    if (!win) {
        std::fprintf(stderr, "glfwCreateWindow failed\n");
        return 1;
    }
    glfwMakeContextCurrent(win);
    glfwSwapInterval(1);
    if (overlayMode)
        makePassiveOverlay(dpy, win);

    // --- Fixed-function pipeline setup ----------------------------------
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_ALPHA_TEST);
    glAlphaFunc(GL_GREATER, 0.5f);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);

    GLuint texA = 0, texB = 0;
    glGenTextures(1, &texA);
    glGenTextures(1, &texB);
    int texAW = 0, texAH = 0, texBW = 0, texBH = 0;
    // Emulator layer: nearest (sharp pixels). Back layer: linear.
    glBindTexture(GL_TEXTURE_2D, texA);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, texB);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    Frame frameA, frameB;
    int placedX = -1, placedY = -1, placedW = -1, placedH = -1;

    // --- Main loop: "latest frame wins" ---------------------------------
    while (!glfwWindowShouldClose(win)) {
        // Source A is the reference window: when it is closed, the
        // composite has nothing to attach to, so exit instead of
        // leaving a lone overlay showing the last frame.
        if (!capA.alive()) {
            std::fprintf(stderr, "source A window closed; exiting\n");
            break;
        }
        // Capture the newest frame of each source.
        bool haveA = capA.grab(frameA, g_cropA, true, g_keyR, g_keyG, g_keyB);
        bool haveB = capB.grab(frameB, g_cropB, false, 0, 0, 0);
        if (haveA) uploadTexture(texA, frameA, texAW, texAH);
        if (haveB) uploadTexture(texB, frameB, texBW, texBH);
        static bool debugged = false;
        if (!debugged && std::getenv("SI_DEBUG")) {
            debugged = true;
            auto center = [](const Frame& f) {
                if (f.width == 0) return;
                const uint8_t* p = &f.rgba[(static_cast<size_t>(f.height / 2) * f.width + f.width / 2) * 4];
                std::fprintf(stderr, "  center pixel RGBA = %d %d %d %d\n", p[0], p[1], p[2], p[3]);
            };
            std::fprintf(stderr, "grab A: %s (%dx%d)\n", haveA ? "ok" : "FAILED", frameA.width, frameA.height);
            center(frameA);
            std::fprintf(stderr, "grab B: %s (%dx%d)\n", haveB ? "ok" : "FAILED", frameB.width, frameB.height);
            center(frameB);
        }

        // Overlay mode: follow source A's picture area.
        if (overlayMode) {
            int wx = 0, wy = 0, ww = 0, wh = 0;
            if (capA.geometry(wx, wy, ww, wh) && texAW > 0) {
                int px = wx + g_cropA.x, py = wy + g_cropA.y;
                if (px != placedX || py != placedY) {
                    glfwSetWindowPos(win, px, py);
                    placedX = px;
                    placedY = py;
                }
                if (texAW != placedW || texAH != placedH) {
                    glfwSetWindowSize(win, texAW, texAH);
                    placedW = texAW;
                    placedH = texAH;
                }
            }
        }

        int viewW = 0, viewH = 0;
        glfwGetFramebufferSize(win, &viewW, &viewH);
        glViewport(0, 0, viewW, viewH);
        glClear(GL_COLOR_BUFFER_BIT);
        if (texBW > 0)  // back layer first
            drawQuad(texB, texBW, texBH, viewW, viewH, true);
        if (texAW > 0)  // front layer (keyed) on top
            drawQuad(texA, texAW, texAH, viewW, viewH, false);
        glfwSwapBuffers(win);
        glfwPollEvents();
    }

    glfwDestroyWindow(win);
    glfwTerminate();
    return 0;
}

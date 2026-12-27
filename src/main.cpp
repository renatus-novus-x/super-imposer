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
// Sources are found by window title substring: "XEiJ" (front, keyed)
// and "EARTH (demo)" (back, the demo_earth window) by default. Example with a real emulator:
//   super-imposer --title-a XEiJ --crop-a 4,52,768,512 --key 000000

#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_X11
#include <GLFW/glfw3native.h>
#include <X11/extensions/shape.h>
#include <X11/Xutil.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "capture_x11.h"
#include "camera.h"
#include "gui.h"
#include "instance_lock.h"

namespace {

// Key color of source A (black by default: emulator screens use
// black backgrounds, which is what gets keyed out in practice).
uint8_t g_keyR = 0, g_keyG = 0, g_keyB = 0;

// Crop for source A: the test emulator draws a 28 px menu bar on top of
// its window; the picture area starts below it. Source B is used whole.
// Both can be overridden with --crop-a / --crop-b.
Crop g_cropA{0, 28, 0, 0};
Crop g_cropB{0, 0, 0, 0};
int g_aspectMode = 0;  // 0 = fit (black bars), 1 = stretch
float g_bgBrightness = 1.0f;  // background brightness 0..1
bool g_sendBgBack = false;  // tuck background under foreground on start
const char* g_titleA = "XEiJ";
const char* g_titleB = "EARTH (demo)";
bool g_cameraB = false;       // background from a camera device
std::string g_cameraIdB;      // device id ("" = first device)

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

// Draw one textured quad scaled to the viewport.
// Mode 0 (fit): keep the aspect ratio, black bars where the
// viewport aspect differs. Mode 1 (stretch): fill the viewport,
// changing the aspect ratio. Mode 2 (fill): crop via texture
// coordinates so the picture covers the viewport undistorted.
void drawQuad(GLuint tex, int texW, int texH, int viewW, int viewH, int mode,
              float brightness = 1.0f) {
    float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
    float x0 = -1.0f, y0 = -1.0f, x1 = 1.0f, y1 = 1.0f;
    if (mode == 0 && texW > 0 && texH > 0 && viewW > 0 && viewH > 0) {
        double srcAspect = static_cast<double>(texW) / texH;
        double dstAspect = static_cast<double>(viewW) / viewH;
        if (srcAspect > dstAspect) {        // bars top/bottom
            float s = static_cast<float>(dstAspect / srcAspect);
            y0 = -s;
            y1 = s;
        } else {                            // bars left/right
            float s = static_cast<float>(srcAspect / dstAspect);
            x0 = -s;
            x1 = s;
        }
    }
    if (mode == 2 && texW > 0 && texH > 0) {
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
    glColor3f(brightness, brightness, brightness);
    glBegin(GL_QUADS);
    glTexCoord2f(u0, v1); glVertex2f(x0, y0);
    glTexCoord2f(u1, v1); glVertex2f(x1, y0);
    glTexCoord2f(u1, v0); glVertex2f(x1, y1);
    glTexCoord2f(u0, v0); glVertex2f(x0, y1);
    glEnd();
    glColor3f(1.0f, 1.0f, 1.0f);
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

// GUI mode: started without arguments. The settings window (shared
// gui.cpp, Dear ImGui) lists the open windows; the user picks the
// two sources, adjusts crop and key color, and starts compositing.
// The settings window stays open while compositing and can stop it.
// Source A closing still ends the whole application, as in CLI mode.
int runGuiMode() {
    X11Capture probe, capA, capB, prevA, prevB;
    if (!probe.openDisplay() || !capA.openDisplay() ||
        !capB.openDisplay() || !prevA.openDisplay() ||
        !prevB.openDisplay()) {
        std::fprintf(stderr, "cannot open X display\n");
        return 1;
    }
    Display* dpy = probe.display();

    if (!glfwInit()) {
        std::fprintf(stderr, "glfwInit failed\n");
        return 1;
    }
    GLFWwindow* gui = glfwCreateWindow(1180, 720, "super-imposer " SUPER_IMPOSER_VERSION,
                                       nullptr, nullptr);
    if (!gui) {
        std::fprintf(stderr, "glfwCreateWindow failed\n");
        return 1;
    }
    glfwMakeContextCurrent(gui);
    glfwSwapInterval(1);
    guiInit(gui);

    GuiState st;
    // Compositing state, created by the start action.
    GLFWwindow* out = nullptr;
    GLuint texA = 0, texB = 0;
    int texAW = 0, texAH = 0, texBW = 0, texBH = 0;
    Frame frameA, frameB, framePreview;
    int placedX = -1, placedY = -1, placedW = -1, placedH = -1;
    Crop cropA{0, 0, 0, 0}, cropB{0, 0, 0, 0};
    uint8_t keyR = 0, keyG = 0, keyB = 0;
    bool overlay = true;
    CameraCapture camB, camPreview;
    std::string camPreviewId;
    bool compBgCamera = false;  // background kind of the running composite
    InstanceLock instanceLock;  // held while compositing

    auto stopComposite = [&]() {
        if (out) {
            glfwMakeContextCurrent(out);
            if (texA) glDeleteTextures(1, &texA);
            if (texB) glDeleteTextures(1, &texB);
            texA = texB = 0;
            texAW = texAH = texBW = texBH = 0;
            glfwDestroyWindow(out);
            out = nullptr;
            glfwMakeContextCurrent(gui);
        }
        camB.close();
        instanceLock.release();
        st.compositing = false;
        st.bGone = false;
    };

    GuiCallbacks cb;
    cb.enumerate = [&]() {
        std::vector<GuiWindowInfo> list;
        uint64_t selfGui = static_cast<uint64_t>(glfwGetX11Window(gui));
        uint64_t selfOut =
            out ? static_cast<uint64_t>(glfwGetX11Window(out)) : 0;
        for (const auto& w : enumerateWindowsX11(dpy)) {
            if (static_cast<uint64_t>(w.id) == selfGui ||
                static_cast<uint64_t>(w.id) == selfOut)
                continue;  // never offer our own windows as sources
            list.push_back({static_cast<uint64_t>(w.id), w.title,
                            w.process, w.className});
        }
        return list;
    };
    cb.canSendToBack = true;
    cb.onStart = [&]() {
        if (!guiParseKey(st, keyR, keyG, keyB)) {
            st.statusId = STR_STATUS_KEY_INVALID;
            return;
        }
        // One composite per foreground title: refuse a second
        // instance over the same foreground window.
        {
            std::string fgTitle;
            for (const auto& w : st.windows)
                if (w.id == st.idA) { fgTitle = w.title; break; }
            if (!instanceLock.acquire(fgTitle)) {
                st.statusId = STR_STATUS_ALREADY_RUNNING;
                return;
            }
        }
        if (!capA.openWindow(static_cast<Window>(st.idA))) {
            instanceLock.release();
            st.statusId = STR_STATUS_OPEN_FAILED;
            return;
        }
        compBgCamera = st.bgSourceType == 1;
        if (compBgCamera) {
            // Release the preview's hold on the device first: some
            // drivers allow only one streaming opener.
            camPreview.close();
            camPreviewId.clear();
            if (!camB.open(st.cameraId)) {
                instanceLock.release();
                st.statusId = STR_STATUS_CAMERA_OPEN_FAILED;
                return;
            }
        } else if (!capB.openWindow(static_cast<Window>(st.idB))) {
            instanceLock.release();
            st.statusId = STR_STATUS_OPEN_FAILED;
            return;
        }
        cropA = Crop{st.cropA[0], st.cropA[1], st.cropA[2], st.cropA[3]};
        cropB = Crop{st.cropB[0], st.cropB[1], st.cropB[2], st.cropB[3]};
        overlay = st.displayMode == 0;
        glfwWindowHint(GLFW_FOCUSED, overlay ? GLFW_FALSE : GLFW_TRUE);
        glfwWindowHint(GLFW_DECORATED, overlay ? GLFW_FALSE : GLFW_TRUE);
        glfwWindowHint(GLFW_FLOATING, overlay ? GLFW_TRUE : GLFW_FALSE);
        out = glfwCreateWindow(640, 452, "super-imposer (prototype)",
                               nullptr, nullptr);
        if (!out) {
            camB.close();
            instanceLock.release();
            st.statusId = STR_STATUS_OUTPUT_FAILED;
            return;
        }
        glfwMakeContextCurrent(out);
        glfwSwapInterval(1);
        if (overlay)
            makePassiveOverlay(dpy, out);
        glEnable(GL_TEXTURE_2D);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_ALPHA_TEST);
        glAlphaFunc(GL_GREATER, 0.5f);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glGenTextures(1, &texA);
        glGenTextures(1, &texB);
        texAW = texAH = texBW = texBH = 0;
        glBindTexture(GL_TEXTURE_2D, texA);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindTexture(GL_TEXTURE_2D, texB);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        placedX = placedY = placedW = placedH = -1;
        if (!compBgCamera && st.sendBgBack && st.idB) {
            int ax = 0, ay = 0, aw = 0, ah = 0;
            if (capA.geometry(ax, ay, aw, ah))
                XMoveWindow(dpy, static_cast<Window>(st.idB), ax, ay);
            XLowerWindow(dpy, static_cast<Window>(st.idB));
            XFlush(dpy);
        }
        st.bGone = false;
        st.compositing = true;
        st.statusId = STR_STATUS_COMPOSITING;
        glfwMakeContextCurrent(gui);
    };
    cb.onStop = [&]() {
        stopComposite();
        st.statusId = STR_STATUS_STOPPED;
    };
    cb.grabPreview = [&](bool isA, uint64_t id, GuiPreviewFrame& out) {
        X11Capture& cap = isA ? prevA : prevB;
        if (cap.window() != static_cast<Window>(id) &&
            !cap.openWindow(static_cast<Window>(id)))
            return false;
        if (!cap.grab(framePreview, Crop{0, 0, 0, 0}, false, 0, 0, 0))
            return false;
        out.width = framePreview.width;
        out.height = framePreview.height;
        out.rgba = framePreview.rgba;
        out.cropScale = 1.0f;
        return true;
    };

    cb.enumerateCameras = [&]() {
        std::vector<GuiCameraInfo> list;
        for (const auto& c : enumerateCameras())
            list.push_back({c.id, c.name});
        return list;
    };
    cb.grabCameraPreview = [&](const std::string& id,
                               GuiPreviewFrame& out) {
        if (camPreviewId != id) {
            camPreview.close();
            camPreviewId.clear();
            if (!camPreview.open(id))
                return false;
            camPreviewId = id;
        }
        if (!camPreview.grab(framePreview, Crop{0, 0, 0, 0}))
            return false;
        out.width = framePreview.width;
        out.height = framePreview.height;
        out.rgba = framePreview.rgba;
        out.cropScale = 1.0f;
        return true;
    };

    while (!glfwWindowShouldClose(gui)) {
        glfwPollEvents();
        if (st.compositing && out) {
            if (glfwWindowShouldClose(out)) {
                // The independent output window was closed by hand:
                // stop compositing, keep the settings window.
                stopComposite();
                st.statusId = STR_STATUS_OUTPUT_CLOSED;
            } else {
                if (!capA.alive()) {
                    std::fprintf(stderr,
                                 "source A window closed; exiting\n");
                    break;
                }
                if (!st.bGone &&
                    !(compBgCamera ? camB.alive() : capB.alive())) {
                    st.bGone = true;
                    std::fprintf(stderr,
                                 "source B lost; showing A only\n");
                }
                glfwMakeContextCurrent(out);
                bool haveA = capA.grab(frameA, cropA, true, keyR, keyG, keyB);
                bool haveB = !st.bGone &&
                             (compBgCamera
                                  ? camB.grab(frameB, cropB)
                                  : capB.grab(frameB, cropB, false, 0, 0, 0));
                if (haveA) uploadTexture(texA, frameA, texAW, texAH);
                if (haveB) uploadTexture(texB, frameB, texBW, texBH);
                if (overlay) {
                    int wx = 0, wy = 0, ww = 0, wh = 0;
                    if (capA.geometry(wx, wy, ww, wh) && texAW > 0) {
                        int px = wx + cropA.x, py = wy + cropA.y;
                        if (px != placedX || py != placedY) {
                            glfwSetWindowPos(out, px, py);
                            placedX = px;
                            placedY = py;
                        }
                        if (texAW != placedW || texAH != placedH) {
                            glfwSetWindowSize(out, texAW, texAH);
                            placedW = texAW;
                            placedH = texAH;
                        }
                    }
                }
                int viewW = 0, viewH = 0;
                glfwGetFramebufferSize(out, &viewW, &viewH);
                glViewport(0, 0, viewW, viewH);
                glClear(GL_COLOR_BUFFER_BIT);
                if (!st.bGone && texBW > 0)
                    drawQuad(texB, texBW, texBH, viewW, viewH,
                             st.aspectMode == 1 ? 1 : 2,
                             st.bgBrightness);
                if (texAW > 0)
                    drawQuad(texA, texAW, texAH, viewW, viewH,
                             st.aspectMode);
                glfwSwapBuffers(out);
                glfwMakeContextCurrent(gui);
            }
        }
        guiDrawFrame(gui, st, cb);
        glfwSwapBuffers(gui);
    }

    if (st.compositing)
        stopComposite();
    guiShutdown();
    glfwDestroyWindow(gui);
    glfwTerminate();
    return 0;
}

void printUsage() {
    std::printf(
        "super-imposer %s (built %s)\n"
        "Usage:\n"
        "  super-imposer            open the settings GUI\n"
        "  super-imposer [options]  composite immediately\n"
        "Options:\n"
        "  --title-a STR     source A window title substring (default XEiJ)\n"
        "  --title-b STR     source B window title substring (default EARTH (demo))\n"
        "  --crop-a X,Y,W,H  crop of A (client coordinates; W/H 0 = to the edge)\n"
        "  --crop-b X,Y,W,H  crop of B (client coordinates; W/H 0 = to the edge)\n"
        "  --key RRGGBB      key color of A (default 000000)\n"
        "  --window          independent output window (default: overlay on A)\n"
        "  --aspect MODE     fit (black bars, default) or stretch\n"
        "  --bg-brightness N background brightness 0.0-1.0 (default 1.0)\n"
        "  --tuck-bg         tuck the background window under the foreground (Windows/Linux)\n"
        "  --camera-b [DEV]  background from a camera / HDMI capture device\n"
        "                    (DEV = device id from --list-cameras; omitted = first)\n"
        "  --list-cameras    list camera devices and exit\n"
        "  --version         print version and exit\n"
        "  --help            print this help and exit\n",
        SUPER_IMPOSER_VERSION, SUPER_IMPOSER_BUILD_STAMP);
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--version") == 0) {
            std::printf("super-imposer %s (built %s)\n",
                        SUPER_IMPOSER_VERSION, SUPER_IMPOSER_BUILD_STAMP);
            return 0;
        }
        if (std::strcmp(argv[i], "--help") == 0) {
            printUsage();
            return 0;
        }
        if (std::strcmp(argv[i], "--list-cameras") == 0) {
            for (const auto& c : enumerateCameras())
                std::printf("%s\t%s\n", c.id.c_str(), c.name.c_str());
            return 0;
        }
    }
    // No arguments: open the settings GUI and let the user pick the
    // source windows (see runGuiMode). Any argument at all selects
    // the classic command-line behavior below.
    if (argc == 1)
        return runGuiMode();
    std::fprintf(stderr, "super-imposer %s (built %s)\n",
                 SUPER_IMPOSER_VERSION, SUPER_IMPOSER_BUILD_STAMP);
    bool overlayMode = true;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--tuck-bg") == 0) {
            g_sendBgBack = true;
        } else if (std::strcmp(argv[i], "--window") == 0) {
            overlayMode = false;
        } else if (std::strcmp(argv[i], "--aspect") == 0 && i + 1 < argc) {
            g_aspectMode =
                std::strcmp(argv[++i], "stretch") == 0 ? 1 : 0;
        } else if (std::strcmp(argv[i], "--bg-brightness") == 0 &&
                   i + 1 < argc) {
            g_bgBrightness = static_cast<float>(std::atof(argv[++i]));
            if (g_bgBrightness < 0.0f) g_bgBrightness = 0.0f;
            if (g_bgBrightness > 1.0f) g_bgBrightness = 1.0f;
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
        } else if (std::strcmp(argv[i], "--camera-b") == 0) {
            g_cameraB = true;
            g_cameraIdB.clear();
            if (i + 1 < argc && argv[i + 1][0] != '-')
                g_cameraIdB = argv[++i];
        } else if (std::strncmp(argv[i], "--camera-b=", 11) == 0) {
            g_cameraB = true;
            g_cameraIdB = argv[i] + 11;
        }
    }

    InstanceLock instanceLock;
    if (!instanceLock.acquire(g_titleA)) {
        std::fprintf(stderr,
                     "another super-imposer is already compositing "
                     "foreground \"%s\"; not starting\n", g_titleA);
        return 1;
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
    CameraCapture camB;
    if (g_cameraB) {
        if (!camB.open(g_cameraIdB)) {
            std::fprintf(stderr, "cannot open camera device (%s)\n",
                         g_cameraIdB.empty() ? "first device"
                                             : g_cameraIdB.c_str());
            return 1;
        }
    } else if (!capB.findWindow(g_titleB)) {
        std::fprintf(stderr, "source B window not found (title: %s)\n", g_titleB);
        return 1;
    }
    Display* dpy = capA.display();
    if (!g_cameraB && g_sendBgBack) {
        int ax = 0, ay = 0, aw = 0, ah = 0;
        if (capA.geometry(ax, ay, aw, ah))
            XMoveWindow(dpy, capB.window(), ax, ay);
        XLowerWindow(dpy, capB.window());
        XFlush(dpy);
    }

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
    bool bGone = false;  // source B closed: draw source A alone

    // --- Main loop: "latest frame wins" ---------------------------------
    while (!glfwWindowShouldClose(win)) {
        // Source A is the reference window: when it is closed, the
        // composite has nothing to attach to, so exit instead of
        // leaving a lone overlay showing the last frame.
        if (!capA.alive()) {
            std::fprintf(stderr, "source A window closed; exiting\n");
            break;
        }
        // Source B is the back layer: when it is closed, showing
        // source A alone is the natural composite.
        if (!bGone && !(g_cameraB ? camB.alive() : capB.alive())) {
            bGone = true;
            std::fprintf(stderr, "source B lost; showing A only\n");
        }
        // Capture the newest frame of each source.
        bool haveA = capA.grab(frameA, g_cropA, true, g_keyR, g_keyG, g_keyB);
        bool haveB = !bGone &&
                     (g_cameraB ? camB.grab(frameB, g_cropB)
                                : capB.grab(frameB, g_cropB, false, 0, 0, 0));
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
        if (!bGone && texBW > 0)  // back layer first
            drawQuad(texB, texBW, texBH, viewW, viewH,
                     g_aspectMode == 1 ? 1 : 2,
                     g_bgBrightness);
        if (texAW > 0)  // front layer (keyed) on top
            drawQuad(texA, texAW, texAH, viewW, viewH, g_aspectMode);
        glfwSwapBuffers(win);
        glfwPollEvents();
    }

    glfwDestroyWindow(win);
    glfwTerminate();
    return 0;
}

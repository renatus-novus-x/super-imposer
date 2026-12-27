// super-imposer -- minimal prototype (Windows).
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
//                      [--capture auto|wgc|print] [--camera-b [DEV]]
//                      [--pos X,Y]  (initial position, --window mode)
// Sources are found by window title substring: "XEiJ" (front, keyed)
// and "EARTH (demo)" (back, the demo_earth window) by default.

#ifndef WINVER
#define WINVER 0x0A00         // Windows 10 (per-monitor DPI awareness)
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#include "capture_win32.h"
#include "capture_wgc.h"
#include "camera.h"
#include "gui.h"
#include "instance_lock.h"

namespace {

// Key color of source A (black by default: emulator screens use
// black backgrounds, which is what gets keyed out in practice).
uint8_t g_keyR = 0, g_keyG = 0, g_keyB = 0;

// Crop for source A: the test emulator draws a 28 px menu bar on top of
// its client area; the picture area starts below it. Source B is used
// whole. Both can be overridden with --crop-a / --crop-b.
Crop g_cropA{0, 28, 0, 0};
Crop g_cropB{0, 0, 0, 0};
int g_aspectMode = 0;  // 0 = fit (black bars), 1 = stretch
float g_bgBrightness = 1.0f;  // background brightness 0..1
bool g_sendBgBack = false;  // tuck background under foreground on start
const char* g_titleA = "XEiJ";
const char* g_titleB = "EARTH (demo)";
int g_posX = -1, g_posY = -1;  // --pos: initial position (--window mode)
bool g_cameraB = false;        // background from a camera device
std::string g_cameraIdB;       // device id ("" = first device)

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
// focus, using the Win32 window behind it.
void makePassiveOverlay(GLFWwindow* win) {
    HWND hwnd = glfwGetWin32Window(win);
    // (GWL_EXSTYLE is the same index for GetWindowLongPtr; the GWLP_
    // spelling of it is missing from some MinGW header sets.)
    LONG_PTR ex = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
    ex |= WS_EX_LAYERED       // required companion of TRANSPARENT
          | WS_EX_TRANSPARENT // mouse input falls through to below
          | WS_EX_NOACTIVATE; // never take keyboard focus
    SetWindowLongPtr(hwnd, GWL_EXSTYLE, ex);
}

// A source counts as gone when its window is destroyed OR hidden.
// Some applications (Java AWT frames with a hide-on-close policy are
// the known case) only hide their window when the user clicks its
// close button: the handle stays alive, IsWindow keeps answering
// true, and capture backends keep receiving the hidden window's
// surface -- so a bare IsWindow check composites a phantom forever
// and the application never ends (field report, 2026-11-25).
// IsWindowVisible follows the WS_VISIBLE flag, so a merely covered
// or minimized window still counts as present; only a window the
// owner deliberately hid (or one that no longer exists) is gone.
bool windowGone(HWND hwnd) {
    return !hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd);
}

}  // namespace

// Capture backend choice (--capture): Auto prefers Windows Graphics
// Capture and falls back to PrintWindow, Wgc makes Graphics Capture
// mandatory, Print forces the PrintWindow backend.
enum class CaptureMode { Auto, Wgc, Print };

// GUI mode: started without arguments. The settings window (shared
// gui.cpp, Dear ImGui) lists the open windows; the user picks the
// two sources, adjusts crop and key color, and starts compositing.
// The settings window stays open while compositing and can stop it.
// Source A closing still ends the whole application, as in CLI mode.
int runGuiMode() {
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
    st.showCaptureMode = true;
    // Compositing state, created by the start action.
    std::unique_ptr<ICapture> capA, capB;
    // Preview captures for the selection screen, recreated when the
    // selected window or the capture mode changes.
    std::unique_ptr<ICapture> prevA, prevB;
    HWND prevIdA = nullptr, prevIdB = nullptr;
    int prevModeA = -1, prevModeB = -1;
    Frame framePreview;
    GLFWwindow* out = nullptr;
    GLuint texA = 0, texB = 0;
    int texAW = 0, texAH = 0, texBW = 0, texBH = 0;
    Frame frameA, frameB;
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
        capA.reset();
        capB.reset();
        camB.close();
        instanceLock.release();
        st.compositing = false;
        st.bGone = false;
    };

    // Create a capture backend bound to a specific window, honoring
    // the GUI's capture mode choice (same policy as the CLI's
    // makeCapture, but by window handle instead of by title).
    auto makeCaptureForId = [&](HWND hwnd) -> std::unique_ptr<ICapture> {
        if (st.captureMode != 2) {  // not Print: try Graphics Capture
            if (auto wgc = createWgcCapture()) {
                if (wgc->openWindow(hwnd))
                    return wgc;
                if (st.captureMode == 1)
                    return nullptr;  // Graphics Capture was mandatory
            } else if (st.captureMode == 1) {
                return nullptr;
            }
        }
        auto pw = std::make_unique<Win32Capture>();
        if (!pw->openWindow(hwnd))
            return nullptr;
        return pw;
    };

    GuiCallbacks cb;
    cb.enumerate = [&]() {
        std::vector<GuiWindowInfo> list;
        for (const auto& w : enumerateWindowsWin32())
            list.push_back({static_cast<uint64_t>(
                                reinterpret_cast<uintptr_t>(w.hwnd)),
                            w.titleUtf8, w.processUtf8, w.classUtf8});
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
        capA = makeCaptureForId(reinterpret_cast<HWND>(
            static_cast<uintptr_t>(st.idA)));
        if (!capA) {
            instanceLock.release();
            st.statusId = STR_STATUS_CAPTURE_FAILED;
            return;
        }
        compBgCamera = st.bgSourceType == 1;
        if (compBgCamera) {
            // Release the preview's hold on the device first: some
            // drivers allow only one streaming opener.
            camPreview.close();
            camPreviewId.clear();
            if (!camB.open(st.cameraId)) {
                capA.reset();
                instanceLock.release();
                st.statusId = STR_STATUS_CAMERA_OPEN_FAILED;
                return;
            }
        } else {
            capB = makeCaptureForId(reinterpret_cast<HWND>(
                static_cast<uintptr_t>(st.idB)));
            if (!capB) {
                capA.reset();
                instanceLock.release();
                st.statusId = STR_STATUS_CAPTURE_FAILED;
                return;
            }
        }
        cropA = Crop{st.cropA[0], st.cropA[1], st.cropA[2], st.cropA[3]};
        cropB = Crop{st.cropB[0], st.cropB[1], st.cropB[2], st.cropB[3]};
        overlay = st.displayMode == 0;
        glfwWindowHint(GLFW_FOCUSED, GLFW_FALSE);  // do not steal focus
        glfwWindowHint(GLFW_DECORATED, overlay ? GLFW_FALSE : GLFW_TRUE);
        glfwWindowHint(GLFW_FLOATING, overlay ? GLFW_TRUE : GLFW_FALSE);
        out = glfwCreateWindow(640, 452, "super-imposer (prototype)",
                               nullptr, nullptr);
        if (!out) {
            capA.reset();
            capB.reset();
            camB.close();
            instanceLock.release();
            st.statusId = STR_STATUS_OUTPUT_FAILED;
            return;
        }
        glfwMakeContextCurrent(out);
        glfwSwapInterval(1);
        if (overlay)
            makePassiveOverlay(out);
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
        st.bGone = false;
        if (!compBgCamera && st.sendBgBack && st.idB && st.idA) {
            RECT ra{};
            if (GetWindowRect(reinterpret_cast<HWND>(
                                  static_cast<uintptr_t>(st.idA)),
                              &ra))
                SetWindowPos(reinterpret_cast<HWND>(
                                 static_cast<uintptr_t>(st.idB)),
                             HWND_BOTTOM, ra.left, ra.top, 0, 0,
                             SWP_NOSIZE | SWP_NOACTIVATE);
        }
        st.compositing = true;
        st.statusId = STR_STATUS_COMPOSITING;
        glfwMakeContextCurrent(gui);
    };
    cb.onStop = [&]() {
        stopComposite();
        st.statusId = STR_STATUS_STOPPED;
    };
    cb.grabPreview = [&](bool isA, uint64_t id, GuiPreviewFrame& out) {
        // The preview uses the same backend policy as compositing,
        // so what the user sees is what will be captured (with
        // PrintWindow, actively rendering windows may fail here
        // exactly as they would while compositing).
        std::unique_ptr<ICapture>& cap = isA ? prevA : prevB;
        HWND& bound = isA ? prevIdA : prevIdB;
        int& boundMode = isA ? prevModeA : prevModeB;
        HWND hwnd =
            reinterpret_cast<HWND>(static_cast<uintptr_t>(id));
        if (!cap || bound != hwnd || boundMode != st.captureMode) {
            cap = makeCaptureForId(hwnd);
            bound = hwnd;
            boundMode = st.captureMode;
            if (!cap)
                return false;
        }
        if (!cap->grab(framePreview, Crop{0, 0, 0, 0}, false, 0, 0, 0))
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
        if (st.compositing && out && capA && (compBgCamera || capB)) {
            if (glfwWindowShouldClose(out)) {
                stopComposite();
                st.statusId = STR_STATUS_OUTPUT_CLOSED;
            } else {
                if (windowGone(capA->window())) {
                    std::fprintf(stderr,
                                 "source A window closed; exiting\n");
                    break;
                }
                if (!st.bGone &&
                    !(compBgCamera ? camB.alive()
                                    : !windowGone(capB->window()))) {
                    st.bGone = true;
                    std::fprintf(stderr,
                                 "source B lost; showing A only\n");
                }
                glfwMakeContextCurrent(out);
                bool haveA = capA->grab(frameA, cropA, true, keyR, keyG, keyB);
                bool haveB = !st.bGone &&
                             (compBgCamera
                                  ? camB.grab(frameB, cropB)
                                  : capB->grab(frameB, cropB, false, 0, 0, 0));
                if (haveA) uploadTexture(texA, frameA, texAW, texAH);
                if (haveB) uploadTexture(texB, frameB, texBW, texBH);
                if (overlay) {
                    int wx = 0, wy = 0, ww = 0, wh = 0;
                    if (capA->geometry(wx, wy, ww, wh) && texAW > 0) {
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
        "  --capture MODE    capture backend: auto | wgc | print (default auto)\n"
        "  --camera-b [DEV]  background from a camera / HDMI capture device\n"
        "                    (DEV = device id from --list-cameras; omitted = first)\n"
        "  --list-cameras    list camera devices and exit\n"
        "  --pos X,Y         output window position (verification aid)\n"
        "  --version         print version and exit\n"
        "  --help            print this help and exit\n",
        SUPER_IMPOSER_VERSION, SUPER_IMPOSER_BUILD_STAMP);
}

int main(int argc, char** argv) {
    // Physical pixel coordinates everywhere: capture surfaces are in
    // physical pixels, and a DPI-unaware process would be given
    // virtualized (scaled) window coordinates by Win32 instead, which
    // would misplace the overlay and the crop on scaled displays.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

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
    CaptureMode captureMode = CaptureMode::Auto;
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
        } else if (std::strcmp(argv[i], "--capture") == 0 && i + 1 < argc) {
            const char* v = argv[++i];
            if (std::strcmp(v, "wgc") == 0)
                captureMode = CaptureMode::Wgc;
            else if (std::strcmp(v, "print") == 0)
                captureMode = CaptureMode::Print;
            else
                captureMode = CaptureMode::Auto;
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
        } else if (std::strcmp(argv[i], "--pos") == 0 && i + 1 < argc) {
            int x = 0, y = 0;
            if (std::sscanf(argv[++i], "%d,%d", &x, &y) == 2) {
                g_posX = x;
                g_posY = y;
            }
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
    // Windows Graphics Capture is the default backend: it reads the
    // window's compositor surface without asking the window to redraw
    // itself, so actively rendering emulators are not disturbed (the
    // PrintWindow backend makes them flicker black). Auto falls back
    // to PrintWindow per source when Graphics Capture cannot start.
    auto makeCapture = [&](const char* title, const char* label)
        -> std::unique_ptr<ICapture> {
        if (captureMode != CaptureMode::Print && findWindowByTitle(title)) {
            if (auto wgc = createWgcCapture()) {
                if (wgc->findWindow(title))
                    return wgc;
                if (captureMode == CaptureMode::Wgc) {
                    std::fprintf(stderr,
                                 "Windows Graphics Capture could not capture "
                                 "source %s (title: %s)\n", label, title);
                    return nullptr;
                }
                std::fprintf(stderr,
                             "note: Windows Graphics Capture unavailable for "
                             "source %s, falling back to PrintWindow\n", label);
            } else if (captureMode == CaptureMode::Wgc) {
                std::fprintf(stderr,
                             "Windows Graphics Capture is not supported "
                             "on this system\n");
                return nullptr;
            }
        }
        auto pw = std::make_unique<Win32Capture>();
        if (!pw->findWindow(title)) {
            std::fprintf(stderr, "source %s window not found (title: %s)\n",
                         label, title);
            return nullptr;
        }
        return pw;
    };
    auto capA = makeCapture(g_titleA, "A");
    if (!capA)
        return 1;
    CameraCapture camB;
    std::unique_ptr<ICapture> capB;
    if (g_cameraB) {
        if (!camB.open(g_cameraIdB)) {
            std::fprintf(stderr, "cannot open camera device (%s)\n",
                         g_cameraIdB.empty() ? "first device"
                                             : g_cameraIdB.c_str());
            return 1;
        }
    } else {
        capB = makeCapture(g_titleB, "B");
        if (!capB)
            return 1;
    }
    if (!g_cameraB && g_sendBgBack && capB->window() && capA->window()) {
        RECT ra{};
        if (GetWindowRect(capA->window(), &ra))
            SetWindowPos(capB->window(), HWND_BOTTOM, ra.left, ra.top,
                         0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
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
        makePassiveOverlay(win);
    else if (g_posX >= 0 && g_posY >= 0)
        glfwSetWindowPos(win, g_posX, g_posY);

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
        if (windowGone(capA->window())) {
            std::fprintf(stderr, "source A window closed; exiting\n");
            break;
        }
        // Source B is the back layer: when it is closed, showing
        // source A alone is the natural composite.
        if (!bGone &&
            !(g_cameraB ? camB.alive() : !windowGone(capB->window()))) {
            bGone = true;
            std::fprintf(stderr, "source B lost; showing A only\n");
        }
        // Capture the newest frame of each source.
        bool haveA = capA->grab(frameA, g_cropA, true, g_keyR, g_keyG, g_keyB);
        bool haveB = !bGone &&
                     (g_cameraB ? camB.grab(frameB, g_cropB)
                                : capB->grab(frameB, g_cropB, false, 0, 0, 0));
        if (haveA) uploadTexture(texA, frameA, texAW, texAH);
        if (haveB) uploadTexture(texB, frameB, texBW, texBH);
        static int dbgFrame = 0;
        ++dbgFrame;
        if (std::getenv("SI_DEBUG") && (dbgFrame == 1 || dbgFrame % 120 == 0)) {
            auto center = [](const Frame& f) {
                if (f.width == 0) return;
                const uint8_t* p = &f.rgba[(static_cast<size_t>(f.height / 2) * f.width + f.width / 2) * 4];
                std::fprintf(stderr, "  center pixel RGBA = %d %d %d %d\n", p[0], p[1], p[2], p[3]);
            };
            std::fprintf(stderr, "[frame %d] grab A: %s (%dx%d)\n", dbgFrame, haveA ? "ok" : "FAILED", frameA.width, frameA.height);
            center(frameA);
            std::fprintf(stderr, "[frame %d] grab B: %s (%dx%d)\n", dbgFrame, haveB ? "ok" : "FAILED", frameB.width, frameB.height);
            center(frameB);
        }

        // Overlay mode: follow source A's picture area.
        if (overlayMode) {
            int wx = 0, wy = 0, ww = 0, wh = 0;
            if (capA->geometry(wx, wy, ww, wh) && texAW > 0) {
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

// super-imposer -- minimal prototype (macOS).
//
// macOS counterpart of the Linux version's src/main.cpp. The flow is
// identical: capture two windows, crop each to its picture area,
// composite them with a color key, and show the result in one of two
// display modes:
//
//   --overlay (default): a borderless window placed exactly over
//                        source A's picture area. It never takes
//                        keyboard focus and ignores mouse events, so
//                        the emulator underneath stays fully usable.
//   --window:            a normal, independent output window.
//
// Rendering uses the OpenGL fixed-function pipeline via GLFW.
// IMPORTANT: on macOS this only works with the LEGACY OpenGL 2.1
// profile. Do not request a core profile or a context version of
// 3.2+ (GLFW_OPENGL_PROFILE / GLFW_CONTEXT_VERSION_* hints): macOS
// would hand out a core-profile context and the fixed-function
// pipeline would disappear. With no version hints, GLFW creates a
// 2.1 legacy context, which has everything this program needs.
//
// Capturing other apps' windows requires the Screen Recording
// permission (System Settings > Privacy & Security > Screen
// Recording). Without it, window titles are hidden from us and
// captures come back without content. The program asks at startup
// via CGPreflightScreenCaptureAccess / CGRequestScreenCaptureAccess.
//
// Usage: super-imposer-mac [--window] [--key RRGGBB]
//                          [--title-a STR] [--title-b STR]
//                          [--crop-a X,Y,W,H] [--crop-b X,Y,W,H]
// Sources are found by window title substring: "XEiJ" (front,
// keyed) and "EARTH (demo)" (back) by default. Crop values are in POINTS (see capture_macos.h).

#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3native.h>

#import <Cocoa/Cocoa.h>
#include <ApplicationServices/ApplicationServices.h>
#include <CoreGraphics/CGRemoteOperation.h>  // CGPreflightScreenCaptureAccess

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "capture_macos.h"
#include "camera.h"
#include "gui.h"
#include "instance_lock.h"

namespace {

// Key color of source A (black by default: emulator screens use
// black backgrounds, which is what gets keyed out in practice).
uint8_t g_keyR = 0, g_keyG = 0, g_keyB = 0;

// Crop for source A: the test emulator draws a 28 pt menu bar on top
// of its window; the picture area starts below it. Source B is used
// whole. Both can be overridden with --crop-a / --crop-b.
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
// sub-image upload otherwise). Identical to the Linux version.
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

// Draw one textured quad scaled to the viewport. Mode 0 (fit):
// keep the aspect ratio, black bars where it differs. Mode 1
// (stretch): fill, changing the aspect. Mode 2 (fill): crop via
// texture coordinates, covering undistorted. Identical to Linux.
void drawQuad(GLuint tex, int texW, int texH, int viewW, int viewH, int mode,
              float brightness = 1.0f) {
    float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
    float x0 = -1.0f, y0 = -1.0f, x1 = 1.0f, y1 = 1.0f;
    if (mode == 0 && texW > 0 && texH > 0 && viewW > 0 && viewH > 0) {
        double srcAspect = static_cast<double>(texW) / texH;
        double dstAspect = static_cast<double>(viewW) / viewH;
        if (srcAspect > dstAspect) {
            float s = static_cast<float>(dstAspect / srcAspect);
            y0 = -s;
            y1 = s;
        } else {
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

// Make the GLFW window a passive overlay: click-through, floating,
// present on all Spaces, and shown without activating this app.
//
// Limitations of doing this without an NSWindow subclass (which GLFW
// does not let us inject):
//   - A truly non-activating window on macOS is an NSPanel with
//     NSWindowStyleMaskNonactivatingPanel. What we can do here is
//     rely on two facts: a borderless NSWindow does not become key
//     by default, and with ignoresMouseEvents it cannot be clicked
//     at all. In practice the overlay therefore never takes keyboard
//     focus, but this is "best effort", not a guarantee.
//     TO VERIFY on real hardware (focus behavior, fullscreen apps).
void makePassiveOverlay(GLFWwindow* win) {
    NSWindow* nswin = glfwGetCocoaWindow(win);
    if (!nswin)
        return;
    // Click-through: all mouse events land on the window below.
    [nswin setIgnoresMouseEvents:YES];
    // Float above normal windows, including other apps' windows.
    [nswin setLevel:NSFloatingWindowLevel];
    // Appear on every Space, and also over fullscreen apps.
    [nswin setCollectionBehavior:
               NSWindowCollectionBehaviorCanJoinAllSpaces |
               NSWindowCollectionBehaviorFullScreenAuxiliary];
    [nswin setHasShadow:NO];
    // Show the window without activating this application.
    [nswin orderFrontRegardless];
    // Never hold keyboard focus: if GLFW made this window key when
    // creating/showing it, give that up. Together with
    // ignoresMouseEvents this keeps both clicks and typing going to
    // the foreground window underneath (verified necessary on real
    // hardware: without it the foreground terminal got neither).
    if ([nswin isKeyWindow])
        [nswin resignKeyWindow];
}

// Hand activation back to the foreground source's application, so
// keyboard input goes to the window under the overlay. Starting
// compositing from the settings GUI otherwise leaves this app
// active and the foreground window unfocused.
void activateOwnerApp(MacCapture& cap) {
    int pid = cap.ownerPid();
    if (pid <= 0)
        return;
    NSRunningApplication* app =
        [NSRunningApplication runningApplicationWithProcessIdentifier:pid];
    if (app)
        [app activateWithOptions:NSApplicationActivateIgnoringOtherApps];
}

// Tuck the background window under the foreground window (macOS).
// Moving another app's window needs the Accessibility permission;
// without it we ask once (system prompt) and otherwise do nothing.
// The window is matched by CGWindowID through the private
// _AXUIElementGetWindow, falling back to geometry matching.
// Lowering is not available via Accessibility, so after moving we
// re-activate the foreground app, which brings it in front.
extern "C" AXError _AXUIElementGetWindow(AXUIElementRef, CGWindowID*);

bool tuckBackgroundUnderForeground(MacCapture& capA, MacCapture& capB) {
    NSDictionary* opts = @{(__bridge id)kAXTrustedCheckOptionPrompt: @YES};
    if (!AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)opts)) {
        std::fprintf(stderr,
                     "super-imposer: tuck-bg needs the Accessibility "
                     "permission (System Settings > Privacy & Security "
                     "> Accessibility); skipping\n");
        return false;
    }
    int ax = 0, ay = 0, aw = 0, ah = 0;
    int bx = 0, by = 0, bw = 0, bh = 0;
    if (!capA.geometry(ax, ay, aw, ah) || !capB.geometry(bx, by, bw, bh))
        return false;
    int pid = capB.ownerPid();
    if (pid <= 0)
        return false;
    AXUIElementRef app = AXUIElementCreateApplication(pid);
    if (!app)
        return false;
    CFArrayRef windows = nullptr;
    AXUIElementCopyAttributeValues(app, kAXWindowsAttribute, 0, 100,
                                   &windows);
    bool moved = false;
    if (windows) {
        AXUIElementRef target = nullptr;
        const CFIndex n = CFArrayGetCount(windows);
        for (CFIndex i = 0; i < n && !target; ++i) {
            AXUIElementRef w =
                (AXUIElementRef)CFArrayGetValueAtIndex(windows, i);
            CGWindowID wid = 0;
            if (_AXUIElementGetWindow(w, &wid) == kAXErrorSuccess &&
                wid == capB.windowID())
                target = w;
        }
        if (!target) {  // fallback: match by position and size
            for (CFIndex i = 0; i < n && !target; ++i) {
                AXUIElementRef w =
                    (AXUIElementRef)CFArrayGetValueAtIndex(windows, i);
                CFTypeRef posRef = nullptr, sizeRef = nullptr;
                CGPoint p = {0, 0};
                CGSize s = {0, 0};
                if (AXUIElementCopyAttributeValue(
                        w, kAXPositionAttribute, &posRef) ==
                        kAXErrorSuccess &&
                    AXUIElementCopyAttributeValue(
                        w, kAXSizeAttribute, &sizeRef) == kAXErrorSuccess &&
                    AXValueGetValue((AXValueRef)posRef,
                                    kAXValueTypeCGPoint, &p) &&
                    AXValueGetValue((AXValueRef)sizeRef,
                                    kAXValueTypeCGSize, &s) &&
                    (int)p.x == bx && (int)p.y == by &&
                    (int)s.width == bw && (int)s.height == bh)
                    target = w;
                if (posRef) CFRelease(posRef);
                if (sizeRef) CFRelease(sizeRef);
            }
        }
        if (target) {
            CGPoint dest = {(CGFloat)ax, (CGFloat)ay};
            AXValueRef v =
                AXValueCreate(kAXValueTypeCGPoint, &dest);
            if (v) {
                moved = AXUIElementSetAttributeValue(
                            target, kAXPositionAttribute, v) ==
                        kAXErrorSuccess;
                CFRelease(v);
            }
        }
        CFRelease(windows);
    }
    CFRelease(app);
    if (moved)
        activateOwnerApp(capA);  // foreground back in front
    return moved;
}

// Startup permission flow (macOS), following the pattern of common
// macOS utilities: explain why each permission is needed, let the
// user open the exact System Settings pane, and trigger the system
// prompt so this app appears in that pane's list.
//   - Screen Recording: required to list and capture windows.
//   - Accessibility: required to tuck the background window under
//     the foreground window.
bool macUiIsJapanese() {
    NSString* lang = [[NSLocale preferredLanguages] firstObject];
    return lang && [lang hasPrefix:@"ja"];
}

void openPrivacyPane(NSString* pane) {
    NSString* url = [NSString stringWithFormat:
        @"x-apple.systempreferences:com.apple.preference.security?%@",
        pane];
    [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:url]];
}

void requestOnePermission(bool japanese, NSString* titleJa,
                          NSString* titleEn, NSString* bodyJa,
                          NSString* bodyEn, NSString* pane) {
    NSAlert* alert = [[NSAlert alloc] init];
    [alert setAlertStyle:NSAlertStyleInformational];
    [alert setMessageText:japanese ? titleJa : titleEn];
    [alert setInformativeText:japanese ? bodyJa : bodyEn];
    [alert addButtonWithTitle:japanese ? @"システム設定を開く"
                                       : @"Open System Settings"];
    [alert addButtonWithTitle:japanese ? @"あとで" : @"Later"];
    [NSApp activateIgnoringOtherApps:YES];
    if ([alert runModal] == NSAlertFirstButtonReturn)
        openPrivacyPane(pane);
    [alert release];
}

void requestMacPermissionsAtStartup() {
    const bool ja = macUiIsJapanese();
    if (!CGPreflightScreenCaptureAccess()) {
        // Adds this app to the Screen Recording list (and may show
        // the system prompt itself).
        CGRequestScreenCaptureAccess();
        requestOnePermission(
            ja,
            @"画面収録の許可が必要です",
            @"Screen Recording permission is needed",
            @"super-imposer は、合成する2つのウインドウの一覧表示と取り込みに"
            @"「画面収録」の許可を使います。システム設定の"
            @"「プライバシーとセキュリティ → 画面収録」で "
            @"super-imposer-mac を有効にしてください。"
            @"許可した後はプログラムを再起動してください。",
            @"super-imposer uses Screen Recording permission to list "
            @"and capture the two windows it composites. Enable "
            @"super-imposer-mac under System Settings -> Privacy & "
            @"Security -> Screen Recording, then restart the program.",
            @"Privacy_ScreenCapture");
    }
    if (!AXIsProcessTrusted()) {
        NSDictionary* opts =
            @{(__bridge id)kAXTrustedCheckOptionPrompt: @YES};
        AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)opts);
        requestOnePermission(
            ja,
            @"アクセシビリティの許可が必要です",
            @"Accessibility permission is needed",
            @"super-imposer は、背景ウインドウを前景ウインドウの下に回す機能に"
            @"「アクセシビリティ」の許可を使います。システム設定の"
            @"「プライバシーとセキュリティ → アクセシビリティ」で "
            @"super-imposer-mac を有効にしてください。",
            @"super-imposer uses Accessibility permission to tuck the "
            @"background window under the foreground window. Enable "
            @"super-imposer-mac under System Settings -> Privacy & "
            @"Security -> Accessibility.",
            @"Privacy_Accessibility");
    }
}

}  // namespace

// GUI mode: started without arguments. The settings window (shared
// gui.cpp, Dear ImGui) lists the open windows; the user picks the
// two sources, adjusts crop and key color, and starts compositing.
// The settings window stays open while compositing and can stop it.
// Source A closing still ends the whole application, as in CLI mode.
// Runs inside the caller's autorelease pool.
int runGuiMode() {
    bool havePermission = CGPreflightScreenCaptureAccess();

    MacCapture capA, capB, prevA, prevB;
    Frame framePreview;

    if (!glfwInit()) {
        std::fprintf(stderr, "glfwInit failed\n");
        return 1;
    }
    // Explain and request Screen Recording + Accessibility, opening
    // the matching System Settings panes (common macOS pattern).
    requestMacPermissionsAtStartup();
    havePermission = CGPreflightScreenCaptureAccess();
    // No OpenGL version / profile hints, as in CLI mode: the legacy
    // 2.1 context is what both the fixed-function composite and the
    // OpenGL2 ImGui backend are written against.
    GLFWwindow* gui = glfwCreateWindow(1180, 720, "super-imposer " SUPER_IMPOSER_VERSION,
                                       nullptr, nullptr);
    if (!gui) {
        std::fprintf(stderr, "glfwCreateWindow failed\n");
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(gui);
    glfwSwapInterval(1);
    guiInit(gui);

    GuiState st;
    if (!havePermission)
        st.emptyNoteId = STR_EMPTY_MAC;
    // Compositing state, created by the start action.
    GLFWwindow* out = nullptr;
    GLuint texA = 0, texB = 0;
    int texAW = 0, texAH = 0, texBW = 0, texBH = 0;
    Frame frameA, frameB;
    int placedX = -1, placedY = -1, placedW = -1, placedH = -1;
    Crop cropA{0, 0, 0, 0}, cropB{0, 0, 0, 0};
    uint8_t keyR = 0, keyG = 0, keyB = 0;
    bool overlay = true;
    bool overlayShown = true;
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
    cb.canSendToBack = true;  // via Accessibility permission
    cb.enumerate = [&]() {
        std::vector<GuiWindowInfo> list;
        for (const auto& w : enumerateWindowsMac())
            list.push_back({w.id, w.title, w.ownerName, ""});
        return list;
    };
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
        if (!capA.openWindow(static_cast<uint32_t>(st.idA))) {
            instanceLock.release();
            st.statusId = STR_STATUS_OPEN_FAILED;
            return;
        }
        compBgCamera = st.bgSourceType == 1;
        if (compBgCamera) {
            // Release the preview's hold on the device first: some
            // drivers allow only one streaming opener. Camera crop
            // values are frame pixels (unlike window crops, which
            // are points), matching the backend's grab().
            camPreview.close();
            camPreviewId.clear();
            if (!camB.open(st.cameraId)) {
                instanceLock.release();
                st.statusId = STR_STATUS_CAMERA_OPEN_FAILED;
                return;
            }
        } else if (!capB.openWindow(static_cast<uint32_t>(st.idB))) {
            instanceLock.release();
            st.statusId = STR_STATUS_OPEN_FAILED;
            return;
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
            camB.close();
            instanceLock.release();
            st.statusId = STR_STATUS_OUTPUT_FAILED;
            return;
        }
        glfwMakeContextCurrent(out);
        glfwSwapInterval(1);
        if (!compBgCamera && st.sendBgBack)
            tuckBackgroundUnderForeground(capA, capB);
        if (overlay) {
            makePassiveOverlay(out);
            activateOwnerApp(capA);
        }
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
        overlayShown = true;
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
        MacCapture& cap = isA ? prevA : prevB;
        if (cap.windowID() != static_cast<uint32_t>(id) &&
            !cap.openWindow(static_cast<uint32_t>(id)))
            return false;
        if (!cap.grab(framePreview, Crop{0, 0, 0, 0}, false, 0, 0, 0))
            return false;
        out.width = framePreview.width;
        out.height = framePreview.height;
        out.rgba = framePreview.rgba;
        // Crops are in points, frames in pixels: report the ratio
        // so the GUI can place the crop rectangle (2 on Retina).
        int gx = 0, gy = 0, gw = 0, gh = 0;
        out.cropScale =
            (cap.geometry(gx, gy, gw, gh) && gw > 0)
                ? static_cast<float>(framePreview.width) / gw
                : 1.0f;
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
        // Camera frames have no point/pixel distinction: the crop
        // rectangle is in frame pixels, so no scaling.
        out.cropScale = 1.0f;
        return true;
    };

    while (!glfwWindowShouldClose(gui)) {
        glfwPollEvents();
        if (st.compositing && out) {
            if (glfwWindowShouldClose(out)) {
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
                    // Same follow logic as CLI mode (points).
                    int wx = 0, wy = 0, ww = 0, wh = 0;
                    if (capA.geometry(wx, wy, ww, wh)) {
                        if (!overlayShown) {
                            glfwShowWindow(out);
                            overlayShown = true;
                        }
                        int px = wx + cropA.x, py = wy + cropA.y;
                        int pw = cropA.w <= 0 ? ww - cropA.x : cropA.w;
                        int ph = cropA.h <= 0 ? wh - cropA.y : cropA.h;
                        if (pw < 1) pw = 1;
                        if (ph < 1) ph = 1;
                        if (px != placedX || py != placedY) {
                            glfwSetWindowPos(out, px, py);
                            placedX = px;
                            placedY = py;
                        }
                        if (pw != placedW || ph != placedH) {
                            glfwSetWindowSize(out, pw, ph);
                            placedW = pw;
                            placedH = ph;
                        }
                    } else if (overlayShown) {
                        glfwHideWindow(out);
                        overlayShown = false;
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
        "  --tuck-bg         tuck the background window under the foreground\n"
        "  --camera-b [DEV]  background from a camera / HDMI capture device\n"
        "                    (DEV = device id from --list-cameras; omitted = first;\n"
        "                    --crop-b is then in frame pixels, not points)\n"
        "  --list-cameras    list camera devices and exit\n"
        "  --version         print version and exit\n"
        "  --help            print this help and exit\n",
        SUPER_IMPOSER_VERSION, SUPER_IMPOSER_BUILD_STAMP);
}

int main(int argc, char** argv) {
    @autoreleasepool {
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
        // No arguments: open the settings GUI and let the user pick
        // the source windows (see runGuiMode). Any argument at all
        // selects the classic command-line behavior below.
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

        // --- Screen Recording permission ----------------------------
        // Without it, other apps' window titles are hidden and window
        // captures come back empty. Ask once at startup; if the user
        // has already denied, macOS shows nothing here and the user
        // must enable it in System Settings instead.
        if (!CGPreflightScreenCaptureAccess()) {
            std::fprintf(stderr,
                         "super-imposer: Screen Recording permission "
                         "not granted; requesting...\n");
            CGRequestScreenCaptureAccess();
        }

        InstanceLock instanceLock;
        if (!instanceLock.acquire(g_titleA)) {
                std::fprintf(stderr,
                                         "another super-imposer is already compositing "
                                         "foreground \"%s\"; not starting\n", g_titleA);
                return 1;
        }
        // --- Find and prepare the two sources -----------------------
        MacCapture capA, capB;
        if (!capA.findWindow(g_titleA)) {
            std::fprintf(stderr, "source A window not found (title: %s)\n",
                         g_titleA);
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
            std::fprintf(stderr, "source B window not found (title: %s)\n",
                         g_titleB);
            return 1;
        }

        // --- Create the display window ------------------------------
        if (!glfwInit()) {
            std::fprintf(stderr, "glfwInit failed\n");
            return 1;
        }
        // NOTE: no OpenGL version / profile hints here on purpose.
        // The defaults give a legacy OpenGL 2.1 context on macOS;
        // asking for 3.2+ core would remove the fixed-function
        // pipeline this program is written against.
        glfwWindowHint(GLFW_FOCUSED, GLFW_FALSE);  // do not steal focus
        if (overlayMode) {
            glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);
            glfwWindowHint(GLFW_FLOATING, GLFW_TRUE);
        }
        GLFWwindow* win = glfwCreateWindow(640, 452,
                                           "super-imposer (prototype)",
                                           nullptr, nullptr);
        if (!win) {
            std::fprintf(stderr, "glfwCreateWindow failed\n");
            glfwTerminate();
            return 1;
        }
        glfwMakeContextCurrent(win);
        glfwSwapInterval(1);
        if (!g_cameraB && g_sendBgBack)
            tuckBackgroundUnderForeground(capA, capB);
        if (overlayMode) {
            makePassiveOverlay(win);
            activateOwnerApp(capA);
        }

        // --- Fixed-function pipeline setup --------------------------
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
        bool overlayShown = true;

        // --- Main loop: "latest frame wins" -------------------------
        while (!glfwWindowShouldClose(win)) {
            // Source A is the reference window: when it is closed,
            // the composite has nothing to attach to, so exit
            // instead of leaving a lone overlay showing the last
            // frame.
            if (!capA.alive()) {
                std::fprintf(stderr, "source A window closed; exiting\n");
                break;
            }
            // Source B is the back layer: when it is closed,
            // showing source A alone is the natural composite.
            if (!bGone && !(g_cameraB ? camB.alive() : capB.alive())) {
                bGone = true;
                std::fprintf(stderr,
                             "source B lost; showing A only\n");
            }
            // Capture the newest frame of each source.
            bool haveA = capA.grab(frameA, g_cropA, true,
                                   g_keyR, g_keyG, g_keyB);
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
            // Positions and sizes here are in POINTS. Quartz window
            // bounds (CGWindowList) and GLFW window positions share
            // the same space -- origin at the top-left of the main
            // display, y growing downward -- so the values can be
            // passed through directly. (Multi-display setups:
            // TO VERIFY on real hardware.)
            if (overlayMode) {
                int wx = 0, wy = 0, ww = 0, wh = 0;
                if (capA.geometry(wx, wy, ww, wh)) {
                    if (!overlayShown) {
                        glfwShowWindow(win);
                        overlayShown = true;
                    }
                    int px = wx + g_cropA.x, py = wy + g_cropA.y;
                    int pw = g_cropA.w <= 0 ? ww - g_cropA.x : g_cropA.w;
                    int ph = g_cropA.h <= 0 ? wh - g_cropA.y : g_cropA.h;
                    if (pw < 1) pw = 1;
                    if (ph < 1) ph = 1;
                    if (px != placedX || py != placedY) {
                        glfwSetWindowPos(win, px, py);
                        placedX = px;
                        placedY = py;
                    }
                    if (pw != placedW || ph != placedH) {
                        glfwSetWindowSize(win, pw, ph);
                        placedW = pw;
                        placedH = ph;
                    }
                } else if (overlayShown) {
                    // Source is minimized or gone: hide the overlay
                    // instead of leaving a stale picture behind.
                    glfwHideWindow(win);
                    overlayShown = false;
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
}

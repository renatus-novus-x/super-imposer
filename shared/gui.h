// gui.h -- settings window for super-imposer (shared by all platforms).
//
// When the program is started without command-line arguments, it
// opens this GUI instead of compositing right away: the user picks
// the two source windows from a list of window titles and presses
// the start button. Settings that are normally left at their
// defaults (crop rectangles, key color, display and capture modes)
// live under a collapsed "Advanced" header and are only shown on
// demand. The compositing itself is unchanged; this file only draws
// the settings window (Dear ImGui on a dedicated GLFW window) and
// talks to the platform main through the callbacks below.
//
// The UI is bilingual (Japanese / English), switchable at runtime
// from the window's Language menu; the initial language follows the
// OS display language. All UI strings go through the string table
// indexed by GuiStrId, so platform mains report status by id, not
// by literal text.
//
// Platform differences are kept out of this file: the platform main
// provides window enumeration (id + UTF-8 title, plus the owner
// process name and window class where the platform has them, for
// the per-list search filter) and the start/stop actions. The window id is the platform's native window
// handle widened to uint64_t (HWND on Windows, CGWindowID on macOS,
// Window on X11).
#pragma once

#include <GLFW/glfw3.h>

#include "version.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct GuiWindowInfo {
    uint64_t id = 0;
    std::string title;      // UTF-8
    std::string process;    // owner process / app name, UTF-8 (may be
                            // empty when the platform cannot provide it)
    std::string className;  // window class, UTF-8 (Windows class name,
                            // X11 WM_CLASS; empty on macOS)
};

// One camera device that may serve as the background source
// instead of a window (UVC webcam, HDMI capture dongle, ...).
// Mirrors CameraDeviceInfo in camera.h; duplicated here so this
// header does not depend on the platform capture headers.
struct GuiCameraInfo {
    std::string id;    // platform device id
    std::string name;  // human-readable device name, UTF-8
};

// String table ids for every piece of UI text. The order must match
// the tables in gui.cpp.
enum GuiStrId {
    STR_SELECT_WINDOWS = 0,
    STR_REFRESH,
    STR_SOURCE_A,
    STR_SOURCE_B,
    STR_EMPTY_DEFAULT,
    STR_EMPTY_MAC,
    STR_ADVANCED,
    STR_CROP_A,
    STR_CROP_B,
    STR_CROP_HINT,
    STR_KEY_COLOR,
    STR_KEY_BLACK,
    STR_KEY_MAGENTA,
    STR_KEY_INVALID,
    STR_DISPLAY,
    STR_ASPECT,
    STR_ASPECT_FIT,
    STR_ASPECT_STRETCH,
    STR_BG_BRIGHTNESS,
    STR_SEND_BG_BACK,
    STR_OVERLAY,
    STR_WINDOW_MODE,
    STR_CAPTURE,
    STR_CAPTURE_AUTO,
    STR_CAPTURE_WGC,
    STR_CAPTURE_PRINT,
    STR_START,
    STR_STOP,
    STR_COMPOSITING,
    STR_B_GONE,
    STR_A_CLOSE_NOTE,
    STR_MENU_LANGUAGE,
    STR_ARGS_PREFIX,
    STR_STATUS_LOST,
    STR_STATUS_KEY_INVALID,
    STR_STATUS_OPEN_FAILED,
    STR_STATUS_CAPTURE_FAILED,
    STR_STATUS_OUTPUT_FAILED,
    STR_STATUS_COMPOSITING,
    STR_STATUS_STOPPED,
    STR_STATUS_OUTPUT_CLOSED,
    STR_SEARCH_HINT,
    STR_PREVIEW,
    STR_PREVIEW_NONE,
    STR_PREVIEW_FAILED,
    STR_PREVIEW_NOTE,
    STR_PREVIEW_KEY,
    STR_PREVIEW_NOTE_CROP_ONLY,
    STR_BG_WINDOW,
    STR_BG_CAMERA,
    STR_CAMERA_NONE,
    STR_STATUS_CAMERA_OPEN_FAILED,
    STR_STATUS_ALREADY_RUNNING,
    GUI_STR_COUNT
};

// One whole-window frame for the selection-screen preview, RGBA,
// uncropped and without keying. cropScale converts crop-rectangle
// coordinates to frame pixels (1.0 except on macOS, where crops are
// in points and frames in pixels).
struct GuiPreviewFrame {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;  // width * height * 4 bytes
    float cropScale = 1.0f;
};

struct GuiState {
    std::vector<GuiWindowInfo> windows;  // result of the last enumeration
    uint64_t idA = 0;  // selected source A window id (0 = none)
    uint64_t idB = 0;  // selected source B window id (0 = none)
    int bgSourceType = 0;  // background source: 0 = window, 1 = camera
    std::vector<GuiCameraInfo> cameras;  // last camera enumeration
    std::string cameraId;  // selected camera device id ("" = none)
    char searchA[128] = "";  // per-list filter text (source A list)
    char searchB[128] = "";  // per-list filter text (source B list)
    int cropA[4] = {0, 0, 0, 0};  // x, y, w, h (w/h 0 = to the edge)
    int cropB[4] = {0, 0, 0, 0};
    // Emulator profiles fill the crop as an initial value when a
    // known emulator window is picked; once the user edits a crop
    // by hand, the profile never reapplies in this session.
    bool cropTouchedA = false;
    bool cropTouchedB = false;
    uint64_t profileIdA = 0, profileIdB = 0;  // window profiled
    int profileWA = 0, profileHA = 0;         // ... at this size
    int profileWB = 0, profileHB = 0;
    char keyHex[8] = "000000";    // key color as RRGGBB text
    bool previewKey = false;      // show the keyed-out area of the
                                  // front preview as a checkerboard
                                  // (off by default: at first sight
                                  // the checkerboard reads as damage
                                  // to the picture, not as keying)
    int displayMode = 0;          // 0 = attached overlay, 1 = window
    int aspectMode = 0;           // 0 = fit (black bars), 1 = stretch
    float bgBrightness = 1.0f;    // background layer brightness 0..1
    bool sendBgBack = false;      // move the background window under the foreground on start
    int captureMode = 0;          // 0 = auto, 1 = Graphics Capture,
                                  // 2 = PrintWindow (Windows only)
    bool showCaptureMode = false;
    bool compositing = false;     // set by the platform main
    bool bGone = false;           // source B closed while compositing
    int lang = -1;                // UI language: -1 = follow the OS,
                                  // 0 = Japanese, 1 = English
    int statusId = -1;            // GuiStrId of the status line (-1 = none)
    int emptyNoteId = -1;         // GuiStrId of the note shown when no
                                  // window is listed (-1 = the default)
    double lastRefresh = -100.0;  // ImGui time of the last enumeration
};

struct GuiCallbacks {
    // List the windows that may be picked (already filtered: no
    // empty titles, not this program's own windows).
    std::function<std::vector<GuiWindowInfo>()> enumerate;
    // Start compositing with the current GuiState. The platform main
    // sets st.compositing / st.statusId to report the outcome.
    std::function<void()> onStart;
    // Stop compositing and return to the selection screen.
    std::function<void()> onStop;
    // Grab the whole window `id` for the selection-screen preview
    // (isA tells which source it is, so the platform can keep one
    // capture object per source). Called at most ~15 times a second
    // per source while the selection screen is shown. May be left
    // empty, in which case the preview panes show a placeholder.
    std::function<bool(bool isA, uint64_t id, GuiPreviewFrame& out)>
        grabPreview;
    // List the camera devices that may be picked as the background
    // source. May be left empty, in which case the background
    // column offers windows only (no Window/Camera toggle).
    std::function<std::vector<GuiCameraInfo>()> enumerateCameras;
    // Grab the latest frame of camera `id` for the background
    // preview (whole frame, uncropped). Same cadence as
    // grabPreview. May be left empty with enumerateCameras.
    std::function<bool(const std::string& id, GuiPreviewFrame& out)>
        grabCameraPreview;
    // Whether this platform can lower another app's window
    // (Windows/Linux yes, macOS no). Gates the checkbox.
    bool canSendToBack = false;
};

// Initialize Dear ImGui on the given GLFW window (its OpenGL context
// must be current). The Japanese font (M PLUS 1p) is embedded in the
// binary, so no font file is needed at runtime, and the atlas is
// built from the font's full glyph set: window titles containing
// kanji outside the Joyo/Jinmeiyo lists, arrows, or other symbols
// still render (a ranged atlas would show '?' for them). The
// compositing windows use a different context and are not affected.
bool guiInit(GLFWwindow* win);
void guiShutdown();

// Draw one frame of the settings window (NewFrame .. Render,
// including clearing the framebuffer). The caller swaps buffers.
void guiDrawFrame(GLFWwindow* win, GuiState& st, const GuiCallbacks& cb);

// Parse st.keyHex ("RRGGBB") into components. False when invalid.
bool guiParseKey(const GuiState& st, uint8_t& r, uint8_t& g, uint8_t& b);

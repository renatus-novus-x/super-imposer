// gui.cpp -- the settings window implementation (see gui.h).
//
// One borderless ImGui window fills the GLFW window. The layout is:
//   [menu bar: Language]
//   "Select the windows..."  [Refresh] | Preview
//   front list / back list             |   Front: <title> [live image,
//   > Advanced (collapsed by default:  |     keyed area optionally
//      crops / key color / display /   |     checkered, crop framed]
//      capture / args line)            |   Back: <title>  [live image]
//   [Start compositing]
//   status line
// While compositing, the window shows a compact panel instead
// (compositing state, the two titles, a stop button).
//
// All visible text comes from the string tables below (Japanese /
// English); the Language menu switches the table at runtime. The
// initial language follows the OS display language.
#include "gui.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "fonts/mplus1p_font.h"
#include "imgui.h"
#include "imgui_impl_glfw.h"
#ifdef __APPLE__
#include "imgui_impl_opengl2.h"
#else
#include "imgui_impl_opengl3.h"
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX  // keep std::min / std::max usable (preview code)
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#endif

namespace {

// ----------------------------------------------------------------
// String tables. The order must match GuiStrId in gui.h.
const char* const kStrJa[GUI_STR_COUNT] = {
    "合成するウインドウを選んでください",
    "更新",
    "前景",
    "背景",
    "ウインドウが見つかりません。対象のアプリを起動してから「更新」を押してください。",
    "画面収録の許可がないため、他のアプリのウインドウが表示されません。システム設定 → "
    "プライバシーとセキュリティ → 画面収録 で super-imposer "
    "を許可してから、「更新」を押してください。",
    "詳細設定",
    "切り取り（前景）",
    "切り取り（背景）",
    "w / h の 0 は「端まで」です。",
    "抜き色",
    "黒",
    "マゼンタ",
    "6桁の16進数で入力してください",
    "表示",
    "アスペクト比",
    "黒帯（既定）",
    "引き伸ばし",
    "背景の明るさ",
    "開始時に背景ウインドウを前景ウインドウの下に重ねる",
    "貼り付きオーバーレイ",
    "独立ウインドウ",
    "取り込み",
    "自動",
    "Graphics Capture",
    "PrintWindow",
    "合成を開始",
    "停止",
    "合成中",
    "（閉じられたため、前景のみ表示しています）",
    "前景のウインドウを閉じると、アプリケーションも終了します。",
    "言語",
    "相当する引数: ",
    "選択していたウインドウが閉じられました。一覧から選び直してください。",
    "抜き色が正しくありません。",
    "選択したウインドウを開けませんでした。",
    "選択したウインドウの取り込みを開始できませんでした。",
    "出力ウインドウを作れませんでした。",
    "合成中です。",
    "停止しました。",
    "出力ウインドウが閉じられたため停止しました。",
    "タイトル、プロセス名で検索",
    "プレビュー",
    "未選択",
    "取得できません",
    "市松＝抜き色で透明になる部分、黄色枠＝切り取り範囲。プレビューをドラッグで切り取り指定、ダブルクリックで全体に戻ります",
    "プレビューで抜き色を市松表示",
    "黄色枠＝切り取り範囲。プレビューをドラッグで切り取り指定、ダブルクリックで全体に戻ります（抜き色の市松表示は詳細設定で有効化できます）",
    "ウインドウ",
    "カメラ",
    "カメラが見つかりません。カメラやHDMIキャプチャ機器を接続してから「更新」を押してください。",
    "選択したカメラを開けませんでした。",
    "同じ前景ウインドウで既に合成中です。先に起動している super-imposer を停止してください。",
};

const char* const kStrEn[GUI_STR_COUNT] = {
    "Select the windows to composite",
    "Refresh",
    "Foreground",
    "Background",
    "No windows found. Start the target apps, then press Refresh.",
    "Other apps' windows are hidden because Screen Recording "
    "permission is not granted. Allow super-imposer under System "
    "Settings > Privacy & Security > Screen Recording, then press "
    "Refresh.",
    "Advanced",
    "Crop (front)",
    "Crop (back)",
    "A w / h of 0 means \"to the edge\".",
    "Key color",
    "Black",
    "Magenta",
    "Enter 6 hex digits",
    "Display",
    "Aspect",
    "Black bars (default)",
    "Stretch",
    "Background brightness",
    "Tuck background window under foreground on start",
    "Attached overlay",
    "Independent window",
    "Capture",
    "Auto",
    "Graphics Capture",
    "PrintWindow",
    "Start compositing",
    "Stop",
    "Compositing",
    "(closed; showing the front only)",
    "Closing the front window quits the application.",
    "Language",
    "Equivalent arguments: ",
    "A selected window was closed. Please pick again from the list.",
    "The key color is invalid.",
    "Could not open the selected window.",
    "Could not start capturing the selected window.",
    "Could not create the output window.",
    "Compositing.",
    "Stopped.",
    "Stopped because the output window was closed.",
    "Search title or process name",
    "Preview",
    "Not selected",
    "Could not capture",
    "Checkerboard: keyed-out area. Yellow frame: crop area. Drag on a preview to set the crop; double-click resets to the whole window.",
    "Show keyed area as checkerboard in preview",
    "Yellow frame: crop area. Drag on a preview to set the crop; "
    "double-click resets to the whole window. (The keyed-area "
    "checkerboard can be enabled under Advanced settings.)",
    "Window",
    "Camera",
    "No cameras found. Connect a camera or HDMI capture device, "
    "then press Refresh.",
    "Could not open the selected camera.",
    "Another super-imposer is already compositing this foreground window. Stop it first.",
};

// The table of the language currently being drawn; set at the top of
// every frame from GuiState::lang.
const char* const* g_str = kStrJa;

const char* S(GuiStrId id) { return g_str[id]; }

// 0 = Japanese, 1 = English, from the OS display language.
int detectOsLanguage() {
#ifdef _WIN32
    LANGID id = GetUserDefaultUILanguage();
    return PRIMARYLANGID(id) == LANG_JAPANESE ? 0 : 1;
#elif defined(__APPLE__)
    int result = 1;
    CFArrayRef langs = CFLocaleCopyPreferredLanguages();
    if (langs) {
        if (CFArrayGetCount(langs) > 0) {
            CFStringRef first =
                static_cast<CFStringRef>(CFArrayGetValueAtIndex(langs, 0));
            char buf[16] = {};
            if (CFStringGetCString(first, buf, sizeof(buf),
                                   kCFStringEncodingUTF8))
                result = std::strncmp(buf, "ja", 2) == 0 ? 0 : 1;
        }
        CFRelease(langs);
    }
    return result;
#else
    const char* loc = std::getenv("LC_ALL");
    if (!loc || !*loc)
        loc = std::getenv("LC_MESSAGES");
    if (!loc || !*loc)
        loc = std::getenv("LANG");
    return (loc && std::strncmp(loc, "ja", 2) == 0) ? 0 : 1;
#endif
}

// Window titles with control characters would break the list layout
// (and could smuggle in ImGui id separators); flatten them to spaces.
std::string sanitizeTitle(const std::string& t) {
    std::string out = t;
    for (char& c : out) {
        unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x20 || u == 0x7f)
            c = ' ';
    }
    return out;
}

std::string titleOf(const GuiState& st, uint64_t id) {
    for (const auto& w : st.windows)
        if (w.id == id)
            return w.title;
    return "";
}

std::string cameraNameOf(const GuiState& st, const std::string& id) {
    for (const auto& c : st.cameras)
        if (c.id == id)
            return c.name;
    return id;
}

// Substring test with ASCII case folding. Folding only bytes below
// 0x80 is safe on UTF-8 text: multibyte sequences never contain
// bytes in the ASCII range, so Japanese text passes through and
// matches as-is.
bool containsFolded(const std::string& hay, const std::string& needle) {
    if (needle.empty())
        return true;
    if (needle.size() > hay.size())
        return false;
    auto fold = [](char c) {
        return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a')
                                      : c;
    };
    for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        size_t j = 0;
        while (j < needle.size() && fold(hay[i + j]) == fold(needle[j]))
            ++j;
        if (j == needle.size())
            return true;
    }
    return false;
}

std::string trimTerm(const char* s) {
    std::string t = s ? s : "";
    size_t b = t.find_first_not_of(" \t");
    size_t e = t.find_last_not_of(" \t");
    return b == std::string::npos ? "" : t.substr(b, e - b + 1);
}

// A window matches the filter when the term appears in its title,
// its owner process name, or its window class (the three fields
// VIZEN's source search also uses). An empty term matches all.
bool windowMatches(const GuiWindowInfo& w, const std::string& term) {
    return term.empty() || containsFolded(w.title, term) ||
           containsFolded(w.process, term) ||
           containsFolded(w.className, term);
}

// One window list (source A or B) with its own search field above
// it. `self` is the selection variable of this list, `other` the
// selection of the other list: the other list's window cannot be
// picked here. Filtering only hides rows; a selection whose window
// is filtered out stays selected.
void windowList(GuiState& st, const char* label, const char* idStr,
                uint64_t& self, uint64_t other, float rows,
                char* searchBuf, size_t searchBufSize) {
    if (label && *label)
        ImGui::TextUnformatted(label);
    ImGui::PushID(idStr);
    std::string term = trimTerm(searchBuf);
    int hits = 0;
    for (const auto& w : st.windows)
        if (windowMatches(w, term))
            ++hits;
    ImGui::SetNextItemWidth(-76.0f);
    ImGui::InputTextWithHint("##search", S(STR_SEARCH_HINT), searchBuf,
                             searchBufSize);
    ImGui::SameLine();
    char cbuf[32];
    std::snprintf(cbuf, sizeof(cbuf), "%d / %d", hits,
                  static_cast<int>(st.windows.size()));
    ImGui::TextUnformatted(cbuf);
    float h = ImGui::GetTextLineHeightWithSpacing() * rows + 8.0f;
    if (ImGui::BeginListBox("##list", ImVec2(-FLT_MIN, h))) {
        for (const auto& w : st.windows) {
            if (!windowMatches(w, term))
                continue;
            std::string item = w.title + "##" + std::to_string(w.id);
            bool disabled = (w.id == other);
            ImGui::BeginDisabled(disabled);
            float rowX = ImGui::GetCursorPosX();
            if (ImGui::Selectable(item.c_str(), w.id == self))
                self = w.id;
            if (!w.process.empty()) {
                // The selectable spans the full row width, so place
                // the process name by absolute offset, right after
                // the title text.
                float tx = rowX + ImGui::CalcTextSize(w.title.c_str()).x +
                           14.0f;
                ImGui::SameLine(tx);
                ImGui::TextColored(ImVec4(0.55f, 0.55f, 0.62f, 1.0f),
                                   "(%s)", w.process.c_str());
            }
            ImGui::EndDisabled();
        }
        ImGui::EndListBox();
    }
    ImGui::PopID();
}

bool cropRow(const char* label, const char* idStr, int v[4]) {
    bool changed = false;
    ImGui::PushID(idStr);
    ImGui::TextUnformatted(label);
    ImGui::SameLine(150.0f);
    const char* names[4] = {"x", "y", "w", "h"};
    for (int i = 0; i < 4; i++) {
        if (i > 0)
            ImGui::SameLine();
        ImGui::TextUnformatted(names[i]);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(64.0f);
        ImGui::PushID(i);
        if (ImGui::InputInt("##v", &v[i], 0, 0))
            changed = true;  // letter shown to the left
        ImGui::PopID();
    }
    ImGui::PopID();
    return changed;
}

void refreshList(GuiState& st, const GuiCallbacks& cb) {
    st.windows = cb.enumerate();
    for (auto& w : st.windows) {
        w.title = sanitizeTitle(w.title);
        w.process = sanitizeTitle(w.process);
        w.className = sanitizeTitle(w.className);
    }
    st.lastRefresh = ImGui::GetTime();
    auto alive = [&](uint64_t id) {
        if (id == 0)
            return true;
        for (const auto& w : st.windows)
            if (w.id == id)
                return true;
        return false;
    };
    bool bAlive = st.bgSourceType == 1 || alive(st.idB);
    if (!alive(st.idA) || !bAlive) {
        st.idA = alive(st.idA) ? st.idA : 0;
        st.idB = alive(st.idB) ? st.idB : 0;
        if (!st.compositing)
            st.statusId = STR_STATUS_LOST;
    }
    if (cb.enumerateCameras) {
        st.cameras = cb.enumerateCameras();
        for (auto& c : st.cameras)
            c.name = sanitizeTitle(c.name);
        bool camAlive = st.cameraId.empty();
        for (const auto& c : st.cameras)
            if (c.id == st.cameraId)
                camAlive = true;
        if (!camAlive) {
            st.cameraId.clear();
            if (!st.compositing && st.bgSourceType == 1)
                st.statusId = STR_STATUS_LOST;
        }
    }
}

// ----------------------------------------------------------------
// Emulator profiles: when a known emulator window is picked, fill
// the crop with the guest picture area as an initial value. The
// crop is derived from the captured frame size (constant chrome
// subtracted) and validated by aspect ratio; when the size does
// not match the expected geometry, no profile is applied and the
// crop is left alone. A crop the user edited by hand is never
// overwritten (GuiState::cropTouchedA/B).
//
// XEiJ (measured 2026-12-13, XEiJ 0.26.10.08 on Linux and
// XEiJ+t 0.26.07.08+t17 on Windows): the drawing canvas sits at
// (4, 58) on Linux and (4, 55) on Windows inside the window, with
// size (clientW-8) x (clientH - top - 4) at every window size.
// The canvas holds the guest picture (768x512 by default) plus,
// when shown, the software keyboard below it (~104 px at 768 px
// width), giving canvas aspects of 768/616 with the keyboard and
// 768/512 without. The crop covers the guest picture only.
bool xeijProfileCrop(const std::string& title,
                     const std::vector<uint8_t>& rgba, int frameW,
                     int frameH, float cropScale, int out[4]) {
    if (title.find("XEiJ") == std::string::npos || frameW <= 0 ||
        frameH <= 0 || cropScale <= 0.0f)
        return false;
    // Frame pixels -> crop coordinates (points on macOS).
    int w = static_cast<int>(frameW / cropScale + 0.5f);
    int h = static_cast<int>(frameH / cropScale + 0.5f);
#if defined(_WIN32)
    const int top = 55;
#elif defined(__APPLE__)
    // macOS frame includes the 28 pt title bar and XEiJ's own
    // title/menu rows below it (measured 2026-12-13: window
    // 776x671, guest picture starts at y=81).
    const int top = 81;
#else
    const int top = 58;
#endif
    int canvasW = w - 8;
    int canvasH = h - top - 4;
    if (canvasW < 160 || canvasH < 120)
        return false;
    // Validate by the space left below the 768x512-proportioned
    // guest picture: either ~nothing (software keyboard hidden)
    // or a keyboard strip (about 0.10-0.14 of the canvas width,
    // varying by OS chrome). Anything else is unexpected
    // geometry: do not guess.
    int guestH = static_cast<int>(canvasW * 512.0 / 768.0 + 0.5);
    double rest = static_cast<double>(canvasH - guestH) / canvasW;
    if (std::abs(rest) < 0.02)
        guestH = canvasH;  // software keyboard hidden
    else if (rest < 0.06 || rest > 0.20)
        return false;
    out[0] = 4;
    out[1] = top;
    out[2] = canvasW;
    out[3] = guestH;
    // Refine with XEiJ's colored frame around the guest picture:
    // a horizontal line of one saturated color spanning most of
    // the canvas width marks the top and bottom frame edges.
    // This absorbs per-OS chrome differences the constants miss.
    if (rgba.size() >= static_cast<size_t>(frameW) * frameH * 4) {
        auto frameRow = [&](int y, int& r, int& g, int& b) {
            // Dominant sampled color in the row; true when it is
            // saturated (not black/gray chrome) and covers most
            // of the canvas width.
            int counts[64] = {};
            int colors[64][3] = {};
            int used = 0, n = 0;
            for (int x = 4; x < frameW - 4; x += 2) {
                const uint8_t* p =
                    &rgba[(static_cast<size_t>(y) * frameW + x) * 4];
                ++n;
                int i = 0;
                for (; i < used; ++i)
                    if (std::abs(colors[i][0] - p[0]) < 24 &&
                        std::abs(colors[i][1] - p[1]) < 24 &&
                        std::abs(colors[i][2] - p[2]) < 24)
                        break;
                if (i == used && used < 64) {
                    colors[used][0] = p[0];
                    colors[used][1] = p[1];
                    colors[used][2] = p[2];
                    ++used;
                }
                if (i < 64)
                    ++counts[i];
            }
            int best = 0;
            for (int i = 1; i < used; ++i)
                if (counts[i] > counts[best])
                    best = i;
            r = colors[best][0];
            g = colors[best][1];
            b = colors[best][2];
            int mx = std::max({r, g, b}), mn = std::min({r, g, b});
            return used > 0 && counts[best] * 20 >= n * 13 &&
                   mx - mn > 15;
        };
        int fr = 0, fg = 0, fb = 0, topRow = -1;
        for (int y = 0; y < frameH * 2 / 5; ++y) {
            if (frameRow(y, fr, fg, fb)) {
                topRow = y;
                break;
            }
        }
        if (topRow >= 0) {
            int bottomRow = -1;
            for (int y = frameH - 1; y > frameH / 2; --y) {
                int r, g, b;
                if (frameRow(y, r, g, b) &&
                    std::abs(r - fr) < 32 && std::abs(g - fg) < 32 &&
                    std::abs(b - fb) < 32) {
                    bottomRow = y;
                    break;
                }
            }
            if (bottomRow > topRow) {
                int gy = topRow + 1;
                int gh = bottomRow - topRow - 1;
                double aspect =
                    static_cast<double>(canvasW) / (gh / cropScale);
                if (aspect > 1.3 && aspect < 1.7) {
                    out[1] = static_cast<int>(gy / cropScale + 0.5f);
                    out[3] = static_cast<int>(gh / cropScale + 0.5f);
                }
            }
        }
    }
    return true;
}


// WebX68k in a browser (measured 2026-12-13: title
// "WebX68k - X68000 Emulator"; the page defaults to a 4:3 display
// area). Two layouts are profiled by image analysis of the
// preview frame:
//  - Windowed: the page background (beige) surrounds a header
//    band and the canvas+toolbar block. The block is the largest
//    non-background band; the canvas is its top part, 4:3.
//  - Fullscreen: black side bars around the centered canvas,
//    toolbar row below; guest height follows the 4:3 default.
bool webx68kProfileCrop(const std::string& title,
                        const std::vector<uint8_t>& rgba, int frameW,
                        int frameH, float cropScale, int out[4]) {
    if (title.find("WebX68k - X68000 Emulator") == std::string::npos ||
        frameW < 320 || frameH < 240 || cropScale <= 0.0f ||
        rgba.size() < static_cast<size_t>(frameW) * frameH * 4)
        return false;
    auto px = [&](int x, int y) -> const uint8_t* {
        return &rgba[(static_cast<size_t>(y) * frameW + x) * 4];
    };
    // --- windowed: page-background margins ---
    {
        // Background color from the four corners (majority).
        int corners[4][3];
        const int cx[4] = {2, frameW - 3, 2, frameW - 3};
        const int cy[4] = {2, 2, frameH - 3, frameH - 3};
        for (int i = 0; i < 4; ++i) {
            const uint8_t* p = px(cx[i], cy[i]);
            corners[i][0] = p[0];
            corners[i][1] = p[1];
            corners[i][2] = p[2];
        }
        int bg[3] = {corners[0][0], corners[0][1], corners[0][2]};
        int bgVotes = 0;
        for (int i = 0; i < 4; ++i) {
            int votes = 0;
            for (int j = 0; j < 4; ++j)
                if (std::abs(corners[i][0] - corners[j][0]) < 24 &&
                    std::abs(corners[i][1] - corners[j][1]) < 24 &&
                    std::abs(corners[i][2] - corners[j][2]) < 24)
                    ++votes;
            // Prefer a light page background over the dark
            // header band that shares the top corners.
            bool light = corners[i][0] > 140 && corners[i][1] > 130;
            bool bgLight = bg[0] > 140 && bg[1] > 130;
            if (votes > bgVotes || (light && !bgLight && votes >= 2)) {
                bgVotes = votes;
                bg[0] = corners[i][0];
                bg[1] = corners[i][1];
                bg[2] = corners[i][2];
            }
        }
        // Only a light page background qualifies (fullscreen is
        // black and handled below).
        if (bgVotes >= 2 && bg[0] > 140 && bg[1] > 130) {
            auto isBg = [&](const uint8_t* p) {
                return std::abs(p[0] - bg[0]) < 24 &&
                       std::abs(p[1] - bg[1]) < 24 &&
                       std::abs(p[2] - bg[2]) < 24;
            };
            auto rowBg = [&](int y) {
                int n = 0, hit = 0;
                for (int x = 0; x < frameW; x += 4) {
                    ++n;
                    if (isBg(px(x, y)))
                        ++hit;
                }
                return hit * 20 >= n * 19;  // >= 95% background
            };
            // Content bands between background rows; the canvas
            // block is the tallest band (header is a thin band).
            int bestTop = -1, bestBottom = -1, y = 0;
            while (y < frameH) {
                while (y < frameH && rowBg(y))
                    ++y;
                int bandTop = y;
                while (y < frameH && !rowBg(y))
                    ++y;
                if (y - bandTop > bestBottom - bestTop) {
                    bestTop = bandTop;
                    bestBottom = y;
                }
            }
            if (bestTop >= 0) {
                // Block width from non-background columns inside
                // the band (sampled rows).
                int left = frameW, right = -1;
                for (int yy = bestTop; yy < bestBottom; yy += 4)
                    for (int x = 0; x < frameW; x += 2)
                        if (!isBg(px(x, yy))) {
                            if (x < left)
                                left = x;
                            if (x > right)
                                right = x;
                        }
                int guestW = right - left + 1;
                int guestH = static_cast<int>(guestW * 3.0 / 4.0 + 0.5);
                int bandH = bestBottom - bestTop;
                // Canvas (4:3) plus a toolbar strip below it.
                if (guestW > frameW * 2 / 5 && guestH <= bandH &&
                    bandH - guestH < guestH / 3) {
                    out[0] = static_cast<int>(left / cropScale + 0.5f);
                    out[1] =
                        static_cast<int>(bestTop / cropScale + 0.5f);
                    out[2] =
                        static_cast<int>(guestW / cropScale + 0.5f);
                    out[3] =
                        static_cast<int>(guestH / cropScale + 0.5f);
                    return true;
                }
            }
        }
    }
    // --- fullscreen: black side bars ---
    auto columnBlack = [&](int x) {
        int black = 0, n = 0;
        for (int y = 0; y < frameH; y += 4) {
            const uint8_t* p = px(x, y);
            if (p[0] <= 10 && p[1] <= 10 && p[2] <= 10)
                ++black;
            ++n;
        }
        return black * 50 >= n * 49;  // >= 98% black
    };
    int left = 0;
    while (left < frameW / 2 && columnBlack(left))
        ++left;
    int right = 0;
    while (right < frameW / 2 && columnBlack(frameW - 1 - right))
        ++right;
    int guestW = frameW - left - right;
    if (guestW < 320)
        return false;
    // Centered bars (or none, on a 4:3 screen) are the fullscreen
    // signature.
    if (std::abs(left - right) > frameW / 50)
        return false;
    int guestH = static_cast<int>(guestW * 3.0 / 4.0 + 0.5);
    if (guestH > frameH)
        return false;
    if (left == 0 && std::abs(static_cast<double>(frameW) / frameH -
                              4.0 / 3.0) > 0.02)
        return false;
    // The toolbar row sits below the canvas; the canvas is
    // centered in the remaining space. Approximate the toolbar
    // as 50 px at 1080p, scaled by frame height.
    int toolbar = static_cast<int>(frameH * 50.0 / 1080.0 + 0.5);
    int top = (frameH - toolbar - guestH) / 2;
    if (top < 0)
        top = 0;
    out[0] = static_cast<int>(left / cropScale + 0.5f);
    out[1] = static_cast<int>(top / cropScale + 0.5f);
    out[2] = static_cast<int>(guestW / cropScale + 0.5f);
    out[3] = static_cast<int>(guestH / cropScale + 0.5f);
    return true;
}


// Other emulators, measured 2026-12-13:
//  - pix68k: title "pix68k - click to use the mouse", the window
//    is exactly the guest picture (768x512 by default).
//  - ix68k: title "ix68k", a light menu bar (~22 px) above the
//    guest picture, nothing below.
//  - XM6 TypeG: title "XM6 [..] - 100%", a light menu bar
//    (~20 px) above and a status bar (~19 px) below the guest
//    picture (Wine measurement; Windows chrome differs but the
//    bands are detected from the frame, not assumed).
//  - MPX68K (macOS): the guest picture fills the window below
//    the 28 pt title bar.
bool otherEmulatorProfileCrop(const std::string& title,
                              const std::vector<uint8_t>& rgba,
                              int frameW, int frameH, float cropScale,
                              int out[4]) {
    if (frameW < 320 || frameH < 240 || cropScale <= 0.0f)
        return false;
    auto setOut = [&](int x, int y, int w, int h) {
        out[0] = static_cast<int>(x / cropScale + 0.5f);
        out[1] = static_cast<int>(y / cropScale + 0.5f);
        out[2] = static_cast<int>(w / cropScale + 0.5f);
        out[3] = static_cast<int>(h / cropScale + 0.5f);
        return true;
    };
    if (title.find("pix68k") != std::string::npos)
        return setOut(0, 0, frameW, frameH);
    if (title.find("MPX68K") != std::string::npos) {
        int titleBar = static_cast<int>(28 * cropScale + 0.5f);
        if (frameH - titleBar < 200)
            return false;
        return setOut(0, titleBar, frameW, frameH - titleBar);
    }
    bool isIx = title == "ix68k" ||
                title.rfind("ix68k ", 0) == 0 ||
                title.rfind("ix68k -", 0) == 0;
    bool isXm6 = title.rfind("XM6 ", 0) == 0 || title == "XM6";
    if (!isIx && !isXm6)
        return false;
    if (rgba.size() < static_cast<size_t>(frameW) * frameH * 4)
        return false;
    // Height of the light band at the top (menu bar) and, for
    // XM6, at the bottom (status bar): rows whose sampled pixels
    // are mostly light gray/white.
    auto lightRow = [&](int y) {
        int n = 0, hit = 0;
        for (int x = 0; x < frameW; x += 4) {
            const uint8_t* p =
                &rgba[(static_cast<size_t>(y) * frameW + x) * 4];
            ++n;
            if (p[0] > 170 && p[1] > 170 && p[2] > 170)
                ++hit;
        }
        return hit * 10 >= n * 7;  // >= 70% light
    };
    int top = 0;
    while (top < frameH / 4 && lightRow(top))
        ++top;
    int bottom = 0;
    if (isXm6)
        while (bottom < frameH / 4 && lightRow(frameH - 1 - bottom))
            ++bottom;
    if (top < 8 || frameH - top - bottom < 200)
        return false;
    return setOut(0, top, frameW, frameH - top - bottom);
}


// Video-site profile (YouTube and similar): find just the video
// picture inside a browser window, so it can sit behind the
// Human68k screen like a television. The player is the largest
// rectangle that differs from the page background; letterbox
// bars inside it are trimmed. Approximate by design: the user
// can drag on the preview to correct it.
bool videoProfileCrop(const std::string& title,
                      const std::vector<uint8_t>& rgba, int frameW,
                      int frameH, float cropScale, int out[4]) {
    static const char* kSites[] = {
        "YouTube", "Vimeo", "Twitch", "Netflix", "Prime Video",
        "Hulu", "TVer", "ABEMA", "\xe3\x83\x8b\xe3\x82\xb3\xe3\x83\x8b\xe3\x82\xb3",
    };
    bool site = false;
    for (const char* s : kSites)
        if (title.find(s) != std::string::npos)
            site = true;
    if (!site || frameW < 480 || frameH < 320 || cropScale <= 0.0f ||
        rgba.size() < static_cast<size_t>(frameW) * frameH * 4)
        return false;
    auto px = [&](int x, int y) -> const uint8_t* {
        return &rgba[(static_cast<size_t>(y) * frameW + x) * 4];
    };
    // Page background: majority color of the four corners and the
    // midpoints of the left/right edges (video rarely touches all).
    int samples[6][3];
    const int sx[6] = {2, frameW - 3, 2, frameW - 3, 2, frameW - 3};
    const int sy[6] = {2, 2, frameH - 3, frameH - 3,
                       frameH / 2, frameH / 2};
    for (int i = 0; i < 6; ++i) {
        const uint8_t* p = px(sx[i], sy[i]);
        samples[i][0] = p[0];
        samples[i][1] = p[1];
        samples[i][2] = p[2];
    }
    int bg[3] = {samples[0][0], samples[0][1], samples[0][2]};
    int bgVotes = 0;
    for (int i = 0; i < 6; ++i) {
        int votes = 0;
        for (int j = 0; j < 6; ++j)
            if (std::abs(samples[i][0] - samples[j][0]) < 24 &&
                std::abs(samples[i][1] - samples[j][1]) < 24 &&
                std::abs(samples[i][2] - samples[j][2]) < 24)
                ++votes;
        if (votes > bgVotes) {
            bgVotes = votes;
            bg[0] = samples[i][0];
            bg[1] = samples[i][1];
            bg[2] = samples[i][2];
        }
    }
    if (bgVotes < 3)
        return false;
    auto isBg = [&](const uint8_t* p) {
        return std::abs(p[0] - bg[0]) < 24 &&
               std::abs(p[1] - bg[1]) < 24 &&
               std::abs(p[2] - bg[2]) < 24;
    };
    // Rows mostly covered by non-background form content bands;
    // the player band is the tallest. Browser chrome, titles and
    // comment text form thinner bands.
    auto rowContent = [&](int y) {
        int n = 0, hit = 0;
        for (int x = 0; x < frameW; x += 4) {
            ++n;
            if (!isBg(px(x, y)))
                ++hit;
        }
        return hit * 5 >= n * 2;  // >= 40% non-background
    };
    int bestTop = -1, bestBottom = -1, y = 0;
    while (y < frameH) {
        while (y < frameH && !rowContent(y))
            ++y;
        int bandTop = y;
        int gap = 0;
        while (y < frameH && (rowContent(y) || gap < 8)) {
            gap = rowContent(y) ? 0 : gap + 1;
            ++y;
        }
        int bandBottom = y - gap;
        if (bandBottom - bandTop > bestBottom - bestTop) {
            bestTop = bandTop;
            bestBottom = bandBottom;
        }
    }
    if (bestTop < 0 || bestBottom - bestTop < frameH / 5)
        return false;
    // Columns within the band, same idea.
    auto colContent = [&](int x) {
        int n = 0, hit = 0;
        for (int yy = bestTop; yy < bestBottom; yy += 4) {
            ++n;
            if (!isBg(px(x, yy)))
                ++hit;
        }
        return hit * 5 >= n * 2;
    };
    int left = 0, right = frameW;
    while (left < frameW && !colContent(left))
        ++left;
    while (right > left && !colContent(right - 1))
        --right;
    int top = bestTop, bottom = bestBottom;
    // Trim uniform near-black letterbox bars inside the player.
    auto rowBlack = [&](int yy) {
        int n = 0, hit = 0;
        for (int x = left; x < right; x += 4) {
            ++n;
            const uint8_t* p = px(x, yy);
            if (p[0] < 24 && p[1] < 24 && p[2] < 24)
                ++hit;
        }
        return hit * 20 >= n * 19;
    };
    auto colBlack = [&](int x) {
        int n = 0, hit = 0;
        for (int yy = top; yy < bottom; yy += 4) {
            ++n;
            const uint8_t* p = px(x, yy);
            if (p[0] < 24 && p[1] < 24 && p[2] < 24)
                ++hit;
        }
        return hit * 20 >= n * 19;
    };
    while (bottom - top > 80 && rowBlack(top))
        ++top;
    while (bottom - top > 80 && rowBlack(bottom - 1))
        --bottom;
    while (right - left > 120 && colBlack(left))
        ++left;
    while (right - left > 120 && colBlack(right - 1))
        --right;
    int w = right - left, h = bottom - top;
    double aspect = static_cast<double>(w) / h;
    if (w < frameW / 4 || h < frameH / 6 || aspect < 1.1 || aspect > 2.6)
        return false;
    out[0] = static_cast<int>(left / cropScale + 0.5f);
    out[1] = static_cast<int>(top / cropScale + 0.5f);
    out[2] = static_cast<int>(w / cropScale + 0.5f);
    out[3] = static_cast<int>(h / cropScale + 0.5f);
    return true;
}

// ----------------------------------------------------------------
// Selection-screen preview: a live view of the two selected windows
// next to the lists, so the user can confirm the pick and the
// crop/key settings before starting. Frames come from the
// platform's grabPreview callback, throttled to ~15 fps, and are
// box-downscaled on the CPU to the pane size. For the front source,
// pixels matching the key color can be shown as a checkerboard
// (GuiState::previewKey, off by default), showing what will be
// transparent; the crop rectangle is drawn as a dashed yellow
// frame over both panes (only when it is not the whole window).
struct PreviewPane {
    GLuint tex = 0;
    int texW = 0, texH = 0;      // uploaded (downscaled) size
    int frameW = 0, frameH = 0;  // full frame size (crop math)
    float cropScale = 1.0f;
    uint64_t id = 0;             // window the texture belongs to
    bool ok = false;             // last grab succeeded
    double lastGrab = -1.0;
    bool dragging = false;       // crop drag in progress
    float dragX0 = 0, dragY0 = 0;  // drag start, frame pixels
};
PreviewPane g_previewA, g_previewB;
GuiPreviewFrame g_previewFrame;        // reused grab buffer
std::vector<uint8_t> g_previewScaled;  // reused downscale buffer

uint64_t cameraPreviewId(const std::string& cameraId) {
    if (cameraId.empty())
        return 0;
    uint64_t h = 1469598103934665603ull;  // FNV-1a
    for (unsigned char c : cameraId) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h ? h : 1;
}

// With cameraId set, the frame comes from the camera preview
// callback instead of a window; `id` is then just a nonzero
// sentinel that changes with the selected device, so the pane
// resets when the user picks another camera.
void updatePreview(PreviewPane& p, bool isA, uint64_t id,
                   const GuiState& st, const GuiCallbacks& cb,
                   int maxW, int maxH,
                   const std::string* cameraId = nullptr) {
    if (id != p.id) {
        p.id = id;
        p.ok = false;
        p.texW = p.texH = 0;
        p.lastGrab = -1.0;
    }
    if (id == 0 || (cameraId ? !cb.grabCameraPreview : !cb.grabPreview))
        return;
    double now = ImGui::GetTime();
    if (now - p.lastGrab < 1.0 / 15.0)
        return;
    p.lastGrab = now;
    bool grabbed = cameraId
                       ? cb.grabCameraPreview(*cameraId, g_previewFrame)
                       : cb.grabPreview(isA, id, g_previewFrame);
    if (!grabbed ||
        g_previewFrame.width <= 0 || g_previewFrame.height <= 0 ||
        g_previewFrame.rgba.size() <
            static_cast<size_t>(g_previewFrame.width) *
                g_previewFrame.height * 4) {
        p.ok = false;  // keep showing the last good frame, if any
        return;
    }
    p.ok = true;
    p.frameW = g_previewFrame.width;
    p.frameH = g_previewFrame.height;
    p.cropScale = g_previewFrame.cropScale;

    float scale = std::min({1.0f, maxW / static_cast<float>(p.frameW),
                            maxH / static_cast<float>(p.frameH)});
    int dw = std::max(1, static_cast<int>(p.frameW * scale));
    int dh = std::max(1, static_cast<int>(p.frameH * scale));
    g_previewScaled.resize(static_cast<size_t>(dw) * dh * 4);

    uint8_t kr = 0, kg = 0, kb = 0;
    bool keyOk = isA && st.previewKey && guiParseKey(st, kr, kg, kb);
    const uint8_t* src = g_previewFrame.rgba.data();
    for (int y = 0; y < dh; ++y) {
        int sy0 = static_cast<int>(y / scale);
        int sy1 = std::min(p.frameH,
                           std::max(sy0 + 1, static_cast<int>((y + 1) / scale)));
        for (int x = 0; x < dw; ++x) {
            int sx0 = static_cast<int>(x / scale);
            int sx1 = std::min(
                p.frameW,
                std::max(sx0 + 1, static_cast<int>((x + 1) / scale)));
            int sumR = 0, sumG = 0, sumB = 0, keyHits = 0, n = 0;
            for (int sy = sy0; sy < sy1; ++sy) {
                const uint8_t* row =
                    src + (static_cast<size_t>(sy) * p.frameW + sx0) * 4;
                for (int sx = sx0; sx < sx1; ++sx, row += 4) {
                    sumR += row[0];
                    sumG += row[1];
                    sumB += row[2];
                    // Small tolerance: downscaling blends edge
                    // pixels, so the exact equality used when
                    // compositing would understate the keyed area.
                    if (keyOk && std::abs(row[0] - kr) <= 10 &&
                        std::abs(row[1] - kg) <= 10 &&
                        std::abs(row[2] - kb) <= 10)
                        ++keyHits;
                    ++n;
                }
            }
            uint8_t* dpx =
                &g_previewScaled[(static_cast<size_t>(y) * dw + x) * 4];
            if (keyOk && keyHits * 2 > n) {
                uint8_t c = ((x / 8) + (y / 8)) % 2 ? 150 : 205;
                dpx[0] = dpx[1] = dpx[2] = c;
            } else {
                dpx[0] = static_cast<uint8_t>(sumR / n);
                dpx[1] = static_cast<uint8_t>(sumG / n);
                dpx[2] = static_cast<uint8_t>(sumB / n);
            }
            dpx[3] = 255;
        }
    }

    if (!p.tex) {
        glGenTextures(1, &p.tex);
        glBindTexture(GL_TEXTURE_2D, p.tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    } else {
        glBindTexture(GL_TEXTURE_2D, p.tex);
    }
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, dw, dh, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, g_previewScaled.data());
    p.texW = dw;
    p.texH = dh;
}

void dashedRect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 color) {
    const float dash = 8.0f, gap = 6.0f;
    for (float x = a.x; x < b.x; x += dash + gap) {
        float x2 = std::min(x + dash, b.x);
        dl->AddLine(ImVec2(x, a.y), ImVec2(x2, a.y), color, 2.0f);
        dl->AddLine(ImVec2(x, b.y), ImVec2(x2, b.y), color, 2.0f);
    }
    for (float y = a.y; y < b.y; y += dash + gap) {
        float y2 = std::min(y + dash, b.y);
        dl->AddLine(ImVec2(a.x, y), ImVec2(a.x, y2), color, 2.0f);
        dl->AddLine(ImVec2(b.x, y), ImVec2(b.x, y2), color, 2.0f);
    }
}

// One preview pane: "A: <title>" over the live image (or a
// placeholder), with the crop rectangle overlaid.
void previewPane(PreviewPane& p, const char* label,
                 const std::string& title, uint64_t id,
                 int crop[4], bool& cropTouched, float paneW, int maxH,
                 float brightness = 1.0f) {
    if (id == 0)
        ImGui::Text("%s: %s", label, S(STR_PREVIEW_NONE));
    else
        ImGui::Text("%s: %s", label, title.c_str());
    ImVec2 pos = ImGui::GetCursorScreenPos();
    if (p.tex && p.texW > 0 && p.id == id) {
        // Tint by the background brightness so the preview shows
        // what the composite will look like (foreground: 1.0).
        ImGui::Image(static_cast<ImTextureID>(p.tex),
                     ImVec2(static_cast<float>(p.texW),
                            static_cast<float>(p.texH)),
                     ImVec2(0, 0), ImVec2(1, 1),
                     ImVec4(brightness, brightness, brightness, 1.0f));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 imgMax(pos.x + p.texW, pos.y + p.texH);
        dl->AddRect(pos, imgMax, IM_COL32(90, 90, 90, 255));
        // Drag on the preview to set the crop rectangle (both
        // panes); double-click resets to the whole window. This
        // makes trimming a background video window (e.g. YouTube)
        // to just the picture practical.
        if (p.frameW > 0 && p.frameH > 0 && p.texW > 0 && p.texH > 0) {
            float dsx = static_cast<float>(p.frameW) / p.texW;
            float dsy = static_cast<float>(p.frameH) / p.texH;
            ImVec2 mouse = ImGui::GetMousePos();
            float mx = std::max(0.0f, std::min((mouse.x - pos.x) * dsx,
                                               static_cast<float>(p.frameW)));
            float my = std::max(0.0f, std::min((mouse.y - pos.y) * dsy,
                                               static_cast<float>(p.frameH)));
            if (ImGui::IsItemHovered()) {
                if (ImGui::IsMouseDoubleClicked(0)) {
                    crop[0] = crop[1] = crop[2] = crop[3] = 0;
                    cropTouched = true;
                    p.dragging = false;
                } else if (ImGui::IsMouseClicked(0)) {
                    p.dragging = true;
                    p.dragX0 = mx;
                    p.dragY0 = my;
                }
            }
            if (p.dragging) {
                float x0 = std::min(p.dragX0, mx), x1 = std::max(p.dragX0, mx);
                float y0 = std::min(p.dragY0, my), y1 = std::max(p.dragY0, my);
                dashedRect(dl,
                           ImVec2(pos.x + x0 / dsx, pos.y + y0 / dsy),
                           ImVec2(pos.x + x1 / dsx, pos.y + y1 / dsy),
                           IM_COL32(120, 220, 255, 255));
                if (!ImGui::IsMouseDown(0)) {
                    p.dragging = false;
                    if (x1 - x0 >= 8 && y1 - y0 >= 8) {
                        float cs = p.cropScale > 0 ? p.cropScale : 1.0f;
                        crop[0] = static_cast<int>(x0 / cs + 0.5f);
                        crop[1] = static_cast<int>(y0 / cs + 0.5f);
                        crop[2] = static_cast<int>((x1 - x0) / cs + 0.5f);
                        crop[3] = static_cast<int>((y1 - y0) / cs + 0.5f);
                        cropTouched = true;
                    }
                }
            }
        }
        // Crop rectangle in frame pixels, scaled to the pane.
        float fx = crop[0] * p.cropScale;
        float fy = crop[1] * p.cropScale;
        float fw = crop[2] > 0 ? crop[2] * p.cropScale : p.frameW - fx;
        float fh = crop[3] > 0 ? crop[3] * p.cropScale : p.frameH - fy;
        bool whole = fx <= 0 && fy <= 0 && fx + fw >= p.frameW &&
                     fy + fh >= p.frameH;
        if (!whole && p.frameW > 0 && p.frameH > 0) {
            float dsx = static_cast<float>(p.texW) / p.frameW;
            float dsy = static_cast<float>(p.texH) / p.frameH;
            ImVec2 a(pos.x + std::max(0.0f, fx) * dsx,
                     pos.y + std::max(0.0f, fy) * dsy);
            ImVec2 b(pos.x + std::min(fx + fw, static_cast<float>(p.frameW)) * dsx,
                     pos.y + std::min(fy + fh, static_cast<float>(p.frameH)) * dsy);
            if (b.x > a.x && b.y > a.y)
                dashedRect(dl, a, b, IM_COL32(255, 210, 60, 255));
        }
        if (!p.ok)
            ImGui::TextDisabled("%s", S(STR_PREVIEW_FAILED));
    } else {
        float ph = std::min(static_cast<float>(maxH), paneW * 9.0f / 16.0f);
        ImGui::Dummy(ImVec2(paneW, ph));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(pos, ImVec2(pos.x + paneW, pos.y + ph),
                          IM_COL32(38, 38, 42, 255));
        dl->AddRect(pos, ImVec2(pos.x + paneW, pos.y + ph),
                    IM_COL32(90, 90, 90, 255));
        const char* msg =
            id == 0 ? S(STR_PREVIEW_NONE) : S(STR_PREVIEW_FAILED);
        ImVec2 ts = ImGui::CalcTextSize(msg);
        dl->AddText(ImVec2(pos.x + (paneW - ts.x) / 2,
                           pos.y + (ph - ts.y) / 2),
                    IM_COL32(160, 160, 160, 255), msg);
    }
}

}  // namespace

bool guiParseKey(const GuiState& st, uint8_t& r, uint8_t& g, uint8_t& b) {
    std::string s = st.keyHex;
    if (s.size() != 6)
        return false;
    for (char c : s)
        if (!std::isxdigit(static_cast<unsigned char>(c)))
            return false;
    unsigned v = std::strtoul(s.c_str(), nullptr, 16);
    r = static_cast<uint8_t>(v >> 16);
    g = static_cast<uint8_t>(v >> 8);
    b = static_cast<uint8_t>(v);
    return true;
}

bool guiInit(GLFWwindow* win) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;  // fixed layout; do not litter imgui.ini
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();

    // Japanese font: the bundled M PLUS 1p (shared/fonts, SIL Open
    // Font License) is embedded in the binary, so it is always
    // available wherever the executable is run from. The atlas is
    // built for the whole Basic Multilingual Plane: ImGui's
    // Japanese ranges cover only the Joyo/Jinmeiyo kanji, so window
    // titles containing other kanji, arrows, or enclosed characters
    // would render as '?' with a ranged atlas. (Passing nullptr as
    // the glyph ranges would select ImGui's default ranges -- basic
    // Latin -- not the full set.)
    static const ImWchar kFullRanges[] = {0x0020, 0xFFFD, 0};
    io.Fonts->TexDesiredWidth = 4096;
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;  // static array; do not free
    cfg.OversampleH = 2;
    cfg.OversampleV = 1;
    ImFont* font = io.Fonts->AddFontFromMemoryTTF(
        const_cast<unsigned char*>(MPLUS1P_FONT_DATA),
        static_cast<int>(MPLUS1P_FONT_SIZE), 20.0f, &cfg, kFullRanges);
    if (!font) {
        io.Fonts->AddFontDefault();
        std::fprintf(stderr,
                     "super-imposer: embedded font failed to load; "
                     "falling back to the default font\n");
    }

    ImGui_ImplGlfw_InitForOpenGL(win, true);
#ifdef __APPLE__
    ImGui_ImplOpenGL2_Init();
#else
    ImGui_ImplOpenGL3_Init("#version 130");
#endif
    return true;
}

void guiShutdown() {
    if (g_previewA.tex)
        glDeleteTextures(1, &g_previewA.tex);
    if (g_previewB.tex)
        glDeleteTextures(1, &g_previewB.tex);
    g_previewA.tex = g_previewB.tex = 0;
#ifdef __APPLE__
    ImGui_ImplOpenGL2_Shutdown();
#else
    ImGui_ImplOpenGL3_Shutdown();
#endif
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
}

void guiDrawFrame(GLFWwindow* win, GuiState& st, const GuiCallbacks& cb) {
    if (st.lang < 0)
        st.lang = detectOsLanguage();
    g_str = st.lang == 1 ? kStrEn : kStrJa;

#ifdef __APPLE__
    ImGui_ImplOpenGL2_NewFrame();
#else
    ImGui_ImplOpenGL3_NewFrame();
#endif
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    int fbw = 0, fbh = 0;
    glfwGetFramebufferSize(win, &fbw, &fbh);
    glViewport(0, 0, fbw, fbh);
    glClearColor(0.10f, 0.10f, 0.12f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("settings", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_MenuBar);

    if (ImGui::BeginMenuBar()) {
        if (ImGui::BeginMenu(S(STR_MENU_LANGUAGE))) {
            if (ImGui::MenuItem("日本語", nullptr, st.lang == 0))
                st.lang = 0;
            if (ImGui::MenuItem("English", nullptr, st.lang == 1))
                st.lang = 1;
            ImGui::EndMenu();
        }
        char vbuf[48];
        std::snprintf(vbuf, sizeof(vbuf), "v%s", SUPER_IMPOSER_VERSION);
        ImGui::SetCursorPosX(ImGui::GetWindowWidth() -
                             ImGui::CalcTextSize(vbuf).x - 16.0f);
        ImGui::TextUnformatted(vbuf);
        ImGui::EndMenuBar();
    }

    if (st.compositing) {
        // ------- compact panel while compositing -------
        ImGui::TextUnformatted(S(STR_COMPOSITING));
        ImGui::Separator();
        ImGui::Text("%s: %s", S(STR_SOURCE_A),
                    titleOf(st, st.idA).c_str());
        if (st.bGone) {
            ImGui::Text("%s: %s", S(STR_SOURCE_B), S(STR_B_GONE));
        } else if (st.bgSourceType == 1) {
            ImGui::Text("%s: %s", S(STR_SOURCE_B),
                        cameraNameOf(st, st.cameraId).c_str());
        } else {
            ImGui::Text("%s: %s", S(STR_SOURCE_B),
                        titleOf(st, st.idB).c_str());
        }
        ImGui::Spacing();
        if (ImGui::Button(S(STR_STOP), ImVec2(160, 36)))
            cb.onStop();
        ImGui::Spacing();
        ImGui::TextWrapped("%s", S(STR_A_CLOSE_NOTE));
    } else {
        // ------- selection screen -------
        // Two columns: the lists and settings on the left, a live
        // preview of the selected windows on the right.
        if (ImGui::GetTime() - st.lastRefresh > 2.0)
            refreshList(st, cb);

        const float previewW = 456.0f;
        float leftW =
            ImGui::GetContentRegionAvail().x - previewW - 12.0f;
        if (leftW < 420.0f)
            leftW = 420.0f;  // narrow window: the column scrolls
        ImGui::BeginChild("leftCol", ImVec2(leftW, 0), false);

        ImGui::TextUnformatted(S(STR_SELECT_WINDOWS));
        ImGui::SameLine(ImGui::GetContentRegionAvail().x - 70.0f +
                        ImGui::GetCursorPosX());
        if (ImGui::Button(S(STR_REFRESH), ImVec2(70, 0)))
            refreshList(st, cb);

        windowList(st, S(STR_SOURCE_A), "listA", st.idA,
                   st.bgSourceType == 1 ? 0 : st.idB, 4.0f,
                   st.searchA, sizeof(st.searchA));
        if (cb.enumerateCameras) {
            ImGui::TextUnformatted(S(STR_SOURCE_B));
            ImGui::SameLine();
            ImGui::RadioButton(S(STR_BG_WINDOW), &st.bgSourceType, 0);
            ImGui::SameLine();
            ImGui::RadioButton(S(STR_BG_CAMERA), &st.bgSourceType, 1);
        }
        if (st.bgSourceType == 1 && cb.enumerateCameras) {
            float h = ImGui::GetTextLineHeightWithSpacing() * 3.0f + 8.0f;
            if (ImGui::BeginListBox("##cameraList", ImVec2(-FLT_MIN, h))) {
                for (const auto& c : st.cameras) {
                    std::string item = c.name + "##" + c.id;
                    if (ImGui::Selectable(item.c_str(),
                                          c.id == st.cameraId))
                        st.cameraId = c.id;
                }
                ImGui::EndListBox();
            }
            if (st.cameras.empty())
                ImGui::TextWrapped("%s", S(STR_CAMERA_NONE));
        } else {
            windowList(st, cb.enumerateCameras ? "" : S(STR_SOURCE_B),
                       "listB", st.idB, st.idA, 3.0f, st.searchB,
                       sizeof(st.searchB));
        }
        if (st.windows.empty()) {
            ImGui::TextWrapped(
                "%s", S(static_cast<GuiStrId>(
                          st.emptyNoteId >= 0 ? st.emptyNoteId
                                              : STR_EMPTY_DEFAULT)));
        }

        uint8_t kr, kg, kb;
        bool keyOk = guiParseKey(st, kr, kg, kb);

        // ------- settings that are normally left at the defaults --
        if (ImGui::CollapsingHeader(S(STR_ADVANCED))) {
            if (cropRow(S(STR_CROP_A), "cropA", st.cropA))
                st.cropTouchedA = true;
            if (cropRow(S(STR_CROP_B), "cropB", st.cropB))
                st.cropTouchedB = true;
            ImGui::TextDisabled("%s", S(STR_CROP_HINT));

            ImGui::TextUnformatted(S(STR_KEY_COLOR));
            ImGui::SameLine(150.0f);
            ImVec4 swatch(keyOk ? kr / 255.0f : 0.0f,
                          keyOk ? kg / 255.0f : 0.0f,
                          keyOk ? kb / 255.0f : 0.0f, 1.0f);
            ImGui::ColorButton("##swatch", swatch,
                               ImGuiColorEditFlags_NoPicker |
                                   ImGuiColorEditFlags_NoTooltip,
                               ImVec2(20, 20));
            ImGui::SameLine();
            ImGui::SetNextItemWidth(90.0f);
            ImGui::InputText("##key", st.keyHex, sizeof(st.keyHex));
            ImGui::SameLine();
            if (ImGui::Button(S(STR_KEY_BLACK)))
                std::strncpy(st.keyHex, "000000", sizeof(st.keyHex));
            ImGui::SameLine();
            if (ImGui::Button(S(STR_KEY_MAGENTA)))
                std::strncpy(st.keyHex, "FF00FF", sizeof(st.keyHex));
            ImGui::SameLine();
            ImGui::Checkbox(S(STR_PREVIEW_KEY), &st.previewKey);
            if (!keyOk) {
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s",
                                   S(STR_KEY_INVALID));
            }

            ImGui::TextUnformatted(S(STR_DISPLAY));
            ImGui::SameLine(150.0f);
            ImGui::RadioButton(S(STR_OVERLAY), &st.displayMode, 0);
            ImGui::SameLine();
            ImGui::RadioButton(S(STR_WINDOW_MODE), &st.displayMode, 1);

            ImGui::TextUnformatted(S(STR_ASPECT));
            ImGui::SameLine(150.0f);
            ImGui::RadioButton(S(STR_ASPECT_FIT), &st.aspectMode, 0);
            ImGui::SameLine();
            ImGui::RadioButton(S(STR_ASPECT_STRETCH), &st.aspectMode, 1);

            ImGui::TextUnformatted(S(STR_BG_BRIGHTNESS));
            ImGui::SameLine(150.0f);
            ImGui::SetNextItemWidth(220.0f);
            ImGui::SliderFloat("##bgbrightness", &st.bgBrightness,
                               0.0f, 1.0f, "%.2f");
            if (cb.canSendToBack) {
                ImGui::BeginDisabled(st.bgSourceType == 1);
                ImGui::Checkbox(S(STR_SEND_BG_BACK), &st.sendBgBack);
                ImGui::EndDisabled();
            }

            if (st.showCaptureMode) {
                ImGui::TextUnformatted(S(STR_CAPTURE));
                ImGui::SameLine(150.0f);
                ImGui::RadioButton(S(STR_CAPTURE_AUTO), &st.captureMode, 0);
                ImGui::SameLine();
                ImGui::RadioButton(S(STR_CAPTURE_WGC), &st.captureMode, 1);
                ImGui::SameLine();
                ImGui::RadioButton(S(STR_CAPTURE_PRINT), &st.captureMode, 2);
            }

            bool bgPicked = st.bgSourceType == 1
                                ? !st.cameraId.empty()
                                : st.idB != 0;
            if (st.idA != 0 && bgPicked) {
                char args[1024];
                std::string bgArg =
                    st.bgSourceType == 1
                        ? "--camera-b \"" + st.cameraId + "\""
                        : "--title-b \"" + titleOf(st, st.idB) + "\"";
                std::snprintf(
                    args, sizeof(args),
                    "%s--title-a \"%s\" %s "
                    "--crop-a %d,%d,%d,%d --crop-b %d,%d,%d,%d "
                    "--key %s%s%s",
                    S(STR_ARGS_PREFIX), titleOf(st, st.idA).c_str(),
                    bgArg.c_str(), st.cropA[0], st.cropA[1],
                    st.cropA[2], st.cropA[3], st.cropB[0], st.cropB[1],
                    st.cropB[2], st.cropB[3], st.keyHex,
                    st.displayMode == 1 ? " --window" : "",
                    st.showCaptureMode && st.captureMode == 1
                        ? " --capture wgc"
                        : st.showCaptureMode && st.captureMode == 2
                              ? " --capture print"
                              : "");
                ImGui::TextWrapped("%s", args);
            }
        }

        bool canStart = st.idA != 0 && keyOk &&
                        (st.bgSourceType == 1 ? !st.cameraId.empty()
                                              : st.idB != 0);
        ImGui::BeginDisabled(!canStart);
        if (ImGui::Button(S(STR_START), ImVec2(-FLT_MIN, 40)))
            cb.onStart();
        ImGui::EndDisabled();

        if (st.statusId >= 0)
            ImGui::TextWrapped("%s",
                               S(static_cast<GuiStrId>(st.statusId)));

        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("previewCol", ImVec2(previewW, 0), false);
        ImGui::TextUnformatted(S(STR_PREVIEW));
        const int paneW = 440;
        updatePreview(g_previewA, true, st.idA, st, cb, paneW, 300);
        if (!st.cropTouchedA && g_previewA.ok &&
            (st.profileIdA != st.idA ||
             st.profileWA != g_previewA.frameW ||
             st.profileHA != g_previewA.frameH) &&
            g_previewFrame.width == g_previewA.frameW &&
            g_previewFrame.height == g_previewA.frameH &&
            (xeijProfileCrop(titleOf(st, st.idA), g_previewFrame.rgba,
                             g_previewA.frameW,
                             g_previewA.frameH, g_previewA.cropScale,
                             st.cropA) ||
             webx68kProfileCrop(titleOf(st, st.idA),
                                g_previewFrame.rgba,
                                g_previewA.frameW, g_previewA.frameH,
                                g_previewA.cropScale, st.cropA) ||
             otherEmulatorProfileCrop(titleOf(st, st.idA),
                                      g_previewFrame.rgba,
                                      g_previewA.frameW,
                                      g_previewA.frameH,
                                      g_previewA.cropScale,
                                      st.cropA) ||
             videoProfileCrop(titleOf(st, st.idA),
                              g_previewFrame.rgba,
                              g_previewA.frameW,
                              g_previewA.frameH,
                              g_previewA.cropScale,
                              st.cropA))) {
            st.profileIdA = st.idA;
            st.profileWA = g_previewA.frameW;
            st.profileHA = g_previewA.frameH;
        }
        previewPane(g_previewA, S(STR_SOURCE_A), titleOf(st, st.idA),
                    st.idA, st.cropA, st.cropTouchedA,
                    static_cast<float>(paneW), 300);
        ImGui::TextWrapped(
            "%s", S(st.previewKey ? STR_PREVIEW_NOTE
                                  : STR_PREVIEW_NOTE_CROP_ONLY));
        ImGui::Spacing();
        bool bgCamera = st.bgSourceType == 1 && cb.enumerateCameras;
        uint64_t previewIdB =
            bgCamera ? cameraPreviewId(st.cameraId) : st.idB;
        updatePreview(g_previewB, false, previewIdB, st, cb, paneW,
                      220, bgCamera ? &st.cameraId : nullptr);
        if (!bgCamera && !st.cropTouchedB && g_previewB.ok &&
            (st.profileIdB != st.idB ||
             st.profileWB != g_previewB.frameW ||
             st.profileHB != g_previewB.frameH) &&
            g_previewFrame.width == g_previewB.frameW &&
            g_previewFrame.height == g_previewB.frameH &&
            (xeijProfileCrop(titleOf(st, st.idB), g_previewFrame.rgba,
                             g_previewB.frameW,
                             g_previewB.frameH, g_previewB.cropScale,
                             st.cropB) ||
             webx68kProfileCrop(titleOf(st, st.idB),
                                g_previewFrame.rgba,
                                g_previewB.frameW, g_previewB.frameH,
                                g_previewB.cropScale, st.cropB) ||
             otherEmulatorProfileCrop(titleOf(st, st.idB),
                                      g_previewFrame.rgba,
                                      g_previewB.frameW,
                                      g_previewB.frameH,
                                      g_previewB.cropScale,
                                      st.cropB) ||
             videoProfileCrop(titleOf(st, st.idB),
                              g_previewFrame.rgba,
                              g_previewB.frameW,
                              g_previewB.frameH,
                              g_previewB.cropScale,
                              st.cropB))) {
            st.profileIdB = st.idB;
            st.profileWB = g_previewB.frameW;
            st.profileHB = g_previewB.frameH;
        }
        previewPane(g_previewB, S(STR_SOURCE_B),
                    bgCamera ? cameraNameOf(st, st.cameraId)
                             : titleOf(st, st.idB),
                    previewIdB, st.cropB, st.cropTouchedB,
                    static_cast<float>(paneW), 220, st.bgBrightness);
        ImGui::EndChild();
    }

    ImGui::End();
    ImGui::Render();
#ifdef __APPLE__
    ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
#else
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
#endif
}

// capture_win32.cpp -- see capture_win32.h
#include "capture_win32.h"

#include <string>

namespace {

// EnumWindows callback data: the needle (wide) and the result.
struct FindState {
    std::wstring needle;
    HWND found = nullptr;
};

BOOL CALLBACK enumProc(HWND hwnd, LPARAM param) {
    auto* st = reinterpret_cast<FindState*>(param);
    if (!IsWindowVisible(hwnd))
        return TRUE;  // a hidden helper window is never the target;
                      // the GUI's window list excludes them too
    wchar_t title[512];
    int len = GetWindowTextW(hwnd, title, 512);
    if (len > 0) {
        std::wstring t(title, static_cast<size_t>(len));
        if (t.find(st->needle) != std::wstring::npos) {
            st->found = hwnd;
            return FALSE;  // stop enumerating
        }
    }
    return TRUE;
}

// Convert an ANSI (argv) string to wide characters.
std::wstring widen(const char* s) {
    int n = MultiByteToWideChar(CP_ACP, 0, s, -1, nullptr, 0);
    if (n <= 0)
        return L"";
    std::wstring w(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_ACP, 0, s, -1, &w[0], n);
    return w;
}

// Convert a wide string to UTF-8 (for the GUI's window list).
std::string narrowUtf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0,
                                nullptr, nullptr);
    if (n <= 1)
        return "";
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, nullptr,
                        nullptr);
    return s;
}

// EnumWindows callback data for enumerateWindowsWin32().
struct EnumState {
    DWORD ownPid = 0;
    std::vector<WindowInfoWin32>* out = nullptr;
};

BOOL CALLBACK enumAllProc(HWND hwnd, LPARAM param) {
    auto* st = reinterpret_cast<EnumState*>(param);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == st->ownPid)
        return TRUE;  // our own settings / output windows
    if (!IsWindowVisible(hwnd))
        return TRUE;  // hidden utility windows are not pickable
    wchar_t title[1024];
    int len = GetWindowTextW(hwnd, title, 1024);
    if (len <= 0)
        return TRUE;  // no title: cannot be picked by title
    wchar_t cls[256];
    std::string classUtf8;
    if (GetClassNameW(hwnd, cls, 256) > 0)
        classUtf8 = narrowUtf8(cls);
    // Owner process name: executable base name, ".exe" stripped so
    // the list reads like VIZEN's Sources screen ("explorer",
    // "chrome", ...). Best effort: stays empty when the process
    // cannot be opened.
    std::string processUtf8;
    if (pid != 0) {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                               pid);
        if (h) {
            wchar_t path[1024];
            DWORD n = 1024;
            if (QueryFullProcessImageNameW(h, 0, path, &n) && n > 0) {
                std::wstring p(path, n);
                size_t slash = p.find_last_of(L"\\/");
                if (slash != std::wstring::npos)
                    p = p.substr(slash + 1);
                if (p.size() > 4 &&
                    _wcsicmp(p.c_str() + p.size() - 4, L".exe") == 0)
                    p.resize(p.size() - 4);
                processUtf8 = narrowUtf8(p);
            }
            CloseHandle(h);
        }
    }
    st->out->push_back(
        {hwnd, narrowUtf8(std::wstring(title, static_cast<size_t>(len))),
         processUtf8, classUtf8});
    return TRUE;
}

}  // namespace

HWND findWindowByTitle(const char* titleSubstring) {
    FindState st;
    st.needle = widen(titleSubstring);
    EnumWindows(enumProc, reinterpret_cast<LPARAM>(&st));
    return st.found;
}

std::vector<WindowInfoWin32> enumerateWindowsWin32() {
    std::vector<WindowInfoWin32> out;
    EnumState st;
    st.ownPid = GetCurrentProcessId();
    st.out = &out;
    EnumWindows(enumAllProc, reinterpret_cast<LPARAM>(&st));
    return out;
}

Win32Capture::~Win32Capture() {
    releaseSurface();
}

bool Win32Capture::findWindow(const char* titleSubstring) {
    hwnd_ = findWindowByTitle(titleSubstring);
    return hwnd_ != nullptr;
}

bool Win32Capture::openWindow(HWND hwnd) {
    hwnd_ = hwnd;
    return hwnd_ != nullptr && IsWindow(hwnd_);
}

bool Win32Capture::ensureSurface(int w, int h) {
    if (memDC_ && surfW_ == w && surfH_ == h)
        return true;
    releaseSurface();
    HDC screen = GetDC(nullptr);
    memDC_ = CreateCompatibleDC(screen);
    bitmap_ = CreateCompatibleBitmap(screen, w, h);
    ReleaseDC(nullptr, screen);
    if (!memDC_ || !bitmap_)
        return false;
    SelectObject(memDC_, bitmap_);
    surfW_ = w;
    surfH_ = h;
    dib_.resize(static_cast<size_t>(w) * h * 4);
    return true;
}

void Win32Capture::releaseSurface() {
    if (bitmap_) {
        DeleteObject(bitmap_);
        bitmap_ = nullptr;
    }
    if (memDC_) {
        DeleteDC(memDC_);
        memDC_ = nullptr;
    }
    surfW_ = surfH_ = 0;
}

bool Win32Capture::grab(Frame& out, const Crop& crop,
                        bool keyEnabled, uint8_t kr, uint8_t kg, uint8_t kb) {
    if (!hwnd_ || !IsWindow(hwnd_))
        return false;  // window is gone

    RECT client;
    if (!GetClientRect(hwnd_, &client))
        return false;
    int winW = client.right - client.left;
    int winH = client.bottom - client.top;
    if (winW <= 0 || winH <= 0)
        return false;

    // Clamp the crop rectangle to the actual client size.
    int cx = crop.x < 0 ? 0 : crop.x;
    int cy = crop.y < 0 ? 0 : crop.y;
    int cw = crop.w <= 0 ? winW - cx : crop.w;
    int ch = crop.h <= 0 ? winH - cy : crop.h;
    if (cx + cw > winW) cw = winW - cx;
    if (cy + ch > winH) ch = winH - cy;
    if (cw <= 0 || ch <= 0)
        return false;

    if (!ensureSurface(winW, winH))
        return false;

    // Ask the window to draw its client area into our memory DC.
    // PW_RENDERFULLCONTENT makes modern (DirectX / layered) windows
    // render too; with plain GDI windows it is a normal redraw.
    bool printed = PrintWindow(hwnd_, memDC_,
                               PW_CLIENTONLY | PW_RENDERFULLCONTENT) != FALSE;

    // Read the bitmap back as 32-bit BGRA, top row first.
    BITMAPINFOHEADER bi{};
    bi.biSize = sizeof(bi);
    bi.biWidth = winW;
    bi.biHeight = -winH;  // negative: top-down
    bi.biPlanes = 1;
    bi.biBitCount = 32;
    bi.biCompression = BI_RGB;
    if (!GetDIBits(memDC_, bitmap_, 0, winH, dib_.data(),
                   reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS))
        return false;

    // An all-black result means the window did not paint its real
    // content for us. Actively rendering windows (emulators) do this
    // whenever their paint path misses the PrintWindow request, and
    // Wine 9.0 does it on every call. There is deliberately no "read
    // the screen instead" fallback here: in overlay mode the screen
    // region of the window shows our own output, so reading it feeds
    // the composite back into itself and strobes violently (observed
    // on real Windows with XEiJ and XM6, 2026-11-25; the same setup
    // in --window mode, where the source is uncovered, looked fine).
    // Report failure instead; the caller keeps the previous frame.
    bool allBlack = true;
    for (uint8_t v : dib_) {
        if (v != 0) {
            allBlack = false;
            break;
        }
    }
    if (!printed || allBlack)
        return false;

    out.width = cw;
    out.height = ch;
    out.rgba.resize(static_cast<size_t>(cw) * ch * 4);

    // Convert BGRA -> RGBA for just the cropped area, applying the
    // color key on the way. (The DIB alpha byte is not meaningful for
    // GDI content, so alpha is fully decided here.)
    for (int y = 0; y < ch; ++y) {
        const uint8_t* src = &dib_[static_cast<size_t>(cy + y) * winW * 4 + cx * 4];
        uint8_t* dst = &out.rgba[static_cast<size_t>(y) * cw * 4];
        for (int x = 0; x < cw; ++x) {
            uint8_t b = src[x * 4 + 0];
            uint8_t g = src[x * 4 + 1];
            uint8_t r = src[x * 4 + 2];
            dst[x * 4 + 0] = r;
            dst[x * 4 + 1] = g;
            dst[x * 4 + 2] = b;
            dst[x * 4 + 3] =
                (keyEnabled && r == kr && g == kg && b == kb) ? 0 : 255;
        }
    }
    return true;
}

bool Win32Capture::geometry(int& x, int& y, int& w, int& h) {
    if (!hwnd_ || !IsWindow(hwnd_))
        return false;
    RECT client;
    if (!GetClientRect(hwnd_, &client))
        return false;
    POINT origin{client.left, client.top};
    if (!ClientToScreen(hwnd_, &origin))
        return false;
    x = origin.x;
    y = origin.y;
    w = client.right - client.left;
    h = client.bottom - client.top;
    return true;
}

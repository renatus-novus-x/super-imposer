// test_source_win.cpp -- fake source windows for the Windows prototype.
//
//   test_source_win A   a fake "emulator" window (client 640x480): a
//                       28 px menu bar on top, and below it a picture
//                       whose background is the key color (magenta)
//                       with moving opaque objects. After about 6
//                       seconds it moves its own window once, so the
//                       overlay's following behavior can be checked.
//   test_source_win B   a fake "video" window (client 400x300): color
//                       stripes and a moving filled circle.
//
// Pure Win32 + GDI, no toolkit. All drawing happens in WM_PAINT, which
// is what PrintWindow asks the window to do when capturing it.
// A timer redraws about 30 times per second.
#include <windows.h>

#include <cstdio>
#include <cstring>

namespace {

bool g_isA = true;
int g_frame = 0;
bool g_moved = false;
int g_homeX = 0;
int g_homeY = 0;

void fillRect(HDC dc, int x, int y, int w, int h, COLORREF color) {
    HBRUSH brush = CreateSolidBrush(color);
    RECT rc{x, y, x + w, y + h};
    FillRect(dc, &rc, brush);
    DeleteObject(brush);
}

void fillEllipse(HDC dc, int x, int y, int w, int h, COLORREF color) {
    HBRUSH brush = CreateSolidBrush(color);
    HPEN pen = CreatePen(PS_SOLID, 1, color);
    HGDIOBJ oldBrush = SelectObject(dc, brush);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    Ellipse(dc, x, y, x + w, y + h);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
}

void drawA(HDC dc) {
    const int W = 640, H = 480, MENU = 28;
    // Menu bar (outside the picture area; must be cropped away).
    fillRect(dc, 0, 0, W, MENU, RGB(200, 200, 200));
    for (int i = 0; i < 4; ++i)
        fillRect(dc, 12 + i * 70, 7, 52, 14, RGB(60, 60, 60));
    // Picture background = key color (magenta).
    fillRect(dc, 0, MENU, W, H - MENU, RGB(255, 0, 255));
    // Opaque objects: dark blue blocks and a moving white "ship".
    for (int i = 0; i < 5; ++i)
        fillRect(dc, 40 + i * 120, MENU + 60, 64, 40, RGB(20, 40, 160));
    int sx = (g_frame * 4) % (W + 120) - 60;
    fillRect(dc, sx, MENU + 300, 56, 24, RGB(255, 255, 255));
    fillRect(dc, sx + 56, MENU + 308, 14, 8, RGB(255, 200, 0));
}

void drawB(HDC dc) {
    const int W = 400, H = 300;
    // Vertical color stripes (the "video" picture).
    static const COLORREF kColors[6] = {
        RGB(255, 80, 80), RGB(80, 255, 80), RGB(80, 80, 255),
        RGB(255, 255, 80), RGB(80, 255, 255), RGB(255, 80, 255)};
    for (int i = 0; i < 6; ++i)
        fillRect(dc, i * W / 6, 0, W / 6 + 1, H, kColors[i]);
    // A moving filled circle.
    int cx = (g_frame * 3) % (W + 80) - 40;
    fillEllipse(dc, cx - 30, 110, 60, 60, RGB(255, 220, 60));
}

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            if (g_isA)
                drawA(dc);
            else
                drawB(dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_PRINTCLIENT: {
            // PrintWindow asks for the client area through this
            // message (via WM_PRINT); drawing only in WM_PAINT would
            // capture as a black rectangle.
            HDC dc = reinterpret_cast<HDC>(wp);
            if (g_isA)
                drawA(dc);
            else
                drawB(dc);
            return 0;
        }
        case WM_TIMER: {
            ++g_frame;
            // Source A moves itself once, after about 6 seconds.
            if (g_isA && !g_moved && g_frame > 180) {
                RECT rc;
                GetWindowRect(hwnd, &rc);
                MoveWindow(hwnd, g_homeX + 230, g_homeY + 150,
                           rc.right - rc.left, rc.bottom - rc.top, TRUE);
                g_moved = true;
                std::printf("TEST-A moved its window\n");
                std::fflush(stdout);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

}  // namespace

int main(int argc, char** argv) {
    g_isA = argc > 1 && std::strcmp(argv[1], "A") == 0;
    HINSTANCE inst = GetModuleHandle(nullptr);

    WNDCLASSEX wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = g_isA ? "SiTestSourceA" : "SiTestSourceB";
    RegisterClassEx(&wc);

    const int W = g_isA ? 640 : 400;
    const int H = g_isA ? 480 : 300;
    g_homeX = g_isA ? 80 : 780;
    g_homeY = g_isA ? 60 : 420;
    // Ask for a window whose *client area* is exactly W x H.
    RECT rc{0, 0, W, H};
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowEx(0, wc.lpszClassName,
                               g_isA ? "TEST-A (emulator)" : "TEST-B (video)",
                               WS_OVERLAPPEDWINDOW,
                               g_homeX, g_homeY,
                               rc.right - rc.left, rc.bottom - rc.top,
                               nullptr, nullptr, inst, nullptr);
    if (!hwnd) {
        std::fprintf(stderr, "CreateWindowEx failed\n");
        return 1;
    }
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    SetTimer(hwnd, 1, 33, nullptr);  // about 30 fps

    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return 0;
}

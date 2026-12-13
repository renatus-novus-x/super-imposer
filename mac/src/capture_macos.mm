// capture_macos.mm -- see capture_macos.h
//
// Objective-C++ implementation. Compiled WITHOUT ARC (manual retain /
// release), matching the Makefile: CoreFoundation objects obtained
// from Copy/Create functions are released explicitly, and no
// Objective-C ownership transfers happen across the C++ interface.

#include "capture_macos.h"

#include <CoreGraphics/CoreGraphics.h>
#include <CoreGraphics/CGWindow.h>
#include <Foundation/Foundation.h>

#include <cmath>
#include <unistd.h>

std::vector<WindowInfoMac> enumerateWindowsMac() {
    std::vector<WindowInfoMac> out;
    @autoreleasepool {
        CFArrayRef list = CGWindowListCopyWindowInfo(
            kCGWindowListOptionOnScreenOnly |
                kCGWindowListExcludeDesktopElements,
            kCGNullWindowID);
        if (!list)
            return out;
        const pid_t own = getpid();
        const CFIndex count = CFArrayGetCount(list);
        for (CFIndex i = 0; i < count; ++i) {
            CFDictionaryRef dict =
                (CFDictionaryRef)CFArrayGetValueAtIndex(list, i);
            // Only normal application windows (layer 0).
            CFNumberRef layerRef =
                (CFNumberRef)CFDictionaryGetValue(dict, kCGWindowLayer);
            long long layer = 0;
            if (layerRef)
                CFNumberGetValue(layerRef, kCFNumberSInt64Type, &layer);
            if (layer != 0)
                continue;
            // Not our own windows (settings / output).
            CFNumberRef pidRef = (CFNumberRef)CFDictionaryGetValue(
                dict, kCGWindowOwnerPID);
            long long pid = 0;
            if (pidRef)
                CFNumberGetValue(pidRef, kCFNumberSInt64Type, &pid);
            if (pid == own)
                continue;
            // Missing when the owner set no title, or when this
            // process lacks the Screen Recording permission.
            NSString* name =
                (NSString*)CFDictionaryGetValue(dict, kCGWindowName);
            if (!name || [name length] == 0)
                continue;
            CFNumberRef numRef =
                (CFNumberRef)CFDictionaryGetValue(dict, kCGWindowNumber);
            if (!numRef)
                continue;
            long long wid = 0;
            CFNumberGetValue(numRef, kCFNumberSInt64Type, &wid);
            NSString* owner = (NSString*)CFDictionaryGetValue(
                dict, kCGWindowOwnerName);
            out.push_back({(uint32_t)wid,
                           std::string([name UTF8String]),
                           owner ? std::string([owner UTF8String])
                                 : std::string()});
        }
        CFRelease(list);
    }
    return out;
}

bool MacCapture::openWindow(uint32_t id) {
    windowID_ = id;
    return windowID_ != 0 && alive();
}

bool MacCapture::findWindow(const char* titleSubstring) {
    windowID_ = 0;
    NSString* needle = [NSString stringWithUTF8String:titleSubstring];
    if (!needle)
        return false;

    // Enumerate the on-screen windows, front to back.
    CFArrayRef list = CGWindowListCopyWindowInfo(
        kCGWindowListOptionOnScreenOnly |
            kCGWindowListExcludeDesktopElements,
        kCGNullWindowID);
    if (!list)
        return false;

    bool found = false;
    const CFIndex count = CFArrayGetCount(list);
    for (CFIndex i = 0; i < count && !found; ++i) {
        CFDictionaryRef dict =
            (CFDictionaryRef)CFArrayGetValueAtIndex(list, i);

        // Only normal application windows (layer 0). This skips the
        // menu bar, the Dock, and other desktop elements.
        CFNumberRef layerRef =
            (CFNumberRef)CFDictionaryGetValue(dict, kCGWindowLayer);
        long long layer = 0;
        if (layerRef)
            CFNumberGetValue(layerRef, kCFNumberSInt64Type, &layer);
        if (layer != 0)
            continue;

        // kCGWindowName is missing when the owner set no title, and
        // for other processes' windows when this process lacks the
        // Screen Recording permission. Such windows cannot be matched
        // by title in this minimal implementation.
        NSString* name =
            (NSString*)CFDictionaryGetValue(dict, kCGWindowName);
        if (!name)
            continue;
        if ([name rangeOfString:needle].location == NSNotFound)
            continue;

        CFNumberRef numRef =
            (CFNumberRef)CFDictionaryGetValue(dict, kCGWindowNumber);
        if (!numRef)
            continue;
        long long wid = 0;
        CFNumberGetValue(numRef, kCFNumberSInt64Type, &wid);
        windowID_ = (uint32_t)wid;
        found = true;
    }
    CFRelease(list);
    return found;
}

bool MacCapture::alive() {
    if (!windowID_)
        return false;
    // Unlike currentBounds(), this looks at all windows, not only the
    // on-screen ones: a minimized window is alive, a closed one is
    // absent from every list.
    CFArrayRef list = CGWindowListCopyWindowInfo(
        kCGWindowListOptionAll | kCGWindowListExcludeDesktopElements,
        kCGNullWindowID);
    if (!list)
        return false;
    bool found = false;
    const CFIndex count = CFArrayGetCount(list);
    for (CFIndex i = 0; i < count && !found; ++i) {
        CFDictionaryRef dict =
            (CFDictionaryRef)CFArrayGetValueAtIndex(list, i);
        CFNumberRef numRef =
            (CFNumberRef)CFDictionaryGetValue(dict, kCGWindowNumber);
        if (!numRef)
            continue;
        long long wid = 0;
        CFNumberGetValue(numRef, kCFNumberSInt64Type, &wid);
        found = (uint32_t)wid == windowID_;
    }
    CFRelease(list);
    return found;
}

bool MacCapture::currentBounds(double& x, double& y, double& w, double& h) {
    if (!windowID_)
        return false;
    CFArrayRef list = CGWindowListCopyWindowInfo(
        kCGWindowListOptionOnScreenOnly |
            kCGWindowListExcludeDesktopElements,
        kCGNullWindowID);
    if (!list)
        return false;
    bool found = false;
    const CFIndex count = CFArrayGetCount(list);
    for (CFIndex i = 0; i < count && !found; ++i) {
        CFDictionaryRef dict =
            (CFDictionaryRef)CFArrayGetValueAtIndex(list, i);
        CFNumberRef numRef =
            (CFNumberRef)CFDictionaryGetValue(dict, kCGWindowNumber);
        if (!numRef)
            continue;
        long long wid = 0;
        CFNumberGetValue(numRef, kCFNumberSInt64Type, &wid);
        if ((uint32_t)wid != windowID_)
            continue;
        // Note: minimized windows are absent from the on-screen list,
        // so a minimized source simply never matches here, and the
        // caller treats that as "not available".
        CFDictionaryRef boundsDict =
            (CFDictionaryRef)CFDictionaryGetValue(dict, kCGWindowBounds);
        CGRect rect = CGRectZero;
        if (boundsDict &&
            CGRectMakeWithDictionaryRepresentation(boundsDict, &rect)) {
            x = rect.origin.x;
            y = rect.origin.y;
            w = rect.size.width;
            h = rect.size.height;
            found = true;
        }
    }
    CFRelease(list);
    return found;
}

bool MacCapture::geometry(int& x, int& y, int& w, int& h) {
    double dx = 0, dy = 0, dw = 0, dh = 0;
    if (!currentBounds(dx, dy, dw, dh))
        return false;
    x = (int)std::lround(dx);
    y = (int)std::lround(dy);
    w = (int)std::lround(dw);
    h = (int)std::lround(dh);
    return true;
}

namespace {

// The macOS capture path lifts pure black slightly: in field
// captures the keyed background arrives dominated by (1,1,1) with a
// short dither tail, instead of the exact (0,0,0) the source window
// shows. An exact comparison then leaves most of the background
// opaque -- black speckle over source B. A small per-channel
// tolerance absorbs the lift. (The Windows and Linux captures are
// bit-exact and keep exact matching.)
bool keyMatches(uint8_t r, uint8_t g, uint8_t b, uint8_t kr, uint8_t kg,
                uint8_t kb) {
    const int kTolerance = 8;
    auto diff = [](uint8_t a, uint8_t c) {
        int d = (int)a - (int)c;
        return d < 0 ? -d : d;
    };
    return diff(r, kr) <= kTolerance && diff(g, kg) <= kTolerance &&
           diff(b, kb) <= kTolerance;
}

}  // namespace

bool MacCapture::grab(Frame& out, const Crop& crop,
                      bool keyEnabled, uint8_t kr, uint8_t kg, uint8_t kb) {
    if (!windowID_)
        return false;

    double bx = 0, by = 0, bw = 0, bh = 0;
    if (!currentBounds(bx, by, bw, bh))
        return false;  // window is gone or minimized

    // Capture the single window. CGRectNull + IncludingWindow means
    // "this window, at its current size".
    // kCGWindowImageBoundsIgnoreFraming is essential: with framing,
    // the image would include the window's drop shadow and be larger
    // than (and offset from) the window bounds, breaking the scale
    // computation below.
    // NOTE: this API is deprecated since macOS 14; the production
    // replacement is ScreenCaptureKit. See capture_macos.h.
    CGImageRef image = CGWindowListCreateImage(
        CGRectNull, kCGWindowListOptionIncludingWindow,
        (CGWindowID)windowID_, kCGWindowImageBoundsIgnoreFraming);
    if (!image)
        return false;  // window gone, or capture denied

    const size_t imgW = CGImageGetWidth(image);
    const size_t imgH = CGImageGetHeight(image);
    if (imgW == 0 || imgH == 0 || bw <= 0 || bh <= 0) {
        CGImageRelease(image);
        return false;
    }

    // Points -> pixels scale (2.0 on Retina displays, 1.0 otherwise).
    const double scaleX = (double)imgW / bw;
    const double scaleY = (double)imgH / bh;

    // Clamp the crop rectangle to the window size, in points
    // (same policy as the Linux version).
    int cx = crop.x < 0 ? 0 : crop.x;
    int cy = crop.y < 0 ? 0 : crop.y;
    int cw = crop.w <= 0 ? (int)bw - cx : crop.w;
    int ch = crop.h <= 0 ? (int)bh - cy : crop.h;
    if (cx + cw > bw) cw = (int)bw - cx;
    if (cy + ch > bh) ch = (int)bh - cy;
    if (cw <= 0 || ch <= 0) {
        CGImageRelease(image);
        return false;
    }

    // Convert the clamped crop rectangle to pixels.
    int px = (int)std::lround(cx * scaleX);
    int py = (int)std::lround(cy * scaleY);
    int pw = (int)std::lround(cw * scaleX);
    int ph = (int)std::lround(ch * scaleY);
    if (px + pw > (int)imgW) pw = (int)imgW - px;
    if (py + ph > (int)imgH) ph = (int)imgH - py;
    if (pw <= 0 || ph <= 0) {
        CGImageRelease(image);
        return false;
    }

    // Draw the whole captured image into our own RGBA buffer.
    // Two details make the buffer come out as plain top-down RGBA:
    //   - NO flip transform. Drawing a CGImage into a bitmap context
    //     with the identity transform already lands the image's top
    //     row at buffer row 0 on macOS (verified on real hardware,
    //     macOS 14: with a translate + negative-y-scale flip added,
    //     the composite came out upside down -- the crop test then
    //     read picture pixels where the window's menu bar should be).
    //     So the buffer matches the Linux version's contract:
    //     row 0 is the TOP row of the window.
    //   - kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big:
    //     memory bytes come out in R, G, B, A order on any host.
    //   - The context uses the CAPTURED IMAGE's color space, not a
    //     fresh DeviceRGB. The window image lives in the display's
    //     color space; drawing it into a different space makes
    //     CoreGraphics convert with dithering, which lifts pure
    //     black to a (1,1,1)-style speckle that the exact color key
    //     then misses (field report, 2026-11-25: the keyed-out
    //     background stayed as black noise over source B). Same
    //     space on both sides means no conversion at all, so pixel
    //     values reach the key comparison bit-exact.
    std::vector<uint8_t> full((size_t)imgW * imgH * 4);
    CGColorSpaceRef cs = CGImageGetColorSpace(image);
    CGColorSpaceRef fallback = nullptr;
    if (!cs) {
        fallback = CGColorSpaceCreateDeviceRGB();
        cs = fallback;
    }
    CGContextRef ctx = CGBitmapContextCreate(
        full.data(), imgW, imgH, 8, imgW * 4, cs,
        (CGBitmapInfo)(kCGImageAlphaPremultipliedLast |
                       kCGBitmapByteOrder32Big));
    if (fallback)
        CGColorSpaceRelease(fallback);
    if (!ctx) {
        CGImageRelease(image);
        return false;
    }
    // Same-size draw; interpolation off so nothing resamples either.
    CGContextSetInterpolationQuality(ctx, kCGInterpolationNone);
    CGContextDrawImage(ctx, CGRectMake(0, 0, (CGFloat)imgW, (CGFloat)imgH),
                       image);
    CGContextRelease(ctx);
    CGImageRelease(image);

    // Copy the crop area out of the full buffer, applying the color
    // key on the way (mirrors the Linux version's conversion loop).
    // The buffer is premultiplied, but window content is opaque in
    // practice (alpha 255), so RGB reaches us unscaled; alpha is
    // overwritten here either way.
    out.width = pw;
    out.height = ph;
    out.rgba.resize((size_t)pw * ph * 4);
    for (int y = 0; y < ph; ++y) {
        const uint8_t* src = &full[((size_t)(py + y) * imgW + px) * 4];
        uint8_t* dst = &out.rgba[(size_t)y * pw * 4];
        for (int x = 0; x < pw; ++x) {
            const uint8_t r = src[x * 4 + 0];
            const uint8_t g = src[x * 4 + 1];
            const uint8_t b = src[x * 4 + 2];
            dst[x * 4 + 0] = r;
            dst[x * 4 + 1] = g;
            dst[x * 4 + 2] = b;
            dst[x * 4 + 3] =
                (keyEnabled && keyMatches(r, g, b, kr, kg, kb)) ? 0 : 255;
        }
    }
    return true;
}

int MacCapture::ownerPid() {
    if (!windowID_)
        return 0;
    CFArrayRef list = CGWindowListCopyWindowInfo(
        kCGWindowListOptionAll | kCGWindowListExcludeDesktopElements,
        kCGNullWindowID);
    if (!list)
        return 0;
    int result = 0;
    const CFIndex count = CFArrayGetCount(list);
    for (CFIndex i = 0; i < count; ++i) {
        CFDictionaryRef dict =
            (CFDictionaryRef)CFArrayGetValueAtIndex(list, i);
        CFNumberRef numRef =
            (CFNumberRef)CFDictionaryGetValue(dict, kCGWindowNumber);
        long long wid = 0;
        if (numRef)
            CFNumberGetValue(numRef, kCFNumberSInt64Type, &wid);
        if (wid != windowID_)
            continue;
        CFNumberRef pidRef = (CFNumberRef)CFDictionaryGetValue(
            dict, kCGWindowOwnerPID);
        long long pid = 0;
        if (pidRef)
            CFNumberGetValue(pidRef, kCFNumberSInt64Type, &pid);
        result = static_cast<int>(pid);
        break;
    }
    CFRelease(list);
    return result;
}

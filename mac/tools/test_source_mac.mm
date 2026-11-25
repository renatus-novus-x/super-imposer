// test_source_mac.mm -- fake source windows for the macOS prototype.
//
// macOS counterpart of the Linux version's tools/test_source.cpp.
//
//   test_source_mac A   a fake "emulator" window (640x480 pt): a 28 pt
//                       menu-bar strip on top, and below it a picture
//                       whose background is the key color (magenta)
//                       with moving opaque objects. After about 6
//                       seconds it moves its own window once, so the
//                       overlay's following behavior can be checked.
//   test_source_mac B   a fake "video" window (400x300 pt): color
//                       stripes and a moving filled circle.
//
// Pure Cocoa, no XIB. Redraws about 30 times per second (NSTimer).
//
// Coordinate note: AppKit drawing uses a BOTTOM-LEFT origin (y grows
// upward), while the capture side works in top-left-origin points.
// This file therefore computes every rectangle "from the top" via
// rectFromTop(), so the menu bar really ends up in the top 28 points
// of the captured image, matching --crop-a 0,28,0,0 of the main app.
//
// Color note: colors are specified in the device RGB color space so
// the key color reaches the captured pixels as exactly (255,0,255).
// With color management in between, exact-match keying could miss;
// that the magenta survives capture unchanged is a real-hardware
// check point (see REVIEW notes).

#import <Cocoa/Cocoa.h>

#include <cstdio>
#include <cstring>

namespace {

// A rectangle measured from the TOP edge of a view with height H,
// converted to AppKit's bottom-left-origin coordinates.
NSRect rectFromTop(CGFloat H, CGFloat x, CGFloat yFromTop, CGFloat w, CGFloat h) {
    return NSMakeRect(x, H - yFromTop - h, w, h);
}

void fillRect(NSRect r, CGFloat cr, CGFloat cg, CGFloat cb) {
    [[NSColor colorWithDeviceRed:cr green:cg blue:cb alpha:1.0] setFill];
    NSRectFill(r);
}

}  // namespace

@interface TestView : NSView
@property (nonatomic) BOOL isA;
@property (nonatomic) int frameCount;  // not "frame": NSView owns that name
@end

@implementation TestView

- (void)drawRect:(NSRect)dirtyRect {
    (void)dirtyRect;
    const CGFloat W = [self bounds].size.width;
    const CGFloat H = [self bounds].size.height;
    if (self.isA)
        [self drawAWithWidth:W height:H];
    else
        [self drawBWithWidth:W height:H];
}

- (void)drawAWithWidth:(CGFloat)W height:(CGFloat)H {
    const CGFloat MENU = 28;
    // Menu bar strip (outside the picture area; must be cropped away).
    fillRect(rectFromTop(H, 0, 0, W, MENU), 200 / 255.0, 200 / 255.0, 200 / 255.0);
    for (int i = 0; i < 4; ++i)
        fillRect(rectFromTop(H, 12 + i * 70, 7, 52, 14),
                 60 / 255.0, 60 / 255.0, 60 / 255.0);
    // Picture background = key color (magenta).
    fillRect(rectFromTop(H, 0, MENU, W, H - MENU), 1.0, 0.0, 1.0);
    // Opaque objects: dark blue blocks and a moving white "ship".
    for (int i = 0; i < 5; ++i)
        fillRect(rectFromTop(H, 40 + i * 120, MENU + 60, 64, 40),
                 20 / 255.0, 40 / 255.0, 160 / 255.0);
    const int sx = (self.frameCount * 4) % (int)(W + 120) - 60;
    fillRect(rectFromTop(H, sx, MENU + 300, 56, 24), 1.0, 1.0, 1.0);
    fillRect(rectFromTop(H, sx + 56, MENU + 308, 14, 8),
             1.0, 200 / 255.0, 0.0);
}

- (void)drawBWithWidth:(CGFloat)W height:(CGFloat)H {
    // Vertical color stripes (the "video" picture).
    static const CGFloat kColors[6][3] = {
        {255 / 255.0, 80 / 255.0, 80 / 255.0},
        {80 / 255.0, 255 / 255.0, 80 / 255.0},
        {80 / 255.0, 80 / 255.0, 255 / 255.0},
        {255 / 255.0, 255 / 255.0, 80 / 255.0},
        {80 / 255.0, 255 / 255.0, 255 / 255.0},
        {255 / 255.0, 80 / 255.0, 255 / 255.0}};
    for (int i = 0; i < 6; ++i)
        fillRect(NSMakeRect(i * W / 6, 0, W / 6 + 1, H),
                 kColors[i][0], kColors[i][1], kColors[i][2]);
    // A moving filled circle (140 pt from the top, like the Linux one).
    const int cx = (self.frameCount * 3) % (int)(W + 80) - 40;
    NSBezierPath* sun = [NSBezierPath
        bezierPathWithOvalInRect:rectFromTop(H, cx - 30, 110, 60, 60)];
    [[NSColor colorWithDeviceRed:1.0 green:220 / 255.0 blue:60 / 255.0
                           alpha:1.0] setFill];
    [sun fill];
}

@end

int main(int argc, const char* argv[]) {
    @autoreleasepool {
        const BOOL isA = argc > 1 && std::strcmp(argv[1], "A") == 0;

        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];

        const CGFloat W = isA ? 640 : 400;
        const CGFloat H = isA ? 480 : 300;
        // Place the window like the Linux version (A at (80,60),
        // B at (780,420), measured from the screen's top-left).
        // AppKit window origins are at the bottom-left of the screen,
        // hence the conversion using the main screen's height.
        const CGFloat x = isA ? 80 : 780;
        const CGFloat yFromTop = isA ? 60 : 420;
        const CGFloat screenH = [[NSScreen mainScreen] frame].size.height;
        const CGFloat y = screenH - yFromTop - H;

        // Kept alive for the whole run on purpose (never released):
        // this is a test tool that runs until killed.
        NSWindow* win = [[NSWindow alloc]
            initWithContentRect:NSMakeRect(x, y, W, H)
                      styleMask:NSWindowStyleMaskTitled |
                                NSWindowStyleMaskClosable
                        backing:NSBackingStoreBuffered
                          defer:NO];
        [win setTitle:isA ? @"TEST-A (emulator)" : @"TEST-B (video)"];
        TestView* view = [[TestView alloc] initWithFrame:NSMakeRect(0, 0, W, H)];
        view.isA = isA;
        [win setContentView:view];
        [win makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];

        __block int frame = 0;
        __block BOOL moved = NO;
        [NSTimer scheduledTimerWithTimeInterval:(1.0 / 30.0)
                                        repeats:YES
                                          block:^(NSTimer* timer) {
            (void)timer;
            view.frameCount = frame;
            [view setNeedsDisplay:YES];
            // Source A moves itself once, after about 6 seconds.
            // AppKit y grows upward, so "down 150 pt" is y -= 150.
            if (isA && !moved && frame > 180) {
                NSPoint origin = [win frame].origin;
                origin.x += 230;
                origin.y -= 150;
                [win setFrameOrigin:origin];
                moved = YES;
                std::printf("TEST-A moved its window by (+230, +150 down)\n");
                std::fflush(stdout);
            }
            ++frame;
        }];

        [NSApp run];
    }
    return 0;
}

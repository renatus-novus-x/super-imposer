// camera_avfoundation.mm -- macOS camera / HDMI-capture input.
//
// Implements the shared camera interface (../shared/camera.h) with
// AVFoundation, so a UVC camera or an HDMI capture device can serve
// as the background source instead of a window. The Linux and
// Windows counterparts implement the same interface over V4L2 and
// Media Foundation respectively.
//
// How it works:
//   - Devices are enumerated with AVCaptureDeviceDiscoverySession.
//     External devices (USB cameras, HDMI capture dongles) come
//     first, so open("") picks one of those over the built-in
//     camera when both exist.
//   - An AVCaptureSession feeds an AVCaptureVideoDataOutput in
//     32BGRA. The delegate runs on a serial queue, converts each
//     frame to RGBA, and keeps only the latest one; grab() copies
//     out of that buffer. Late frames are discarded by AVFoundation
//     (alwaysDiscardsLateVideoFrames), so latency stays at roughly
//     one frame instead of growing a queue.
//   - Format policy: prefer 1920x1080 at 60 fps (the common HDMI
//     capture mode); otherwise the closest offered format by the
//     scoring in chooseFormat(). The frame rate is capped at 60.
//
// Permission:
//   - Camera access needs the user's grant (System Settings >
//     Privacy & Security > Camera). open() requests it when the
//     status is still undetermined and waits for the answer.
//   - The distributed macOS build is a plain executable, not an
//     .app bundle, so it has no Info.plist and therefore no
//     NSCameraUsageDescription. TCC then attributes the request to
//     the responsible process (usually the terminal that launched
//     it) and the prompt names that app instead. To present our
//     own name and usage text, the packaging needs either an .app
//     bundle with NSCameraUsageDescription in its Info.plist, or an
//     embedded __TEXT,__info_plist section carrying the same key.
//     Until then this code still works when launched from a
//     terminal that itself holds camera permission.
//
// Crop rectangles here are in PIXELS of the camera frame (unlike
// window capture, where they are in points): a camera has no
// point/pixel distinction to convert between.
//
// Compiled WITHOUT ARC (manual retain / release), like the rest of
// the macOS sources. No Objective-C ownership crosses the C++
// interface.

#include "capture_macos.h"  // Frame / Crop (must precede camera.h)
#include "camera.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {

// Device types to look for, in the order they should be offered:
// external capture hardware first, built-in camera last.
// AVCaptureDeviceTypeExternal exists from macOS 14; before that the
// same devices report AVCaptureDeviceTypeExternalUnknown. The
// deployment target is 12.3, so pick at runtime.
NSArray<AVCaptureDeviceType>* discoveryDeviceTypes() {
    NSMutableArray<AVCaptureDeviceType>* types =
        [NSMutableArray array];
    if (@available(macOS 14.0, *)) {
        [types addObject:AVCaptureDeviceTypeExternal];
    } else {
        [types addObject:AVCaptureDeviceTypeExternalUnknown];
    }
    if (@available(macOS 13.0, *)) {
        [types addObject:AVCaptureDeviceTypeContinuityCamera];
        [types addObject:AVCaptureDeviceTypeDeskViewCamera];
    }
    [types addObject:AVCaptureDeviceTypeBuiltInWideAngleCamera];
    return types;
}

NSArray<AVCaptureDevice*>* discoverDevices() {
    AVCaptureDeviceDiscoverySession* session =
        [AVCaptureDeviceDiscoverySession
            discoverySessionWithDeviceTypes:discoveryDeviceTypes()
                                  mediaType:AVMediaTypeVideo
                                   position:AVCaptureDevicePositionUnspecified];
    return [session devices];
}

std::string toStdString(NSString* s) {
    if (!s)
        return std::string();
    const char* utf8 = [s UTF8String];
    return utf8 ? std::string(utf8) : std::string();
}

// Highest frame rate a format offers (0 when it reports none).
double formatMaxFps(AVCaptureDeviceFormat* format) {
    double best = 0;
    for (AVFrameRateRange* range in [format videoSupportedFrameRateRanges]) {
        if ([range maxFrameRate] > best)
            best = [range maxFrameRate];
    }
    return best;
}

// Pick the format to run the device in. Preference order:
//   1. exactly 1920x1080 at 60 fps or more (typical HDMI capture),
//   2. exactly 1920x1080 at the highest frame rate offered,
//   3. anything else, preferring at least 30 fps, then the largest
//      picture up to 3840x2160 (bigger only costs conversion time
//      for a background that is keyed over anyway).
AVCaptureDeviceFormat* chooseFormat(AVCaptureDevice* device) {
    AVCaptureDeviceFormat* best = nil;
    long long bestScore = -1;
    for (AVCaptureDeviceFormat* format in [device formats]) {
        CMFormatDescriptionRef desc = [format formatDescription];
        if (CMFormatDescriptionGetMediaType(desc) != kCMMediaType_Video)
            continue;
        const CMVideoDimensions dims =
            CMVideoFormatDescriptionGetDimensions(desc);
        if (dims.width <= 0 || dims.height <= 0)
            continue;
        const double fps = formatMaxFps(format);
        long long score;
        if (dims.width == 1920 && dims.height == 1080) {
            score = 3000000000LL + (long long)(fps * 1000.0);
            if (fps >= 59.0)
                score += 1000000000LL;
        } else {
            const long long area =
                (long long)dims.width * (long long)dims.height;
            const long long cappedArea =
                area > 3840LL * 2160LL ? 3840LL * 2160LL : area;
            score = cappedArea + (fps >= 29.0 ? 100000000LL : 0) +
                    (long long)(fps * 1000.0);
        }
        if (score > bestScore) {
            bestScore = score;
            best = format;
        }
    }
    return best;
}

}  // namespace

// Delegate receiving frames from the data output. Converts BGRA to
// RGBA immediately (on the capture queue) so grab() is a plain copy
// and the pixel buffer can be released back to AVFoundation at once.
@interface SICameraDelegate
    : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate> {
@public
    std::mutex mutex;
    int width;
    int height;
    std::vector<uint8_t> rgba;  // latest frame, top-down, alpha 255
    bool hasFrame;
}
@end

@implementation SICameraDelegate

- (instancetype)init {
    self = [super init];
    if (self) {
        width = 0;
        height = 0;
        hasFrame = false;
    }
    return self;
}

- (void)captureOutput:(AVCaptureOutput*)output
    didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer
           fromConnection:(AVCaptureConnection*)connection {
    (void)output;
    (void)connection;
    CVImageBufferRef image = CMSampleBufferGetImageBuffer(sampleBuffer);
    if (!image)
        return;
    if (CVPixelBufferGetPixelFormatType(image) !=
        kCVPixelFormatType_32BGRA)
        return;
    if (CVPixelBufferLockBaseAddress(image, kCVPixelBufferLock_ReadOnly) !=
        kCVReturnSuccess)
        return;
    const int w = (int)CVPixelBufferGetWidth(image);
    const int h = (int)CVPixelBufferGetHeight(image);
    const size_t rowBytes = CVPixelBufferGetBytesPerRow(image);
    const uint8_t* base =
        (const uint8_t*)CVPixelBufferGetBaseAddress(image);
    if (base && w > 0 && h > 0) {
        std::lock_guard<std::mutex> lock(mutex);
        width = w;
        height = h;
        rgba.resize((size_t)w * (size_t)h * 4);
        for (int y = 0; y < h; ++y) {
            const uint8_t* src = base + (size_t)y * rowBytes;
            uint8_t* dst = rgba.data() + (size_t)y * (size_t)w * 4;
            for (int x = 0; x < w; ++x) {
                dst[0] = src[2];  // R (BGRA in memory)
                dst[1] = src[1];  // G
                dst[2] = src[0];  // B
                dst[3] = 255;
                src += 4;
                dst += 4;
            }
        }
        hasFrame = true;
    }
    CVPixelBufferUnlockBaseAddress(image, kCVPixelBufferLock_ReadOnly);
}

@end

struct CameraCapture::Impl {
    AVCaptureSession* session = nil;
    AVCaptureDevice* device = nil;
    SICameraDelegate* delegate = nil;
    dispatch_queue_t queue = nullptr;  // delegate + session control
    std::atomic<bool> failed{false};
    id runtimeErrorObserver = nil;
    id disconnectObserver = nil;
};

CameraCapture::CameraCapture() : impl_(new Impl) {}

CameraCapture::~CameraCapture() {
    close();
    delete impl_;
}

std::vector<CameraDeviceInfo> enumerateCameras() {
    std::vector<CameraDeviceInfo> out;
    @autoreleasepool {
        // Match the shared interface: no list when access is
        // denied. (Undetermined still lists; open() asks.)
        const AVAuthorizationStatus status =
            [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo];
        if (status == AVAuthorizationStatusDenied ||
            status == AVAuthorizationStatusRestricted)
            return out;
        for (AVCaptureDevice* device in discoverDevices()) {
            if (![device isConnected])
                continue;
            CameraDeviceInfo info;
            info.id = toStdString([device uniqueID]);
            info.name = toStdString([device localizedName]);
            if (!info.id.empty())
                out.push_back(info);
        }
    }
    return out;
}

bool CameraCapture::open(const std::string& id) {
    close();
    @autoreleasepool {
        // Camera permission. Without a grant the session would
        // simply deliver no frames, so ask up front and fail
        // clearly instead.
        const AVAuthorizationStatus status =
            [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo];
        if (status == AVAuthorizationStatusNotDetermined) {
            dispatch_semaphore_t sem = dispatch_semaphore_create(0);
            __block BOOL granted = NO;
            [AVCaptureDevice
                requestAccessForMediaType:AVMediaTypeVideo
                        completionHandler:^(BOOL ok) {
                            granted = ok;
                            dispatch_semaphore_signal(sem);
                        }];
            // The prompt is a system dialog; give the user a
            // generous minute to answer it. Blocking here is safe:
            // the completion runs on an AVFoundation queue, not
            // this thread.
            const dispatch_time_t deadline =
                dispatch_time(DISPATCH_TIME_NOW, 60LL * NSEC_PER_SEC);
            if (dispatch_semaphore_wait(sem, deadline) != 0 || !granted) {
                dispatch_release(sem);
                std::fprintf(stderr,
                             "camera: access not granted\n");
                return false;
            }
            dispatch_release(sem);
        } else if (status != AVAuthorizationStatusAuthorized) {
            std::fprintf(stderr,
                         "camera: access denied (System Settings > "
                         "Privacy & Security > Camera)\n");
            return false;
        }

        AVCaptureDevice* device = nil;
        if (id.empty()) {
            NSArray<AVCaptureDevice*>* devices = discoverDevices();
            for (AVCaptureDevice* candidate in devices) {
                if ([candidate isConnected]) {
                    device = candidate;
                    break;
                }
            }
        } else {
            device = [AVCaptureDevice
                deviceWithUniqueID:[NSString stringWithUTF8String:id.c_str()]];
        }
        if (!device) {
            std::fprintf(stderr, "camera: device not found\n");
            return false;
        }

        NSError* error = nil;
        AVCaptureDeviceInput* input =
            [AVCaptureDeviceInput deviceInputWithDevice:device
                                                  error:&error];
        if (!input) {
            std::fprintf(stderr, "camera: cannot open device: %s\n",
                         error ? [[error localizedDescription] UTF8String]
                               : "unknown error");
            return false;
        }

        AVCaptureSession* session = [[AVCaptureSession alloc] init];
        // InputPriority: the device format chosen below stands,
        // instead of a session preset renegotiating it on commit.
        if ([session canSetSessionPreset:AVCaptureSessionPresetInputPriority])
            [session setSessionPreset:AVCaptureSessionPresetInputPriority];
        [session beginConfiguration];
        if (![session canAddInput:input]) {
            [session release];
            std::fprintf(stderr, "camera: cannot add input\n");
            return false;
        }
        [session addInput:input];

        AVCaptureVideoDataOutput* output =
            [[AVCaptureVideoDataOutput alloc] init];
        [output setVideoSettings:@{
            (id)kCVPixelBufferPixelFormatTypeKey :
                @(kCVPixelFormatType_32BGRA)
        }];
        // Keep only the newest frame: a background that lags behind
        // the foreground looks broken, and dropping is free.
        [output setAlwaysDiscardsLateVideoFrames:YES];

        SICameraDelegate* delegate = [[SICameraDelegate alloc] init];
        dispatch_queue_t queue = dispatch_queue_create(
            "super-imposer.camera", DISPATCH_QUEUE_SERIAL);
        [output setSampleBufferDelegate:delegate queue:queue];
        if (![session canAddOutput:output]) {
            [output release];
            [delegate release];
            dispatch_release(queue);
            [session release];
            std::fprintf(stderr, "camera: cannot add output\n");
            return false;
        }
        [session addOutput:output];
        [output release];  // retained by the session

        // Format: set after input/output are in, so the session
        // does not renegotiate it away. Failure to lock is not
        // fatal; the device then runs in its default format.
        AVCaptureDeviceFormat* format = chooseFormat(device);
        if (format && [device lockForConfiguration:&error]) {
            [device setActiveFormat:format];
            const double fps = formatMaxFps(format);
            if (fps > 0) {
                const double capped = fps > 60.0 ? 60.0 : fps;
                const CMTime duration =
                    CMTimeMake(1000, (int32_t)(capped * 1000.0));
                [device setActiveVideoMinFrameDuration:duration];
                [device setActiveVideoMaxFrameDuration:duration];
            }
            [device unlockForConfiguration];
        }

        [session commitConfiguration];

        impl_->session = session;    // owned (+1 from alloc)
        impl_->device = [device retain];
        impl_->delegate = delegate;  // owned (+1 from alloc)
        impl_->queue = queue;
        impl_->failed.store(false);

        // A runtime error or an unplugged device ends the stream;
        // alive() reports it so the caller can fall back instead
        // of compositing over a frozen frame forever. The blocks
        // capture impl_ (not this), which outlives them because
        // close() removes the observers before teardown.
        Impl* impl = impl_;
        NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
        impl_->runtimeErrorObserver = [[center
            addObserverForName:AVCaptureSessionRuntimeErrorNotification
                        object:session
                         queue:nil
                    usingBlock:^(NSNotification* note) {
                        (void)note;
                        impl->failed.store(true);
                    }] retain];
        impl_->disconnectObserver = [[center
            addObserverForName:AVCaptureDeviceWasDisconnectedNotification
                        object:device
                         queue:nil
                    usingBlock:^(NSNotification* note) {
                        (void)note;
                        impl->failed.store(true);
                    }] retain];

        // startRunning can block while the device spins up; keep
        // it off the caller's thread. Frames simply arrive when
        // they arrive (grab() returns false until then).
        dispatch_async(queue, ^{
            [session startRunning];
        });
        return true;
    }
}

bool CameraCapture::grab(Frame& out, const Crop& crop) {
    if (!impl_->delegate || impl_->failed.load())
        return false;
    SICameraDelegate* delegate = impl_->delegate;
    std::lock_guard<std::mutex> lock(delegate->mutex);
    if (!delegate->hasFrame)
        return false;

    // Crop in pixels, clamped to the frame; w/h <= 0 means up to
    // the edge (same convention as window capture).
    int x = crop.x < 0 ? 0 : crop.x;
    int y = crop.y < 0 ? 0 : crop.y;
    if (x >= delegate->width || y >= delegate->height)
        return false;
    int w = crop.w > 0 ? crop.w : delegate->width - x;
    int h = crop.h > 0 ? crop.h : delegate->height - y;
    if (x + w > delegate->width)
        w = delegate->width - x;
    if (y + h > delegate->height)
        h = delegate->height - y;
    if (w <= 0 || h <= 0)
        return false;

    out.width = w;
    out.height = h;
    out.rgba.resize((size_t)w * (size_t)h * 4);
    for (int row = 0; row < h; ++row) {
        const uint8_t* src = delegate->rgba.data() +
                             ((size_t)(y + row) * (size_t)delegate->width +
                              (size_t)x) *
                                 4;
        std::memcpy(out.rgba.data() + (size_t)row * (size_t)w * 4, src,
                    (size_t)w * 4);
    }
    return true;
}

bool CameraCapture::alive() {
    if (!impl_->session || impl_->failed.load())
        return false;
    return [impl_->device isConnected];
}

void CameraCapture::close() {
    @autoreleasepool {
        NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
        if (impl_->runtimeErrorObserver) {
            [center removeObserver:impl_->runtimeErrorObserver];
            [impl_->runtimeErrorObserver release];
            impl_->runtimeErrorObserver = nil;
        }
        if (impl_->disconnectObserver) {
            [center removeObserver:impl_->disconnectObserver];
            [impl_->disconnectObserver release];
            impl_->disconnectObserver = nil;
        }
        if (impl_->session) {
            // Stop on the capture queue so it cannot race the
            // startRunning dispatched in open(); wait for it so no
            // delegate call can land after the delegate is freed.
            AVCaptureSession* session = impl_->session;
            if (impl_->queue) {
                dispatch_sync(impl_->queue, ^{
                    [session stopRunning];
                });
            } else {
                [session stopRunning];
            }
            [session release];
            impl_->session = nil;
        }
        if (impl_->delegate) {
            [impl_->delegate release];
            impl_->delegate = nil;
        }
        if (impl_->device) {
            [impl_->device release];
            impl_->device = nil;
        }
        if (impl_->queue) {
            dispatch_release(impl_->queue);
            impl_->queue = nullptr;
        }
        impl_->failed.store(false);
    }
}

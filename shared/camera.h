// camera.h -- camera / HDMI capture device as a background source
// (shared interface; one backend per platform).
//
// The background layer can come from a camera device (UVC webcam,
// HDMI capture dongle, ...) instead of a window. Each platform
// provides a backend implementing this interface:
//   Linux:   src/camera_v4l2.cpp   (V4L2, mmap streaming)
//   Windows: win/src/camera_*.cpp  (Media Foundation)
//   macOS:   mac/src/camera_*.mm   (AVFoundation)
//
// Frame and Crop are defined by each platform's capture header
// (capture_x11.h / capture_wgc.h / capture_macos.h); they are only
// forward-declared here, so include camera.h after the platform
// capture header in the platform mains. Audio is out of scope.
#pragma once

#include <string>
#include <vector>

struct Frame;
struct Crop;

struct CameraDeviceInfo {
    std::string id;    // platform device id (Linux: /dev/videoN path)
    std::string name;  // human-readable device name, UTF-8
};

// List the camera devices that can be opened for capture. Empty
// when the machine has none (or permission is denied).
std::vector<CameraDeviceInfo> enumerateCameras();

class CameraCapture {
public:
    CameraCapture();
    ~CameraCapture();
    CameraCapture(const CameraCapture&) = delete;
    CameraCapture& operator=(const CameraCapture&) = delete;

    // Open the device with the given id (from enumerateCameras);
    // an empty id opens the first device. Starts streaming.
    bool open(const std::string& id);
    // Latest frame, cropped, RGBA top-down with alpha 255. The
    // crop follows the window-capture semantics: w/h <= 0 means
    // "to the edge", and the rectangle is clamped to the frame.
    // Returns false when no frame has arrived yet (or the device
    // is gone). Non-blocking: callers poll once per composite
    // frame and reuse the previous texture when this returns the
    // same picture again.
    bool grab(Frame& out, const Crop& crop);
    // True while the device is still present and streaming.
    bool alive();
    void close();

private:
    struct Impl;
    Impl* impl_;
};

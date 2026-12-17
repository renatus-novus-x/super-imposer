// camera_mf.cpp -- camera / HDMI capture input backend (Windows).
//
// Reads a video capture device (USB camera, UVC HDMI capture dongle,
// ...) through Media Foundation and hands the newest frame to the
// compositor as the background layer. This is the camera counterpart
// of the window capture backends: the foreground window is keyed over
// whatever the capture device sees, which is how the real X68000
// superimpose input (CZ-6TU and friends) was used with a video
// source.
//
// A dedicated reader thread owns the IMFSourceReader and converts
// each sample to RGBA as it arrives, keeping only the latest frame.
// grab() therefore never blocks on the device: it copies the newest
// complete frame (cropped) or reports that none has arrived yet.
// Latest-frame-wins is deliberate -- for a live background, showing
// a slightly dropped frame beats building up latency in a queue.
//
// Media Foundation is asked for MFVideoFormat_RGB32 output with
// video processing enabled, so the conversion from the device's
// native format (MJPEG / YUY2 / NV12 on typical UVC hardware) is
// done by MF's own transform instead of hand-written converters for
// every format a capture dongle might offer. The remaining work here
// is the BGRA -> RGBA channel swap and stride handling.
//
// Note on HDCP: an HDMI capture device fed an HDCP-protected signal
// typically delivers black frames (or refuses the format). That is
// the capture hardware enforcing HDCP, not a failure this backend
// can or should work around; such frames are passed through as-is.
// Audio from the capture device is out of scope.
#include "capture_win32.h"  // Frame, Crop (must precede camera.h)
#include "camera.h"

#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <thread>
#include <utility>

namespace {

// Minimal COM smart pointer: the MF interfaces used here are few
// enough that pulling in WRL (MSVC-only) or ATL is not worth it, and
// this file must also build with MinGW.
template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    ~ComPtr() { reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    T* get() const { return p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
    // Address for out-parameters; releases any current reference.
    T** put() {
        reset();
        return &p_;
    }
    void reset() {
        if (p_) {
            p_->Release();
            p_ = nullptr;
        }
    }

private:
    T* p_ = nullptr;
};

// COM initialization for the calling thread. The GUI thread may
// already be initialized as STA (Windows Graphics Capture), in
// which case CoInitializeEx reports RPC_E_CHANGED_MODE and the
// existing apartment is used as-is; only a successful call here is
// paired with CoUninitialize.
struct ComScope {
    bool initialized = false;
    ComScope() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        initialized = SUCCEEDED(hr);
    }
    ~ComScope() {
        if (initialized)
            CoUninitialize();
    }
};

// MFStartup once per process, never shut down: capture devices can
// be opened and closed repeatedly from the GUI, and restarting MF
// between them buys nothing.
bool ensureMfStarted() {
    static std::once_flag flag;
    static bool ok = false;
    std::call_once(flag, [] {
        ok = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    });
    return ok;
}

std::string narrowUtf8(const wchar_t* w) {
    if (!w)
        return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0,
                                nullptr, nullptr);
    if (n <= 1)
        return std::string();
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    return s;
}

std::wstring widenUtf8(const std::string& s) {
    if (s.empty())
        return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1)
        return std::wstring();
    std::wstring w(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}

// Enumerate video capture devices. The symbolic link is the stable
// identity (it survives reboots and distinguishes two identical
// dongles); the friendly name is only for display.
bool enumDevices(IMFActivate*** outDevices, UINT32* outCount) {
    ComPtr<IMFAttributes> attrs;
    if (FAILED(MFCreateAttributes(attrs.put(), 1)))
        return false;
    if (FAILED(attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,
                              MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID)))
        return false;
    return SUCCEEDED(MFEnumDeviceSources(attrs.get(), outDevices, outCount));
}

void freeDevices(IMFActivate** devices, UINT32 count) {
    for (UINT32 i = 0; i < count; ++i)
        devices[i]->Release();
    CoTaskMemFree(devices);
}

// Score a native media type. 1920x1080 at (about) 60 fps is the
// target: it matches the Full HD sources HDMI capture is usually
// fed, and going above it only costs conversion time for a
// background that is scaled to the foreground window anyway.
// Below that, larger area wins; above it, the smallest overshoot
// wins. Frame rate is capped at 60 in the score so a 720p120 mode
// does not beat 1080p60, and the subtype is only a tie-breaker
// (MJPEG/NV12 are what UVC devices use for high frame rates).
struct TypeScore {
    int tier = 99;      // lower is better
    long long area = 0; // compared within a tier
    double fps = 0;     // capped at 60
    int subtypeRank = 0;
};

bool better(const TypeScore& a, const TypeScore& b) {
    if (a.tier != b.tier)
        return a.tier < b.tier;
    if (a.area != b.area)
        // Tiers 0-2 reward larger area, tier 3 (above 1080p)
        // rewards the smallest overshoot.
        return a.tier == 3 ? a.area < b.area : a.area > b.area;
    if (a.fps != b.fps)
        return a.fps > b.fps;
    return a.subtypeRank > b.subtypeRank;
}

bool describeType(IMFMediaType* type, int& w, int& h, double& fps,
                  TypeScore& score) {
    GUID major = {};
    if (FAILED(type->GetGUID(MF_MT_MAJOR_TYPE, &major)) ||
        major != MFMediaType_Video)
        return false;
    UINT32 uw = 0, uh = 0;
    if (FAILED(MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &uw, &uh)) ||
        uw == 0 || uh == 0)
        return false;
    w = static_cast<int>(uw);
    h = static_cast<int>(uh);
    UINT32 num = 0, den = 0;
    fps = 0;
    if (SUCCEEDED(MFGetAttributeRatio(type, MF_MT_FRAME_RATE, &num, &den)) &&
        den != 0)
        fps = static_cast<double>(num) / den;

    GUID sub = {};
    type->GetGUID(MF_MT_SUBTYPE, &sub);
    score.subtypeRank =
        (sub == MFVideoFormat_MJPG || sub == MFVideoFormat_RGB32) ? 3 :
        (sub == MFVideoFormat_NV12) ? 2 :
        (sub == MFVideoFormat_YUY2) ? 1 : 0;
    score.area = static_cast<long long>(w) * h;
    score.fps = fps > 60.0 ? 60.0 : fps;
    const long long fullHd = 1920LL * 1080;
    if (w == 1920 && h == 1080 && fps >= 59.0 && fps <= 61.0)
        score.tier = 0;
    else if (w == 1920 && h == 1080)
        score.tier = 1;
    else if (score.area <= fullHd)
        score.tier = 2;
    else
        score.tier = 3;
    return true;
}

}  // namespace

std::vector<CameraDeviceInfo> enumerateCameras() {
    std::vector<CameraDeviceInfo> result;
    ComScope com;
    if (!ensureMfStarted())
        return result;
    IMFActivate** devices = nullptr;
    UINT32 count = 0;
    if (!enumDevices(&devices, &count))
        return result;
    for (UINT32 i = 0; i < count; ++i) {
        WCHAR* name = nullptr;
        WCHAR* link = nullptr;
        UINT32 nameLen = 0, linkLen = 0;
        devices[i]->GetAllocatedString(
            MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &nameLen);
        devices[i]->GetAllocatedString(
            MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK,
            &link, &linkLen);
        CameraDeviceInfo info;
        info.id = narrowUtf8(link);
        info.name = narrowUtf8(name);
        if (info.name.empty())
            info.name = info.id;
        // A device without a symbolic link cannot be reopened by
        // id later, so it is not offered.
        if (!info.id.empty())
            result.push_back(std::move(info));
        CoTaskMemFree(name);
        CoTaskMemFree(link);
    }
    freeDevices(devices, count);
    return result;
}

struct CameraCapture::Impl {
    std::thread thread;
    std::atomic<bool> stop{false};
    std::atomic<bool> aliveFlag{false};

    // Latest converted frame, guarded by mutex. The reader thread
    // converts into its own buffer and swaps, so grab() only ever
    // waits for the swap, not for a conversion.
    std::mutex mutex;
    Frame latest;
    bool hasFrame = false;

    // open() handshake: the reader thread reports whether the
    // device and reader were set up, so open() can fail fast for a
    // missing device instead of looking successful until the first
    // grab() times out.
    std::mutex openMutex;
    std::condition_variable openCv;
    int openResult = 0;  // 0 = pending, 1 = opened, -1 = failed

    // Kept so close() can shut the source down to interrupt a
    // blocking ReadSample. Guarded by mutex.
    ComPtr<IMFMediaSource> source;

    void reportOpen(bool ok) {
        {
            std::lock_guard<std::mutex> lock(openMutex);
            if (openResult == 0)
                openResult = ok ? 1 : -1;
        }
        openCv.notify_all();
    }

    void run(const std::string& id);
};

CameraCapture::CameraCapture() : impl_(new Impl) {}

CameraCapture::~CameraCapture() {
    close();
    delete impl_;
}

bool CameraCapture::open(const std::string& id) {
    close();
    impl_->stop = false;
    impl_->aliveFlag = false;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->hasFrame = false;
        impl_->latest = Frame();
    }
    {
        std::lock_guard<std::mutex> lock(impl_->openMutex);
        impl_->openResult = 0;
    }
    impl_->thread = std::thread([this, id] { impl_->run(id); });

    // Wait for the device to be set up (not for the first frame:
    // HDMI capture dongles can take seconds to lock onto a signal,
    // and grab() already reports "no frame yet" meanwhile).
    std::unique_lock<std::mutex> lock(impl_->openMutex);
    bool signaled = impl_->openCv.wait_for(
        lock, std::chrono::seconds(10),
        [this] { return impl_->openResult != 0; });
    if (!signaled || impl_->openResult < 0) {
        lock.unlock();
        close();
        return false;
    }
    return true;
}

bool CameraCapture::grab(Frame& out, const Crop& crop) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->hasFrame)
        return false;
    const int srcW = impl_->latest.width;
    const int srcH = impl_->latest.height;
    // Same crop semantics as the window backends: w / h <= 0 means
    // "up to the edge", and the rectangle is clamped to the frame.
    int cx = crop.x < 0 ? 0 : crop.x;
    int cy = crop.y < 0 ? 0 : crop.y;
    int cw = crop.w <= 0 ? srcW - cx : crop.w;
    int ch = crop.h <= 0 ? srcH - cy : crop.h;
    if (cx + cw > srcW) cw = srcW - cx;
    if (cy + ch > srcH) ch = srcH - cy;
    if (cw <= 0 || ch <= 0)
        return false;
    out.width = cw;
    out.height = ch;
    out.rgba.resize(static_cast<size_t>(cw) * ch * 4);
    const uint8_t* src = impl_->latest.rgba.data();
    for (int y = 0; y < ch; ++y) {
        std::memcpy(&out.rgba[static_cast<size_t>(y) * cw * 4],
                    src + (static_cast<size_t>(cy + y) * srcW + cx) * 4,
                    static_cast<size_t>(cw) * 4);
    }
    return true;
}

bool CameraCapture::alive() {
    return impl_->aliveFlag.load();
}

void CameraCapture::close() {
    impl_->stop = true;
    // Shutting the source down makes a blocking ReadSample return
    // with an error, which is the reliable way to stop the reader
    // thread promptly when no frames are arriving (signal lost,
    // device unplugged).
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if (impl_->source)
            impl_->source->Shutdown();
    }
    if (impl_->thread.joinable())
        impl_->thread.join();
    impl_->aliveFlag = false;
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->source.reset();
    impl_->hasFrame = false;
}

void CameraCapture::Impl::run(const std::string& id) {
    ComScope com;
    if (!ensureMfStarted()) {
        reportOpen(false);
        return;
    }

    // Find the requested device (empty id = first one).
    IMFActivate** devices = nullptr;
    UINT32 count = 0;
    if (!enumDevices(&devices, &count) || count == 0) {
        if (devices)
            freeDevices(devices, count);
        reportOpen(false);
        return;
    }
    std::wstring wantLink = widenUtf8(id);
    IMFActivate* chosen = nullptr;
    for (UINT32 i = 0; i < count && !chosen; ++i) {
        if (wantLink.empty()) {
            chosen = devices[i];
            break;
        }
        WCHAR* link = nullptr;
        UINT32 linkLen = 0;
        if (SUCCEEDED(devices[i]->GetAllocatedString(
                MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK,
                &link, &linkLen)) &&
            link && wantLink == link)
            chosen = devices[i];
        CoTaskMemFree(link);
    }
    ComPtr<IMFMediaSource> mediaSource;
    if (chosen)
        chosen->ActivateObject(IID_PPV_ARGS(mediaSource.put()));
    freeDevices(devices, count);
    if (!mediaSource) {
        reportOpen(false);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mutex);
        source.reset();
        // Impl::source shares ownership for close(); AddRef by hand
        // because ComPtr has no copy assignment by design.
        mediaSource.get()->AddRef();
        // Steal into the member without releasing the local ref.
        // (put() would release the member's old value first.)
        IMFMediaSource** slot = source.put();
        *slot = mediaSource.get();
    }
    // close() may have run while the device was being set up, too
    // early to shut this source down; do not enter the read loop
    // (it would block in ReadSample with nobody left to stop it).
    if (stop.load())
        return;

    // Source reader with video processing enabled (format
    // conversion to RGB32) and low-latency mode: this is a live
    // background, so MF should not buffer for smoothness.
    ComPtr<IMFAttributes> readerAttrs;
    MFCreateAttributes(readerAttrs.put(), 2);
    if (readerAttrs) {
        readerAttrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        readerAttrs->SetUINT32(MF_LOW_LATENCY, TRUE);
    }
    ComPtr<IMFSourceReader> reader;
    if (FAILED(MFCreateSourceReaderFromMediaSource(
            mediaSource.get(), readerAttrs.get(), reader.put()))) {
        reportOpen(false);
        return;
    }
    // Video stream only; capture audio is out of scope, and leaving
    // it selected would make MF deliver samples nobody reads.
    reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
    reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);

    // Pick the best native type (see TypeScore), then ask for
    // RGB32 at the same size.
    ComPtr<IMFMediaType> bestType;
    TypeScore bestScore;
    int frameW = 0, frameH = 0;
    for (DWORD i = 0;; ++i) {
        ComPtr<IMFMediaType> type;
        HRESULT hr = reader->GetNativeMediaType(
            MF_SOURCE_READER_FIRST_VIDEO_STREAM, i, type.put());
        if (FAILED(hr))
            break;  // MF_E_NO_MORE_TYPES ends the list
        int w = 0, h = 0;
        double fps = 0;
        TypeScore score;
        if (!describeType(type.get(), w, h, fps, score))
            continue;
        if (!bestType || better(score, bestScore)) {
            bestScore = score;
            frameW = w;
            frameH = h;
            bestType.reset();
            type.get()->AddRef();
            *bestType.put() = type.get();
        }
    }
    if (!bestType ||
        FAILED(reader->SetCurrentMediaType(
            MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, bestType.get()))) {
        reportOpen(false);
        return;
    }

    ComPtr<IMFMediaType> outType;
    if (FAILED(MFCreateMediaType(outType.put()))) {
        reportOpen(false);
        return;
    }
    outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    MFSetAttributeSize(outType.get(), MF_MT_FRAME_SIZE,
                       static_cast<UINT32>(frameW),
                       static_cast<UINT32>(frameH));
    outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    UINT32 rateNum = 0, rateDen = 0;
    if (SUCCEEDED(MFGetAttributeRatio(bestType.get(), MF_MT_FRAME_RATE,
                                      &rateNum, &rateDen)))
        MFSetAttributeRatio(outType.get(), MF_MT_FRAME_RATE,
                            rateNum, rateDen);
    if (FAILED(reader->SetCurrentMediaType(
            MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, outType.get()))) {
        reportOpen(false);
        return;
    }

    // Read back the actual type: MF may adjust the size, and the
    // stride (possibly negative for bottom-up frames) comes from
    // here when the sample buffer does not carry its own pitch.
    auto readCurrentType = [&](int& w, int& h, LONG& stride) {
        ComPtr<IMFMediaType> cur;
        if (FAILED(reader->GetCurrentMediaType(
                MF_SOURCE_READER_FIRST_VIDEO_STREAM, cur.put())))
            return false;
        UINT32 uw = 0, uh = 0;
        if (FAILED(MFGetAttributeSize(cur.get(), MF_MT_FRAME_SIZE, &uw, &uh)))
            return false;
        w = static_cast<int>(uw);
        h = static_cast<int>(uh);
        UINT32 rawStride = 0;
        if (SUCCEEDED(cur->GetUINT32(MF_MT_DEFAULT_STRIDE, &rawStride)))
            stride = static_cast<LONG>(rawStride);
        else
            stride = w * 4;
        return w > 0 && h > 0 && stride != 0;
    };
    LONG stride = frameW * 4;
    if (!readCurrentType(frameW, frameH, stride)) {
        reportOpen(false);
        return;
    }

    aliveFlag = true;
    reportOpen(true);

    Frame converted;  // reused; swapped with `latest` each frame
    while (!stop.load()) {
        DWORD streamIndex = 0, flags = 0;
        LONGLONG timestamp = 0;
        ComPtr<IMFSample> sample;
        HRESULT hr = reader->ReadSample(
            MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0,
            &streamIndex, &flags, &timestamp, sample.put());
        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ERROR) ||
            (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
            // Device removed, signal lost beyond recovery, or
            // close() shut the source down. Either way this
            // capture is over; alive() reports it.
            break;
        }
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
            // HDMI source changed resolution: follow the new size.
            if (!readCurrentType(frameW, frameH, stride))
                break;
        }
        if (!sample)
            continue;  // stream tick / gap: no picture this time

        ComPtr<IMFMediaBuffer> buffer;
        if (FAILED(sample->ConvertToContiguousBuffer(buffer.put())))
            continue;

        // Prefer IMF2DBuffer: it reports the real pitch, which can
        // exceed width*4 when the driver pads rows.
        BYTE* data = nullptr;
        LONG pitch = stride;
        DWORD maxLen = 0, curLen = 0;
        ComPtr<IMF2DBuffer> buffer2d;
        bool locked2d = SUCCEEDED(buffer.get()->QueryInterface(
                            IID_PPV_ARGS(buffer2d.put()))) &&
                        SUCCEEDED(buffer2d->Lock2D(&data, &pitch));
        if (!locked2d &&
            FAILED(buffer->Lock(&data, &maxLen, &curLen)))
            continue;

        converted.width = frameW;
        converted.height = frameH;
        converted.rgba.resize(static_cast<size_t>(frameW) * frameH * 4);
        const LONG rowBytes = frameW * 4;
        const LONG absPitch = pitch < 0 ? -pitch : pitch;
        // A negative pitch means bottom-up storage. The two lock
        // APIs report it differently: Lock2D points at the top row
        // and lets the signed pitch walk backwards through memory,
        // while a plain Lock points at the start of the buffer,
        // which is the bottom row, so rows must be read in reverse.
        for (int y = 0; y < frameH; ++y) {
            const BYTE* srcRow;
            if (locked2d)
                srcRow = data + static_cast<std::ptrdiff_t>(y) * pitch;
            else if (pitch >= 0)
                srcRow = data + static_cast<size_t>(y) * absPitch;
            else
                srcRow = data +
                         static_cast<size_t>(frameH - 1 - y) * absPitch;
            uint8_t* dstRow =
                &converted.rgba[static_cast<size_t>(y) * rowBytes];
            // BGRA -> RGBA, alpha forced opaque: the background
            // layer is never keyed, and capture alpha is undefined.
            for (int x = 0; x < frameW; ++x) {
                const BYTE* px = srcRow + static_cast<size_t>(x) * 4;
                uint8_t* dst = dstRow + static_cast<size_t>(x) * 4;
                dst[0] = px[2];
                dst[1] = px[1];
                dst[2] = px[0];
                dst[3] = 255;
            }
        }
        if (locked2d)
            buffer2d->Unlock2D();
        else
            buffer->Unlock();

        {
            std::lock_guard<std::mutex> lock(mutex);
            std::swap(latest, converted);
            hasFrame = true;
        }
    }
    aliveFlag = false;
    reportOpen(false);  // no-op if open() already succeeded
}

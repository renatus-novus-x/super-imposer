// camera_v4l2.cpp -- Linux camera backend (see shared/camera.h).
//
// V4L2 mmap streaming over /dev/video* capture nodes. The format
// is chosen once at open(): 1920x1080 is preferred, then the
// largest available size; at a given size MJPEG wins over YUYV,
// because HDMI capture dongles commonly offer 1080p30 only as
// MJPEG (YUYV at that size would not fit USB 2.0 bandwidth).
// MJPEG frames are decoded with stb_image (vendored in tools/);
// YUYV is converted with BT.601 limited-range coefficients, which
// is what UVC devices send.
//
// grab() drains the driver queue without blocking and converts
// only the newest buffer, so the composite always shows the
// latest picture and never accumulates latency in the queue.
#include "capture_x11.h"  // Frame, Crop
#include "camera.h"

#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <string>
#include <vector>

#define STBI_ONLY_JPEG
#define STB_IMAGE_IMPLEMENTATION
#include "../tools/stb_image.h"

namespace {

bool xioctl(int fd, unsigned long request, void* arg) {
    int r;
    do {
        r = ioctl(fd, request, arg);
    } while (r == -1 && errno == EINTR);
    return r != -1;
}

uint8_t clampByte(int v) {
    return static_cast<uint8_t>(v < 0 ? 0 : v > 255 ? 255 : v);
}

// YUYV (packed Y0 U Y1 V) to RGBA, BT.601 limited range:
//   Y in [16,235], U/V in [16,240] centered on 128.
// Integer arithmetic with 8 fractional bits.
void yuyvToRgba(const uint8_t* src, int stride, int w, int h,
                uint8_t* dst) {
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = src + static_cast<size_t>(y) * stride;
        uint8_t* out = dst + static_cast<size_t>(y) * w * 4;
        for (int x = 0; x < w; x += 2) {
            int u = row[1] - 128;
            int v = row[3] - 128;
            for (int i = 0; i < 2 && x + i < w; ++i) {
                int yy = (row[i * 2] - 16) * 298;
                out[0] = clampByte((yy + 409 * v + 128) >> 8);
                out[1] = clampByte((yy - 100 * u - 208 * v + 128) >> 8);
                out[2] = clampByte((yy + 516 * u + 128) >> 8);
                out[3] = 255;
                out += 4;
            }
            row += 4;
        }
    }
}

// Copy the crop rectangle out of a full RGBA frame, with the same
// clamping as the window capture (w/h <= 0 = to the edge).
bool cropFrame(const Frame& src, const Crop& crop, Frame& out) {
    int cx = crop.x < 0 ? 0 : crop.x;
    int cy = crop.y < 0 ? 0 : crop.y;
    int cw = crop.w <= 0 ? src.width - cx : crop.w;
    int ch = crop.h <= 0 ? src.height - cy : crop.h;
    if (cx + cw > src.width) cw = src.width - cx;
    if (cy + ch > src.height) ch = src.height - cy;
    if (cw <= 0 || ch <= 0)
        return false;
    out.width = cw;
    out.height = ch;
    out.rgba.resize(static_cast<size_t>(cw) * ch * 4);
    for (int y = 0; y < ch; ++y) {
        const uint8_t* s =
            &src.rgba[(static_cast<size_t>(cy + y) * src.width + cx) * 4];
        std::memcpy(&out.rgba[static_cast<size_t>(y) * cw * 4], s,
                    static_cast<size_t>(cw) * 4);
    }
    return true;
}

// Numeric suffix of a /dev/videoN name, for stable ordering.
int videoIndex(const std::string& name) {
    return std::atoi(name.c_str() + 5);  // after "video"
}

}  // namespace

std::vector<CameraDeviceInfo> enumerateCameras() {
    std::vector<CameraDeviceInfo> out;
    DIR* dir = opendir("/dev");
    if (!dir)
        return out;
    std::vector<std::string> names;
    while (dirent* e = readdir(dir)) {
        std::string n = e->d_name;
        if (n.rfind("video", 0) == 0 && n.size() > 5 &&
            std::isdigit(static_cast<unsigned char>(n[5])))
            names.push_back(n);
    }
    closedir(dir);
    std::sort(names.begin(), names.end(),
              [](const std::string& a, const std::string& b) {
                  return videoIndex(a) < videoIndex(b);
              });
    for (const std::string& n : names) {
        std::string path = "/dev/" + n;
        int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK);
        if (fd < 0)
            continue;
        v4l2_capability cap = {};
        bool ok = xioctl(fd, VIDIOC_QUERYCAP, &cap);
        ::close(fd);
        if (!ok)
            continue;
        // device_caps is the per-node capability (a UVC camera
        // exposes a second, metadata-only node); fall back to the
        // aggregate capabilities on old drivers.
        uint32_t caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS)
                            ? cap.device_caps
                            : cap.capabilities;
        if (!(caps & V4L2_CAP_VIDEO_CAPTURE))
            continue;
        std::string name = reinterpret_cast<const char*>(cap.card);
        if (name.empty())
            name = path;
        out.push_back({path, name});
    }
    return out;
}

struct CameraCapture::Impl {
    int fd = -1;
    int width = 0, height = 0;
    uint32_t pixfmt = 0;
    int stride = 0;  // bytes per line (YUYV)
    struct Buffer {
        void* start = nullptr;
        size_t length = 0;
    };
    std::vector<Buffer> buffers;
    Frame latest;       // newest converted frame, uncropped
    bool haveFrame = false;
    bool dead = false;  // device disappeared / stream broke

    void release() {
        if (fd >= 0) {
            v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            xioctl(fd, VIDIOC_STREAMOFF, &type);
            for (auto& b : buffers)
                if (b.start)
                    munmap(b.start, b.length);
            ::close(fd);
        }
        fd = -1;
        buffers.clear();
        haveFrame = false;
        dead = false;
    }
};

CameraCapture::CameraCapture() : impl_(new Impl) {}
CameraCapture::~CameraCapture() {
    close();
    delete impl_;
}

bool CameraCapture::open(const std::string& id) {
    close();
    std::string path = id;
    if (path.empty()) {
        auto devices = enumerateCameras();
        if (devices.empty())
            return false;
        path = devices[0].id;
    }
    int fd = ::open(path.c_str(), O_RDWR | O_NONBLOCK);
    if (fd < 0)
        return false;
    impl_->fd = fd;

    v4l2_capability cap = {};
    uint32_t caps = 0;
    if (xioctl(fd, VIDIOC_QUERYCAP, &cap))
        caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS)
                   ? cap.device_caps
                   : cap.capabilities;
    if (!(caps & V4L2_CAP_VIDEO_CAPTURE) ||
        !(caps & V4L2_CAP_STREAMING)) {
        close();
        return false;
    }

    // Pick the format: prefer 1920x1080, then the largest size;
    // MJPEG over YUYV at equal size (see the file header).
    struct Candidate {
        uint32_t pixfmt;
        int w, h;
        long score;
    };
    std::vector<Candidate> cands;
    for (uint32_t i = 0;; ++i) {
        v4l2_fmtdesc fmt = {};
        fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        fmt.index = i;
        if (!xioctl(fd, VIDIOC_ENUM_FMT, &fmt))
            break;
        if (fmt.pixelformat != V4L2_PIX_FMT_MJPEG &&
            fmt.pixelformat != V4L2_PIX_FMT_YUYV)
            continue;
        for (uint32_t j = 0;; ++j) {
            v4l2_frmsizeenum size = {};
            size.pixel_format = fmt.pixelformat;
            size.index = j;
            if (!xioctl(fd, VIDIOC_ENUM_FRAMESIZES, &size))
                break;
            int w = 0, h = 0;
            if (size.type == V4L2_FRMSIZE_TYPE_DISCRETE) {
                w = static_cast<int>(size.discrete.width);
                h = static_cast<int>(size.discrete.height);
            } else {  // stepwise / continuous: cap at 1080p
                w = std::min<int>(1920,
                                  static_cast<int>(size.stepwise.max_width));
                h = std::min<int>(1080,
                                  static_cast<int>(size.stepwise.max_height));
            }
            if (w <= 0 || h <= 0)
                continue;
            long score = static_cast<long>(w) * h;
            if (w == 1920 && h == 1080)
                score += 1L << 40;  // the preferred size wins outright
            if (fmt.pixelformat == V4L2_PIX_FMT_MJPEG)
                score += 1L << 32;  // tie-break at equal size
            cands.push_back({fmt.pixelformat, w, h, score});
            if (size.type != V4L2_FRMSIZE_TYPE_DISCRETE)
                break;  // one entry describes the whole range
        }
    }
    if (cands.empty()) {
        close();
        return false;
    }
    std::sort(cands.begin(), cands.end(),
              [](const Candidate& a, const Candidate& b) {
                  return a.score > b.score;
              });

    // Try candidates in order; a driver may refuse a size it
    // enumerated (or silently substitute another format).
    bool formatSet = false;
    for (const Candidate& c : cands) {
        v4l2_format fmt = {};
        fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        fmt.fmt.pix.width = static_cast<uint32_t>(c.w);
        fmt.fmt.pix.height = static_cast<uint32_t>(c.h);
        fmt.fmt.pix.pixelformat = c.pixfmt;
        fmt.fmt.pix.field = V4L2_FIELD_NONE;
        if (!xioctl(fd, VIDIOC_S_FMT, &fmt))
            continue;
        if (fmt.fmt.pix.pixelformat != c.pixfmt)
            continue;  // driver substituted a format we cannot read
        impl_->width = static_cast<int>(fmt.fmt.pix.width);
        impl_->height = static_cast<int>(fmt.fmt.pix.height);
        impl_->pixfmt = fmt.fmt.pix.pixelformat;
        impl_->stride = static_cast<int>(fmt.fmt.pix.bytesperline);
        if (impl_->stride <= 0)
            impl_->stride = impl_->width * 2;
        formatSet = impl_->width > 0 && impl_->height > 0;
        if (formatSet)
            break;
    }
    if (!formatSet) {
        close();
        return false;
    }

    v4l2_requestbuffers req = {};
    req.count = 4;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (!xioctl(fd, VIDIOC_REQBUFS, &req) || req.count == 0) {
        close();
        return false;
    }
    impl_->buffers.resize(req.count);
    for (uint32_t i = 0; i < req.count; ++i) {
        v4l2_buffer buf = {};
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;
        if (!xioctl(fd, VIDIOC_QUERYBUF, &buf)) {
            close();
            return false;
        }
        impl_->buffers[i].length = buf.length;
        impl_->buffers[i].start =
            mmap(nullptr, buf.length, PROT_READ | PROT_WRITE,
                 MAP_SHARED, fd, buf.m.offset);
        if (impl_->buffers[i].start == MAP_FAILED) {
            impl_->buffers[i].start = nullptr;
            close();
            return false;
        }
        if (!xioctl(fd, VIDIOC_QBUF, &buf)) {
            close();
            return false;
        }
    }
    v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (!xioctl(fd, VIDIOC_STREAMON, &type)) {
        close();
        return false;
    }
    return true;
}

bool CameraCapture::grab(Frame& out, const Crop& crop) {
    if (impl_->fd < 0 || impl_->dead)
        return false;
    // Drain every queued buffer, converting only the newest one.
    // The fd is non-blocking, so DQBUF fails with EAGAIN when the
    // queue is empty; any other error means the device is gone.
    int newest = -1;
    size_t newestBytes = 0;
    std::vector<int> drained;
    for (;;) {
        v4l2_buffer buf = {};
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        if (!xioctl(impl_->fd, VIDIOC_DQBUF, &buf)) {
            if (errno != EAGAIN) {
                impl_->dead = true;
                // Requeue what we hold before giving up, so close()
                // does not fight the driver over mapped buffers.
                for (int idx : drained) {
                    v4l2_buffer b = {};
                    b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
                    b.memory = V4L2_MEMORY_MMAP;
                    b.index = static_cast<uint32_t>(idx);
                    xioctl(impl_->fd, VIDIOC_QBUF, &b);
                }
                return false;
            }
            break;
        }
        drained.push_back(static_cast<int>(buf.index));
        newest = static_cast<int>(buf.index);
        newestBytes = buf.bytesused;
    }
    if (newest >= 0) {
        const uint8_t* data = static_cast<const uint8_t*>(
            impl_->buffers[newest].start);
        Frame& f = impl_->latest;
        if (impl_->pixfmt == V4L2_PIX_FMT_MJPEG) {
            int w = 0, h = 0, comp = 0;
            uint8_t* px = stbi_load_from_memory(
                data, static_cast<int>(newestBytes), &w, &h, &comp, 4);
            if (px) {
                f.width = w;
                f.height = h;
                f.rgba.assign(px, px + static_cast<size_t>(w) * h * 4);
                stbi_image_free(px);
                impl_->haveFrame = true;
            }
            // A corrupt JPEG just keeps the previous frame.
        } else {  // YUYV
            f.width = impl_->width;
            f.height = impl_->height;
            f.rgba.resize(static_cast<size_t>(f.width) * f.height * 4);
            yuyvToRgba(data, impl_->stride, f.width, f.height,
                       f.rgba.data());
            impl_->haveFrame = true;
        }
        for (int idx : drained) {
            v4l2_buffer b = {};
            b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            b.memory = V4L2_MEMORY_MMAP;
            b.index = static_cast<uint32_t>(idx);
            if (!xioctl(impl_->fd, VIDIOC_QBUF, &b) && errno != EAGAIN)
                impl_->dead = true;
        }
    }
    if (!impl_->haveFrame)
        return false;
    return cropFrame(impl_->latest, crop, out);
}

bool CameraCapture::alive() {
    if (impl_->fd < 0 || impl_->dead)
        return false;
    // A removed device reports POLLERR/POLLHUP on its fd.
    pollfd pfd = {};
    pfd.fd = impl_->fd;
    pfd.events = POLLIN;
    if (poll(&pfd, 1, 0) < 0 || (pfd.revents & (POLLERR | POLLHUP))) {
        impl_->dead = true;
        return false;
    }
    return true;
}

void CameraCapture::close() { impl_->release(); }

// instance_lock.h -- one composite per foreground window title.
//
// Two composites over the same foreground window would fight over
// the overlay (and a camera background usually allows a single
// opener), so starting a composite takes a lock keyed by the
// foreground title. Different foreground titles may composite in
// parallel. The lock is held only while compositing: opening the
// settings GUI alone takes no lock, and stopping releases it, so
// the same foreground can be started again right away.
//
// Windows: a named mutex. Linux/macOS: an flock()ed file in the
// runtime/temp directory. The title is hashed (FNV-1a) into the
// lock name, so arbitrary titles need no escaping.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cstdlib>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

class InstanceLock {
public:
    InstanceLock() = default;
    InstanceLock(const InstanceLock&) = delete;
    InstanceLock& operator=(const InstanceLock&) = delete;
    ~InstanceLock() { release(); }

    // True when the lock was taken (or was already held by us for
    // the same key); false when another instance holds it.
    bool acquire(const std::string& key) {
        std::string name = lockName(key);
        if (held_ && name == name_)
            return true;
        release();
#if defined(_WIN32)
        HANDLE h = CreateMutexA(nullptr, FALSE, name.c_str());
        if (!h)
            return true;  // cannot lock: do not block compositing
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(h);
            return false;
        }
        handle_ = h;
#else
        int fd = ::open(name.c_str(), O_CREAT | O_RDWR, 0600);
        if (fd < 0)
            return true;  // cannot lock: do not block compositing
        if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
            ::close(fd);
            return false;
        }
        fd_ = fd;
#endif
        name_ = name;
        held_ = true;
        return true;
    }

    void release() {
        if (!held_)
            return;
#if defined(_WIN32)
        if (handle_) {
            CloseHandle(handle_);
            handle_ = nullptr;
        }
#else
        if (fd_ >= 0) {
            ::flock(fd_, LOCK_UN);
            ::close(fd_);
            fd_ = -1;
        }
#endif
        held_ = false;
        name_.clear();
    }

private:
    static std::string lockName(const std::string& key) {
        uint64_t hash = 1469598103934665603ULL;  // FNV-1a 64
        for (unsigned char c : key) {
            hash ^= c;
            hash *= 1099511628211ULL;
        }
        char hex[17];
        std::snprintf(hex, sizeof(hex), "%016llx",
                      static_cast<unsigned long long>(hash));
#if defined(_WIN32)
        return std::string("Local\\super-imposer-") + hex;
#else
        const char* dir = std::getenv("XDG_RUNTIME_DIR");
        if (!dir || !*dir)
            dir = "/tmp";
        return std::string(dir) + "/super-imposer-" +
               std::to_string(static_cast<long long>(::getuid())) +
               "-" + hex + ".lock";
#endif
    }

    bool held_ = false;
    std::string name_;
#if defined(_WIN32)
    HANDLE handle_ = nullptr;
#else
    int fd_ = -1;
#endif
};

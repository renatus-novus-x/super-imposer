// capture_wgc.h -- Windows Graphics Capture backend factory.
//
// The implementation lives in capture_wgc.cpp and is only built with
// MSVC: it uses C++/WinRT, which the MinGW cross build does not have.
// In a MinGW build the factory simply returns nullptr and the caller
// falls back to the PrintWindow backend (capture_win32.h).
#pragma once

#include <memory>

#include "capture_win32.h"  // ICapture

// Create a Windows Graphics Capture backend, or return nullptr when
// the platform does not support it. The backend is not bound to a
// window yet; call findWindow() on it like on any other backend.
std::unique_ptr<ICapture> createWgcCapture();

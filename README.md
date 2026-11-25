# super-imposer

[English](README.md) | [日本語](README.ja.md)

Superimpose two windows into one: captures an emulator window and any other app window, crops each to its picture area, and composites them with color-key transparency — a software take on the X68000's superimpose display.

> **Status:** Specification phase. This repository currently contains this specification only; no code yet.

## Overview

On the original X68000, superimpose was done by the dedicated display: the computer's picture was combined with an external video picture (such as television) so that one showed through parts of the other. Modern emulators have no equivalent, and general-purpose tools such as OBS can composite windows but are built for streaming and recording, not for this single purpose.

super-imposer recreates that experience in software, without modifying any emulator:

1. Capture the **drawing area only** of an emulator window (source A).
2. Capture the **drawing area only** of any other application's window (source B).
3. Composite the two pictures and show the result in one of two display modes: an **attached overlay** placed exactly over source A's picture area (the primary mode — no extra window to manage), or an **independent output window**.

```
[ Emulator window ] --capture+crop--+
                                      +--> [ Attached overlay on source A ]
[ Any other window ] --capture+crop--+    or [ Independent output window ]
```

## Intended use

- Source A: an X68000 emulator such as XEiJ, WebX68k, or XM6 TypeG; MSX emulators such as openMSX also work, because any window can be a source.
- Source B: any application window — a video player, a camera preview, a browser, another emulator, and so on.
- Typical setup: the external picture fills the output, and the emulator picture is drawn on top with its key color made transparent, like the original superimpose display. The layer order can also be swapped.

## Specification

### Sources

- Two sources, A and B. Each source is selected from the list of running windows.
- Source A is the front layer by default and is the layer the color key applies to. The layer order (which source is in front) can be swapped.
- If a source window is closed, the last captured frame is kept and the output indicates that the source is gone.

### Cropping

A window capture includes the title bar and frame, and the picture area inside a window is not always the window's client area: XEiJ has a menu bar inside its window, and WebX68k shows its picture inside a browser page with margins. Cropping is therefore a core part of the specification, in three steps:

1. Capture the whole window.
2. Adjust a crop rectangle (left, top, width, height) per source, both numerically and by dragging on a preview.
3. Save the rectangle per application / window title and restore it on the next launch.

The rectangle is stored as an offset from the top-left of the window's client area plus a size, so it follows the window when it moves. If the source window is resized, the user is prompted to re-check the rectangle.

Automatic detection of the picture area **is** included in version 1, profile-first:

1. **Per-emulator profiles (primary):** a profile keyed by process name and window title gives the known layout of that emulator — the crop rectangle relative to the client area, plus the expected aspect ratio. Native applications with a fixed layout (such as XM6 TypeG, or XEiJ with its in-window menu bar) are handled this way.
2. **Generic detection (fallback):** when no profile matches, trim uniform borders and find the largest rectangle that matches an expected aspect ratio. This is the main route for WebX68k, whose picture sits inside a browser page whose layout changes with the browser and zoom level.
3. **Manual fine-tuning (always available):** the detected rectangle can be adjusted as described above, and the saved manual result takes precedence over detection on the next launch.

### Compositing

- The output aspect ratio follows source A. Source B is fitted to the output in one of three modes: **fit** (whole picture visible), **fill** (fill the output, cropping the overflow), or **stretch**.
- Color key: pixels of the front layer that exactly match the key color become transparent. An optional tolerance (allowed color distance) may be provided as a setting.
- Implementation note: the key is applied on the CPU while uploading each frame — key-color pixels get alpha 0, all others alpha 255 — and the actual blending is done by the fixed-function OpenGL pipeline (alpha test and alpha blending). No shaders are required for version 1.
- Scaling filter can be switched between nearest (sharp pixels) and linear (smooth). An integer-scaling mode for the emulator layer is desirable.
- Frames are handled "latest frame wins": the output runs at the display refresh rate (typically 60 Hz) and always shows the newest frame of each source, even when a source updates at a different rate. Target latency is within 2 frames.

### Display modes

The composite is shown in one of two modes, which share the same capture and compositing core. In both modes the application also has a **settings window** (a normal window that takes focus, where sources and options are configured), and the application is managed from the settings window and from a tray / status-bar icon. Neither display mode ever takes keyboard focus: keyboard focus stays with the emulator window at all times, so keys and gamepads operate the emulator while the composite is shown — no input forwarding is needed in version 1. This also avoids emulators that pause when they lose focus. GLFW alone cannot provide this behavior, so the display windows are adjusted with a small amount of per-OS native code (extended window styles on Windows, a non-activating panel style on macOS, window-manager hints on X11), alongside the capture backends.

**Attached overlay (primary).** A borderless, display-only window is placed exactly over source A's picture area (the crop rectangle, in screen coordinates), so the user keeps working with what looks and feels like the original two windows — there is no third window to place, resize, or close.

- In this mode the overlay must also be **transparent to mouse input** (click-through), so clicks on the picture area reach the emulator below; the parts of the emulator window outside the picture area (its menu bar, for example) stay directly usable as usual.
- The overlay follows source A: it tracks moves and resizes, hides when source A is minimized or fully covered by other windows, and reappears with it. Maximizing and fullscreen are done on the emulator as usual — when source A fills the screen (borderless fullscreen), the overlay covers the screen with it. Exclusive fullscreen, which does not allow another window on top, and native fullscreen Spaces on macOS may not accept an overlay; the independent mode is the fallback there.
- The output size in this mode is source A's picture size; to see a larger picture, enlarge the emulator window itself.
- The overlay draws the **full composite** (see "Compositing"): source A's picture also arrives via capture, with the usual latency of 1–2 frames. No separate rendering that leaves source A native is provided.
- Following a move or resize can lag by a frame, which may briefly show at the edges. On Wayland this mode is largely unavailable: the compositor restricts reading other windows' positions, placing windows at absolute positions, and always-on-top behavior. Use the independent mode on Wayland.

**Independent output window.** The composite is shown in its own window, which can be placed anywhere, including on another monitor.

- "No keyboard focus" does not mean "no mouse": mouse input is a separate channel, so the output window can still be **closed, moved, resized, and maximized with the mouse**. It can also be operated through **global hotkeys** (registered with the OS, for example to toggle fullscreen or to quit) and through the tray / status-bar icon menu.
- Note: while the emulator holds focus, the OS close shortcut (Alt+F4 on Windows, Cmd+Q on macOS) acts on the emulator, not on the output window. Quitting super-imposer is therefore done with the mouse, the global hotkey, or the tray icon.
- Resizable, with a fullscreen mode that covers the monitor without changing the display mode. On macOS this is a borderless window covering the screen rather than a native fullscreen Space, which does not suit non-activating panels. On Wayland, fullscreen is requested from the compositor, and window positioning and always-on-top behavior are limited by the compositor.

### Platforms and capture backends

The compositing, cropping, and settings code is shared C++ code. Only the window-capture backend differs per operating system:

| Platform | Capture backend |
|---|---|
| Windows | Windows Graphics Capture |
| macOS | ScreenCaptureKit (macOS 12.3 or later) |
| Ubuntu (Wayland session) | ScreenCast portal + PipeWire |
| Ubuntu (X11 session) | X11 window capture |

### Architecture

- Language: C++.
- Window and OpenGL context: GLFW. Rendering uses the OpenGL fixed-function pipeline (compatibility profile; the legacy 2.1 profile on macOS), with two textured quads drawn in layer order.
- Capture layer: an abstraction that returns the latest frame of a window as BGRA pixels. Per-OS native implementations are the goal; using GStreamer (with its `appsink` element handing frames to the application) is a candidate for the first prototype of this layer.
- Settings: window selections, crop rectangles, key color, layer order, fit mode, and display mode are persisted and restored on launch.

## Not in version 1

- Recording to a video file
- Streaming
- Audio capture or mixing
- Virtual camera output
- Input forwarding from a display window to a source window (a "control mode")

These are excluded from version 1 but should not be designed out; they may be added later.

## Decisions and open questions

- **Automatic detection:** decided — included in version 1, profile-first (see "Cropping").
- **Display:** decided — two modes: an attached overlay over source A's picture area (primary) and an independent output window (the fallback for Wayland, exclusive fullscreen, and placing the composite separately, for example on another monitor). See "Display modes". Both modes draw the full composite only; a "key-hole" rendering that would draw source B only at source A's key color and leave source A native is not provided — hardware superimpose only ever places the external picture behind the computer's picture, and the full composite reproduces that with a single uniform latency.
- **Input:** decided for version 1 — neither display mode takes keyboard focus, and the attached overlay is click-through, so input stays with the source window and no forwarding is needed. A control mode with input forwarding remains a later candidate; how far forwarding can go differs a lot per platform (macOS can post events to a specific process, Windows synthetic input goes to the focused window, and Wayland deliberately restricts injection into other windows). A virtual gamepad / virtual HID device is a further focus-independent candidate.
- **License:** undecided while the repository is private (all rights reserved). The direction is to keep commercial use possible: the project's own license candidates for a public release are Apache License 2.0 or MIT, and copyleft dependencies are avoided so the choice stays open. (GLFW's zlib-style license is fine; GStreamer is LGPL and only a capture-prototype candidate, and the final capture backends are native.)

## Roadmap

1. This specification (English and Japanese READMEs).
2. A single-platform prototype: capture, crop, color-key composite, attached overlay drawing the full composite.
3. Capture backends for the remaining platforms.
4. Refinements: settings persistence, integer scaling, the independent output window, and the later input option above (control mode).

# <img src="docs/images/icon.png" width="48" align="absmiddle" alt=""> super-imposer

[日本語](README.md) | [English](README.en.md)

[![super-imposer (Linux)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-linux.yml/badge.svg?branch=main)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-linux.yml) [![super-imposer (Windows)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-windows.yml/badge.svg?branch=main)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-windows.yml) [![super-imposer (macOS)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-macos.yml/badge.svg?branch=main)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-macos.yml)

![super-imposer](docs/images/teaser.png)

Superimpose two windows into one: captures an emulator window and any other app window, crops each to its picture area, and composites them with color-key transparency — a software take on the X68000's superimpose display.

> **Status:** All three platforms — Linux (X11), Windows, and macOS — are implemented and verified on real machines. Started without arguments, the program opens a settings GUI where the front and back windows are picked from a list with a live preview of both. A demo Earth window (demo_earth) is included as a ready-made back layer. GitHub Actions builds all three platforms, and per-platform zips are available from [Releases](https://github.com/renatus-novus-x/super-imposer/releases) (latest release v0.1.6; the macOS build is a universal binary for arm64 and x86_64). Parts of the specification that are not implemented yet are listed under "Prototype scope".

## Overview

On the original X68000, superimpose was done by the dedicated display: the computer's picture was combined with an external video picture (such as television) so that one showed through parts of the other. Modern emulators do not cover this well enough yet, and general-purpose tools such as OBS can composite windows but are built for streaming and recording, not for this single purpose.

super-imposer recreates that experience in software, without modifying any emulator:

1. Capture the **drawing area only** of an emulator window (source A).
2. Capture the **drawing area only** of any other application's window (source B).
3. Composite the two pictures and show the result in one of two display modes: an **attached overlay** placed exactly over source A's picture area (the primary mode — no extra window to manage), or an **independent output window**.

```
[ Emulator window ] --capture+crop--+
                                      +--> [ Attached overlay on source A ]
[ Any other window ] --capture+crop--+    or [ Independent output window ]
```

The settings window shows a live preview of the two selected windows while you pick them, with the crop rectangle as a dashed yellow frame. A checkbox under Advanced settings can also show the front source (A)'s keyed-out area as a checkerboard (off by default).

## Demo

An example composite: a game running in XEiJ (source A) over the demo_earth window (source B), which draws the Earth. The black of source A becomes transparent through the key color. demo_earth opens a 4:3 window; its brightness is adjustable from the right-click menu or with `--brightness 0.0` to `1.0` (default 0.5, dim enough to sit behind the game as a moving wallpaper).

![Composite](docs/images/demo-composite.gif)

| Source A (front) | Source B (back) |
|---|---|
| ![Source A](docs/images/demo-source-a.gif) | ![Source B](docs/images/demo-source-b.gif) |

## Intended use

- Source A: an X68000 emulator such as XEiJ, WebX68k, or XM6 TypeG; MSX emulators such as openMSX also work, because any window can be a source.
- Source B: any application window — a video player, a camera preview, a browser, another emulator, and so on.
- Typical setup: the external picture fills the output, and the emulator picture is drawn on top with its key color made transparent, like the original superimpose display.

## Building and running

### Linux (X11)

Dependencies (Debian/Ubuntu package names): `libglfw3-dev libxcomposite-dev libx11-dev libxext-dev libgl1-mesa-dev`

```sh
make GLFW_PREFIX=/usr XCOMP_PREFIX=/usr   # -> super-imposer / test_source / demo_earth
./test_source &                            # test windows A and B (one program draws both)
./demo_earth &                             # demo window: the Earth from space (fixed-pipeline OpenGL)
./super-imposer                            # attached overlay (default)
```

### Windows

A Visual Studio 2022 solution is in `win/`. Extract the official GLFW binary package (glfw-3.3.10.bin.WIN64) into `win/`, then:

```bat
msbuild win\super-imposer.sln /p:Configuration=Release /p:Platform=x64
    -> win\x64\Release\super-imposer.exe / test_source_win.exe / demo_earth_win.exe
```

The GLFW location can be changed via `GLFW_DIR` in `win/Directory.Build.props`. A MinGW cross-build file (`win/Makefile.mingw`) is also provided.

```bat
test_source_win.exe A
test_source_win.exe B
demo_earth_win.exe
super-imposer.exe
```

### macOS

```sh
brew install glfw
make -C mac                 # -> mac/super-imposer-mac / mac/test_source_mac / mac/demo_earth_mac
./mac/test_source_mac A &
./mac/test_source_mac B &
./mac/demo_earth_mac &      # demo window: the Earth from space (fixed-pipeline OpenGL)
./mac/super-imposer-mac     # Screen Recording permission is required
```

### GUI mode (no arguments)

Started without arguments, the program opens a settings GUI: pick the front and back windows from a list of open windows and press the start button to begin compositing. Each list has a search field that filters windows by title or process name, and the right side shows a live preview of the two selected windows with the crop rectangle as a dashed yellow frame. Settings such as the crop rectangles, the key color, and the display mode live under an "Advanced" header and stay hidden until opened; a checkbox there can also show the front window's keyed-out area as a checkerboard (off by default). The settings window stays open while compositing, and its stop button returns to the selection screen. Giving any argument at all keeps the classic behavior of compositing immediately (table below). The GUI is bilingual (Japanese / English), switchable from the "Language" menu at the top; the initial language follows the OS display language. The settings window's title and the right end of its menu bar show the version, so the running build can always be identified (the command line prints it too, with `--version`). The Japanese font (M PLUS 1p, SIL Open Font License 1.1) is embedded in the program, so no font file needs to be installed.

### Command-line options (all platforms)

| Option | Meaning | Default |
|---|---|---|
| `--title-a STR` / `--title-b STR` | Select a source window by title substring | `TEST-A` / `TEST-B` |
| `--crop-a X,Y,W,H` / `--crop-b X,Y,W,H` | Crop rectangle (offset from the client top-left, plus size; W/H of 0 means "to the edge") | A: top 28 excluded; B: whole window |
| `--key RRGGBB` | Key color (made transparent in the front layer) | `000000` (black) |
| `--window` | Use the independent output window instead of the attached overlay | overlay |
| `--capture auto\|wgc\|print` (Windows only) | Capture backend: `wgc` = Windows Graphics Capture, `print` = PrintWindow, `auto` = try wgc, fall back to print | `auto` |
| `--version` | Print the version and build date/time, then exit | — |
| `--help` | Print usage, then exit | — |

## Verification status (2026-12-12)

- **Linux**: composited XEiJ (Human68k 3.02) as source A over a test video, with the black background showing the video through it; recorded on video. Keyboard input to the guest also passed through the overlay.
- **Windows**: on a real Windows 10 machine with the Visual Studio 2022 build, verified the overlay composite with the test windows and that it follows source A when it moves. Field testing then found that with real emulators (XEiJ+t, XM6) the PrintWindow capture strobes black violently in overlay mode (it does not happen in the independent-window mode: the screen-reading fallback path feeds the overlay's own output back into the capture). v0.1.1 switches capture to Windows Graphics Capture, which reads the window's composited surface directly without asking the window to redraw, and removes the screen-reading fallback from the PrintWindow backend. That build is field-verified: flicker-free compositing in the attached overlay against both XEiJ+t and XM6 (both have black backgrounds, so the key color was black; from v0.1.3 black is the default). In v0.1.5 the source-A exit check was widened: an application that only hides its window when its close button is clicked (XEiJ) now also ends the composite, because the window becoming invisible counts as closed (field-verified with both XM6 TypeG and XEiJ).
- **macOS**: on a real Mac mini (macOS 14), composited pix68k running ChoRenSha 68k (key color: black) and recorded it on video. In v0.1.5, a speckle problem — pure black lifted slightly on the capture side, so keying left black noise behind — was fixed by avoiding the color-space conversion and allowing a small tolerance in the key comparison; field-verified.
- **Settings GUI live preview** (2026-12-11): verified on Linux and on a real Windows machine — front/back previews, the checkerboard toggle, and the crop frame. On macOS only the build is verified; the preview has not been run there yet.
- Not yet verified: click-through and focus behavior in the field, fullscreen and separate Spaces (macOS), and the Retina path.

## Specification

The following is the version 1 specification. Differences from the current prototype are collected in the next section.

### Sources

- Two sources, A and B. Each source is selected from the list of running windows.
- Source A is the front layer by default and is the layer the color key applies to. The layer order (which source is in front) can be swapped.
- If source A's window is closed, the application exits too (a lone front layer holding the last frame makes no sense). If source B's window is closed, the output switches to source A alone (with the back layer gone, showing the one remaining picture is the natural result).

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

| Platform | Specification (product) | Current prototype |
|---|---|---|
| Windows | Windows Graphics Capture | Windows Graphics Capture (Visual Studio build, default); PrintWindow + GetDIBits kept for comparison and fallback |
| macOS | ScreenCaptureKit (macOS 12.3 or later) | CGWindowListCreateImage (deprecated in macOS 14) |
| Ubuntu (Wayland session) | ScreenCast portal + PipeWire | Not implemented |
| Ubuntu (X11 session) | X11 window capture | XComposite + XGetImage |

### Architecture

- Language: C++.
- Window and OpenGL context: GLFW. Rendering uses the OpenGL fixed-function pipeline (compatibility profile; the legacy 2.1 profile on macOS), with two textured quads drawn in layer order.
- Capture layer: an abstraction that returns the latest frame of a window as BGRA pixels. Per-OS native implementations are the goal; using GStreamer (with its `appsink` element handing frames to the application) is a candidate for the first prototype of this layer.
- Settings: window selections, crop rectangles, key color, layer order, fit mode, and display mode are persisted and restored on launch.

## Prototype scope

The current prototype implements capture, numeric cropping, color-key compositing (exact match; on macOS a small tolerance absorbs the capture side's lift of pure black), the attached overlay and the independent output window, following source A when it moves, a settings GUI (opened when started without arguments: pick windows from searchable lists with a live preview of both, set crops and the key color, start/stop), and the demo_earth back-layer window (4:3, adjustable brightness). Not implemented yet:

- Automatic picture-area detection (including per-emulator profiles)
- Settings persistence and a tray icon
- Layer-order swapping, fit/fill selection, and filter selection
- The remaining product capture backends (ScreenCaptureKit, the Wayland portal; Windows Graphics Capture is implemented)
- Wayland support

## Not in version 1

- Recording to a video file
- Streaming
- Audio capture or mixing
- Virtual camera output
- Input forwarding from a display window to a source window (a "control mode")

These are excluded from version 1 but should not be designed out; they may be added later.

## Decisions and open questions

- **Automatic detection:** decided — included in version 1, profile-first (see "Cropping").
- **Display:** decided — two modes: an attached overlay over source A's picture area (primary) and an independent output window (the fallback for Wayland, exclusive fullscreen, and placing the composite separately, for example on another monitor). Both modes draw the full composite only; a "key-hole" rendering that would draw source B only at source A's key color and leave source A native is not provided — hardware superimpose only ever places the external picture behind the computer's picture, and the full composite reproduces that with a single uniform latency.
- **Input:** decided for version 1 — neither display mode takes keyboard focus, and the attached overlay is click-through, so input stays with the source window and no forwarding is needed. A control mode with input forwarding remains a later candidate; how far forwarding can go differs a lot per platform (macOS can post events to a specific process, Windows synthetic input goes to the focused window, and Wayland deliberately restricts injection into other windows). A virtual gamepad / virtual HID device is a further focus-independent candidate.
- **License:** undecided while the repository is private (all rights reserved). The direction is to keep commercial use possible: the project's own license candidates for a public release are Apache License 2.0 or MIT, and copyleft dependencies are avoided so the choice stays open. (GLFW's zlib-style license is fine; GStreamer is LGPL and only a capture-prototype candidate, and the final capture backends are native.)

## Roadmap

1. ~~This specification (English and Japanese READMEs).~~ — done
2. ~~A single-platform prototype: capture, crop, color-key composite, attached overlay drawing the full composite.~~ — done on Linux, then ported to Windows and macOS; all three are verified on real machines and built in CI
3. Replace the capture backends with the product ones (Windows Graphics Capture done; ScreenCaptureKit, the Wayland portal).
4. Refinements: settings persistence, integer scaling, automatic detection and a settings window, and the later input option above (control mode).

## Icon credits

The globe in the application icon is adapted from the Earth day, night and cloud
textures by [Solar System Scope](https://www.solarsystemscope.com/textures/),
licensed under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
Changes: projected onto a sphere, relit, colour-adjusted, cropped, and combined
with original window frames and pixel art.

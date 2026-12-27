# <img src="docs/images/icon.png" width="48" align="absmiddle" alt=""> super-imposer

[日本語](README.md) | [English](README.en.md)

[![super-imposer (Windows)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-windows.yml/badge.svg?branch=main)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-windows.yml) [![super-imposer (macOS)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-macos.yml/badge.svg?branch=main)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-macos.yml) [![super-imposer (Linux)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-linux.yml/badge.svg?branch=main)](https://github.com/renatus-novus-x/super-imposer/actions/workflows/build-linux.yml)

![super-imposer](docs/images/teaser.png)

Superimpose two pictures into one: captures an emulator window and any other app window (or a camera / HDMI input), crops each to its picture area, and composites them with color-key transparency — a software take on the X68000's superimpose display.

It runs on Windows, macOS, and Linux (X11), verified on real machines on all three. Started without arguments, the program opens a settings GUI where the front and back windows are picked from a list with a live preview of both. A demo Earth window (demo_earth) is included as a ready-made back layer. Per-platform zips are available from [Releases](https://github.com/renatus-novus-x/super-imposer/releases) (the macOS build is a universal binary for arm64 and x86_64).

## Overview

On the original X68000, superimpose was a feature of the dedicated color display television: the computer's picture was overlaid on the television or video input picture, and with the computer picture's background color set to black, the input picture showed in that background area (X68000 XVI manual, "Television control, superimpose"). Modern emulators do not cover this well enough yet, and general-purpose tools such as OBS can composite windows, but they are far more than this single purpose needs.

super-imposer recreates that experience in software, without modifying any emulator:

1. Capture the **drawing area only** of an emulator window (the foreground).
2. Capture the **drawing area only** of any other application's window, or the picture from a camera / HDMI input (the background).
3. Composite the two pictures and show the result in one of two display modes: an **attached overlay** placed exactly over the foreground's picture area (the primary mode — no extra window to manage), or an **independent output window**.

```
[ Emulator window ] --capture+crop--+
                                      +--> [ Attached overlay on the foreground ]
[ Any other window ] --capture+crop--+    or [ Independent output window ]
```

The settings window shows a live preview of the two selected windows while you pick them, with the crop rectangle as a dashed yellow frame; drag on a preview to set the crop (double-click resets to the whole window), and video-site windows such as YouTube are auto-cropped to just the video picture. A checkbox under Advanced settings can also show the front source (A)'s keyed-out area as a checkerboard (off by default).

## Demo

An example composite: a game running in XEiJ (the foreground) over the demo_earth window (the background), which draws the Earth. The black of the foreground becomes transparent through the key color. demo_earth opens a 4:3 window. The background brightness is adjusted on the super-imposer side, in the settings GUI (Advanced → Background brightness) or with `--bg-brightness 0.0` to `1.0`. Put a video window such as YouTube in the background and dim it, and you can work in Human68k while watching television, just like the original.

![Composite](docs/images/demo-composite.gif)

| Foreground | Background |
|---|---|
| ![The foreground](docs/images/demo-source-a.gif) | ![The background](docs/images/demo-source-b.gif) |

The game footage in the demo is from Gradius (Konami); all rights belong to the rights holder. It is shown here to demonstrate superimpose.

## Intended use

- The foreground: an X68000 emulator such as XEiJ, WebX68k, or XM6 TypeG; MSX emulators such as openMSX also work, because any window can be a source.
- The background: any application window — a video player, a browser, another emulator, and so on — or a camera / HDMI input device (below).
- Typical setup: the external picture fills the output, and the emulator picture is drawn on top with its key color made transparent, like the original superimpose display.
- Only one composite per foreground window: starting another composite over a foreground that is already being composited is refused with a message. Different foregrounds may composite in parallel.

## Using a UVC camera input (HDMI capture) as the background

The background source can be a camera device instead of a window. USB HDMI capture devices appear as cameras over UVC (USB Video Class), so the HDMI output of a television, a video player, or another computer can serve directly as the background — the closest setup to the original superimpose display, which overlaid the computer picture on a television picture.

In the settings GUI, switch the background column to Camera and pick a device from the list; crop, background brightness, and aspect settings work exactly as with a window background. On the command line, use `--camera-b` (omit the device to take the first one) and `--list-cameras` to see the device list.

Below is an example composite: the Human68k boot screen over live-action footage (a green tunnel in a park). A bright background makes the foreground text hard to read, so the background brightness is reduced to about 50% for the composite (Advanced → Background brightness in the settings GUI, or `--bg-brightness 0.5`).

![Composite](docs/images/uvc-composite.gif)

| Foreground (Human68k boot screen) | Background (live-action footage) |
|---|---|
| ![The foreground](docs/images/uvc-source-a.gif) | ![The background](docs/images/uvc-source-b.gif) |

- 1920×1080 is preferred when the device offers it. Only the latest frame is ever used, so latency does not accumulate.
- HDMI audio is not captured (video only); listen through the source device or another route.
- HDCP-protected pictures may come through as black from the capture device.
- On macOS, camera permission is required.

## Tutorial

See [docs/tutorial.en.md](docs/tutorial.en.md) for a step-by-step walkthrough with screenshots, from picking the windows to starting the composite, using XEiJ as the foreground and the bundled demo_earth as the background.

The same steps as a captioned video (about 68 seconds, Japanese captions), from the Human68k boot screen to the start of the composite, at real speed.

https://github.com/user-attachments/assets/876de267-0ff9-4c9f-953d-ff6f54d3eb13

## Building and running

### Windows

A Visual Studio 2022 solution is in `win/`. Extract the official GLFW binary package (glfw-3.3.10.bin.WIN64) into `win/`, then:

```bat
msbuild win\super-imposer.sln /p:Configuration=Release /p:Platform=x64
    -> win\x64\Release\super-imposer.exe / demo_earth_win.exe
```

The GLFW location can be changed via `GLFW_DIR` in `win/Directory.Build.props`. A MinGW cross-build file (`win/Makefile.mingw`) is also provided.

```bat
demo_earth_win.exe
super-imposer.exe
```

### macOS

The distribution zip contains a `super-imposer` folder holding `super-imposer.app`, `demo-earth.app` (the demo window, the Earth from space), and the license files. Extract the zip and copy the whole `super-imposer` folder into the Applications folder before the first launch: launching the apps from the Downloads folder (or wherever the zip was extracted) triggers macOS App Translocation, and the "Open Anyway" button may not appear in System Settings. After copying, double-click the .app bundles inside the folder to launch. The apps are not notarized, so Gatekeeper blocks the first launch. On macOS 14 and earlier, right-click (or Control-click) and choose Open. On macOS 15 and later that no longer works: try to launch once, then allow it with "Open Anyway" at the bottom of System Settings → Privacy & Security. Removing the quarantine attribute in Terminal with `xattr -dr com.apple.quarantine super-imposer.app` (adjust the path to where you put it) also works.

On startup, if a permission is missing, an explanation dialog appears and can open the matching System Settings pane. The permissions are Screen Recording (to list and capture windows; without it the window list and previews stay empty; restart the app after granting it) and Accessibility (to tuck the background window under the foreground); using a camera background also asks for Camera permission. All of them are granted to super-imposer itself and appear under System Settings -> Privacy & Security. If you previously granted them to a terminal for the bare-executable build, you will need to grant them again to super-imposer.

To build from source:

```sh
brew install glfw
make -C mac                 # -> mac/super-imposer.app / mac/demo-earth.app
open mac/demo-earth.app     # demo window
open mac/super-imposer.app
```

### Linux (X11)

Dependencies (Debian/Ubuntu package names): `libglfw3-dev libxcomposite-dev libx11-dev libxext-dev libgl1-mesa-dev`

```sh
make GLFW_PREFIX=/usr XCOMP_PREFIX=/usr   # -> super-imposer / demo_earth
./demo_earth &                             # demo window: the Earth from space (fixed-pipeline OpenGL)
./super-imposer                            # opens the settings GUI
```

### GUI mode (no arguments)

Started without arguments, the program opens a settings GUI: pick the front and back windows from a list of open windows and press the start button to begin compositing. Each list has a search field that filters windows by title or process name, and the right side shows a live preview of the two selected windows with the crop rectangle as a dashed yellow frame. Settings such as the crop rectangles, the key color, and the display mode live under an "Advanced" header and stay hidden until opened. Picking an XEiJ, XM6 TypeG, pix68k, ix68k, or MPX68k window, or WebX68k in a browser (fullscreen or windowed), fills in a crop covering just the guest picture as an initial value (never overwriting a crop edited by hand); a checkbox there can also show the front window's keyed-out area as a checkerboard (off by default). The settings window stays open while compositing, and its stop button returns to the selection screen. Giving any argument at all keeps the classic behavior of compositing immediately (table below). The GUI is bilingual (Japanese / English), switchable from the "Language" menu at the top; the initial language follows the OS display language. The settings window's title and the right end of its menu bar show the version, so the running build can always be identified (the command line prints it too, with `--version`). The Japanese font (M PLUS 1p, SIL Open Font License 1.1) is embedded in the program, so no font file needs to be installed.

### Automatic cropping

Picking any of these windows in the settings GUI fills in a crop covering just the picture as an initial value (never overwriting a crop edited by hand; drag on the preview to correct it).

- **X68000 emulators**: XEiJ, WebX68k (in a browser, fullscreen or windowed), XM6 TypeG, pix68k, ix68k, and MPX68K. Menus, status bars, the software keyboard, and the like are excluded; only the guest picture is cropped.
- **Video sites**: YouTube, Vimeo, Twitch, Netflix, Prime Video, Hulu, TVer, ABEMA, and Niconico. The crop is estimated to cover just the video picture, excluding the browser address bar, comments, and so on (DRM-protected video may capture as black).

### Tucking the background window under the foreground

With a video window as the background, the same picture occupies the screen twice: the composite and the original window. Minimizing would stop the capture, so instead, enabling "Tuck background window under foreground on start" under Advanced settings (or `--tuck-bg` on the command line; off by default) moves the background window to the foreground window's top-left and sends it to the back when compositing starts, hiding it underneath. Capture continues. If the background window is larger than the foreground, the excess sticks out. On macOS this needs the Accessibility permission (explained at startup, with a shortcut to the settings pane).

![Tucking the background window under the foreground](docs/images/tuck-bg.png)

### Command-line options (all platforms)

| Option | Meaning | Default |
|---|---|---|
| `--title-a STR` / `--title-b STR` | Select a source window by title substring | `XEiJ` / `EARTH (demo)` |
| `--camera-b [DEV]` | Use a camera / HDMI input device as the background (DEV is an id from `--list-cameras`; omitted = first device) | — |
| `--list-cameras` | List camera devices (id and name), then exit | — |
| `--crop-a X,Y,W,H` / `--crop-b X,Y,W,H` | Crop rectangle (offset from the client top-left, plus size; W/H of 0 means "to the edge") | A: top 28 excluded; B: whole window |
| `--key RRGGBB` | Key color (made transparent in the front layer) | `000000` (black) |
| `--window` | Use the independent output window instead of the attached overlay | overlay |
| `--aspect fit\|stretch` | How to scale when resolutions/aspect ratios differ: `fit` keeps the aspect with black bars, `stretch` fills by changing it | `fit` |
| `--bg-brightness N` | Background brightness (0.0–1.0) | `1.0` |
| `--tuck-bg` | Tuck the background window under the foreground window on start (align top-lefts, send to back, so the same picture does not occupy the screen twice; needs Accessibility permission on macOS) | off |
| `--capture auto\|wgc\|print` (Windows only) | Capture backend: `wgc` = Windows Graphics Capture, `print` = PrintWindow, `auto` = try wgc, fall back to print | `auto` |
| `--version` | Print the version and build date/time, then exit | — |
| `--help` | Print usage, then exit | — |

### Matching resolutions and aspect ratios

When the foreground and background resolutions differ, both layers are scaled to the output size. How differing aspect ratios are handled can be chosen in the settings GUI (Advanced → Aspect) or with the `--aspect` option.

![fit vs stretch](docs/images/aspect.png)

- **`fit` (default, black bars)**: scales to the largest size that fits the output while keeping the aspect ratio, centered. The leftover area shows the background, or black bars when there is no background (it was closed). The background layer itself is cropped and scaled to fill the output, so normally you see the background there rather than black. The picture is never distorted, so this is the recommended choice.
- **`stretch`**: fills the output by changing the aspect ratio. No margins, but the picture looks wider or taller than it should.

With the attached overlay the output size equals the foreground crop size, so the foreground is always 1:1; this setting mainly matters when resizing the independent output window, and for how the background is matched.

## Specification and development status

The version 1 specification, prototype scope, verification status, and roadmap are collected in [docs/spec.en.md](docs/spec.en.md).

## Beyond emulators, quietly

This is first and foremost a recreation of the X68000 superimpose, but the mechanism is just "make the black of a black-background window transparent and show the window behind it", so the foreground does not have to be an emulator. Working in a black-background editor or terminal with a YouTube video behind it works just as well. A small bonus for reading this far.

## Icon credits

The globe in the application icon is adapted from the Earth day, night and cloud
textures by [Solar System Scope](https://www.solarsystemscope.com/textures/),
licensed under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
Changes: projected onto a sphere, relit, colour-adjusted, cropped, and combined
with original window frames and pixel art.

## Acknowledgements

This project was developed with Muse, Meta's personal AI agent (builds, emulator verification, and documentation).

If you are interested in a personal agent, you can try Muse here: https://muse.ai/join (enter the code **RARMB6** in Settings within 48 hours of joining, and both you and I receive bonus tokens)

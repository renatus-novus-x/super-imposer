# super-imposer tutorial

[日本語](tutorial.md) | [English](tutorial.en.md)

How to make the black parts of an emulator screen transparent so another window shows through. This walkthrough uses XEiJ as the foreground and the bundled demo Earth window (demo_earth) as the background. The screenshots are from the Linux build; the steps are the same on Windows and macOS.

## 1. Open the foreground and background windows

Open the two windows you want to composite first.

- **Foreground**: an X68000 emulator (XEiJ here). The black parts of its screen become transparent through the key color.
- **Background**: demo_earth, the bundled window that draws the Earth from space. Any application window works too — a video player, a browser, and so on.

## 2. Start super-imposer

Started without arguments, the program opens the settings screen.

![Settings screen](images/tutorial-1-gui.png)

Window selection is on the left, a live preview of the selected windows on the right. The UI language (Japanese / English) can be switched from the "Language" menu at the top left; it initially follows the OS display language.

## 3. Pick the foreground window

Type `XEiJ` into the foreground search field to narrow the list, then click the emulator window ("X68000 Hybrid - XEiJ …").

![Searching for the foreground](images/tutorial-2-search.png)

Search matches substrings of the title and process name. Filtering with the search field is the reliable way when the list is long or the window you want is not visible.

## 4. Pick the background window

Likewise, type `EARTH` into the background search field and pick `EARTH (demo)`.

![Both windows selected](images/tutorial-3-selected.png)

Once both are picked, live previews of each appear on the right. The dashed yellow frame is the crop rectangle. Use the previews to confirm you picked the right windows.

## 5. Start compositing

Press the start button. An overlay appears exactly over the foreground window, its black parts become transparent, and the Earth behind it shows through.

![Composite result](images/tutorial-4-composite.png)

- The overlay is click-through, so the foreground window stays fully usable; key input reaches the emulator as usual.
- Moving the foreground window moves the overlay with it.
- The stop button on the settings screen returns to window selection. Closing the foreground window also exits super-imposer.

## Troubleshooting

- **A window is missing from the list**: press the refresh button at the top right. Minimized windows may not be listed.
- **The crop rectangle is off**: emulator windows include a menu bar and the like, so the picture area can be cropped numerically (left, top, width, height) under "Advanced" settings, with the yellow frame in the preview showing the result.
- **Black does not become transparent**: the default key color is black (`000000`). If the foreground background is not black, change the key color under "Advanced". A checkbox there can also show the keyed-out area as a checkerboard.
- **The background is too bright**: demo_earth's brightness is adjustable from its right-click menu (default 0.5). A dimmer setting suits a background.
- **Show the result on another monitor**: switch the display mode under "Advanced" to the independent output window.

## Starting from the command line

Giving any argument skips the settings screen and starts compositing immediately. By default the foreground is a window whose title contains `XEiJ` and the background is `EARTH (demo)`, so with XEiJ and demo_earth open this is enough:

```sh
./super-imposer --window   # show in an independent output window
```

See "Command-line options" in the [README](../README.en.md) for the full list.

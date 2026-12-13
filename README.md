# Walley

A small, native animated wallpaper engine for Windows 10 and 11. It covers the everyday
features of Wallpaper Engine (video, web, animated and scene wallpapers, multi-monitor,
playlists, audio-reactive wallpapers, auto-pause) and is built to stay out of the way of
whatever else you run on the PC.

Walley is plain C++ and Win32: one ~600 KB executable plus the WebView2 loader DLL. It has no
.NET, no Electron and no bundled browser.

## Features

| Feature | How Walley does it |
|---|---|
| **Video wallpapers** (mp4, webm, mkv, mov, avi, wmv…) | Media Foundation Media Engine with hardware (GPU) decoding and seamless looping |
| **Web wallpapers** (HTML/JS, Wallpaper Engine "web" projects) | Edge WebView2, which is already installed on Windows 10/11 |
| **Animated GIFs** | Direct2D, decoded frame by frame so memory stays flat |
| **Still images** (jpg, png, webp, heic, avif…) | Handed to Windows itself, so they cost nothing while shown |
| **Fluids** (bundled): Pavel Dobryakov's WebGL fluid simulation | Stir it by moving the mouse over the desktop; splashes to the beat of your music |
| **Built-in scenes**: particle network, snowfall, rain, starfield, audio visualizer | Direct2D on the GPU, optional background image, react to the mouse |
| **Audio-reactive wallpapers** | WASAPI loopback, 128-band spectrum (same format as Wallpaper Engine) |
| **Mouse interaction** | Desktop mouse moves and clicks are forwarded to web wallpapers |
| **Multi-monitor** | A wallpaper per display, the same on every display, or one spanned across all |
| **Playlist** | Rotate through the library on a timer, in order or shuffled |
| **Wallpaper Engine projects** | Import *video* and *web* workshop folders (`project.json`), including their default user properties |
| **Scaling** | Fill, Fit, Stretch, Center |
| **Tray icon, start with Windows, command line** | See below |

Wallpaper Engine's own *scene* format (`.pkg`) and *application* wallpapers are not supported.
The scene format is proprietary, and application wallpapers run arbitrary programs.

## Built to use as little of your PC as possible

- **Auto-pause.** For each display you choose what happens when another app is full-screen,
  maximized or focused, and when the laptop runs on battery: *keep running*, *pause*, or
  *stop (free memory)*. Walley also pauses when the PC is locked or the display turns off.
  Detection is event-driven through Windows notifications, with no busy polling. In span
  mode a wallpaper pauses only when every display it covers is hidden.
- **Stop frees everything.** The decoder, the browser and the GPU surfaces are released, and
  the normal Windows wallpaper shows until the desktop is visible again.
- **No timer when nothing animates.** Still images and paused wallpapers cause no wake-ups.
  Scenes and GIFs run on a single high-resolution frame clock with an FPS cap (30 by default).
- **Everything stays on the GPU.** Every wallpaper is presented through DirectComposition:
  video frames go straight from the hardware decoder into the screen surface, scenes and
  GIFs are drawn with Direct2D, and web pages use WebView2's composition mode.
- **Web wallpapers** share one browser instance, which runs in low-memory mode. When a web
  wallpaper pauses it is replaced by a screenshot and the page is suspended, so it uses
  0% CPU. When no web wallpaper remains, the browser processes exit.
- **Audio capture** runs only while a visible wallpaper asks for it, and goes quiet during silence.
- **Efficiency mode** (on by default): Windows 11 EcoQoS and below-normal priority, so games
  and foreground apps always come first.
- **The settings window is destroyed when closed** and the working set is trimmed. Only the
  tray icon stays resident.

## Download / build

### Ready-made build

Every push builds the app on GitHub Actions. Open the **Actions** tab, select the latest
**Build** run, and download the `Walley-win-x64` artifact. Unzip it anywhere and run `Walley.exe`.

### Build it yourself

Requirements: Visual Studio 2022 or newer (Desktop development with C++) and CMake 3.20+.
The WebView2 SDK is downloaded from NuGet automatically.

```bat
cmake -S . -B build -A x64
cmake --build build --config Release
build\Release\Walley.exe
```

MinGW-w64 (including cross-compiling from Linux) works as well:

```bash
cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=<your mingw toolchain file> -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Keep `WebView2Loader.dll` next to `Walley.exe`. It is only needed for web wallpapers.

## Using it

1. Run `Walley.exe`. The window opens on first start; after that Walley lives in the tray.
2. Use **Add files…**, **Add folder…** (for Wallpaper Engine projects or a folder with
   `index.html`), **Add scene…**, or drag files onto the window.
3. Click an item in the library: it is applied to the selected display right away (or use
   **Set on display** / **Set on all displays**). *Fluids* and *Aurora* come bundled.
4. Close the window. Walley keeps running in the tray: left-click opens it, right-click shows
   *Pause*, *Next wallpaper*, *Mute* and *Exit*.

Settings are stored in `%APPDATA%\Walley` (`settings.ini`, `library.ini`).

### Command line

```bat
Walley.exe --set "D:\Wallpapers\ocean.mp4" --monitor 2
```

| Option | Effect |
|---|---|
| `--set <file or folder>` | Add to the library and show it (all displays, or `--monitor N`) |
| `--pause` / `--play` / `--toggle` | Pause or resume all wallpapers |
| `--next` | Next wallpaper in the library |
| `--mute` / `--unmute` | Audio of video and web wallpapers |
| `--open` | Open the settings window |
| `--background` | Start without opening the window (used by "Start with Windows") |
| `--quit` | Exit the running instance |

When Walley is already running, these commands go to the running instance.

### Writing web wallpapers

Walley loads the page from a virtual `https://wallpaper.walley/` origin that maps to its
folder, so relative paths, `fetch()` and modules work. It also provides the parts of the
Wallpaper Engine web API that wallpapers use most:

```js
window.wallpaperRegisterAudioListener(bands => { /* 128 numbers: 64 left + 64 right */ });
window.wallpaperPropertyListener = {
  applyUserProperties(p) { /* { key: { value } } from project.json */ },
  applyGeneralProperties(p) { /* { fps } */ },
  setPaused(paused) {},
};
```

See `wallpapers/aurora` and `wallpapers/fluid` for complete examples.

## Troubleshooting

- **Nothing appears behind the icons.** Keep *Performance → Attach* on *Automatic*. It
  detects the classic desktop and the Windows 11 24H2+ "raised desktop" and draws through
  DirectComposition, which works with both. The status line at the bottom of the window says
  which layout was found. After an Explorer restart Walley re-attaches by itself.
- **Anything else.** Click **Open log** (or *Open log file* in the tray menu). The log at
  `%LOCALAPPDATA%\Walley\walley.log` records your Windows build, the GPU, the desktop windows
  found and every wallpaper load or error. Include it when reporting a problem.
- **A video shows an error.** Its codec is missing. Install the free *HEVC*, *VP9* or *AV1
  Video Extensions* from the Microsoft Store, or use an H.264 mp4. On Windows N editions,
  install the *Media Feature Pack*.
- **Web wallpapers show an error.** Install the Microsoft Edge WebView2 Runtime.
- **A video stutters while other apps are busy.** Turn off *Efficiency mode*.

## Project layout

```
src/app.*              monitors, host windows, pause policy, playlist, tray, commands
src/desktop.*          attaching behind the desktop icons (classic and 24H2 layouts)
src/gpu.*              shared Direct3D 11 / Direct2D / DirectComposition device, swap-chain surfaces
src/log.*              diagnostic log
src/video_wallpaper    Media Foundation Media Engine (frame-server mode)
src/web_wallpaper      WebView2 + Wallpaper Engine web API shim
src/scene_wallpaper    Direct2D scenes
src/image_wallpaper    still images and animated GIFs (Direct2D)
wallpapers/            bundled wallpapers (Fluids: MIT, (c) Pavel Dobryakov; Aurora)
src/audio.*            WASAPI loopback + FFT
src/ui.*               settings / library window
src/settings.*         settings and library storage, Wallpaper Engine project import
```

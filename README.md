# Waller

Plays [Wallpaper Engine](https://www.wallpaperengine.io) wallpapers on the Linux desktop. It is a native program: no Wine, no Proton, no Windows code.

It reads the wallpapers you subscribed to in the Steam Workshop, the ones that come with Wallpaper Engine, and your own files.

> Waller is a separate project. It is not made or endorsed by the makers of Wallpaper Engine. You need your own copy of Wallpaper Engine: scene wallpapers use its shared files, and none of them are included here.

## What works

| Part | State |
| --- | --- |
| Scene wallpapers | Layers, effects, particles, 3D models, puppets, text, sounds, SceneScript, user settings |
| Video wallpapers | Any format your ffmpeg reads, decoded on the graphics card where possible |
| Web wallpapers | Settings, audio, media and random-file functions of the Wallpaper Engine web API |
| Presets | Yes, when the wallpaper they build on is installed |
| Reacts to | Sound, the music that is playing (with cover art), mouse movement and clicks |
| Desktop | One wallpaper per monitor, playlists, pausing behind fullscreen or maximized windows, desktop icons stay usable |

### Known gaps

- Application wallpapers are Windows programs, so they cannot run.
- Scenes do not yet draw shadows, volumetric light, fur or ambient occlusion.
- Bloom can look slightly weaker than in Wallpaper Engine.
- Web wallpapers can be muted, but have no volume control. In Plasma they receive simulated mouse events, so CSS `:hover` styles and scrolling do not react.
- RGB keyboard lighting, the screensaver and the wallpaper editor are not included.
- Only AMD graphics have been tested. It needs OpenGL 4.6.

## Desktops

Waller picks the right way by itself. `WALLER_BACKEND=plasma`, `layer` or `x11` forces one.

- **KDE Plasma 6**: through a Plasma wallpaper type, so icons, widgets and menus keep working. Plasma 5 has not been tried.
- **Desktops with the layer-shell protocol** (Sway, Hyprland, river, Wayfire and others): on the wallpaper layer. The mouse only reaches the wallpaper where no window covers it, and only the battery rule pauses it. Compositors like these may not start programs by themselves at login, so add `exec ~/.local/bin/waller daemon` to their configuration.
- **X11 desktops, and GNOME through XWayland**: as a desktop window behind all others. It covers desktop icons drawn by another program. On GNOME, the pause rules only see XWayland windows.

## Install

Download the `.tar.gz` from the [latest release](https://github.com/Awperati/Waller/releases/latest), unpack it, and run this in its folder:

```bash
./install.sh
```

It shows which packages your distribution still needs and asks before installing them. It knows `apt`, `dnf`, `rpm-ostree`, `pacman`, `zypper`, `apk` and `xbps`. The ready-made programs need glibc 2.34 or newer and a 64-bit Intel or AMD processor. On other systems the installer compiles them instead. Compiling does not work on Debian 12, whose shader compiler library is incomplete, so use the download there.

Waller itself goes under `~/.local`, for your user only. Remove it with `./install.sh --uninstall`.

You need these at run time: Python 3 with `dbus-python`, `PyGObject`, `Pillow` and `PySide6` (with WebEngine), `ffmpeg`, `libepoxy`, `shaderc`, `lz4`, `libpng`, `libjpeg`, `freetype`, `harfbuzz`, `fontconfig`, PipeWire and `libjavascriptcoregtk-4.1`.

To build from source you need either

- `g++`, `meson`, `ninja`, `wayland-scanner`, `wayland-protocols` and the development files of the libraries above, or
- the Flatpak developer kit, which `build.sh` uses by itself when no compiler is found: `flatpak install flathub org.freedesktop.Sdk//26.08`

If your ffmpeg has no H.264 decoder, as on Fedora, Waller borrows the one from an installed Flatpak runtime.

## Use

Open **Waller** from the application menu, pick a wallpaper and press **Use this wallpaper**. Or use the command line:

```bash
waller list
```
```bash
waller set "Neon Sunset" --monitor DP-1
```
```bash
waller settings "Neon Sunset"
```
```bash
waller stop
```

`waller stop` also puts your old Plasma background back. `waller --help` shows everything else, such as playlists and options.

## Wallpapers from the Workshop

Install Wallpaper Engine in Steam (turn on Steam Play for it; it never has to run) and subscribe to wallpapers. Waller finds them in every Steam library, and reads `scene.pkg` packages directly.

### Discover

**Discover** in the window browses the Workshop and subscribes without opening Steam. You can search, sort by trending, popularity, date or rating, and pick scenes, videos or web wallpapers. A wallpaper appears in your list as soon as Steam has downloaded it.

Discover talks to the Steam client the way Wallpaper Engine does, through Valve's `libsteam_api.so`. Waller may not include that file. Download the Steamworks SDK from [partner.steamgames.com/downloads](https://partner.steamgames.com/downloads) (free, with your Steam account), then choose its zip in Discover, or run:

```bash
waller steam-sdk ~/Downloads/steamworks_sdk_165.zip
```

While Discover is open:

- Steam must be running, and your account must own Wallpaper Engine.
- Steam shows you as playing Wallpaper Engine. That ends when you close Discover.
- Steam deletes the files of a wallpaper you unsubscribe from after you close Discover.

Discover hides Application wallpapers, which cannot run, and mature ones unless you tick **Show mature**. `waller workshop` still opens the Workshop in Steam.

## Your own wallpapers, without the Workshop

Nothing is uploaded. Use **Add your own**, drag files onto the window, or:

```bash
waller add ~/Videos/rain.mp4
```
```bash
waller add ~/Wallpapers
```
```bash
waller folder add ~/Wallpapers
```

`add` copies files into Waller. `folder add` watches a folder and leaves the files where they are. Both accept:

- videos and animated GIFs, and pictures
- folders with an `index.html`, or a single HTML file
- Wallpaper Engine projects (a folder with `project.json`), `scene.pkg` files, and zips of either

An added picture becomes a normal scene, in `~/.local/share/waller/wallpapers`, that you can edit by hand.

## Privacy

Waller has no telemetry. It uses the internet in three cases only: a web wallpaper loads something itself, your music player gives a web address for its cover art, or you open Discover, which asks Steam for search results and loads their preview pictures. A small server listens on `127.0.0.1` with a random address, to hand settings and sound levels to web wallpapers. Workshop scenes and web wallpapers contain scripts by their authors, so install the ones you trust.

## How it fits together

| Path | Purpose |
| --- | --- |
| `src/` | `waller-scene`, the C++ renderer: packages, textures, shader translation, scenes, particles, scripts, sound |
| `wallerlib/` | Background service, command line, picker window and Discover page, in Python |
| `plasma/` | Plasma wallpaper type; it receives pictures through PipeWire |
| `data/` | The JavaScript for web wallpapers and the KWin pointer script |
| `tests/` | `python3 -m unittest discover tests`, and the checks GitHub runs on each distribution |

`waller-shot`, also built, draws a wallpaper to a PNG without a desktop, which is handy when reporting a wallpaper that looks wrong.

## Licence

[MIT](LICENSE). The shortened layer-shell protocol in `proto/` keeps its own notice.

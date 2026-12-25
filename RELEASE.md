The first release of Waller. It plays Wallpaper Engine wallpapers on the Linux desktop, without Wine or Proton.

## Install

Download `waller-0.1.0-linux-x86_64.tar.gz` below, unpack it, and run this in its folder:

```bash
./install.sh
```

The installer shows which packages your distribution still needs, and asks before installing them. Waller itself is installed for your user only. `./install.sh --uninstall` removes it.

## What it does

- Plays scene, video and web wallpapers from your Steam Workshop subscriptions.
- Plays your own videos, pictures, web pages and packages. Nothing is uploaded.
- Runs on KDE Plasma 6, on desktops with the layer-shell protocol such as Sway, on X11 desktops, and on GNOME through XWayland.

Scene wallpapers need your own copy of Wallpaper Engine from Steam. It never has to run.

## Where it was tested

| | |
| --- | --- |
| This download | Debian 12 and 13, Ubuntu 22.04, 24.04 and 26.04, Fedora, Arch, openSUSE Tumbleweed and Leap 16, Void |
| Compiled from source | The same, except Debian 12 and Ubuntu 22.04, plus Alpine |
| Desktops, by an automatic screenshot | Sway, GNOME, Xfce |
| Desktops, by hand | KDE Plasma 6 |

These tests install Waller in a clean system, draw a picture, open the window and remove Waller again. They run on GitHub's computers, without a real graphics card. Distributions based on these ones use the same packages, but were not tried.

## Known gaps

- Application wallpapers are Windows programs, so they cannot run.
- Shadows, volumetric light, fur and ambient occlusion are not drawn yet.
- On GNOME and X11 the wallpaper covers desktop icons that another program draws.
- Only AMD graphics have been tried on a real screen. It needs OpenGL 4.6.
- NixOS, Gentoo and distributions with another package manager need the packages from the README by hand.

`SHA256SUMS` holds the checksum of the download.

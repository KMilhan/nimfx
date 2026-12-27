# Nimfx

[![Build](https://github.com/KMilhan/nimfx/actions/workflows/build.yml/badge.svg?branch=master)](https://github.com/KMilhan/nimfx/actions/workflows/build.yml)
[![Memory safety](https://github.com/KMilhan/nimfx/actions/workflows/memory.yml/badge.svg?branch=master)](https://github.com/KMilhan/nimfx/actions/workflows/memory.yml)
[![Distribution regression](https://github.com/KMilhan/nimfx/actions/workflows/regression.yml/badge.svg?branch=master)](https://github.com/KMilhan/nimfx/actions/workflows/regression.yml)
![version](https://img.shields.io/badge/version-1.4.19-blue)

**English** | [한국어](README-ko.md)

Nimfx is an input method framework for typing Korean, Japanese and Chinese on Linux.

This project is based on the work of the [HamoniKR Team](https://hamonikr.org), who continued the original Nimf by Hodong Kim. It started from [hamonikr/nimf](https://github.com/hamonikr/nimf) 1.4.19. It now has its own name and is developed separately. HamoniKR releases do not contain the changes listed below.

## Changes since HamoniKR 1.4.19

- The settings window uses GTK4.
- The candidate window uses GTK4 too, but not in compositors such as KWin and sway 1.10 or later. There, Nimfx draws the window itself, next to the text cursor, for programs that get their input through the compositor. [INSTALL.md](INSTALL.md#hanja-and-other-candidates) explains where the window opens in other cases.
- **Nimfx Settings** shows why a program does not use Nimfx, and fixes most causes with one click. The command `nimfx-doctor` does the same in a terminal.
- `Ctrl+Space` and `Shift+Space` switch between the last two languages you used. `Ctrl+Alt+Space` goes to the next language.
- The Wayland service supports `zwp_input_method_v2` and falls back to `zwp_input_method_v1`.
- An IBus engine reaches apps that accept input only through GNOME, such as JetBrains IDEs in Wayland mode.
- Mozc replaces Anthy as the Japanese engine.
- The tray icon uses StatusNotifierItem over D-Bus and no longer needs `libayatana-appindicator`.
- Password fields use the system keyboard, and your language comes back when you leave them. This also works when `sudo`, `su` or `ssh` asks for a password in GNOME Terminal, Ptyxis and other VTE terminals. [INSTALL.md](INSTALL.md#password-fields) lists the cases that do not work.
- The GTK2 input module is gone.

## What it supports

| Language | Engine | Default shortcuts | Notes |
|---|---|---|---|
| Korean | `libhangul` | `Hangul` | Dubeolsik, Sebeolsik and custom layouts |
| Japanese | Mozc | `半角/全角` or `Ctrl+Alt+J` | Needs `mozc_emacs_helper`. The deb and rpm packages install it. On Arch, install `emacs-mozc` from the AUR. |
| Chinese | `librime` | Left or right `Shift` alone, `Ctrl+Alt+R` | Traditional and simplified |

Each shortcut selects its language. Press it again to return to the system keyboard.

Nimfx works on X11 and Wayland. It has input modules for GTK3, GTK4, Qt5 and Qt6, an IBus engine, and an XIM server for other X11 programs.

A separate project, `nimfx-m17n`, has engines for 60 more languages.

## Installation

There is no release to download yet, so you build the package yourself. For example, on Ubuntu 24.04:

```bash
sudo apt install git podman
git clone https://github.com/KMilhan/nimfx
cd nimfx
./scripts/build-docker.sh ubuntu.2404
sudo apt install ./dist/ubuntu.2404/nimfx_*.deb
```

Then open **Nimfx Settings**, press **Fix All** on the **Status** page, and log in again. You can [change the shortcuts](INSTALL.md#3-log-in-again-and-check), languages and keyboard layout in **Nimfx Settings**.

[INSTALL.md](INSTALL.md) has the steps for every distribution and desktop:

- Packages for [Ubuntu and Debian](INSTALL.md#ubuntu-and-debian), [Fedora](INSTALL.md#fedora), [openSUSE](INSTALL.md#opensuse-leap-161), [Arch Linux](INSTALL.md#arch-linux) and [other distributions](INSTALL.md#other-distributions)
- Setup for [GNOME and Cinnamon](INSTALL.md#gnome-and-cinnamon-on-wayland), [KDE](INSTALL.md#kde-plasma-on-wayland) and [sway, labwc, Hyprland and Wayfire](INSTALL.md#sway-labwc-hyprland-and-wayfire)
- Moving from [Fcitx5](INSTALL.md#moving-from-fcitx5), [IBus](INSTALL.md#moving-from-ibus) or [Nimf](INSTALL.md#moving-from-nimf)

The packages on the HamoniKR release page contain HamoniKR's Nimf, without the changes above.

## Documentation

- [INSTALL.md](INSTALL.md): installation, setup and moving from another input method
- [BUILD.md](BUILD.md): dependencies, configure options and debugging
- [DOCKER-BUILD.md](DOCKER-BUILD.md): package builds with Podman (Korean)
- [BENCHMARK.md](BENCHMARK.md): input latency compared with HamoniKR Nimf and other frameworks
- [docs/memory-safety.md](docs/memory-safety.md): ownership rules and sanitizer checks
- [tests/regression](tests/regression/README.md): package tests in sway and KWin

## Contributing

Open a pull request against `master` in this repository. If a problem also occurs in HamoniKR's release, report it to [hamonikr/nimf](https://github.com/hamonikr/nimf/issues) as well.

## Credits and license

Based on the work of the [HamoniKR Team](https://hamonikr.org) and the original [Nimf](https://gitlab.com/nimf-i18n/nimf) by Hodong Kim. You can support the HamoniKR Team on [Liberapay](https://liberapay.com/hamonikr/).

Nimfx is licensed under the GNU Lesser General Public License, version 3 or later. See [COPYING](COPYING).

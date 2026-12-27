# Installing Nimfx

**English** | [한국어](INSTALL-ko.md)

There are three steps:

1. [Install the package](#1-install-the-package) of your distribution.
2. [Set up your desktop](#2-set-up-your-desktop), so that programs use Nimfx.
3. [Log in again and check](#3-log-in-again-and-check).

If you already use another input method, start with the section for it. It tells you what to save first and what to remove at the end.

Each section gives the order for its own move. Read it first. Do not remove the old input method before the section says to.

- [Moving from Fcitx5](#moving-from-fcitx5)
- [Moving from IBus](#moving-from-ibus)
- [Moving from Nimf](#moving-from-nimf)

## 1. Install the package

There is no release to download yet, so you build the package yourself. On Ubuntu, Debian, Fedora and openSUSE, a script builds it in a Podman container and writes it to `dist/<target>/`. Your system gets only the finished package, not the build tools. A *target* is the name the script uses to pick the container and the output directory.

### Ubuntu and Debian

This example is for Ubuntu 24.04. For another release, replace `ubuntu.2404` in both places with the target from the table. The first `ubuntu.2404` is the build target. The second is the output directory under `dist/`.

```bash
sudo apt install git podman
git clone https://github.com/KMilhan/nimfx
cd nimfx
./scripts/build-docker.sh ubuntu.2404
sudo apt install ./dist/ubuntu.2404/nimfx_*.deb
```

| Release | x86_64 target | arm64 target |
|---|---|---|
| Ubuntu 22.04 | `ubuntu.2204` | |
| Ubuntu 24.04 | `ubuntu.2404` | `ubuntu.2404.arm64` |
| Ubuntu 26.04 | `ubuntu.2604` | `ubuntu.2604.arm64` |
| Debian 12 | `debian.bookworm` | `debian.bookworm.arm64` |
| Debian 13 | `debian.trixie` | `debian.trixie.arm64` |

To build an arm64 target on an x86_64 computer, run `./scripts/setup-multiarch.sh` once first.

An empty cell in the arm64 column means the table has no arm64 target for that release.

### Fedora

```bash
sudo dnf install git podman
git clone https://github.com/KMilhan/nimfx
cd nimfx
./scripts/build-docker.sh fedora.latest
sudo dnf install ./dist/fedora.latest/nimfx-[0-9]*.x86_64.rpm
```

The script builds for the newest Fedora release. On an older release, use the `rpmbuild` steps in [BUILD.md](BUILD.md#rpm-package).

On an arm64 computer, use `fedora.latest.arm64` as the target. In the install command, replace `fedora.latest` with `fedora.latest.arm64` and `.x86_64.rpm` with `.aarch64.rpm`.

### openSUSE Leap 16.1

```bash
sudo zypper install git podman
git clone https://github.com/KMilhan/nimfx
cd nimfx
./scripts/build-docker.sh opensuse
sudo zypper install --allow-unsigned-rpm ./dist/opensuse/nimfx-[0-9]*.x86_64.rpm
```

Your own build has no signature. Without `--allow-unsigned-rpm`, `zypper` stops and asks what to do.

On an arm64 computer, use `opensuse.arm64` as the target. In the install command, replace `opensuse` with `opensuse.arm64` and `.x86_64.rpm` with `.aarch64.rpm`.

On Tumbleweed, use the `rpmbuild` steps in [BUILD.md](BUILD.md#rpm-package). Tumbleweed is not tested.

### Arch Linux

`makepkg` builds the package, so you do not need Podman.

```bash
sudo pacman -S --needed base-devel git
mkdir -p nimfx-build/src
cd nimfx-build
git clone https://github.com/KMilhan/nimfx src/nimfx
cp src/nimfx/PKGBUILD .
makepkg --noextract -si
```

`PKGBUILD` normally downloads a release tag, and this repository has no tag yet. `--noextract` makes `makepkg` use the source that you cloned.

The clone goes to `src/nimfx` under `nimfx-build`. The `PKGBUILD` goes to `nimfx-build` itself. Run `makepkg` from `nimfx-build`.

For Japanese, also install `emacs-mozc` from the AUR. It contains `mozc_emacs_helper`, which Nimfx uses to talk to Mozc. The packages of the other distributions install it for you.

### Other distributions

Linux Mint, Pop!_OS, LMDE and other distributions based on Ubuntu or Debian can use the target of the release that they are based on. This command shows the name of that base release, for example `noble` for Ubuntu 24.04:

```bash
. /etc/os-release; echo "${UBUNTU_CODENAME:-${DEBIAN_CODENAME:-$VERSION_CODENAME}}"
```

Find the base release in the Ubuntu and Debian table above. Use the target in its row.

These distributions are not tested.

Everywhere else, install the dependencies listed in [BUILD.md](BUILD.md#get-the-source-and-the-dependencies) and build from source:

```bash
git clone https://github.com/KMilhan/nimfx
cd nimfx
NOCONFIGURE=1 ./autogen.sh
./configure --prefix=/usr/local
make -j "$(nproc)"
sudo make install
```

`./configure --help` lists the options, such as `--disable-x11` for a Wayland-only build.

### Chinese input data

Chinese input needs Rime schemas, which describe input methods such as Luna Pinyin. Ubuntu, Debian and Arch install a set together with Nimfx. On Fedora and openSUSE, install one yourself after step 1. Each package below provides Rime schemas:

```bash
# Fedora
sudo dnf install brise

# openSUSE
sudo zypper install rime-schema-default
```

## 2. Set up your desktop

Open **Nimfx Settings** from the list of programs. The first page, **Status**, shows what is still missing on your computer. Press **Fix All**, or the button next to a problem.

If you prefer a terminal, this command does the same. Run it in a terminal window of your desktop, without `sudo`:

```bash
nimfx-doctor --fix
```

Some problems have no button that solves them, for example a line that you wrote in one of your own files. The page says what to do, and **Open File** opens the file. In the terminal, such a problem stays marked with `[problem]`.

[What `nimfx-doctor` changes](#what-nimfx-doctor-changes) explains each change. The page and the command use the same code.

sway, labwc, Hyprland and Wayfire need one more step, which is described next. Other desktops do not.

### sway, labwc, Hyprland and Wayfire

These compositors do not start the programs that a package registers for the login. Start Nimfx from their own config file:

| Compositor | File | What to add |
|---|---|---|
| sway | `~/.config/sway/config` | `exec nimfx` |
| labwc | `~/.config/labwc/autostart` | `nimfx &` |
| Hyprland | `~/.config/hypr/hyprland.lua` | The Lua lines below |
| Wayfire | `~/.config/wayfire.ini` | The section below, and `input-method-v1` in the `plugins` list |

For Hyprland:

```lua
hl.on("hyprland.start", function ()
    hl.exec_cmd("nimfx")
end)
```

Older versions of Hyprland use `hyprland.conf`. Add `exec-once = nimfx` there.

For Wayfire:

```ini
[autostart]
nimfx = nimfx
```

The `input-method-v1` plugin lets Wayfire pass input to Nimfx. It is off by default. The `enable_input_method_v2` option of Wayfire did not work in our test.

These compositors pass input to Nimfx directly, so most Wayland programs work now. X11 programs and Qt 5 programs also need [variables](#variables-for-programs). `nimfx-doctor` tells you if your session does not load them.

### Tray icon

The tray icon shows the current language. It needs a panel that supports StatusNotifierItem. Without one, as in i3bar or tint2, input still works and `nimfx-settings` opens the settings.

GNOME needs the AppIndicator extension. Ubuntu already includes it. On Debian, Fedora and Arch, install `gnome-shell-extension-appindicator`, log in again, and turn the extension on in the GNOME Extensions app. openSUSE Leap has no package for it.

## 3. Log in again and check

Log out and log in again. Then open **Status** in **Nimfx Settings** once more. It must say **Nimfx is ready.** If there is still a problem, the text below it says what to do.

In a terminal, run the command without `--fix`. It only shows the result, and changes nothing:

```bash
nimfx-doctor
```

Open a text editor and try the default shortcuts. A language's shortcuts work only while that language is enabled.

| Key | What it does |
|---|---|
| `Ctrl+Space`, `Shift+Space` | Switches between the last two languages |
| `Ctrl+Alt+Space` | Goes to the next language |
| `Hangul` | Switches between Korean and the system keyboard |
| `半角/全角` (`Zenkaku_Hankaku`) or `Ctrl+Alt+J` | Switches between Japanese and the system keyboard |
| Left or right `Shift` alone, `Ctrl+Alt+R` | Switches between Chinese and the system keyboard |

To switch between Chinese and the system keyboard, tap either `Shift` key. Release it within half a second without pressing another key.

Select Japanese, then press `Hangul` to switch to Korean. Press `Shift+Space` to return to Japanese and again to switch back to Korean.

In **Nimfx Settings**, use **Language Engines** to turn languages on or off. Open **Keyboard** to change the shortcuts for the last two languages or the next language.

On the **Keyboard** page, **Language shortcuts** shows two lists for each enabled language. One selects the language and the other returns to the system keyboard.

Click **Settings...** next to a language to edit its shortcuts. For example, to turn off the `Shift` shortcut for Chinese, remove left and right `Shift` from both lists. The Korean settings also let you choose a keyboard layout.

If a language shortcut also appears in **Keys for the last two languages**, it switches between the last two. Only `Hangul` keeps its language shortcut in this case.

If shortcuts conflict, the **Status** page and `nimfx-doctor` list the keys and their actions. **Fix All** and `nimfx-doctor --fix` leave your shortcuts unchanged.

### Hanja and other candidates

The `Hanja` key shows the Chinese characters for a Korean syllable. Press the number of a character, or click on it. Japanese and Chinese have such lists too.

The key also converts the syllable before the text cursor, after you have finished it. On Ubuntu 22.04 and Debian 12, `GTK_IM_MODULE` must be `nimfx` for this. Otherwise, GTK programs on Wayland can delete more characters than the one that you convert. GTK 3 before version 3.24.36 and GTK 4 before version 4.9.2 have this bug. See [variables](#variables-for-programs).

On X11, the list opens next to the text that you type. Ubuntu 22.04 has one exception: programs that use XIM, the input method protocol of X11. Its libX11 is older than version 1.8.2 and does not always tell Nimfx where the text cursor is. The list then opens below the text field or the window.

A Wayland program does not know where its window is on the screen. If such a program uses the GTK or Qt module of Nimfx, the list opens at the bottom of the screen.

In sway before version 1.10, the list opens at the bottom of the screen for every Wayland program. This needs Xwayland, which sway turns on by default.

### Password fields

In a password field, Nimfx types with the system keyboard, and the tray icon shows this. The language keys do nothing there. When you leave the field, your language comes back.

This also works when `sudo`, `su` or `ssh` asks for a password in GNOME Terminal, Ptyxis or another terminal that uses the VTE library. `GTK_IM_MODULE` must be `nimfx` for this. The tray icon changes when you type the first letter of the password.

In the cases below, Nimfx cannot see that a password is needed. Switch to English yourself:

- Other terminals, such as Konsole, kitty, foot and Alacritty
- Password prompts inside tmux, or on another computer that you reach through `ssh`
- Programs that `sudo` starts, such as `sudo passwd` (the password of `sudo` itself works)
- Programs that use XIM

## What `nimfx-doctor` changes

You can also make these changes yourself.

### Variables for programs

GTK, Qt and X11 programs read variables to find the input method. In a new session, `GTK_IM_MODULE` and `QT_IM_MODULE` must be `nimfx`, and `XMODIFIERS` must be `@im=nimfx`. `nimfx-doctor --fix` sets them in these files in your home directory:

| File | When it is used |
|---|---|
| `~/.config/environment.d/50-input.conf` | Wayland sessions |
| `~/.xprofile` | X11 sessions |
| `~/.config/imsettings/xinputrc` | X11 sessions on Fedora. A tool named `imsettings` sets the variables there. If you wrote this file yourself, your version stays as `xinputrc.bak`. |
| `~/.xim` | X11 sessions on openSUSE |
| `~/.xinputrc` | Ubuntu and Debian. A tool named `im-config` writes it. If you wrote this file yourself, your version stays as `.xinputrc.bak`. |

The switch **Select Nimfx for new sessions** in **Nimfx Settings** changes the same files. It is on the page **Keyboard**. Turn it off to undo the change.

### GNOME and Cinnamon on Wayland

Some Wayland programs ignore the variables. They get their input only from the desktop. Chromium, Electron programs and JetBrains IDEs in Wayland mode do this. Programs that use Qt 6.7 or later do this too. GNOME and Cinnamon pass the input of these programs to IBus, and Nimfx has its own IBus engine.

`nimfx-doctor --fix` makes this engine the only input source. While another source is active, keys do not reach Nimfx. You can do the same with one of these commands:

```bash
# GNOME
gsettings set org.gnome.desktop.input-sources sources "[('ibus', 'nimfx')]"

# Cinnamon
gsettings set org.cinnamon.desktop.input-sources sources "[('ibus', 'nimfx')]"
```

In GNOME, you can also use **Settings → Keyboard → Input Sources**. Add **Other → Nimfx** and remove the other sources.

Keep the `ibus` package installed. Both desktops need it to pass the input on.

### KDE Plasma on Wayland

KDE has the same kind of programs. KWin, the window manager of KDE, passes their input to one input method, and starts that input method itself. `nimfx-doctor --fix` selects Nimfx for this. You can do the same on the **Virtual Keyboard** page of the KDE System Settings. To undo it, choose **None** there.

### Other input methods

If another input method starts when you log in, `nimfx-doctor --fix` turns that off:

- It renames a file in `~/.config/autostart`. The new name ends in `.bak`.
- It does not change a file in `/etc/xdg/autostart`, because that file is for all users. It writes a file with the same name to `~/.config/autostart`, which turns the program off for you.

The command prints the name of the file, and how to undo the change.

## Moving from Fcitx5

Do the steps in this order:

1. Save your settings.
2. Do steps 1 and 2 of this guide.
3. Remove Fcitx5.
4. Delete [old settings](#old-settings) and log in again as in step 3.

Nimfx has engines for Korean, Japanese (Mozc) and Chinese (Rime). If you use another Fcitx5 engine, such as Unikey or Chewing, Nimfx cannot replace it.

### Save your settings

Nimfx does not read the Fcitx5 settings. If you use a Korean layout other than Dubeolsik, look up its name:

```bash
grep Keyboard ~/.config/fcitx5/conf/hangul.conf
```

Mozc keeps its dictionary in `~/.config/mozc` for every input method, so there is nothing to copy. For Rime, close Fcitx5 and copy its files. Do this before you remove Fcitx5:

```bash
fcitx5-remote -e
mkdir -p ~/.config/nimfx
cp -r ~/.local/share/fcitx5/rime ~/.config/nimfx/
```

### Install Nimfx, then remove Fcitx5

First follow steps 1 and 2 of this guide. Then remove Fcitx5:

```bash
# Ubuntu, Debian
sudo apt purge 'fcitx5*'

# Fedora
sudo dnf remove 'fcitx5*'

# openSUSE
sudo zypper remove 'fcitx5*'

# Arch
sudo pacman -Rns $(pacman -Qq | grep '^fcitx5')
```

On Fedora, do not skip this step. The package `fcitx5-autostart` sets the variables to `fcitx` for every user at login.

On Arch, remove `fcitx5-mozc` before you install `emacs-mozc`. Both contain Mozc and cannot be installed together.

Then delete [old settings](#old-settings) and log in again as in step 3.

### What is different

- In Fcitx5, `Ctrl+Space` turns the input method on and off. In Nimfx, it switches between the last two languages. If you use only one language besides English, you see no difference.
- Select your Korean layout in **Nimfx Settings**. The layouts come from libhangul in both programs, so they have the same names.

## Moving from IBus

Do the steps in this order:

1. Do steps 1 and 2 of this guide.
2. Copy your settings. Do this before you remove the IBus engines.
3. Remove the IBus engines.
4. Delete [old settings](#old-settings) and log in again as in step 3.

Nimfx has engines for Korean, Japanese (Mozc) and Chinese (Rime). If you use another IBus engine, such as `ibus-table` or `ibus-unikey`, Nimfx cannot replace it.

### Install Nimfx and copy your settings

First follow steps 1 and 2 of this guide. Do not remove the IBus engines yet, because the next command reads the settings of `ibus-hangul`. It copies the Korean layout:

```bash
gsettings set org.nimfx.engines.nimfx-libhangul get-method-infos \
    "$(gsettings get org.freedesktop.ibus.engine.hangul hangul-keyboard)"
```

The command reads the layout from `ibus-hangul` and writes the same value to the Nimfx Korean engine.

Mozc keeps its dictionary in `~/.config/mozc` for every input method, so there is nothing to copy. For Rime, copy the files:

```bash
mkdir -p ~/.config/nimfx
cp -r ~/.config/ibus/rime ~/.config/nimfx/
```

### Remove the IBus engines

Remove the engines that you no longer need, for example `ibus-hangul`:

```bash
# Ubuntu, Debian
sudo apt purge ibus-hangul

# Fedora
sudo dnf remove --no-autoremove ibus-hangul

# openSUSE
sudo zypper remove ibus-hangul

# Arch
sudo pacman -R ibus-hangul
```

These commands leave the `ibus` package itself in place. [GNOME and Cinnamon](#gnome-and-cinnamon-on-wayland) need it, so do not remove it there. On other desktops, you can remove it too if no other package needs it.

Then delete [old settings](#old-settings) and log in again as in step 3.

### What is different

- In `ibus-hangul`, `Shift+Space` switches between English and Korean. In Nimfx, it switches between the last two languages. If you use no third language, you see no difference.
- On GNOME, `Super+Space` no longer switches languages, because Nimfx is the only input source. Use the Nimfx keys or the tray icon.

## Moving from Nimf

Do the steps in this order:

1. Install Nimfx. The table below shows what happens to Nimf.
2. Copy your settings and your Rime files.
3. Do step 2 of this guide again, even if Nimf worked before.
4. Log in again as in step 3.

You cannot have Nimf and Nimfx installed at the same time. What happens to Nimf depends on how you install Nimfx:

| Installation | Nimf |
|---|---|
| `apt` | Removed. Its configuration files stay in `/etc` until you run `sudo apt purge nimf`. |
| `dnf`, `zypper` | Removed. |
| `pacman`, `makepkg -si` | `pacman` asks whether to remove it. Answer `y`. With any other answer, it installs nothing. |
| `make install` | Stops with an error. Uninstall Nimf first. |

Nimfx does not read the settings of Nimf. After step 1, copy your settings and your Rime files. The first command copies the dconf settings from `/org/nimf/` to `/org/nimfx/` and changes the names. The second command copies the Rime files only if `~/.config/nimf` exists:

```bash
dconf dump /org/nimf/ | sed 's/nimf/nimfx/g' | dconf load /org/nimfx/
mkdir -p ~/.config/nimfx
test ! -d ~/.config/nimf || cp -r ~/.config/nimf/. ~/.config/nimfx/
```

Commands and input modules also have new names. Follow step 2 again, even if Nimf worked before. It replaces the files that selected Nimf.

HamoniKR's `install` script disables `ibus-daemon` by default. If you ran that script, restore `/usr/bin/ibus-daemon` from `/usr/bin/ibus-daemon.bak`. GNOME needs `ibus-daemon`.

## Old settings

An old line in one of your own files can still select Fcitx5, IBus or Nimf after you remove the package. The page **Status** and `nimfx-doctor` show these lines, with the name of the file and the number of the line. They do not change them, because you wrote them.

Delete the lines. You need `sudo` to edit files in `/etc`.

Files in `~/.config/environment.d` are read in alphabetical order. The last file wins. A file such as `fcitx5.conf` therefore overrides the `50-input.conf` of Nimfx.

## What is not tested

- Snap and Flatpak programs. They do not see the input modules that Nimfx installs on the system.
- Cinnamon, labwc, Hyprland and Wayfire. The regression tests do not cover them. The steps worked when we tried them on Arch Linux in December 2026.
- arm64 packages. The table above lists arm64 targets, but the [regression tests](tests/regression/README.md) cover x86_64 only.

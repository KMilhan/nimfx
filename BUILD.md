# Building Nimfx

To install Nimfx, start with [INSTALL.md](INSTALL.md). It builds the package in a container, so you do not need the dependencies listed here. After a build from this page, continue with [the setup](INSTALL.md#2-set-up-your-desktop).

## Get the source and the dependencies

```bash
git clone https://github.com/KMilhan/nimfx
cd nimfx
```

The package files in this folder name the dependencies. These commands install them:

```bash
# Debian, Ubuntu and Linux Mint
sudo apt-get update
sudo apt-get build-dep ./

# Fedora
sudo dnf install rpm-build
sudo dnf builddep ./nimfx.spec

# openSUSE Leap 16.1
sudo zypper install rpm-build
rpmspec -q --buildrequires nimfx.spec | xargs -d '\n' sudo zypper install

# Arch Linux
(source ./PKGBUILD && sudo pacman -S --needed base-devel git "${depends[@]}" "${makedepends[@]}")
```

## Debian package

```bash
dpkg-buildpackage -b -us -uc
sudo apt install ../nimfx_*.deb
```

## RPM package

```bash
version=$(sed -n 's/^Version: *//p' nimfx.spec)
mkdir -p ~/rpmbuild/SOURCES
git archive --prefix="nimfx-$version/" -o ~/rpmbuild/SOURCES/nimfx-$version.tar.gz HEAD
rpmbuild -bb nimfx.spec

# Fedora
sudo dnf install ~/rpmbuild/RPMS/$(uname -m)/nimfx-$version-*.rpm

# openSUSE
sudo zypper install --allow-unsigned-rpm ~/rpmbuild/RPMS/$(uname -m)/nimfx-$version-*.rpm
```

`git archive` takes the last commit, so commit your changes first.

If you want to sign the package, add your GPG key to `~/.rpmmacros` and run `rpm --addsign`:

```bash
echo "%_gpg_name YOUR NAME <you@example.org>" >> ~/.rpmmacros
rpm --addsign ~/rpmbuild/RPMS/$(uname -m)/nimfx-$version-*.rpm
```

## Arch Linux package

`PKGBUILD` downloads a release tag, and this repository has no tag yet. Until then, build from a clone as described in [INSTALL.md](INSTALL.md#arch-linux).

## Build from source

```bash
NOCONFIGURE=1 ./autogen.sh
./configure --prefix=/usr/local
make -j "$(nproc)"
make check
sudo make install    # Stops if nimf is installed. Uninstall nimf first.
```

`make install` does not install Mozc. For Japanese input, install `mozc_emacs_helper`. It is in `emacs-mozc-bin` on Debian and Ubuntu, in `mozc` on Fedora and openSUSE, and in `emacs-mozc` from the AUR on Arch.

The code must compile without warnings from `-Wall -Wextra`. The Xi18n sources in `modules/services/xim/IMdkit` come from another project and keep their own flags.

`./configure` stops if a dependency is missing. GTK3, Qt5, Qt6 and IBus are the exceptions: it leaves out their modules and goes on. To make it stop for these too, name them, for example `--enable-qt6`.

These options leave parts out or add them:

| Option | Effect |
|---|---|
| `--disable-gtk3`, `--disable-gtk4`, `--disable-qt5`, `--disable-qt6` | Leaves out the input module of a toolkit |
| `--disable-ibus` | Leaves out the IBus engine |
| `--disable-x11` | Builds for Wayland only |
| `--disable-nimfx-libhangul`, `--disable-nimfx-mozc`, `--disable-nimfx-rime` | Leaves out Korean, Japanese or Chinese |
| `--disable-hardening` | Compiles without hardening flags |
| `--with-im-config-data` | Installs the data for `im-config` (Debian and Ubuntu) |
| `--with-imsettings-data` | Installs the data for `im-chooser` (Fedora) |

To remove Nimfx, run `sudo make uninstall`.

## Engines from other projects

An engine is a shared library in the engine folder of Nimfx, with a GSettings schema. It can live in its own repository. The headers and `nimfx-server.pc` come with Nimfx. To print the engine folder, run:

```bash
pkg-config --variable=enginedir nimfx-server
```

`nimfx-m17n` is such a project. It adds 60 languages, for example Hindi and Vietnamese.

## Debug

`nimfx-doctor` shows what is wrong with the setup. To see log messages from Nimfx in a terminal, stop the running server and start it in the foreground:

```bash
nimfx --no-daemon --debug
```

A program with the input module of Nimfx prints its messages too:

```bash
G_MESSAGES_DEBUG=nimfx gedit
```

## Translate

`po/ko.po` is the Korean translation. After a change of the texts in the source, update all translations:

```bash
make -C po update-po
```

To add a language, for example French, create its file and add its code to `po/LINGUAS`:

```bash
make -C po nimfx.pot-update
msginit --input=po/nimfx.pot --locale=fr --output=po/fr.po
echo fr >> po/LINGUAS
```

## Test

`make check` runs the unit tests. The other tests need Podman:

- [Regression tests](tests/regression/README.md) install the package of a distribution in a container and type into real programs in sway and KWin. Start with `bash tests/regression/run.sh fedora.latest`.
- [Memory checks](docs/memory-safety.md) run Nimfx with sanitizers.
- [Latency tests](tests/latency/README.md) measure the time from a key to the screen.

`python3 tests/repository/check.py` checks the version numbers, the scripts, and the links in the guides.

## Make a release

1. Write an entry for the new version at the top of `debian/changelog`.
2. Run `./update-version.sh 1.5.0`. It sets the version in all files.
3. Commit the change.
4. Push the tag `v1.5.0`.

GitHub Actions then runs all tests, builds the packages of all distributions, and publishes them as a release. If a step fails, nothing is published.

To try this without a release, run the workflow **Release** by hand on GitHub. It does everything except the last step.

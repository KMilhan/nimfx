# Regression tests per distribution

Run from the repository root:

```sh
bash tests/regression/run.sh DISTRO [SUITE...]
```

`DISTRO` is one of `ubuntu.2204`, `ubuntu.2404`, `ubuntu.2604`,
`debian.bookworm`, `debian.trixie`, `fedora.latest`, `opensuse` and `arch`.
Podman must be available. An ordinary user can run it, so no root and no daemon
are needed. If its container network cannot reach package mirrors, set
`BUILD_NETWORK=host`. This changes build networking only.

Each run starts from the build image in `.docker`, builds the distribution's own
package (deb, rpm or pacman), installs it, and runs the suites as an ordinary
user in a container without network, capabilities or host mounts. Logs go to a new
`build/regression-<distribution>-*` directory.

KWin 6.8 and later draw windows only with a graphics device. Without one, the suites
skip the clicks on candidates in these versions. To run them too, name the device:

```sh
RENDER_DEVICE=/dev/dri/renderD128 bash tests/regression/run.sh fedora.latest
```

| Suite | Checks |
| --- | --- |
| `package` | files, linkage, removal of an installed nimf, no changes to the files of users, upgrades that keep changed files in `/etc`, no system unit, user unit disabled, start at login in GNOME and KDE, IBus component, schemas, Mozc enabled with its helper, Qt5 and Qt6 plugin directories, no dependency on Qt5 |
| `migration` | moving from Fcitx5, IBus and Nimf: removal of the old packages, copied settings, **Fix All** in Nimfx Settings, `nimfx-doctor --fix`, old settings in the home directory, the variables of a new Wayland or X11 login, what starts at login, and typing with the old Korean layout |
| `unit` | `make check` with the distribution's libraries, an X server and the data of Rime. A skipped test counts as a failure |
| `distribution` | Builds and installs the source archive from `make dist`, checks both library SONAMEs and verifies that uninstall keeps the old client library |
| `clients` | several programs at once: a composition in each of them, a slow program, calls from signal handlers, the text around the cursor, a daemon or a Mozc helper that hangs, language hotkeys, settings that change while the daemon runs, the tray menu, and other versions of the protocol |
| `daemon` | start without a display, XIM registration in plain X11, clean exit |
| `ibus` | the IBus engine without a daemon, with a daemon that starts late, and after a restart: start time, composition, password fields, tray icon. Then the Hanja key and a reset in a program that starts later |
| `toolkits` | typing Hangul and clicking on a Hanja candidate in GTK3, GTK4, Qt5 and Qt6 programs on Wayland and X11, and through XIM. Qt must show the second ㄱ while it commits the first. Clicks while composing and Hanja for committed text, except through XIM. Password fields, except through XIM, and password prompts in VTE terminals. Then `Ctrl+Alt+J` and Japanese with the Mozc of the distribution |
| `kwin` | composition, key repeat, clicks, candidates, Hanja for committed text, focus changes and password fields in KWin with input-method-v1, and with a daemon that KWin did not start. Then `nimfx-doctor --fix` selects Nimfx in KDE, and KWin starts its own daemon |
| `sway` | the same cases in sway with input-method-v2. From sway 1.10 on, they run without an X server |

The `migration` suite runs the commands of [INSTALL.md](../../INSTALL.md), so it
fails when a command there is wrong. The suites have no root and no network. For
this reason `migrate.sh` runs the steps that need the old packages while the image
builds, and the suite checks the result. Its log is in `migration/migrate.log`.

A suite that cannot run counts as a failure. The exception is `sway` on openSUSE
Leap, which may lack the package.

The compositors are the distribution's own, run headless with software
rendering. `nimfx-inject` types through virtual-keyboard-v1 in sway and through
the fake-input protocol in KWin. The entry probes log the text, preedit, keys and
focus that a real program sees. In the `ibus` suite, `nimfx-ibus-probe` selects the
engine and types through `ibus-daemon`, as GNOME Shell does. `nimfx-tray-probe`
stands for the panel of the desktop. It reads the tray icon and clicks on the menu.

## Adding a case

Cases for several compositors or toolkits go to `suites/wayland-cases.sh`. To see
whether a case catches a bug, run it on a package without the fix.

## Limits

- Arch has the Mozc helper only in the AUR, so the Arch run does not type Japanese.
  `tests/mozc` covers Arch with a Mozc built from source.
- The `migration` suite does not log in. It reads the files that a login reads, in
  the same order. It does not try the lines for sway, labwc, Hyprland and Wayfire.
- GNOME Shell itself, the panels of desktops, fractional scaling and ARM64 are not covered.
- GTK 4 before version 4.9.2 deletes too many characters if a Wayland compositor asks
  it to. On Ubuntu 22.04 and Debian 12, the `kwin` and `sway` suites therefore have no
  case for Hanja in committed text. The `toolkits` suite has it everywhere.
- The runners of GitHub have no graphics device, so the runs there skip the clicks
  on candidates for distributions with KWin 6.8 or later.

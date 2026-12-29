#!/bin/bash
# What the installed distribution package contains and enables.
set -uo pipefail
cd "$(dirname "$0")" || exit 1
# shellcheck source=tests/regression/suites/lib.sh
source ./lib.sh

if command -v dpkg > /dev/null && dpkg -s nimfx > /dev/null 2>&1; then
    format=deb
    files=$(dpkg -L nimfx)
elif command -v rpm > /dev/null && rpm -q nimfx > /dev/null 2>&1; then
    format=rpm
    files=$(rpm -ql nimfx nimfx-devel)
elif command -v pacman > /dev/null; then
    format=arch
    files=$(pacman -Qlq nimfx)
else
    fail 'the nimfx package is not installed'
    exit
fi
echo "$files" > "$results/files.txt"

# find_file REGEX, for the end of a path
find_file() { grep -E "$1\$" <<< "$files" | head -n 1; }

missing=()
for pattern in \
    /bin/nimfx /bin/nimfx-doctor /bin/nimfx-settings /bin/nimfx-settings-wrapper \
    '/libnimfx\.so\.2' /nimfx/nimfx.h /pkgconfig/nimfx.pc \
    '/libnimfx-server\.so\.1' /nimfx/nimfx-server.h /pkgconfig/nimfx-server.pc \
    /immodules/im-nimfx-gtk3.so /immodules/libim-nimfx-gtk4.so \
    /platforminputcontexts/libqt{5,6}im-nimfx.so \
    /nimfx-ibus /ibus/component/nimfx.xml \
    /modules/libnimfx-{system-keyboard,libhangul,rime,mozc}.so \
    /services/libnimfx-{indicator,nim,popup,wayland,xim}.so \
    /org.nimfx.gschema.xml /applications/nimfx-settings.desktop \
    /applications/nimfx-kwin.desktop /xdg/autostart/nimfx-autostart.desktop; do
    [[ -n $(find_file "$pattern") ]] || missing+=("$pattern")
done
if ((${#missing[@]} == 0)); then
    pass "the $format package has every module and client"
else
    fail "missing from the $format package: ${missing[*]}"
fi

# install-package.sh installed packages with the old name before this one.
case $format in
deb) old=$(dpkg-query -W -f '${db:Status-Abbrev}${Package}\n' '*nimf' 'nimf-*' 2>/dev/null | grep '^ii') ;;
rpm) old=$(rpm -qa 'nimf' 'nimf-*') ;;
arch) old=$(pacman -Qq nimf 2>/dev/null) ;;
esac
if [[ -z $old ]]; then
    pass 'replaces the nimf packages'
else
    fail "leaves nimf packages installed: $old"
fi

broken=$(while read -r file; do
    [[ -f $file && ($file == *.so* || $file == */bin/* || $file == */nimfx-ibus) ]] || continue
    ldd "$file" 2>/dev/null | grep 'not found' | sed "s|^|$file:|"
    readelf -d "$file" 2>/dev/null | grep -E 'R(UN)?PATH' |
        grep -vE '\[/usr/lib(64)?\]' | sed "s|^|$file:|"
done <<< "$files")
if [[ -z $broken ]]; then
    pass 'all libraries resolve, without a foreign run path'
else
    fail "bad linkage: $broken"
fi

# install-package.sh recorded the files of two users at each step.
for step in install upgrade removal; do
    if diff /package-state/before "/package-state/$step" > "$results/user-files-$step.log"; then
        pass "the $step leaves the files of users alone"
    else
        fail "the $step changes files of users: $(tr '\n' ' ' < "$results/user-files-$step.log")"
    fi
done

if [[ -e /package-state/lost-changes && ! -s /package-state/lost-changes ]]; then
    pass 'an upgrade keeps changed files in /etc'
else
    fail "an upgrade replaces changed files in /etc: $(tr '\n' ' ' < /package-state/lost-changes)"
fi

# The daemon belongs to the user session. It must never run as root.
if grep -E '/systemd/system/' <<< "$files" ||
   find /etc/systemd/system /usr/lib/systemd/system /lib/systemd/system \
       -name 'nimfx*' 2>/dev/null | grep .; then
    fail 'installs a system unit'
else
    pass 'installs no system unit'
fi
# XDG autostart runs the daemon, so an enabled user unit would start a second.
if find /etc/systemd/user /usr/lib/systemd/user -name 'nimfx*' -path '*.wants/*' \
       2>/dev/null | grep .; then
    fail 'enables the user unit'
else
    pass 'leaves the user unit disabled'
fi

# On most desktops, systemd starts the programs in /etc/xdg/autostart. It leaves
# entries with a phase to GNOME, and GNOME 49 and later refuse them. Old versions of
# systemd stop a unit when its first process ends, so the daemon must not fork.
units=$session/units
mkdir "$units"
XDG_CONFIG_DIRS=/etc/xdg /usr/lib/systemd/user-generators/systemd-xdg-autostart-generator \
    "$units" "$units" "$units" 2> "$results/autostart.log"
unit=$(grep -lxE 'ExecStart=:?/usr/s?bin/nimfx "?--no-daemon"?' "$units"/*.service 2> /dev/null)
if [[ -z $unit ]]; then
    fail "the desktop session does not start the daemon: $(grep -h '^ExecStart=' "$units"/*.service)"
else
    condition=$(sed -n 's/^ExecCondition=//p' "$unit")
    for desktop in GNOME KDE; do
        if XDG_CURRENT_DESKTOP=$desktop bash -c "${condition:-true}"; then
            pass "$desktop starts the daemon at login"
        else
            fail "$desktop does not start the daemon at login: ExecCondition=$condition"
        fi
    done
fi

component=$(find_file /ibus/component/nimfx.xml)
bridge=$(sed -n 's|.*<exec>\(.*\)</exec>.*|\1|p' "${component:-/dev/null}")
if [[ -x $bridge ]]; then
    pass "IBus finds $bridge"
else
    fail "the IBus component starts '$bridge', which does not exist"
fi

if [[ $(gsettings get org.nimfx.engines default-engine 2>&1) == *nimfx-* ]]; then
    pass 'the settings schemas are compiled'
else
    fail 'the settings schemas are not compiled'
fi

# Mozc is the Japanese engine, so it must work without further setup. Arch has
# the helper only in the AUR.
if [[ $(gsettings get org.nimfx.engines.nimfx-mozc active-engine 2>&1) != true ]]; then
    fail 'Mozc is not enabled by default'
elif [[ $format != arch ]] && ! command -v mozc_emacs_helper > /dev/null; then
    fail "the $format package does not install mozc_emacs_helper"
else
    pass 'Mozc is enabled by default'
fi

# check_qt_plugin VERSION QMAKE
check_qt_plugin() {
    local plugins
    plugins=$("$2" -query QT_INSTALL_PLUGINS)
    if [[ -e $plugins/platforminputcontexts/libqt$1im-nimfx.so ]]; then
        pass "the Qt$1 plugin is in $plugins"
    else
        fail "Qt$1 looks for plugins in '$plugins'"
    fi
}
check_qt_plugin 5 "$(command -v qmake-qt5 /usr/lib/qt5/bin/qmake | head -n 1)"
check_qt_plugin 6 "$(command -v qmake6 qmake-qt6 | head -n 1)"

# Most desktops no longer need Qt5, so the package must not install it.
case $format in
deb) requires=$(dpkg-query -W -f '${Depends}' nimfx) ;;
rpm) requires=$(rpm -q --requires nimfx) ;;
arch) requires=$(pacman -Qi nimfx | sed -n '/^Depends On/p') ;;
esac
if [[ -z $requires ]]; then
    fail 'cannot read the dependencies of the package'
elif grep -iE 'qt5|qtbase5' <<< "$requires"; then
    fail 'the package depends on Qt5'
else
    pass 'the package does not depend on Qt5'
fi

apparmor_profile=$(find_file /apparmor\.d/abstractions/nimfx)
if [[ -z $apparmor_profile ]]; then
    fail 'the AppArmor abstraction is not packaged'
elif command -v apparmor_parser > /dev/null; then
    tmp_profile=$session/apparmor-check.profile
    printf 'profile nimfx-check {\n  #include "%s"\n}\n' "$apparmor_profile" > "$tmp_profile"
    if apparmor_parser --preprocess --skip-kernel-load -Q "$tmp_profile" > /dev/null 2> "$results/apparmor.log"; then
        pass 'the packaged AppArmor abstraction parses cleanly'
    else
        fail "AppArmor abstraction parse failed: $(tr '\n' ' ' < "$results/apparmor.log")"
    fi
else
    pass 'the AppArmor abstraction is packaged'
fi

if [[ $format == rpm ]]; then
    imsettings_conf=$(find_file /xinput\.d/nimfx\.conf)
    if [[ -z $imsettings_conf ]]; then
        fail 'nimfx.conf is missing from the rpm package'
    elif grep -q '@bindir@' "$imsettings_conf"; then
        fail 'nimfx.conf contains unsubstituted @bindir@'
    elif ! grep -qx 'XIM_ARGS="--no-daemon"' "$imsettings_conf"; then
        fail 'nimfx.conf omits XIM_ARGS="--no-daemon"'
    else
        xim_prog=$(sed -n 's/^XIM_PROGRAM=//p' "$imsettings_conf" | tr -d '"')
        pref_prog=$(sed -n 's/^PREFERENCE_PROGRAM=//p' "$imsettings_conf" | tr -d '"')
        if [[ -x $xim_prog && -x $pref_prog && $pref_prog == */nimfx-settings-wrapper ]]; then
            pass 'nimfx.conf references executable nimfx and nimfx-settings-wrapper'
        else
            fail "nimfx.conf points to invalid programs: XIM_PROGRAM=$xim_prog PREFERENCE_PROGRAM=$pref_prog"
        fi
    fi

    devel_requires=$(rpm -q --requires nimfx-devel)
    if grep -q 'gtk4-devel' <<< "$devel_requires"; then
        fail 'nimfx-devel depends on gtk4-devel'
    else
        pass 'nimfx-devel does not depend on gtk4-devel'
    fi
fi

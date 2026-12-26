#!/bin/bash
# Moving from Fcitx5, IBus and Nimf as INSTALL.md describes it. migrate.sh did
# the steps that need the old packages. Here the user sets up the desktop, looks
# for old settings, logs in again and types.
set -uo pipefail
cd "$(dirname "$0")" || exit 1
# shellcheck source=tests/regression/suites/lib.sh
source ./lib.sh
# shellcheck source=tests/regression/suites/kwin-session.sh
source ./kwin-session.sh
# shellcheck source=tests/regression/guide.sh
source ../guide.sh
source /etc/os-release
kwin_home=$HOME
cp /migration/migrate.log "$results/"

# follow TEXT: runs the code block of INSTALL.md that contains TEXT.
follow() {
    local commands
    commands=$(guide_commands "$1") || { fail "INSTALL.md has no single block with '$1'"; return 1; }
    bash -c "$commands"
}

# use_home NAME: goes on with the home directory that migrate.sh prepared.
use_home() {
    export HOME=$session/$1
    export XDG_CONFIG_HOME=$HOME/.config XDG_CACHE_HOME=$HOME/.cache XDG_DATA_HOME=$HOME/.local/share
    mkdir -p "$XDG_CONFIG_HOME"
    # kwin-session.sh wrote files for KWin to the first home.
    cp -R "$kwin_home/." "$HOME/"
    if [[ -d /migration/$1 ]]; then cp -R "/migration/$1/." "$HOME/"; fi
    # Services that D-Bus starts, such as dconf, must use these directories too.
    dbus-update-activation-environment HOME XDG_CONFIG_HOME XDG_CACHE_HOME XDG_DATA_HOME \
        XDG_RUNTIME_DIR
}

# leave_old_settings NAME: what users add by hand to select an input method.
leave_old_settings() {
    local program=$1
    if [[ $1 == ibus ]]; then program='ibus-daemon -drx'; fi
    mkdir -p "$XDG_CONFIG_HOME"/{environment.d,autostart}
    printf '%s\n' "GTK_IM_MODULE=$1" "QT_IM_MODULE=$1" "XMODIFIERS=@im=$1" \
        > "$XDG_CONFIG_HOME/environment.d/$1.conf"
    sed 's/^/export /' "$XDG_CONFIG_HOME/environment.d/$1.conf" | tee "$HOME/.profile" > "$HOME/.xprofile"
    printf '%s\n' '[Desktop Entry]' Type=Application "Name=$1" "Exec=$program" \
        > "$XDG_CONFIG_HOME/autostart/$1.desktop"
}

# What the desktop starts at login. It skips programs that are not installed.
login_commands() {
    local line
    sed -n 's/^Exec=//p' /etc/xdg/autostart/nimfx-autostart.desktop \
            "$XDG_CONFIG_HOME"/autostart/*.desktop 2> /dev/null |
        while read -r line; do
            if command -v "${line%% *}" > /dev/null; then echo "$line"; fi
        done
}

# login_variables SESSION_TYPE: what a program sees after a login. In a Wayland
# session, systemd reads environment.d before the login shell runs. In an X11
# session, most display managers read .xprofile after it, and then the scripts of
# Debian and Fedora run. SDDM and LightDM on openSUSE use a script of openSUSE
# before the login shell, and do not read .xprofile.
#
# The script of Fedora changes a setting. In the default backend, that would start
# a dconf service that keeps the home directory of this case for the next one.
login_variables() {
    # shellcheck disable=SC2016
    env -i HOME="$HOME" USER=tester SHELL=/bin/bash PATH=/usr/bin:/bin LANG=C.UTF-8 \
        DBUS_SESSION_BUS_ADDRESS="$DBUS_SESSION_BUS_ADDRESS" \
        GSETTINGS_BACKEND="$GSETTINGS_BACKEND" DISTRIBUTION="$ID" \
        XDG_SESSION_TYPE="$1" XDG_CURRENT_DESKTOP=KDE bash -c '
            set -a
            if [ -r /etc/environment ]; then . /etc/environment; fi
            case $XDG_SESSION_TYPE-$DISTRIBUTION in
            wayland-*)
                eval "$(/usr/lib/systemd/user-environment-generators/30-systemd-environment-d-generator)"
                ;;
            x11-opensuse*)
                WINDOWMANAGER=true
                . /etc/X11/xinit/xinitrc.common >&2
                ;;
            esac
            exec bash -l -c '\''
                case $XDG_SESSION_TYPE-$DISTRIBUTION in
                wayland-* | x11-opensuse*) ;;
                *)
                    . "$HOME/.xprofile"
                    for script in /etc/X11/Xsession.d/70im-config_launch \
                            /etc/X11/xinit/xinitrc.d/50-xinput.sh; do
                        if [ -r "$script" ]; then . "$script" >&2; fi
                    done
                    ;;
                esac
                env'\''' 2>> "$results/login.log" |
        grep -E '^(GTK_IM_MODULE|QT_IM_MODULE|XMODIFIERS|INPUT_METHOD)=' | sort
}
selects_nimfx=$'GTK_IM_MODULE=nimfx\nQT_IM_MODULE=nimfx\nXMODIFIERS=@im=nimfx'

# run_in_session DESKTOP SESSION_TYPE COMMAND...: in a terminal window of a session
# that started with the present files.
run_in_session() {
    local desktop=$1 type=$2 variables options=()
    shift 2
    if [[ $type == x11 ]]; then options=(-u WAYLAND_DISPLAY); fi
    mapfile -t variables < <(login_variables "$type")
    env "${options[@]}" "${variables[@]}" XDG_CURRENT_DESKTOP="$desktop" \
        XDG_SESSION_TYPE="$type" DISPLAY="${DISPLAY:-:0}" "$@"
}

# A logout ends the daemon that nimfx-doctor started.
stop_daemon() {
    local pid
    pid=$(head -n 1 "$XDG_RUNTIME_DIR/nimfx/lock.pid" 2> /dev/null)
    if [[ -n $pid && $(cat "/proc/$pid/comm" 2> /dev/null) == nimfx ]]; then
        kill "$pid"
        wait_for 5 is_gone "$pid" || fail 'the daemon does not end'
    fi
}

# Deletes the lines that nimfx-doctor names, as the guide says.
remove_old_settings() {
    local file='' line
    while IFS= read -r line; do
        if [[ $line =~ ^\[problem\]\ (.*)\ still\ selects\ another\ input\ method\.$ ]]; then
            file=${BASH_REMATCH[1]/#\~/$HOME}
        elif [[ $line =~ ^\ +Line\ ([0-9]+):\  ]]; then
            # Keep the line, so that the other line numbers stay right.
            sed -i "${BASH_REMATCH[1]}s/.*//" "$file"
        fi
    done < "$1"
}

# open_settings DESKTOP SESSION_TYPE
open_settings() {
    # shellcheck disable=SC2016
    run_in_session "$1" "$2" bash -c 'echo $$ > "$0"; exec nimfx-settings' "$session/settings.pid" \
        >> "$results/settings.log" 2>&1 &
    wait_for 5 test -s "$session/settings.pid"
    settings_pid=$(cat "$session/settings.pid")
    pids+=("$settings_pid")
}

close_settings() {
    kill "$settings_pid" 2> /dev/null
    wait_for 5 is_gone "$settings_pid" || fail 'nimfx-settings does not end'
    rm "$session/settings.pid"
}

# press_until KEYS COMMAND...: the window appears a while after the program starts.
press_until() {
    local keys=$1
    shift
    for _ in {1..20}; do
        "$keys"
        if wait_for 1 "$@"; then return 0; fi
    done
    return 1
}
press_down() { inject tap $KEY_DOWN; }
press_fix_all() {
    inject down $KEY_LEFTALT
    inject tap $KEY_F
    inject up $KEY_LEFTALT
}

# fix_in_settings NAME DESKTOP SESSION_TYPE: presses "Fix All" on the page Status.
fix_in_settings() {
    local entry=$XDG_CONFIG_HOME/autostart/$1.desktop
    open_settings "$2" "$3"
    # Turning off the other input method is the last change.
    if press_until press_fix_all test -e "$entry.bak"; then
        pass "$1: Fix All in nimfx-settings sets up the account"
    else
        fail "$1: Fix All in nimfx-settings does nothing"
    fi
    close_settings
    if run_in_session "$2" "$3" nimfx-doctor | tee "$4" | grep -c 'nimfx-doctor --fix' > /dev/null; then
        fail "$1: Fix All in nimfx-settings leaves something that nimfx-doctor can fix"
    fi
}

# check_login NAME DESKTOP SESSION_TYPE [settings]: sets up the desktop next to the old
# settings of NAME, with the command or with nimfx-settings.
check_login() {
    local type variables commands log=$results/$1-doctor.log
    leave_old_settings "$1"
    if [[ $1 == nimf ]]; then
        rm "$XDG_CONFIG_HOME/environment.d/nimf.conf"
        ln -s /etc/input.d/nimf.conf "$XDG_CONFIG_HOME/environment.d/50-input.conf"
        # shellcheck disable=SC2016
        echo 'export $(/usr/lib/systemd/user-environment-generators/30-systemd-environment-d-generator)' \
            >> "$HOME/.xprofile"
        # im-config does not change a file that it did not write.
        if command -v im-config > /dev/null; then echo 'run_im nimf' > "$HOME/.xinputrc"; fi
    fi
    if [[ $(login_variables wayland) != *"XMODIFIERS=@im=$1" ]]; then
        fail "$1: the old settings do not select $1, so this test proves nothing"
    fi

    # Rime deploys its dictionaries on the first run, which is slow.
    gsettings set org.nimfx.engines.nimfx-rime active-engine false
    if [[ ${4:-} == settings ]]; then
        fix_in_settings "$1" "$2" "$3" "$log"
    else
        run_in_session "$2" "$3" bash -c "$(guide_commands 'nimfx-doctor --fix')" > "$log"
    fi
    remove_old_settings "$log"
    stop_daemon

    for type in wayland x11; do
        variables=$(login_variables "$type")
        if [[ $variables == "$selects_nimfx" ]]; then
            pass "$1: a new $type session selects nimfx"
        else
            fail "$1: a new $type session has: ${variables//$'\n'/ }"
        fi
    done
    commands=$(login_commands)
    if [[ $commands == 'nimfx --no-daemon' ]]; then
        pass "$1: only nimfx starts at login"
    else
        fail "$1: not only nimfx starts at login: ${commands//$'\n'/, }"
    fi
}

# check_ready NAME DESKTOP SESSION_TYPE: step 3 of the guide
check_ready() {
    local report
    if report=$(run_in_session "$2" "$3" nimfx-doctor) &&
       [[ $(tail -n 1 <<< "$report") == 'Nimfx is ready.' ]]; then
        pass "$1: nimfx-doctor finds no problem after the login"
    else
        fail "$1: nimfx-doctor finds problems after the login: ${report//$'\n'/ }"
    fi
    echo "$report" >> "$results/$1-doctor.log"
}

setting_is() { [[ $(gsettings get org.nimfx setup-environment-variables) == "$1" ]]; }
is_selected() { [[ $(readlink "$XDG_CONFIG_HOME/environment.d/50-input.conf") == /etc/input.d/nimfx.conf ]]; }
is_not_selected() { ! is_selected; }

# The program reacts in the same way when gsettings changes the setting and when the
# user clicks the switch. The switch is on the second page.
check_settings_switch() {
    gsettings set org.nimfx setup-environment-variables false
    open_settings GNOME wayland
    if press_until press_down setting_is true; then
        pass 'the switch in nimfx-settings shows that nimfx is selected'
    else
        fail 'the switch in nimfx-settings does not show that nimfx is selected'
    fi
    gsettings set org.nimfx setup-environment-variables false
    wait_for 5 is_not_selected || fail 'the switch in nimfx-settings does not undo the change'
    gsettings set org.nimfx setup-environment-variables true
    wait_for 5 is_selected || fail 'the switch in nimfx-settings does not select nimfx'
    close_settings
}

# check_rime NAME
check_rime() {
    if [[ $(cat "$XDG_CONFIG_HOME/nimfx/rime/default.custom.yaml") == "$1" ]]; then
        pass "$1: Nimfx has the Rime files"
    else
        fail "$1: the Rime files are not in ~/.config/nimfx/rime"
    fi
}

# Starts the daemon and a program with the variables of the new session.
start_typing() {
    local variables
    mapfile -t variables < <(login_variables wayland)
    start_daemon
    wait_for 20 nimfx_is_ready 'nimfx_wayland_start' || { fail 'the daemon did not start'; return 1; }
    start_probe nimfx-entry-probe "${variables[@]}" GDK_BACKEND=wayland ||
        { fail 'the window did not get the focus'; return 1; }
    sleep 0.5
}

stop_typing() {
    cp "$probe_log" "$results/$1.log"
    kill "$probe_pid" "$nimfx_pid" 2> /dev/null
    wait_for 5 is_gone "$probe_pid"
    wait_for 5 is_gone "$nimfx_pid"
}

# type_keys EXPECTED NAME KEY...: types the keys and a space.
type_keys() {
    local expected=$1 name=$2
    shift 2
    inject tap "$@" $KEY_SPACE
    expect_text "$expected" "$name"
}
press_shift_space() {
    inject down $KEY_LEFTSHIFT
    inject tap $KEY_SPACE
    inject up $KEY_LEFTSHIFT
}

# The keys for 한: "mfs" on Sebeolsik 390, "gks" on Dubeolsik
sebeolsik_han=("$KEY_M" "$KEY_F" "$KEY_S")
dubeolsik_han=("$KEY_G" "$KEY_K" "$KEY_S")

echo '-- packages'
for package in fcitx5 fcitx5-hangul fcitx5-mozc ibus-hangul; do
    if ! grep -qx "$package" /migration/installed-before; then
        fail "$package was not installed before, so this test proves nothing"
    elif is_installed "$package"; then
        fail "the guide does not remove $package"
    else
        pass "the guide removes $package"
    fi
done
for package in ibus nimfx; do
    if is_installed "$package"; then pass "$package stays installed"; else fail "$package is gone"; fi
done
# shellcheck disable=SC2016
if diff <(sed -n '/^```/,/^```/p' ../../../INSTALL.md) \
        <(sed -n '/^```/,/^```/p' ../../../INSTALL-ko.md) > "$results/languages.log"; then
    pass 'both languages of the guide have the same commands'
else
    fail 'INSTALL.md and INSTALL-ko.md have different commands'
fi

start_kwin wayland-migration 800 600 || { fail 'KWin did not start'; exit; }
start_injector || { fail 'the injector did not start'; exit; }

echo '-- from IBus, on GNOME'
use_home from-ibus
check_login ibus GNOME wayland settings
check_rime ibus
# The schema belongs to GNOME, but GTK brings it to most systems.
if sources=$(gsettings get org.gnome.desktop.input-sources sources 2> /dev/null); then
    if [[ $sources == "[('ibus', 'nimfx')]" ]]; then
        pass 'ibus: GNOME uses the IBus engine of nimfx'
    else
        fail "ibus: GNOME has the input sources $sources"
    fi
fi
if start_typing; then
    check_ready ibus GNOME wayland
    type_keys 'gks ' 'ibus: starts in English' "${dubeolsik_han[@]}"
    inject tap $KEY_HANGUL
    type_keys 'gks 한 ' 'ibus: keeps the Korean layout' "${sebeolsik_han[@]}"
    press_shift_space
    type_keys 'gks 한 gks ' 'ibus: Shift+Space switches to English' "${dubeolsik_han[@]}"
    press_shift_space
    type_keys 'gks 한 gks 한 ' 'ibus: Shift+Space switches back to Korean' "${sebeolsik_han[@]}"
    stop_typing ibus
fi
check_settings_switch

echo '-- from Nimf, on XFCE'
use_home from-nimf
# No distribution has Nimf, but it can still be there.
mkdir "$session/bin"
ln -s /bin/true "$session/bin/nimf"
export PATH=$PATH:$session/bin
export GSETTINGS_BACKEND=dconf
dconf write /org/nimf/engines/default-engine "'nimf-libhangul'"
dconf write /org/nimf/engines/nimf-libhangul/get-method-infos "'39'"
mkdir -p "$XDG_CONFIG_HOME/nimf/rime"
echo nimf > "$XDG_CONFIG_HOME/nimf/rime/default.custom.yaml"
follow 'dconf dump /org/nimf/'
check_login nimf XFCE x11
check_rime nimf
if start_typing; then
    check_ready nimf XFCE x11
    type_keys '한 ' 'nimf: keeps the default language and the Korean layout' "${sebeolsik_han[@]}"
    stop_typing nimf
fi
export GSETTINGS_BACKEND=keyfile

echo '-- from Fcitx5, on KDE'
use_home from-fcitx5
stop_session
# KWin started Fcitx5 before.
# shellcheck disable=SC2016
printf '%s\n' '[Wayland]' 'InputMethod[$e]=/usr/share/applications/org.fcitx.Fcitx5.desktop' \
    > "$XDG_CONFIG_HOME/kwinrc"
check_login fcitx5 KDE wayland
check_rime fcitx5
# The next login. The program ignores the variables.
if ! start_kwin wayland-migration-kde 800 600 || ! start_injector; then
    fail 'KWin did not start'
elif ! wait_for 20 test -S "$XDG_RUNTIME_DIR/nimfx/socket"; then
    fail 'fcitx5: KWin does not start nimfx'
elif ! start_probe nimfx-entry-probe GTK_IM_MODULE=wayland GDK_BACKEND=wayland; then
    fail 'the window did not get the focus'
else
    sleep 1
    check_ready fcitx5 KDE wayland
    inject tap $KEY_HANGUL
    type_keys '한 ' 'fcitx5: KWin passes the input to nimfx' "${dubeolsik_han[@]}"
fi

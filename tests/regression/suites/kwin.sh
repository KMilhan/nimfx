#!/bin/bash
# Real KWin sessions, since KWin starts its input method itself.
#
# KWin offers input-method-v1 only to the program that it starts (Virtual
# Keyboard in System Settings). A daemon from XDG autostart gets no input-method
# protocol, so clients reach it through the toolkit modules.
set -uo pipefail
cd "$(dirname "$0")" || exit 1
# shellcheck source=tests/regression/suites/lib.sh
source ./lib.sh
# shellcheck source=tests/regression/suites/kwin-session.sh
source ./kwin-session.sh
# shellcheck source=tests/regression/suites/wayland-cases.sh
source ./wayland-cases.sh
kwin_wayland --version

echo '-- started by KWin (input-method-v1)'
cat > "$session/input-method" <<EOF
#!/bin/bash
echo \$\$ > '$session/nimfx.pid'
exec nimfx --debug --no-daemon > '$results/nimfx.log' 2>&1
EOF
chmod +x "$session/input-method"
configure_nimfx
start_kwin wayland-nimfx-v1 "$OUTPUT_WIDTH" "$OUTPUT_HEIGHT" \
    --inputmethod "$session/input-method" || { fail 'KWin did not start'; exit; }
start_injector || { fail 'the injector did not start'; exit; }
if ! wait_for 20 nimfx_is_ready 'global: zwp_input_method_v1'; then
    fail 'KWin did not start the daemon, or it got no input-method-v1'
    exit
fi
nimfx_pid=$(cat "$session/nimfx.pid")
# It has to end before KWin. Otherwise it leaves its socket behind, and the next
# session takes that for a running daemon.
pids+=("$nimfx_pid")
start_probe nimfx-entry-probe GTK_IM_MODULE=wayland GDK_BACKEND=wayland ||
    { fail 'the probe window did not get the focus'; exit; }
if wait_for 5 grep -q 'input_method_keyboard_keymap' "$results/nimfx.log"; then
    pass 'uses input-method-v1'
else
    fail 'the daemon did not grab the keyboard through input-method-v1'
fi
sleep 0.5
run_wayland_cases untold "${below_cursor[@]}"
case_daemon_ends
stop_session

echo '-- started by the desktop session (toolkit module)'
start_kwin wayland-nimfx-im "$OUTPUT_WIDTH" "$OUTPUT_HEIGHT" ||
    { fail 'KWin did not start again'; exit; }
start_injector || { fail 'the injector did not start again'; exit; }
start_nimfx
wait_for 20 nimfx_is_ready 'nimfx_wayland_start' ||
    { fail 'the daemon does not run without an input-method protocol'; exit; }
start_probe nimfx-entry-probe GTK_IM_MODULE=nimfx GDK_BACKEND=wayland ||
    { fail 'the probe window did not get the focus again'; exit; }
sleep 0.5
case_composition
case_release_after_focus_change
if kill -0 "$nimfx_pid" 2>/dev/null; then
    pass 'the daemon survives without an input-method protocol'
else
    fail 'the daemon died without an input-method protocol'
fi

# doctor [OPTION]: nimfx-doctor in a terminal of this desktop session
doctor() {
    env XDG_CURRENT_DESKTOP=KDE XDG_SESSION_TYPE=wayland GTK_IM_MODULE=wayland \
        QT_IM_MODULE=wayland XMODIFIERS=@im=nimfx nimfx-doctor "$@" | tee -a "$results/doctor.log"
}

echo '-- selected in KDE while the daemon runs'
if [[ $(doctor) == *'[problem] KWin does not pass input to Nimfx'* ]]; then
    pass 'nimfx-doctor finds that KWin passes no input'
else
    fail 'nimfx-doctor does not find that KWin passes no input'
fi
clear_entry || fail 'cannot clear the entry'
inject tap $KEY_G $KEY_K
doctor --fix > /dev/null
# The settings page of KDE lists the entries with this key.
kreadconfig=$(command -v kreadconfig6 || command -v kreadconfig5)
entry=$("$kreadconfig" --file kwinrc --group Wayland --key InputMethod)
if grep -qx 'X-KDE-Wayland-VirtualKeyboard=true' "$entry"; then
    pass 'KDE has an entry for nimfx'
else
    fail "KDE has no entry for nimfx: '$entry'"
fi
if [[ $kreadconfig == *6 ]]; then
    if wait_for 10 is_gone "$nimfx_pid" && wait_for 10 test -S "$XDG_RUNTIME_DIR/nimfx/socket"; then
        pass 'the daemon of KWin replaces the one that ran'
    else
        fail 'the daemon of KWin does not replace the one that ran'
    fi
    expect_text '하' 'the text that was being composed stays'
    kill "$probe_pid"
    wait_for 5 is_gone "$probe_pid"
else
    # The tool of Plasma 5 cannot tell KWin about the change.
    if [[ $(doctor) == *'Log out and log in again.'* ]]; then
        pass 'nimfx-doctor asks for a new login'
    else
        fail 'nimfx-doctor does not ask for a new login'
    fi
    stop_session
    start_kwin wayland-nimfx-login "$OUTPUT_WIDTH" "$OUTPUT_HEIGHT" ||
        { fail 'KWin did not start a third time'; exit; }
    start_injector || { fail 'the injector did not start a third time'; exit; }
    wait_for 10 test -S "$XDG_RUNTIME_DIR/nimfx/socket" || fail 'KWin does not start the daemon'
fi
start_probe nimfx-entry-probe GTK_IM_MODULE=wayland GDK_BACKEND=wayland ||
    { fail 'the probe window did not get the focus a third time'; exit; }
sleep 1
inject tap $KEY_G $KEY_K $KEY_S $KEY_SPACE
expect_text '한 ' 'KWin passes the input to nimfx'
if [[ $(doctor) == *'[ok] KWin passes input to Nimfx'* ]]; then
    pass 'nimfx-doctor finds that KWin passes the input'
else
    fail 'nimfx-doctor does not find that KWin passes the input'
fi

nimfx --no-daemon > "$results/second.log" 2>&1
status=$?
if ((status == 0)) && kill -0 "$(head -n 1 "$XDG_RUNTIME_DIR/nimfx/lock.pid")"; then
    pass 'a daemon that the desktop session starts later leaves it alone'
else
    fail "a second daemon ends with status $status: $(tail -n 1 "$results/second.log")"
fi

# KWin starts its input method again after a crash.
nimfx_pid=$(head -n 1 "$XDG_RUNTIME_DIR/nimfx/lock.pid")
kill -KILL "$kwin_pid"
if wait_for 10 is_gone "$nimfx_pid"; then
    pass 'the daemon ends together with its KWin'
else
    fail 'the daemon outlives its KWin, so that the next KWin cannot use its own'
fi

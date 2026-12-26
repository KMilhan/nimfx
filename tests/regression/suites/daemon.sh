#!/bin/bash
# The daemon without a session, and in a plain X11 session.
set -uo pipefail
cd "$(dirname "$0")" || exit 1
# shellcheck source=tests/regression/suites/lib.sh
source ./lib.sh

# stop_nimfx NAME
stop_nimfx() {
    local status=0
    kill -TERM "$nimfx_pid" 2>/dev/null
    wait "$nimfx_pid" || status=$?
    if ((status == 0)); then pass "$1: stops cleanly"; else fail "$1: exit status $status"; fi
    if grep -E 'CRITICAL|ERROR' "$results/nimfx.log"; then
        fail "$1: the daemon logged critical messages"
    fi
    cp "$results/nimfx.log" "$results/nimfx-$2.log"
}

is_running() { kill -0 "$nimfx_pid" 2>/dev/null; }

# A user unit or a login shell may start the daemon before any display exists.
start_nimfx
sleep 2
if is_running && nimfx_is_ready 'nimfx_server_start'; then
    pass 'headless: keeps running and serves its socket'
    stop_nimfx headless headless
else
    wait "$nimfx_pid"
    fail "headless: the daemon died with status $?"
fi

command -v Xvfb > /dev/null || { fail 'Xvfb is not installed'; exit; }
start_xvfb || { fail 'Xvfb did not start'; exit; }
start_nimfx
xim_is_registered() { [[ $(xprop -root XIM_SERVERS 2>/dev/null) == *@server=nimfx* ]]; }
if wait_for 20 xim_is_registered; then
    pass 'X11: registers its XIM server'
else
    fail "X11: no XIM server: $(xprop -root XIM_SERVERS 2>&1)"
fi
sleep 1
if is_running; then
    pass 'X11: keeps running without a tray'
    stop_nimfx X11 x11
else
    wait "$nimfx_pid"
    fail "X11: the daemon died with status $?"
fi

# A compositor passes its connection to the daemon that it starts. This one stands
# for a compositor that says nothing.
start_as_compositor() {
    WAYLAND_SOCKET=5 nimfx --no-daemon 5< <(sleep 60) > "$results/$1.log" 2>&1 &
    compositor_nimfx_pid=$!
    pids+=("$compositor_nimfx_pid")
}
lock=$XDG_RUNTIME_DIR/nimfx/lock.pid
names_itself() { [[ $(head -n 1 "$lock" 2>/dev/null) == "$1" ]]; }
start_nimfx
wait_for 20 names_itself "$nimfx_pid" || fail 'the daemon did not start again'
cp "$lock" "$session/lock"

# Between getting the lock and writing the file, the file is about the daemon before.
echo 1 > "$lock"
start_as_compositor second
sleep 1
if is_running; then
    pass 'a compositor waits until it knows which daemon runs'
else
    fail 'a compositor ends a daemon that it does not know'
fi
cp "$session/lock" "$lock"
if wait_for 5 is_gone "$nimfx_pid" && wait_for 5 names_itself "$compositor_nimfx_pid"; then
    pass 'the daemon of a compositor replaces the one that runs'
else
    fail 'the daemon of a compositor does not replace the one that runs'
fi

first=$compositor_nimfx_pid
start_as_compositor third
if wait_for 10 is_gone "$compositor_nimfx_pid" && kill -0 "$first" && names_itself "$first"; then
    pass 'it leaves the daemon of another compositor alone'
else
    fail 'it replaces the daemon of another compositor'
fi

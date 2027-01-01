#!/bin/bash
set -euo pipefail
mode=$1
export NIMFX_TEST_STATE=/results/shutdown-$mode.state
gsettings set org.nimfx setup-environment-variables false
gsettings set org.nimfx.engines.nimfx-mozc active-engine false
gsettings set org.nimfx.engines.nimfx-rime active-engine false
gsettings set org.nimfx.engines.nimfx-libhangul active-engine false
gsettings set org.nimfx.engines default-engine nimfx-system-keyboard
nimfx --no-daemon --debug > "/results/shutdown-$mode.log" 2>&1 &
nimfx_pid=$!
app_pid=
# Called by the EXIT trap.
# shellcheck disable=SC2329
cleanup() {
    kill "$nimfx_pid" ${app_pid:+"$app_pid"} 2>/dev/null || true
}
trap cleanup EXIT
wait_for_exit() {
    local pid=$1 name=$2 i
    for ((i=0; i<30; i++)); do
        kill -0 "$pid" 2>/dev/null || break
        sleep 0.1
    done
    if kill -0 "$pid" 2>/dev/null; then
        echo "FAIL shutdown $mode: $name did not exit" >&2
        kill -KILL "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
        return 1
    fi
    wait "$pid"
}

for ((i=0; i<100; i++)); do
    [[ -S $XDG_RUNTIME_DIR/nimfx/socket ]] && break
    sleep 0.1
done
test -S "$XDG_RUNTIME_DIR/nimfx/socket"
# The socket exists before main() installs its graceful SIGTERM handler.
ready=false
for ((i=0; i<100; i++)); do
    signal_mask=$(awk '/^SigCgt:/ {print $2}' "/proc/$nimfx_pid/status")
    if ((16#$signal_mask & (1 << 14))); then
        ready=true
        break
    fi
    sleep 0.1
done
"$ready"
if [[ $mode != no-client ]]; then
    nimfx-gtk3-probe > "/results/shutdown-$mode-app.log" 2>&1 &
    app_pid=$!
    window=$(timeout 15 xdotool search --sync --onlyvisible --pid "$app_pid" --name 'Nimfx Mozc probe' | head -n1)
    timeout 15 xdotool windowactivate --sync "$window"
    for ((i=0; i<100; i++)); do
        if [[ -f $NIMFX_TEST_STATE ]] && [[ $(sed -n '3p' "$NIMFX_TEST_STATE") == 1 ]]; then break; fi
        sleep 0.1
    done
    test "$(sed -n '3p' "$NIMFX_TEST_STATE")" = 1
    if [[ $mode == client-first ]]; then
        kill -USR1 "$app_pid"
        wait_for_exit "$app_pid" client
        app_pid=
    fi
fi
kill "$nimfx_pid"
wait_for_exit "$nimfx_pid" server
echo "PASS shutdown $mode without Mozc"

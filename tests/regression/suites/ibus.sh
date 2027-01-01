#!/bin/bash
# The IBus engine with a daemon that starts late or restarts. GNOME Shell sends
# the keys of some Wayland programs only to IBus. At login it gives the engine 4
# seconds to start, then selects a plain keyboard and does not try again.
set -uo pipefail
cd "$(dirname "$0")" || exit 1
# shellcheck source=tests/regression/suites/lib.sh
source ./lib.sh

for program in ibus-daemon nimfx-ibus-probe nimfx-tray-probe; do
    command -v "$program" > /dev/null || { fail "$program is not installed"; exit; }
done
# Well below the limit of GNOME, so that a pass does not depend on timing.
engine_limit_ms=2000

# The engine starts the daemon by name. This one only records the request, as a
# daemon that waits for the display does not listen yet either.
mkdir "$session/bin"
cat > "$session/bin/nimfx" << EOF
#!/bin/sh
touch "$session/daemon-requested"
EOF
chmod +x "$session/bin/nimfx"

PATH=$session/bin:$PATH ibus-daemon --panel disable --config disable \
    > "$results/ibus-daemon.log" 2>&1 &
pids+=("$!")
probe_log=$results/probe.log
start_commands "$probe_log" nimfx-ibus-probe || { fail 'cannot connect to ibus-daemon'; exit; }

tray_icon() { nimfx-tray-probe icon 2>&1; }
shows() { [[ $(tray_icon) == "$1" ]]; }
ends_with() { [[ $(last_text) == *"$1" ]]; }
shows_hangul() { shows nimfx-libhangul; }

# check_composition NAME TEXT: types without a focus change since the last start.
check_composition() {
    if wait_for 10 shows_hangul; then
        pass "$1: the tray shows the language"
    else
        fail "$1: the tray shows $(tray_icon)"
    fi
    mark
    inject tap $KEY_G $KEY_K $KEY_S
    if wait_for 5 logged 'preedit 한'; then pass "$1: shows the preedit"; else fail "$1: no preedit"; fi
    inject tap $KEY_SPACE
    expect_text "$2" "$1: composes"
}

if inject engine nimfx $engine_limit_ms; then
    pass 'no daemon: the engine starts in time'
else
    fail "no daemon: $(grep '^engine nimfx' "$probe_log")"
    # The rest needs the engine, however long it takes.
    wait_for 10 inject engine nimfx 10000 || { fail 'the engine does not start'; exit; }
fi
if [[ -e $session/daemon-requested ]]; then
    pass 'no daemon: the engine asks for one'
else
    fail 'no daemon: the engine does not ask for one'
fi
inject focus || { fail 'no input context'; exit; }
inject tap $KEY_G
if logged 'key g unhandled'; then
    pass 'no daemon: keys reach the program'
else
    fail 'no daemon: keys are lost'
fi

start_nimfx
check_composition 'late daemon' '한 '

inject purpose 8 # IBUS_INPUT_PURPOSE_PASSWORD
if wait_for 5 shows nimfx-system-keyboard; then
    pass 'password field: the tray shows the system keyboard'
else
    fail "password field: the tray shows $(tray_icon)"
fi
mark
inject tap $KEY_G
if logged 'key g unhandled'; then
    pass 'password field: keys reach the program'
else
    fail 'password field: the engine takes the keys'
fi

# The new daemon learns about the password field too.
kill -TERM "$nimfx_pid"
wait "$nimfx_pid" 2> /dev/null
start_nimfx
if wait_for 10 shows nimfx-system-keyboard; then
    pass 'restarted daemon: the tray shows the system keyboard'
else
    fail "restarted daemon: the tray shows $(tray_icon)"
fi
inject purpose 0
check_composition 'restarted daemon' '한 한 '

# A program that starts after the engine. The Hanja key converts the character before
# its cursor.
inject focus || fail 'cannot create another input context'
if wait_for 5 inject surrounding 대한; then
    pass 'another program: the engine asks for the text around the cursor'
else
    fail 'another program: the engine does not ask for the text around the cursor'
fi
mark
inject tap $KEY_HANJA $KEY_1
if wait_for 5 logged 'delete -1 1' && [[ $(last_text) == *韓 ]]; then
    pass 'another program: the first Hanja key converts the character'
else
    fail "another program: the first Hanja key does nothing: $(since_mark | tr '\n' ',')"
fi

mark
inject tap $KEY_G $KEY_K
inject reset
if wait_for 5 ends_with 하 && wait_for 5 logged 'preedit '; then
    pass 'a reset keeps the syllable'
else
    fail "a reset loses the syllable: $(since_mark | tr '\n' ',')"
fi

if inject hold-switch && wait_for 5 shows nimfx-system-keyboard; then
    pass 'held Shift+Space switches once and consumes the repeats'
else
    fail "$(grep '^held ' "$probe_log" | tail -n 1), icon $(tray_icon)"
fi
if inject hold-switch && wait_for 5 shows_hangul; then
    pass 'a new Shift+Space switches back'
else
    fail "second shortcut: $(grep '^held ' "$probe_log" | tail -n 1), icon $(tray_icon)"
fi

# A second nimfx-ibus instance must fail cleanly with status 1 when the name is taken.
ibus_bin=$(sed -n 's|.*<exec>\(.*\)</exec>.*|\1|p' /usr/share/ibus/component/nimfx.xml 2>/dev/null || true)
if [[ -x $ibus_bin ]]; then
    dup_status=0
    timeout 5 "$ibus_bin" --ibus > "$results/ibus-dup.log" 2>&1 || dup_status=$?
    if [[ $dup_status -eq 1 ]]; then
        pass 'a duplicate nimfx-ibus exits cleanly with status 1'
    else
        fail "duplicate nimfx-ibus exited with status $dup_status"
    fi
fi

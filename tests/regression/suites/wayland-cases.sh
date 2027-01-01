# shellcheck shell=bash
# Cases shared by the suites that run a compositor. They need a running daemon, an
# entry probe and an injector.
#
# The probe window covers the output, with the entry along its top edge.

OUTPUT_WIDTH=800
OUTPUT_HEIGHT=600

case_composition() {
    mark
    inject tap $KEY_G $KEY_K $KEY_S
    if wait_for 5 logged 'preedit 한'; then
        pass 'shows the composed syllable as preedit'
    else
        fail "no preedit for a composed syllable: $(since_mark | tr '\n' ',')"
    fi
    inject tap $KEY_SPACE
    expect_text '한 ' 'commits the syllable'
}

# The key press that empties the preedit is consumed, so only a repeat by the
# daemon can delete the committed text.
case_repeat() {
    local committed
    clear_entry || fail 'cannot clear the entry'
    mark
    inject down $KEY_Z
    sleep 1.6
    inject up $KEY_Z
    inject tap $KEY_SPACE
    sleep 0.5
    committed=$(last_text)
    if [[ $committed =~ ^ㅋㅋㅋ+\ $ ]]; then
        pass "repeats a held key: $committed"
    else
        fail "a held key does not repeat: '$committed'"
    fi

    sleep 0.6
    if text_is "$committed"; then
        pass 'stops repeating on release'
    else
        fail "still repeats after the release: '$(last_text)'"
    fi

    inject tap $KEY_G $KEY_K
    inject down $KEY_BACKSPACE
    if wait_for 5 text_is ''; then
        pass 'held Backspace goes on from the preedit to the text'
    else
        fail "held Backspace stops at the preedit: '$(last_text)'"
    fi
    inject up $KEY_BACKSPACE
}

# case_click_while_composing PREFIX told|untold
#
# A client tells its compositor that a click changed the text. sway passes this
# on, so the daemon commits at once. KWin does not pass it on through
# input-method-v1, so the composition just goes on at the new position.
case_click_while_composing() {
    clear_entry || fail 'cannot clear the entry'
    inject tap $KEY_G $KEY_K $KEY_SPACE
    wait_for 5 text_is '하 ' || fail "setup: '$(last_text)'"
    mark
    inject tap $KEY_G $KEY_K $KEY_S
    wait_for 5 logged 'preedit 한' || fail 'setup: no preedit'
    # On the first character, which moves the cursor. The client decides
    # whether the syllable lands at the old or at the new position.
    inject click 12 17 "$OUTPUT_WIDTH" "$OUTPUT_HEIGHT"
    if [[ $2 == untold ]]; then
        sleep 0.3
        inject tap $KEY_SPACE
    fi
    if wait_for 5 both_syllables_committed; then
        pass "${1}keeps the syllable when a click moves the cursor: $(last_text)"
    else
        fail "${1}a click loses the syllable: '$(last_text)'"
    fi
    if wait_for 2 preedit_is_clear; then
        pass "${1}clears the preedit after the click"
    else
        fail "${1}stale preedit after the click: $(since_mark | grep '^preedit' | tail -n 1)"
    fi
}
both_syllables_committed() { [[ $(last_text) == *한* && $(last_text) == *하* ]]; }
preedit_is_clear() { [[ $(since_mark | grep '^preedit' | tail -n 1) == 'preedit ' ]]; }

# case_committed_text PREFIX: the Hanja key converts the character before the cursor
case_committed_text() {
    clear_entry || fail 'cannot clear the entry'
    # The End key commits the syllable and leaves the cursor behind it.
    inject tap $KEY_G $KEY_K $KEY_S $KEY_END
    wait_for 5 text_is '한' || fail "${1}setup: '$(last_text)'"
    # The program has to tell the new text first.
    sleep 0.3
    inject tap $KEY_HANJA $KEY_1
    if wait_for 5 hanja_follows ''; then
        pass "${1}the Hanja key converts committed text: ${character}"
    else
        fail "${1}the Hanja key does not convert committed text: '$(last_text)'"
    fi
}

popup_logged() {
    tail -n "+$1" "$results/nimfx.log" | grep -F "$2" > /dev/null
}

popup_key() {
    local start
    start=$(wc -l < "$results/nimfx.log")
    inject tap "$1" && wait_for 5 popup_logged "$((start + 1))" "$2"
}

# Click across a GTK redraw. KWin and the input module send the button and
# key events over different connections.
hold_candidate() {
    local key=$1 message=$2 start status=1
    shift 2
    start=$(wc -l < "$results/nimfx.log")
    if inject press "$@" &&
            wait_for 5 popup_logged "$((start + 1))" 'on_row_pressed: row ' &&
            popup_key "$key" "$message"; then
        status=0
    fi
    inject release || status=1
    return "$status"
}

# case_candidates PREFIX PLACE X Y [turn-page]: the list of Hanja has to open here and
# leave the focus alone. It has candidates_delay seconds for this.
below_cursor=('below the cursor' 340 60)
bottom_of_screen=('at the bottom of the screen' 400 500)
candidates_delay=1
case_candidates() {
    local before='' keys=()
    if ! compositor_draws; then
        echo "SKIP $suite: ${1}a click on a candidate, because this KWin has no graphics device"
        return
    fi
    clear_entry || fail 'cannot clear the entry'
    # Moves the cursor away from the corner of the output.
    for ((i = 0; i < 20; i++)); do
        keys+=("$KEY_K")
        before+=ㅏ
    done
    before+=' '
    inject tap "${keys[@]}" $KEY_SPACE
    wait_for 5 text_is "$before" || fail "${1}setup: '$(last_text)'"
    inject tap $KEY_G $KEY_K $KEY_S $KEY_HANJA
    sleep "$candidates_delay"
    if [[ ${5:-} == turn-page ]]; then
        if ! hold_candidate "$KEY_PAGEDOWN" 'nimfx_popup_window_show: page 2' \
                "$3" "$4" "$OUTPUT_WIDTH" "$OUTPUT_HEIGHT"; then
            fail "${1}could not hold the candidate across Page Down"
            return
        fi
        sleep "$candidates_delay"
        if ! text_is "$before"; then
            fail "${1}the mouse release selected a candidate from another page: '$(last_text)'"
            return
        fi
        pass "${1}releasing the button on another page leaves the text alone"
        # Reopen the list under the stationary pointer.
        if ! hold_candidate "$KEY_HANJA" 'nimfx_popup_window_hide' ||
                ! popup_key "$KEY_HANJA" 'nimfx_popup_window_show: page 1'; then
            fail "${1}could not reopen the list under the pointer"
            return
        fi
        # The daemon has shown its window. Give KWin time to map it.
        sleep "$candidates_delay"
        # Moving just the highlight must leave the new click intact.
        if ! hold_candidate "$KEY_DOWN" 'nimfx_popup_window_show: page 1'; then
            fail "${1}could not hold the candidate across Down"
            return
        fi
    else
        inject click "$3" "$4" "$OUTPUT_WIDTH" "$OUTPUT_HEIGHT"
    fi
    if wait_for 5 hanja_follows "$before"; then
        pass "${1}a click $2 selects a candidate: ${character}"
    else
        fail "${1}no candidate $2: '$(last_text)', focus: $(grep '^focus' "$probe_log" | tail -n 1)"
    fi
    before=$(last_text)
    inject tap $KEY_G $KEY_K $KEY_S $KEY_SPACE
    expect_text "${before}한 " "${1}the program keeps the focus after the click"
}
# Without a drawn window, the program does not tell where its text cursor is.
compositor_draws() { ! grep -qs 'requires compositing' "$results/$WAYLAND_DISPLAY.log"; }
# hanja_follows TEXT
hanja_follows() {
    character=$(last_text)
    character=${character#"$1"}
    [[ ${#character} == 1 && $character != [가-힣] ]]
}

# Return moves the focus to a button while the key is down.
case_release_after_focus_change() {
    local presses
    clear_entry || fail 'cannot clear the entry'
    mark
    inject down $KEY_ENTER
    wait_for 5 logged 'focus button' || fail 'setup: Return does not reach the client'
    sleep 1.5
    inject up $KEY_ENTER
    if wait_for 5 logged 'up Return'; then
        pass 'the client gets the release after the text input is gone'
    else
        fail 'the client never gets the release'
    fi
    sleep 0.3
    presses=$(count_logged 'down Return')
    sleep 1
    if (($(count_logged 'down Return') == presses)); then
        pass 'the client does not repeat the released key'
    else
        fail "the client repeats a stuck key: $(count_logged 'down Return') presses"
    fi

    # Shift+Tab, back to the entry.
    inject down $KEY_LEFTSHIFT
    inject tap $KEY_TAB
    inject up $KEY_LEFTSHIFT
    wait_for 5 logged 'focus entry' || fail 'cannot focus the entry again'
    sleep 0.3
    inject tap $KEY_G $KEY_K $KEY_S $KEY_SPACE
    expect_text '한 ' 'composes again after the focus returns'
}

# The toolkit tells the compositor, which tells the daemon.
case_password_field() {
    kill "$probe_pid" 2>/dev/null
    wait "$probe_pid" 2>/dev/null
    if start_probe nimfx-entry-probe PROBE_PASSWORD=purpose \
        GTK_IM_MODULE=wayland GDK_BACKEND=wayland; then
        sleep 0.5
        case_password 'input method protocol'
    else
        fail 'the password window did not get the focus'
    fi
}

# The daemon does not run after this.
case_daemon_ends() {
    clear_entry || fail 'cannot clear the entry'
    mark
    inject tap $KEY_G $KEY_K $KEY_S
    wait_for 5 logged 'preedit 한' || fail 'setup: no preedit'
    kill "$nimfx_pid"
    expect_text '한' 'keeps the syllable when the daemon ends'
    wait_for 5 is_gone "$nimfx_pid" || fail 'the daemon does not end'
}

# run_wayland_cases told|untold PLACE X Y
run_wayland_cases() {
    case_composition
    case_repeat
    case_click_while_composing '' "$1"
    # Older versions take the number of bytes to delete for a number of characters.
    if pkg-config --atleast-version=4.9.2 gtk4; then
        case_committed_text ''
    else
        echo "NOTE $suite: no case for committed text, since this GTK deletes too much of it"
    fi
    case_candidates '' "${@:2}"
    case_release_after_focus_change
    case_password_field
    if kill -0 "$nimfx_pid" 2>/dev/null; then
        pass 'the daemon survives'
    else
        fail 'the daemon died'
    fi
    if grep -E 'CRITICAL|ERROR' "$results/nimfx.log" | grep -v rime; then
        fail 'the daemon logged critical messages'
    fi
}

#!/bin/bash
# Several programs at once, each with its own input context. Needs no display.
set -uo pipefail
cd "$(dirname "$0")" || exit 1
# shellcheck source=tests/regression/suites/lib.sh
source ./lib.sh

for program in python3 nimfx nimfx-im-probe nimfx-tray-probe; do
    command -v "$program" > /dev/null || { fail "$program is not installed"; exit; }
done
configure_nimfx
# NIMFX_CASES="hotkeys handlers" runs only these.
read -r -a cases <<< "${NIMFX_CASES:-}"
python3 clients.py "$results" "$session" "${cases[@]}" || failures=$((failures + $?))

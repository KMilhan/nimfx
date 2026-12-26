#!/bin/bash
# "make check" of the build tree, with this distribution's libraries.
set -uo pipefail
cd "$(dirname "$0")" || exit 1
# shellcheck source=tests/regression/suites/lib.sh
source ./lib.sh
build=${NIMFX_BUILD_TREE:-/src}
[[ -e $build/Makefile ]] || { fail "no build tree in $build"; exit; }
start_xvfb || { fail 'Xvfb did not start'; exit; }

unset GSETTINGS_BACKEND
if make -C "$build" check > "$results/make-check.log" 2>&1; then
    pass "$(grep -c '^PASS: ' "$results/make-check.log") unit test programs pass"
else
    fail "unit tests: $(grep -E '^(FAIL|ERROR): ' "$results/make-check.log" | tr '\n' ' ')"
    find "$build/" -name test-suite.log -exec grep -lE '^# (FAIL|ERROR): +[1-9]' {} + |
        while read -r log; do tail -n 40 "$log"; done
fi
# A test without its data or display does nothing.
skipped=$(grep '^SKIP: ' "$results/make-check.log" | cut -d ' ' -f 2 | tr '\n' ' ')
if [[ -z $skipped ]]; then pass 'no unit test is skipped'; else fail "skipped unit tests: $skipped"; fi

# On the system of a developer, that would be the daemon that they use.
if [[ -e $XDG_RUNTIME_DIR/nimfx ]]; then
    fail 'a unit test starts the installed daemon'
else
    pass 'no unit test uses the installed daemon'
fi

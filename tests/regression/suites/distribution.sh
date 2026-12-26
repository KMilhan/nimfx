#!/bin/bash
# Build from the release archive without access to files left in the checkout.
set -euo pipefail
cd "$(dirname "$0")"
# shellcheck source=tests/regression/suites/lib.sh
source ./lib.sh

build=${NIMFX_BUILD_TREE:-/src}
archive=$(basename "$session")
stage=$session/stage
lib=$stage/usr/lib

(
    make -C "$build" dist distdir="$archive"
    mv "$build/$archive.tar.gz" "$session/"
    cd "$session"
    tar -xzf "$archive.tar.gz"
    cd "$archive"
    ./configure --prefix=/usr --libdir=/usr/lib --with-im-config-data
    make -j4
    make -C libnimfx check TESTS=libnimfx.symbols
    make -C libnimfx-server check TESTS=libnimfx-server.symbols
    make DESTDIR="$stage" install
) > "$results/distribution.log" 2>&1
pass 'the release archive builds and installs with both symbol lists'

for library in libnimfx.so.2 libnimfx-server.so.1; do
    if readelf -d "$lib/$library" | grep -F '(SONAME)' | grep -F "[$library]"; then
        pass "the loader sees $library"
    else
        fail "missing or wrong SONAME for $library"
    fi
done

# An older client still needs the ABI 1 symlink and its target.
echo 'old client library' > "$lib/libnimfx.so.1.0.0"
ln -s libnimfx.so.1.0.0 "$lib/libnimfx.so.1"
make -C "$session/$archive/libnimfx" DESTDIR="$stage" uninstall >> "$results/distribution.log" 2>&1
if [[ -L $lib/libnimfx.so.1 ]] && grep -qx 'old client library' "$lib/libnimfx.so.1" &&
   [[ ! -L $lib/libnimfx.so ]] && ! compgen -G "$lib/libnimfx.so.2*" > /dev/null; then
    pass 'uninstall removes the current client library and keeps ABI 1'
else
    fail 'uninstall removed ABI 1 or left the current client library behind'
fi

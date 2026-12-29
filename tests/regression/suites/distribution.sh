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
    mkdir "$session/vpath"
    cd "$session/vpath"
    "../$archive/configure" --prefix=/usr --libdir=/usr/lib \
        --with-im-config-data --with-imsettings-data
    make -j4
    make -C libnimfx check TESTS=libnimfx.symbols
    make -C libnimfx-server check TESTS=libnimfx-server.symbols
    make DESTDIR="$stage" install
) > "$results/distribution.log" 2>&1
pass 'the release archive builds out-of-tree and installs with both symbol lists'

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
make -C "$session/vpath/libnimfx" DESTDIR="$stage" uninstall >> "$results/distribution.log" 2>&1
if [[ -L $lib/libnimfx.so.1 ]] && grep -qx 'old client library' "$lib/libnimfx.so.1" &&
   [[ ! -L $lib/libnimfx.so ]] && ! compgen -G "$lib/libnimfx.so.2*" > /dev/null; then
    pass 'uninstall removes the current client library and keeps ABI 1'
else
    fail 'uninstall removed ABI 1 or left the current client library behind'
fi

# Uninstalling icons into DESTDIR must leave the shared icon cache intact.
mkdir -p "$stage/usr/share/icons/hicolor"
echo 'shared cache' > "$stage/usr/share/icons/hicolor/icon-theme.cache"
make -C "$session/vpath/data/icons" DESTDIR="$stage" uninstall >> "$results/distribution.log" 2>&1
if grep -qx 'shared cache' "$stage/usr/share/icons/hicolor/icon-theme.cache"; then
    pass 'DESTDIR uninstall of data/icons preserves icon-theme.cache'
else
    fail 'DESTDIR uninstall of data/icons removed icon-theme.cache'
fi

# Verify configure options in lightweight out-of-tree dirs.
mkdir "$session/cfg-without"
(
    cd "$session/cfg-without"
    "../$archive/configure" --without-im-config-data --without-imsettings-data
) >> "$results/distribution.log" 2>&1
if grep -q '^WITH_IM_CONFIG_DATA_TRUE = #' "$session/cfg-without/data/Makefile" &&
   grep -q '^WITH_IMSETTINGS_DATA_TRUE = #' "$session/cfg-without/data/Makefile"; then
    pass '--without-im-config-data and --without-imsettings-data disable data installation'
else
    fail '--without-im-config-data or --without-imsettings-data remained enabled'
fi

custom_prefix=$session/custom
custom_stage=$session/stage-custom
mkdir "$session/cfg-custom"
(
    cd "$session/cfg-custom"
    "../$archive/configure" --prefix="$custom_prefix" \
        --with-im-config-data --with-imsettings-data
    make -C data DESTDIR="$custom_stage" install
) >> "$results/distribution.log" 2>&1
outside=$(find "$custom_stage" -type f ! -path "$custom_stage$custom_prefix/*" 2>/dev/null || true)
if grep -q '^sysconfdir = \${prefix}/etc$' "$session/cfg-custom/Makefile" && [[ -z $outside ]]; then
    pass 'custom --prefix installs data under prefix/etc'
else
    fail "custom --prefix leaked files outside prefix: $outside"
fi

mkdir "$session/cfg-nox11"
(
    cd "$session/cfg-nox11"
    "../$archive/configure" --disable-x11
) >> "$results/distribution.log" 2>&1
if grep -E '^SUBDIRS =.*\bindicator\b' "$session/cfg-nox11/modules/services/Makefile" > /dev/null &&
   ! grep -E '^SUBDIRS =.*\bxim\b' "$session/cfg-nox11/modules/services/Makefile" > /dev/null; then
    pass '--disable-x11 keeps indicator and omits xim'
else
    fail '--disable-x11 SUBDIRS mismatch in modules/services/Makefile'
fi

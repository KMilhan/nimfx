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

if [[ -s $stage/usr/share/im-config/data/23_nimfx.conf &&
      -s $stage/usr/share/im-config/data/23_nimfx.rc &&
      -s $stage/etc/X11/xinit/xinput.d/nimfx.conf ]]; then
    pass 'both optional input method configurations are installed when requested'
else
    fail 'im-config or imsettings files missing from the staged installation'
fi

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

without_stage=$session/stage-without
mkdir "$session/cfg-without"
(
    cd "$session/cfg-without"
    "../$archive/configure" --prefix=/usr --without-im-config-data --without-imsettings-data
    make -j4 -C data DESTDIR="$without_stage" install
) >> "$results/distribution.log" 2>&1
if [[ -s $without_stage/etc/input.d/nimfx.conf &&
      ! -e $without_stage/usr/share/im-config &&
      ! -e $without_stage/etc/X11/xinit/xinput.d/nimfx.conf ]]; then
    pass 'disabling both options keeps the common configuration only'
else
    fail 'unexpected configuration files with --without-im-config-data and --without-imsettings-data'
fi

custom_prefix=$session/custom
custom_stage=$session/stage-custom
mkdir "$session/cfg-custom"
(
    cd "$session/cfg-custom"
    "../$archive/configure" --prefix="$custom_prefix" \
        --without-im-config-data --with-imsettings-data
    make -j4 -C data DESTDIR="$custom_stage" install
) >> "$results/distribution.log" 2>&1
outside=$(find "$custom_stage" -type f ! -path "$custom_stage$custom_prefix/*")
custom_root=$custom_stage$custom_prefix
if [[ -z $outside && -s $custom_root/etc/input.d/nimfx.conf && ! -e $custom_root/share/im-config ]] &&
   grep -Fxq "XIM_PROGRAM=$custom_prefix/bin/nimfx" "$custom_root/etc/X11/xinit/xinput.d/nimfx.conf"; then
    pass 'imsettings alone uses the custom prefix for configuration and commands'
else
    fail "incorrect imsettings installation under custom prefix, files outside it: $outside"
fi

nox11_stage=$session/stage-nox11
mkdir "$session/cfg-nox11"
(
    cd "$session/cfg-nox11"
    "../$archive/configure" --prefix=/usr --disable-x11 --with-im-config-data --without-imsettings-data
    make -j4 -C data DESTDIR="$nox11_stage" install
    make -j4 -C libnimfx
    make -j4 -C libnimfx-server
    make -j4 -C modules/services
) >> "$results/distribution.log" 2>&1
if [[ -s $nox11_stage/usr/share/im-config/data/23_nimfx.conf &&
      -s $nox11_stage/usr/share/im-config/data/23_nimfx.rc &&
      ! -e $nox11_stage/etc/X11/xinit/xinput.d/nimfx.conf ]]; then
    pass 'im-config can be installed without imsettings'
else
    fail 'unexpected configuration files with --with-im-config-data and --without-imsettings-data'
fi

services=$session/cfg-nox11/modules/services
if [[ -s $services/indicator/.libs/libnimfx-indicator.so && ! -e $services/xim/.libs/libnimfx-xim.so ]]; then
    pass '--disable-x11 keeps indicator and omits xim'
else
    fail 'unexpected service modules with --disable-x11'
fi

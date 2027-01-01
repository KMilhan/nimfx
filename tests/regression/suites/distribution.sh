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
    GTK_QUERY_IMMODULES3="$(type -P false)" "../$archive/configure" \
        --prefix="$custom_prefix" --libdir="$custom_prefix/lib64" \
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

# A private installation must never install or unregister a system input module.
(
    cd "$session/cfg-custom"
    make -j4 -C libnimfx DESTDIR="$custom_stage" install
    make -j4 -C modules/clients/qt libqt5im-nimfx.la libqt6im-nimfx.la test-qt5-im test-qt6-im
    make -j4 -C modules/clients DESTDIR="$custom_stage" install
) >> "$results/distribution.log" 2>&1
pass 'Qt 5 and Qt 6 generate moc files for direct module and test builds'
outside=$(find "$custom_stage" ! -type d ! -path "$custom_root/*")
if [[ -z $outside ]]; then
    pass 'client modules stay inside the custom prefix'
else
    fail "installed outside the custom prefix: $outside"
fi
plugins=(im-nimfx-gtk3.so libim-nimfx-gtk4.so libqt{5,6}im-nimfx.so)
for plugin in "${plugins[@]}"; do
    if [[ -n $(find "$custom_root/lib64" -type f -name "$plugin" -print -quit) ]]; then
        pass "$plugin uses the custom library directory"
    else
        fail "$plugin missing from the custom library directory"
    fi
done
(
    cd "$session/cfg-custom"
    make update-gtk-im-cache
    make -C modules/clients DESTDIR="$custom_stage" uninstall
    make -C "$session/vpath" DESTDIR="$stage" GTK_QUERY_IMMODULES3=false update-gtk-im-cache
) >> "$results/distribution.log" 2>&1
pass 'private and staged installations leave the system input method cache alone'
for plugin in "${plugins[@]}"; do
    if [[ -n $(find "$custom_stage" -name "$plugin" -print -quit) ]]; then
        fail "$plugin left behind after uninstall"
    fi
done

nox11_stage=$session/stage-nox11
mkdir "$session/cfg-nox11"
(
    cd "$session/cfg-nox11"
    "../$archive/configure" --prefix=/usr --disable-x11 --enable-gtk3 \
        --with-im-config-data --without-imsettings-data
    make -j4 -C data DESTDIR="$nox11_stage" install
    make -j4 -C libnimfx
    make -j4 -C modules/clients/gtk all test-gtk3-context test-gtk4-context
    make -j4 -C libnimfx-server
    make -j4 -C modules/services
    make -C modules/services/popup test-popup-window CFLAGS="${CFLAGS:-} -Werror=unused-function"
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

gtk=$session/cfg-nox11/modules/clients/gtk/.libs
nm -D --undefined-only "$gtk/im-nimfx-gtk3.so" "$gtk/libim-nimfx-gtk4.so" > "$results/gtk-imports.log"
if grep -E '[[:space:]](gdk_x11_|X[A-Z])' "$results/gtk-imports.log"; then
    fail 'a GTK module still uses X11 with --disable-x11'
else
    pass '--disable-x11 builds both GTK modules and their context tests without X11 calls'
fi

qt=$session/partial-qt
mkdir -p "$qt/no-moc"
# Simulate a missing moc even on a build host with both toolkits installed.
(
    cd "$qt/no-moc"
    ac_cv_path_QT5_MOC=no ac_cv_path_QT6_MOC=no "$session/$archive/configure" --prefix=/usr
    make -C modules/clients/qt DESTDIR="$qt/stage" install
) > "$results/qt-no-moc.log" 2>&1
pass 'a missing moc leaves the optional Qt modules out of the build'

# The public development packages can be installed without all the QPA headers.
mkdir -p "$qt/bin" "$qt/auto"
ln -s "$(type -P true)" "$qt/bin/moc"
for version in 5 6; do
    include=$qt/include/qt$version
    gui=$include/QtGui/$version.0.0/QtGui
    mkdir -p "$gui/private" "$gui/qpa"
    touch "$gui/private/qhighdpiscaling_p.h" "$gui/qpa/qplatforminputcontextplugin_p.h"
    for module in Core Gui Widgets; do
        cat > "$qt/Qt$version$module.pc" <<EOF
includedir=$include
libdir=$qt/lib
host_bins=$qt/bin
Name: Qt$version$module
Description: Qt with incomplete private headers
Version: $version.0.0
Cflags: -I$include
EOF
    done
done
export PKG_CONFIG_PATH="$qt${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
(
    cd "$qt/auto"
    "$session/$archive/configure" --prefix=/usr
    make -C modules/clients/qt DESTDIR="$qt/stage" install
) > "$results/qt-auto.log" 2>&1
pass 'missing private headers leave both optional Qt modules out of the build'

for version in 5 6; do
    mkdir "$qt/required-$version"
    log=$results/qt-required-$version.log
    if (cd "$qt/required-$version" &&
        "$session/$archive/configure" "--enable-qt$version") > "$log" 2>&1; then
        fail "--enable-qt$version accepted missing private headers"
    elif grep -q "Qt$version support requested" "$log"; then
        pass "--enable-qt$version reports missing private headers"
    else
        fail "unexpected configure failure with --enable-qt$version"
    fi
done

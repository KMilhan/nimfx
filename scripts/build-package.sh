#!/bin/bash
# Builds the package of the distribution that runs this script, usually in a
# container from .docker. The release and the regression tests both use it, so
# the tests cover the packages that users get.
# Usage: build-package.sh SOURCE_DIR OUTPUT_DIR
set -euo pipefail
source_dir=$(realpath "$1")
output=$(realpath "$2")
source /etc/os-release
version=$(sed -n 's/^Version: *//p' "$source_dir/nimfx.spec")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

case "$ID" in
debian|ubuntu)
    cp -R "$source_dir" "$work/nimfx"
    (cd "$work/nimfx" && dpkg-buildpackage -b -us -uc)
    cp "$work"/nimfx_*.deb "$output/"
    ;;
fedora|opensuse*)
    mkdir -p "$work/rpm/SOURCES"
    cp -R "$source_dir" "$work/nimfx-$version"
    tar -C "$work" -czf "$work/rpm/SOURCES/nimfx-$version.tar.gz" "nimfx-$version"
    rpmbuild -bb --define "_topdir $work/rpm" "$source_dir/nimfx.spec"
    find "$work/rpm/RPMS" -name '*.rpm' ! -name '*-debug*' -exec cp -t "$output" {} +
    ;;
arch)
    # PKGBUILD fetches a release tag. Put this tree where makepkg expects it.
    mkdir -p "$work/src"
    cp -R "$source_dir" "$work/src/nimfx"
    cp "$source_dir/PKGBUILD" "$work/"
    # makepkg refuses to run as root.
    chown -R builduser "$work"
    (cd "$work" && su builduser -c 'makepkg --noextract --nodeps --noconfirm')
    find "$work" -maxdepth 1 -name 'nimfx-*.pkg.tar*' ! -name '*-debug-*' \
        -exec cp -t "$output" {} +
    ;;
*)
    echo "Unsupported distribution: $ID" >&2
    exit 1
    ;;
esac

# "find" succeeds without a match.
compgen -G "$output/nimfx*" > /dev/null || {
    echo "The build left no package" >&2
    exit 1
}

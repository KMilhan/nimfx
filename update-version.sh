#!/bin/bash
# Sets the version of the next release in every file that has it.
set -euo pipefail

VERSION=${1:-}
if [[ $# != 1 || -z $VERSION || $VERSION == *[!0-9.]* ]]; then
    echo "Usage: $0 VERSION, for example 1.5.0" >&2
    exit 1
fi

sed -i -E "s/AC_INIT\(\[?nimfx\]?, \[?[^])]+\]?\)/AC_INIT([nimfx], [$VERSION])/" configure.ac
sed -i "1s/.*/nimfx ($VERSION) unstable; urgency=medium/" debian/changelog
sed -i "s/^Version:.*$/Version:  $VERSION/" nimfx.spec
sed -i "s/^pkgver=.*$/pkgver=$VERSION/" PKGBUILD
sed -i -E "s,badge/version-[^-]+-,badge/version-$VERSION-," README.md README-ko.md

# sed succeeds even when nothing matches, so check every file.
grep -qF "AC_INIT([nimfx], [$VERSION])" configure.ac &&
grep -qF "nimfx ($VERSION)" debian/changelog &&
grep -qxF "Version:  $VERSION" nimfx.spec &&
grep -qxF "pkgver=$VERSION" PKGBUILD &&
grep -qF "badge/version-$VERSION-" README.md &&
grep -qF "badge/version-$VERSION-" README-ko.md || {
    echo "Could not update every version to $VERSION" >&2
    exit 1
}

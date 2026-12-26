#!/bin/bash
# Collects the packages of all targets for a release, with their checksums, and
# writes release-notes.md to the current directory. ARTIFACTS has one directory per
# target, which is called package-TARGET.
# Usage: collect-release.sh ARTIFACTS OUTPUT_DIR
set -euo pipefail
root=$(dirname "${BASH_SOURCE[0]}")/..
artifacts=$1
output=$2

fail() {
    echo "Error: $*" >&2
    exit 1
}

# The workflow builds these targets. GitHub deletes the packages after some days, so
# one can be missing if a job runs again later.
mapfile -t targets < <(sed -n '/^ *target:$/,/^ *steps:$/s/^ *- //p' \
    "$root/.github/workflows/release.yml")
[[ ${#targets[@]} -gt 0 ]] || fail 'release.yml names no targets'

mkdir "$output"
for target in "${targets[@]}"; do
    for package in "$artifacts/package-$target"/*; do
        # Without a match, the pattern itself stays.
        [[ -f $package ]] || fail "no package for $target"
        # Packages of different Debian and Ubuntu releases have the same name.
        cp "$package" "$output/$target-${package##*/}"
    done
done
(cd "$output" && sha256sum -- * > SHA256SUMS)

# find_package PATTERN: prints the name of the file that a user installs.
find_package() {
    local packages
    mapfile -t packages < <(compgen -G "$output/$1")
    [[ ${#packages[@]} -eq 1 ]] || fail "${#packages[@]} packages match $1"
    echo "${packages[0]##*/}"
}
ubuntu=$(find_package 'ubuntu.2404-nimfx_*.deb')
fedora=$(find_package 'fedora.latest-nimfx-[0-9]*.rpm')
opensuse=$(find_package 'opensuse-nimfx-[0-9]*.rpm')
arch=$(find_package 'arch-nimfx-[0-9]*.pkg.tar.*')

version=$(sed -n 's/^AC_INIT(\[nimfx\], \[\(.*\)\])$/\1/p' "$root/configure.ac")
guide=https://github.com/KMilhan/nimfx/blob/v$version/INSTALL.md
cat > release-notes.md <<END
Download the package of your distribution and install it:

\`\`\`bash
# Ubuntu 24.04. Other versions of Ubuntu and Debian have their own file.
sudo apt install ./$ubuntu

# Fedora
sudo dnf install ./$fedora

# openSUSE Leap
sudo zypper install --allow-unsigned-rpm ./$opensuse

# Arch Linux
sudo pacman -U ./$arch
\`\`\`

The start of a file name is the distribution. \`SHA256SUMS\` has the checksums.
Then follow [step 2 of the installation guide]($guide#2-set-up-your-desktop).
END

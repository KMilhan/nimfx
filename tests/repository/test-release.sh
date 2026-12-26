#!/bin/bash
# Tests the release scripts with a Podman that builds nothing.
# Usage: bash tests/repository/test-release.sh
set -uo pipefail
source_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
failed=0

# check NAME STATUS EXPECTED: EXPECTED is "success" or "failure".
check() {
    local result=failure
    if (($2 == 0)); then result=success; fi
    if [[ $result == "$3" ]]; then
        echo "PASS: $1"
    else
        echo "FAIL: $1 (status $2)"
        failed=1
    fi
}

# The scripts write next to themselves, so test a copy.
tree=$work/tree
mkdir -p "$tree/debian" "$tree/.github" "$work/bin"
cp -R "$source_dir"/{scripts,.docker} "$tree/"
cp -R "$source_dir/.github/workflows" "$tree/.github/"
cp "$source_dir/debian/changelog" "$tree/debian/"
cp "$source_dir"/{configure.ac,nimfx.spec,PKGBUILD,README.md,README-ko.md,update-version.sh} "$tree/"
cat > "$work/bin/podman" <<'END'
#!/bin/bash
# "podman run" mounts the output directory with -v DIRECTORY:/packages.
echo "$*" >> "$PODMAN_LOG"
if [[ $1 == "$PODMAN_FAILS" ]]; then exit 1; fi
if [[ $1 == run ]]; then
    while [[ $1 != -v ]]; do shift; done
    touch "${2%:/packages}/nimfx_1.0_amd64.deb"
fi
END
chmod +x "$work/bin/podman"
export PATH=$work/bin:$PATH PODMAN_LOG=$work/podman.log

# build FAILING_COMMAND TARGET...
build() {
    : > "$PODMAN_LOG"
    PODMAN_FAILS=$1 bash "$tree/scripts/build-docker.sh" "${@:2}" > "$work/output.log" 2>&1
}
build none ubuntu.2404
check 'a build that works succeeds' $? success
build build ubuntu.2404
check 'a container image that does not build is an error' $? failure
build run ubuntu.2404
check 'a package that does not build is an error' $? failure
build run ubuntu.2404 debian.trixie
[[ $(grep -c '^run' "$PODMAN_LOG") == 2 ]]
check 'the script tries every target, also after an error' $? success
rm -r "$tree/dist"
touch "$tree/dist"
build none ubuntu.2404
check 'an output directory that cannot be created is an error' $? failure
grep -q '^run' "$PODMAN_LOG"
check 'then the script builds no package' $? failure

version=$(sed -n 's/^AC_INIT(\[nimfx\], \[\(.*\)\])$/\1/p' "$source_dir/configure.ac")
for dockerfile in "$source_dir"/.docker/*.Dockerfile; do
    target=$(basename "$dockerfile" .Dockerfile)
    directory=$work/artifacts/package-$target
    # A release has no package for Debian sid.
    if [[ $target == debian.sid ]]; then continue; fi
    mkdir -p "$directory"
    case "$target" in
    ubuntu*|debian*) echo "$target" > "$directory/nimfx_${version}_amd64.deb" ;;
    arch) echo "$target" > "$directory/nimfx-$version-1-x86_64.pkg.tar.zst" ;;
    *)
        echo "$target" > "$directory/nimfx-$version-2.x86_64.rpm"
        echo "$target devel" > "$directory/nimfx-devel-$version-2.x86_64.rpm"
        ;;
    esac
done
collect() {
    rm -rf "$work/release"
    (cd "$work" && bash tree/scripts/collect-release.sh artifacts release) > "$work/output.log" 2>&1
}
collect
check 'a release with all packages succeeds' $? success
(cd "$work/release" && sha256sum --check --quiet SHA256SUMS) &&
    [[ $(wc -l < "$work/release/SHA256SUMS") == $(find "$work/artifacts" -type f | wc -l) ]]
check 'the release has a checksum for each package' $? success
names=$(grep -o '\./[^ ]*' "$work/release-notes.md")
missing=$(while read -r name; do
    compgen -G "$work/release/$name" > /dev/null || echo "$name"
done <<< "$names")
if [[ -n $missing ]]; then echo "The release does not have: $missing"; fi
[[ -n $names && -z $missing ]]
check 'the release has the files that its notes name' $? success
rm "$work/artifacts/package-arch"/*
collect
check 'a target without a package is an error' $? failure
rmdir "$work/artifacts/package-arch"
collect
check 'a missing target is an error' $? failure

# set_version VERSION
set_version() { (cd "$tree" && bash update-version.sh "$@") > "$work/output.log" 2>&1; }
save_versions() { (cd "$tree" && cat configure.ac nimfx.spec PKGBUILD debian/changelog ./*.md); }
# The second run starts from the form that the first one wrote.
for version in 9.8.7 9.8.8; do
    set_version "$version" &&
        (($(cd "$tree" && grep -lF "$version" configure.ac nimfx.spec PKGBUILD debian/changelog ./*.md | wc -l) == 6))
    check "update-version.sh sets $version everywhere" $? success
done
save_versions > "$work/before"
for version in 9.9-rc1 9/9 ''; do
    set_version "$version"
    check "update-version.sh refuses the version \"$version\"" $? failure
done
set_version 9.8.9 9.9.0
check 'update-version.sh refuses two versions' $? failure
mv "$tree/configure.ac" "$work/"
set_version 9.8.9
check 'update-version.sh reports a missing file' $? failure
mv "$work/configure.ac" "$tree/"
save_versions | cmp - "$work/before"
check 'update-version.sh changes nothing after an error' $? success
sed -i 's/^pkgver=/version=/' "$tree/PKGBUILD"
set_version 9.8.9
check 'update-version.sh reports a file that it cannot update' $? failure
exit "$failed"

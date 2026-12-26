#!/bin/bash
# Builds the package of a distribution in a Podman container and writes it to
# dist/TARGET. The targets are the Dockerfiles in .docker.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

mapfile -t targets < <(basename --multiple --suffix=.Dockerfile .docker/*.Dockerfile)

usage() {
    cat <<END
Usage: $0 [OPTION...] TARGET...
       $0 [OPTION...] --all

Options:
  --all          Build every target
  --build-only   Only compile, without a package
  --clean        Compile again without the cached container layers
  --help         Show this text

Targets:
$(printf '  %s\n' "${targets[@]}")

An arm64 target on an x86_64 computer needs ./scripts/setup-multiarch.sh once.
END
}

fail() {
    echo "Error: $*" >&2
    exit 1
}

all=false
build_only=false
selected=()
options=()
for argument in "$@"; do
    case "$argument" in
    --all) all=true ;;
    --build-only) build_only=true ;;
    --clean) options+=(--no-cache) ;;
    --help|-h) usage; exit 0 ;;
    -*) usage >&2; fail "unknown option: $argument" ;;
    *) selected+=("$argument") ;;
    esac
done
if $all; then selected=("${targets[@]}"); fi
if [[ ${#selected[@]} -eq 0 ]]; then
    usage >&2
    fail "no target"
fi
for target in "${selected[@]}"; do
    [[ -f .docker/$target.Dockerfile ]] || fail "unknown target: $target"
done
command -v podman > /dev/null || fail "Podman is not installed"

# "set -e" has no effect here, because the caller checks the result.
build() {
    local target=$1 image=nimfx-build-$1
    # Without a registered QEMU, Podman only says "exec format error".
    if [[ $target == *.arm64 && $(uname -m) != aarch64 ]] &&
       ! compgen -G '/proc/sys/fs/binfmt_misc/qemu-aarch64*' > /dev/null; then
        echo "Run ./scripts/setup-multiarch.sh first" >&2
        return 1
    fi
    podman build "${options[@]}" -t "$image" -f ".docker/$target.Dockerfile" . || return
    if $build_only; then return; fi

    # Packages of an older version must not stay next to the new ones.
    rm -rf "dist/$target" && mkdir -p "dist/$target" || return
    # The mounted source has the build files of this computer. The copy in the
    # image does not, because of .dockerignore.
    podman run --rm --security-opt label=disable --user root \
        -v "$PWD/dist/$target:/packages" --entrypoint bash "$image" \
        -c 'source=/src; [[ -d $source ]] || source=/home/builduser/src
            bash "$source/scripts/build-package.sh" "$source" /packages' || return
    echo "Packages in dist/$target:"
    ls "dist/$target"
}

failed=()
for target in "${selected[@]}"; do
    echo "== $target =="
    build "$target" || failed+=("$target")
done
if [[ ${#failed[@]} -gt 0 ]]; then
    fail "the build failed for: ${failed[*]}"
fi

#!/usr/bin/env python3
"""Checks of the repository itself, which need no build.

Usage: python3 tests/repository/check.py
Runs actionlint and shellcheck too, if they are installed.
"""
import pathlib
import re
import shutil
import subprocess
import sys

root = pathlib.Path(__file__).resolve().parents[2]
failures = []


def check(name, problems):
    print(("FAIL: " if problems else "ok: ") + name)
    for problem in problems:
        print("    " + problem)
    if problems:
        failures.append(name)


def git_files(*options):
    output = subprocess.run(["git", "ls-files", "-z", *options], cwd=root,
                            check=True, capture_output=True, text=True).stdout
    return [name for name in output.split("\0") if name and (root / name).exists()]


def read(name):
    return (root / name).read_text(encoding="utf-8")


def find_version(name, pattern):
    match = re.search(pattern, read(name), re.MULTILINE)
    return match.group(1) if match else None


files = sorted(set(git_files() + git_files("--others", "--exclude-standard")))
guides = [name for name in files
          if name.endswith(".md") and not name.startswith("tests/benchmarks/")]

check("no generated file is tracked",
      git_files("--cached", "--ignored", "--exclude-standard"))

version = find_version("configure.ac", r"^AC_INIT\(\[nimfx\], \[(.+)\]\)$")
versions = {
    "nimfx.spec": find_version("nimfx.spec", r"^Version: *(\S+)$"),
    "PKGBUILD": find_version("PKGBUILD", r"^pkgver=(\S+)$"),
    "debian/changelog": find_version("debian/changelog", r"^nimfx \(([^-)]+)"),
    "README.md": find_version("README.md", r"badge/version-([^-]+)-"),
    "README-ko.md": find_version("README-ko.md", r"badge/version-([^-]+)-"),
}
wrong = [f"{name} has {value}, configure.ac has {version}"
         for name, value in versions.items() if value != version]
# Commands in the guides name the files of a build.
for name in guides:
    for found in re.findall(r"\bnimfx[-_](\d+\.\d+\.\d+)", read(name)):
        if found != version:
            wrong.append(f"{name} names version {found}, configure.ac has {version}")
check("all version numbers agree", wrong)


def anchors(name):
    """The anchors that GitHub makes from the headings of a file."""
    text = re.sub(r"^(```|~~~).*?^\1", "", read(name), flags=re.MULTILINE | re.DOTALL)
    result = {}
    for heading in re.findall(r"^#+ +(.+?) *$", text, re.MULTILINE):
        heading = re.sub(r"\[([^]]*)\]\([^)]*\)", r"\1", heading)
        anchor = re.sub(r"[^\w\- ]", "", heading.lower()).replace(" ", "-")
        count = result.get(anchor, 0)
        result[anchor] = count + 1
        if count:
            result[f"{anchor}-{count}"] = 1
    return result


broken = []
for name in guides:
    text = re.sub(r"^(```|~~~).*?^\1", "", read(name), flags=re.MULTILINE | re.DOTALL)
    for link in re.findall(r"\]\(([^)\s]+)\)", text):
        if re.match(r"[a-z]+:", link):
            continue
        path, _, anchor = link.partition("#")
        target = (root / name).parent / path if path else root / name
        if not target.exists():
            broken.append(f"{name}: {link}")
        elif anchor and target.suffix == ".md":
            relative = target.resolve().relative_to(root).as_posix()
            if anchor not in anchors(relative):
                broken.append(f"{name}: {link}")
    # Files that the text or a command names.
    for path in re.findall(r"(?:\./|`)((?:scripts|tests|docs)/[\w./-]+\w)", read(name)):
        if not (root / path).exists():
            broken.append(f"{name}: {path}")
check("the guides link to existing files and headings", sorted(set(broken)))

# Podman caches each step. Weeks later, the mirrors no longer have the versions that
# the package list of an older step names.
stale = []
for name in files:
    if "Dockerfile" not in name or name.startswith("tests/benchmarks/"):
        continue
    for step in re.findall(r"^RUN .*(?:\\\n.*)*", read(name), re.MULTILINE):
        install = re.search(r"apt-get [^&|;]*\b(install|build-dep)\b|mk-build-deps", step)
        if install and not re.search(r"apt-get [^&|;]*\bupdate\b", step[:install.start()]):
            stale.append(f"{name}: {install.group()}")
check("each step that installs Debian packages updates their list first", stale)


def tool(name, *arguments):
    if shutil.which(name) is None:
        print(f"skipped: {name} is not installed")
        return
    result = subprocess.run([name, *arguments], cwd=root, capture_output=True, text=True)
    check(name, (result.stdout + result.stderr).splitlines() if result.returncode else [])


tool("actionlint")
scripts = [name for name in files
           if name.endswith(".sh") and not name.startswith("tests/benchmarks/")]
tool("shellcheck", "--external-sources", "--severity=error", *scripts)

sys.exit(1 if failures else 0)

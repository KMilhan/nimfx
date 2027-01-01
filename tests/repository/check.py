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
import tempfile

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

# Synced .schemas/ XML copies and compiled database.
schema_problems = []
source_schemas = {
    pathlib.PurePosixPath(name).name: name
    for name in files
    if name.endswith(".gschema.xml")
    and not name.startswith(".schemas/")
    and not name.startswith("tests/")
}
tracked_schemas = {
    pathlib.PurePosixPath(name).name: name
    for name in files
    if name.startswith(".schemas/") and name.endswith(".gschema.xml")
}
if sorted(source_schemas) != sorted(tracked_schemas):
    schema_problems.append(
        f".schemas XML set differs: source={sorted(source_schemas)} tracked={sorted(tracked_schemas)}"
    )
for base in sorted(set(source_schemas) & set(tracked_schemas)):
    if (root / source_schemas[base]).read_bytes() != (root / tracked_schemas[base]).read_bytes():
        schema_problems.append(f".schemas/{base} differs from {source_schemas[base]}")
if shutil.which("glib-compile-schemas") and shutil.which("gsettings"):
    with tempfile.TemporaryDirectory() as tmpdir:
        compile_res = subprocess.run(
            ["glib-compile-schemas", "--targetdir", tmpdir, str(root / ".schemas")],
            capture_output=True, text=True
        )
        if compile_res.returncode != 0:
            schema_problems.append(f"glib-compile-schemas failed: {compile_res.stderr.strip()}")
        else:
            def dump_schemas(schema_dir):
                env = {
                    "PATH": "/usr/bin:/bin",
                    "XDG_DATA_HOME": "/nonexistent",
                    "XDG_DATA_DIRS": "/nonexistent",
                    "GSETTINGS_BACKEND": "memory",
                    "GSETTINGS_SCHEMA_DIR": str(schema_dir),
                }
                res = subprocess.run(["gsettings", "list-recursively"], env=env,
                                     capture_output=True, text=True, check=True)
                return sorted(res.stdout.splitlines())
            if dump_schemas(root / ".schemas") != dump_schemas(tmpdir):
                schema_problems.append(".schemas/gschemas.compiled is out of sync with XML files")
check(".schemas matches source gschema XML files", schema_problems)

# Documentation debug flags and GitHub README anchors in source files.
doc_problems = []
readme_anchors = anchors("README.md")
for name in guides:
    for line_no, line in enumerate(read(name).splitlines(), 1):
        if re.search(r"\bnimfx\s+--debug\b", line) and "--no-daemon" not in line:
            doc_problems.append(f"{name}:{line_no}: nimfx --debug must include --no-daemon")
for name in files:
    if name.startswith("tests/benchmarks/"):
        continue
    if pathlib.PurePosixPath(name).suffix in {".c", ".h", ".cpp", ".sh", ".in", ".md"}:
        for anchor in re.findall(r"https://github\.com/KMilhan/nimfx#([\w-]+)", read(name)):
            if anchor not in readme_anchors:
                doc_problems.append(f"{name}: broken README anchor #{anchor}")
check("guides use --no-daemon with --debug and README anchors exist", sorted(set(doc_problems)))

# Makefile.am and configure.ac hygiene.
make_problems = []
makefile_ams = [name for name in files if pathlib.PurePosixPath(name).name == "Makefile.am"]
build_outputs = {"data/imsettings/nimfx.conf", "modules/clients/ibus/nimfx.xml", "docs/nimfx.actions"}
strict_ldflags_files = {
    "bin/nimfx/Makefile.am",
    "modules/clients/gtk/Makefile.am",
    "modules/services/wayland/Makefile.am",
}
for name in makefile_ams:
    text = read(name)
    logical_text = text.replace("\\\n", " ")
    for line in logical_text.splitlines():
        variable, _, values = line.partition("#")[0].partition("=")
        if variable.strip().removesuffix("+").rstrip() in {"bin_PROGRAMS", "libexec_PROGRAMS", "check_PROGRAMS"}:
            for program in values.split():
                if "$" not in program:
                    build_outputs.add(str(pathlib.PurePosixPath(name).parent / program))
    for line_no, line in enumerate(text.splitlines(), 1):
        if line.startswith("\t"):
            if re.search(r"\bcd\s+\S+\s*;", line):
                make_problems.append(f"{name}:{line_no}: use && instead of ; after cd")
            if re.search(r"(?<![$(\w.-])make(?![\w-])", line) and "echo " not in line:
                make_problems.append(f"{name}:{line_no}: use $(MAKE) instead of make")
            if re.search(r"(?<![$(\w-])pkg-config(?![\w-])", line):
                make_problems.append(f"{name}:{line_no}: use $(PKG_CONFIG) instead of pkg-config")
            if name == "data/icons/Makefile.am" and "RSVG_CONVERT" in line:
                if re.search(r"(?<!\$\(srcdir\)/)\bscalable/", line):
                    make_problems.append(f"{name}:{line_no}: prefix scalable/ with $(srcdir)/")
            if name == "data/icons/Makefile.am" and re.search(r"\brm\b.*icon-theme\.cache", line):
                make_problems.append(f"{name}:{line_no}: do not remove shared icon-theme.cache")
        else:
            if re.search(r"\bpkg-config\b", line) and not re.search(r"\$\(PKG_CONFIG\)", line):
                make_problems.append(f"{name}:{line_no}: use $(PKG_CONFIG) instead of pkg-config")
            if re.match(r"^\s*\w*dir\s*=\s*/(?:etc|usr)/", line):
                make_problems.append(f"{name}:{line_no}: avoid hardcoded /etc or /usr install dir")
            if name in strict_ldflags_files and re.search(r"_LDFLAGS\s*=.*_LIBS\b", line):
                make_problems.append(f"{name}:{line_no}: move *_LIBS from *_LDFLAGS to *_LDADD/*_LIBADD")
            if re.search(r"\btest_\w+_LDFLAGS\s*=.*_LIBS\b", line):
                make_problems.append(f"{name}:{line_no}: move *_LIBS from test *_LDFLAGS to *_LDADD")
    if name != "docs/Makefile.am":
        if not re.search(r"^DISTCLEANFILES\s*=.*\bMakefile\.in\b", logical_text, re.MULTILINE):
            make_problems.append(f"{name}: DISTCLEANFILES must include Makefile.in")
    has_am_extra = bool(re.search(r"^AM_(?:C|CXX)FLAGS\s*=.*\$\(EXTRA_CFLAGS\)", logical_text, re.MULTILINE))
    if not has_am_extra:
        for m in re.finditer(r"^(\w+)_(?:C|CXX)FLAGS\s*=(.*)$", logical_text, re.MULTILINE):
            target, val = m.group(1), m.group(2)
            if "$(EXTRA_CFLAGS)" not in val and not re.search(r"\$\(\w+_CFLAGS\)", val):
                make_problems.append(f"{name}: {target} flags should include $(EXTRA_CFLAGS)")
    if name == "libnimfx/Makefile.am":
        for m in re.finditer(r"^\t.*glib-mkenums.*$", text.replace("\\\n", " "), re.MULTILINE):
            cmdline = m.group(0).split(">", 1)[0]
            for tok in re.findall(r"(?:--template\s+)?(\S+\.(?:template|h))", cmdline):
                if not tok.startswith("$(srcdir)/"):
                    make_problems.append(f"{name}: prefix glib-mkenums input {tok} with $(srcdir)/")
    if "uninstall-hook:" in text:
        hook = text.split("uninstall-hook:", 1)[1].split("\n\n", 1)[0]
        if ("GTK_UPDATE_ICON_CACHE" in hook or "GTK_QUERY_IMMODULES3" in hook):
            if 'test -z "$(DESTDIR)"' not in hook:
                make_problems.append(f"{name}: guard cache updates in uninstall-hook with test -z \"$(DESTDIR)\"")

ignored = subprocess.run(
    ["git", "-c", "core.excludesFile=/dev/null", "check-ignore", "--no-index", "--stdin"],
    input="\n".join(sorted(build_outputs)) + "\n", cwd=root, capture_output=True, text=True,
)
if ignored.returncode not in (0, 1):
    ignored.check_returncode()
check("in-tree builds leave no unignored programs or configuration files",
      sorted(build_outputs.difference(ignored.stdout.splitlines())))

services_am = read("modules/services/Makefile.am")
services_before_x11 = services_am.split("if ENABLE_X11", 1)[0]
if not re.search(r"^SUBDIRS\s*=.*\bindicator\b", services_before_x11, re.MULTILINE):
    make_problems.append("modules/services/Makefile.am: indicator must stay in unconditional SUBDIRS")

imsettings_am = read("data/imsettings/Makefile.am")
imsettings_in = read("data/imsettings/nimfx.conf.in")
if "data/imsettings/nimfx.conf" in files:
    make_problems.append("data/imsettings/nimfx.conf must not be tracked (use nimfx.conf.in)")
for needle in ("XIM_PROGRAM=@bindir@/nimfx", 'XIM_ARGS="--no-daemon"',
               "PREFERENCE_PROGRAM=@bindir@/nimfx-settings-wrapper"):
    if needle not in imsettings_in:
        make_problems.append(f"data/imsettings/nimfx.conf.in missing {needle}")
for needle in ("nodist_imsettings_DATA", "EXTRA_DIST", "CLEANFILES", "$(srcdir)/nimfx.conf.in"):
    if needle not in imsettings_am:
        make_problems.append(f"data/imsettings/Makefile.am missing {needle}")

configure_ac = read("configure.ac")
for m in re.finditer(r"AC_ARG_(?:WITH|ENABLE)\(\[([^\]]+)\],\s*\[[^\]]*\],\s*\[([^\]]*)\]", configure_ac):
    opt_name, action = m.group(1), m.group(2)
    if re.search(r"=\s*(?:yes|no)\b", action) and "$withval" not in action and "$enableval" not in action:
        make_problems.append(f"configure.ac: AC_ARG_*({opt_name}) hardcodes yes/no instead of $withval/$enableval")
if not re.search(r"NONE\s*\|\s*/usr\s*\|\s*/usr/local", configure_ac):
    make_problems.append("configure.ac: sysconfdir=/etc must be gated on NONE|/usr|/usr/local")
if not re.search(r"AC_PATH_PROGS\(\[GTK_QUERY_IMMODULES3\].*\$GTK3_LIBDIR.*\$PATH", configure_ac, re.DOTALL):
    make_problems.append("configure.ac: GTK_QUERY_IMMODULES3 search path must include $GTK3_LIBDIR and $PATH")
if not re.search(r"AC_PATH_PROGS\(\[GTK_UPDATE_ICON_CACHE\].*\$PATH", configure_ac, re.DOTALL):
    make_problems.append("configure.ac: GTK_UPDATE_ICON_CACHE search path must include $PATH")

# Cross-check HAVE_* macros in C/C++ sources against configure.ac and Makefile.am.
defined_have = set(re.findall(r"AC_DEFINE\(\[(HAVE_[A-Z0-9_]+)\]", configure_ac))
for decl in re.findall(r"AC_CHECK_DECLS\(\[([^\]]+)\]", configure_ac):
    for sym in decl.replace(",", " ").split():
        defined_have.add(f"HAVE_DECL_{sym.upper()}")
defined_have |= set(re.findall(r"-D(HAVE_[A-Z0-9_]+)\b", "\n".join(read(m) for m in makefile_ams)))
defined_have.add("HAVE_CONFIG_H")
for name in files:
    if not name.startswith(("libnimfx/", "libnimfx-server/", "bin/", "modules/")):
        continue
    if pathlib.PurePosixPath(name).suffix not in {".c", ".h", ".cpp"}:
        continue
    for m in re.finditer(r"^\s*#\s*(?:if|ifdef|ifndef|elif)\b.*$", read(name), re.MULTILINE):
        for macro in re.findall(r"\b(HAVE_[A-Z0-9_]+)\b", m.group(0)):
            if macro not in defined_have:
                make_problems.append(f"{name}: {macro} is not defined in configure.ac or Makefile.am")

# Both modules must compile the same private headers during configuration.
qt_check = configure_ac.partition("AC_DEFUN([NIMFX_CHECK_QT_HEADERS], [")[2].partition("\n])")[0]
for version in (5, 6):
    if f"NIMFX_CHECK_QT_HEADERS([{version}])" not in configure_ac:
        make_problems.append(f"configure.ac: missing Qt{version} header check")
qt_private_headers = set()
for name in files:
    if name.startswith("modules/clients/qt/") and pathlib.PurePosixPath(name).suffix in {".cpp", ".h"}:
        qt_private_headers.update(re.findall(r"#include\s+<(Qt(?:Core|Gui)/(?:private|qpa)/[^>]+)>",
                                             read(name)))
for hdr in sorted(qt_private_headers):
    if f"#include <{hdr}>" not in qt_check:
        make_problems.append(f"configure.ac: add {hdr} to NIMFX_CHECK_QT_HEADERS")
check("Makefile.am and configure.ac follow repository conventions", sorted(set(make_problems)))

# docs/Makefile.am IGNORE_HFILES exact match with non-public headers.
docs_am = read("docs/Makefile.am").replace("\\\n", " ")
ignore_match = re.search(r"^IGNORE_HFILES\s*=(.*)$", docs_am, re.MULTILINE)
ignored_hfiles = set(ignore_match.group(1).split()) if ignore_match else set()
public_hfiles = set()
for pub_am in ("libnimfx/Makefile.am", "libnimfx-server/Makefile.am"):
    pub_text = read(pub_am).replace("\\\n", " ")
    pm = re.search(r"^nimfxinclude_HEADERS\s*=(.*)$", pub_text, re.MULTILINE)
    if pm:
        public_hfiles |= set(tok for tok in pm.group(1).split() if tok.endswith(".h"))
doc_source_hfiles = {
    pathlib.PurePosixPath(name).name
    for name in files
    if name.startswith(("libnimfx/", "libnimfx-server/", "bin/")) and name.endswith(".h")
}
for pub_am in ("libnimfx/Makefile.am", "libnimfx-server/Makefile.am"):
    pub_text = read(pub_am).replace("\\\n", " ")
    bm = re.search(r"^BUILT_SOURCES\s*=(.*)$", pub_text, re.MULTILINE)
    if bm:
        doc_source_hfiles |= set(tok for tok in bm.group(1).split() if tok.endswith(".h"))
expected_ignored = doc_source_hfiles - public_hfiles
ignore_problems = []
if ignored_hfiles != expected_ignored:
    missing = sorted(expected_ignored - ignored_hfiles)
    extra = sorted(ignored_hfiles - expected_ignored)
    if missing:
        ignore_problems.append(f"docs/Makefile.am IGNORE_HFILES missing: {' '.join(missing)}")
    if extra:
        ignore_problems.append(f"docs/Makefile.am IGNORE_HFILES extra: {' '.join(extra)}")
check("docs/Makefile.am IGNORE_HFILES matches private headers", ignore_problems)

# Scalable icon set matches data/icons/Makefile.am.
icons_am = read("data/icons/Makefile.am").replace("\\\n", " ")
im = re.search(r"^status_scalable_icon_DATA\s*=(.*)$", icons_am, re.MULTILINE)
listed_svgs = set(tok for tok in (im.group(1).split() if im else []) if tok.endswith(".svg"))
tracked_svgs = {
    name.removeprefix("data/icons/")
    for name in files
    if name.startswith("data/icons/scalable/") and name.endswith(".svg")
}
svg_problems = []
if listed_svgs != tracked_svgs:
    svg_problems.append(
        f"scalable SVGs mismatch: missing={sorted(tracked_svgs - listed_svgs)} extra={sorted(listed_svgs - tracked_svgs)}"
    )
check("data/icons/scalable matches data/icons/Makefile.am", svg_problems)

# AppArmor abstraction and packaging checks.
pkg_problems = []
apparmor_text = read("data/apparmor-abstractions/nimfx")
if 'peer=(addr="/' in apparmor_text:
    pkg_problems.append("data/apparmor-abstractions/nimfx contains invalid peer=(addr=\"/...) rule")
if "owner /{,var/}run/user/[0-9]*/nimfx/socket rw," not in apparmor_text:
    pkg_problems.append("data/apparmor-abstractions/nimfx missing filesystem socket rule")
if shutil.which("apparmor_parser"):
    with tempfile.NamedTemporaryFile("w", suffix=".profile", delete=False) as tf:
        tf.write(f'profile nimfx-test {{\n  #include "{root / "data/apparmor-abstractions/nimfx"}"\n}}\n')
        profile_path = pathlib.Path(tf.name)
    try:
        res = subprocess.run(
            ["apparmor_parser", "--preprocess", "--skip-kernel-load", "-Q", str(profile_path)],
            capture_output=True, text=True
        )
        if res.returncode != 0:
            pkg_problems.append(f"apparmor_parser failed: {res.stderr.strip()}")
    finally:
        profile_path.unlink(missing_ok=True)

def strip_shell_comments(text):
    return "\n".join(line for line in text.splitlines() if not line.lstrip().startswith("#"))


for name in files:
    if re.match(r"^debian/[^/]+\.(?:preinst|postinst|prerm|postrm)$", name):
        if "systemctl --user" in strip_shell_comments(read(name)):
            pkg_problems.append(f"{name}: must not call systemctl --user")
spec_text = read("nimfx.spec")
for sec in re.split(r"^%(?:pre|post|preun|postun|posttrans)\b", spec_text, flags=re.MULTILINE)[1:]:
    body = re.split(r"^%", sec, maxsplit=1, flags=re.MULTILINE)[0]
    if "systemctl --user" in strip_shell_comments(body):
        pkg_problems.append("nimfx.spec: scriptlet must not call systemctl --user")
devel_match = re.search(r"^%package devel\b(.*?)(?=^%|\Z)", spec_text, re.MULTILINE | re.DOTALL)
if devel_match and re.search(r"^Requires:.*\bgtk4-devel\b", devel_match.group(1), re.MULTILINE):
    pkg_problems.append("nimfx.spec: nimfx-devel must not Require gtk4-devel")
build_match = re.search(r"^%build\b(.*?)(?=^%|\Z)", spec_text, re.MULTILINE | re.DOTALL)
if build_match:
    btext = build_match.group(1)
    for needle in ('CFLAGS="%{optflags}"', 'CXXFLAGS="%{optflags}"', "--sysconfdir=%{_sysconfdir}"):
        if needle not in btext:
            pkg_problems.append(f"nimfx.spec %build missing {needle}")
pkgbuild_text = read("PKGBUILD")
if "--sysconfdir=/etc" not in pkgbuild_text:
    pkg_problems.append("PKGBUILD missing --sysconfdir=/etc")
if re.search(r"optdepends=\([^)]*'brise:", pkgbuild_text, re.DOTALL):
    pkg_problems.append("PKGBUILD optdepends must not list brise")
if not all(pat in pkgbuild_text for pat in ("*.la", "*.lo", "*.o", "*.moc", ".libs")):
    pkg_problems.append("PKGBUILD build() must clean stale .la/.lo/.o/.moc/.libs artifacts")
check("AppArmor abstraction and packaging files are valid", pkg_problems)


def tool(name, *arguments):
    if shutil.which(name) is None:
        print(f"skipped: {name} is not installed")
        return
    result = subprocess.run([name, *arguments], cwd=root, capture_output=True, text=True)
    check(name, (result.stdout + result.stderr).splitlines() if result.returncode else [])


tool("actionlint")
scripts = [name for name in files
           if name.endswith(".sh") and not name.startswith("tests/benchmarks/")]
if (root / "debian/nimfx.postinst").exists():
    scripts.append("debian/nimfx.postinst")
tool("shellcheck", "--external-sources", "--severity=error", *scripts)

sys.exit(1 if failures else 0)

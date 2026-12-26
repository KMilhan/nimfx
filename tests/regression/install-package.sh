#!/bin/bash
# Builds the distribution package of a source tree and installs it in place of nimf.
# Usage: install-package.sh SOURCE_DIR
set -euo pipefail
source /etc/os-release
source_dir=$1
work=$(mktemp -d)

# Some build images also run "make install", which would hide missing files.
if [[ -e /usr/local/bin/nimfx ]]; then
    make -C /src uninstall
    rm -f /usr/local/share/glib-2.0/schemas/gschemas.compiled
fi
left=$(find /usr/local /etc -name '*nimfx*' ! -type d)
if [[ -n $left ]]; then
    echo "The build image leaves files behind: $left" >&2
    exit 1
fi

# A nimfx package must remove nimf. Install empty packages with the old names
# first. The package suite then checks that they are gone. Their version is
# higher than that of nimfx, because nimf must go whatever its version is.
old=$work/old
mkdir -p "$old"
case "$ID" in
debian|ubuntu)
    for name in nimf nimf-i18n; do
        depends=
        if [[ $name == nimf-i18n ]]; then depends='Depends: nimf (= 99)'; fi
        mkdir -p "$old/$name/DEBIAN"
        printf '%s\n' "Package: $name" 'Version: 99' 'Architecture: all' \
            'Maintainer: Test <test@localhost>' ${depends:+"$depends"} \
            'Description: old package' > "$old/$name/DEBIAN/control"
        if [[ $name == nimf ]]; then
            # apt leaves the configuration files of a removed package in /etc.
            mkdir -p "$old/nimf/etc/input.d"
            printf '%s\n' GTK_IM_MODULE=nimf QT_IM_MODULE=nimf XMODIFIERS=@im=nimf \
                > "$old/nimf/etc/input.d/nimf.conf"
            echo /etc/input.d/nimf.conf > "$old/nimf/DEBIAN/conffiles"
        fi
        dpkg-deb --build "$old/$name"
    done
    dpkg -i "$old/nimf.deb" "$old/nimf-i18n.deb"
    ;;
fedora|opensuse*)
    printf '%s\n' 'Name: nimf' 'Version: 99' 'Release: 1' 'Summary: Old package' \
        'License: MIT' 'BuildArch: noarch' '%description' 'Old package.' \
        '%package devel' 'Summary: Old package' 'Requires: nimf = 99' \
        '%description devel' 'Old package.' '%files' '%files devel' > "$old/nimf.spec"
    rpmbuild -bb --define "_topdir $old" "$old/nimf.spec"
    # rpm refuses unsigned packages on Fedora 45.
    rpm -i --nosignature "$old"/RPMS/noarch/nimf-*.rpm
    ;;
arch)
    # The package that provides nimf can have another name.
    printf '%s\n' 'pkgname=nimf-gtk' 'pkgver=99' 'pkgrel=1' "arch=('any')" \
        "provides=('nimf')" 'package() { :; }' > "$old/PKGBUILD"
    chmod 755 "$work"
    chown -R builduser "$old"
    su builduser -c "cd '$old' && makepkg --noconfirm"
    pacman -U --noconfirm "$old"/nimf-*.pkg.tar*
    ;;
esac

# Packages must not touch the files of users. A script that writes to ~/.xprofile
# as root also follows a link that the user put there, so make one.
state=/package-state
install -d "$state" /home/guest
echo 'export EDITOR=vi' > /srv/private.txt
chmod 600 /srv/private.txt
ln -s /srv/private.txt /home/guest/.xprofile
echo 'export PAGER=less' > /home/tester/.xprofile
chown -R tester /home/guest /home/tester/.xprofile
chown -h tester /home/guest/.xprofile
# save_user_files STEP: the package suite compares these lists.
save_user_files() {
    {
        find /home/guest /home/tester /srv/private.txt -printf '%p %u:%g %m %s %l\n' | sort
        cat /home/guest/.xprofile /home/tester/.xprofile
    } > "$state/$1"
}
save_user_files before

mkdir "$work/packages"
bash "$source_dir/scripts/build-package.sh" "$source_dir" "$work/packages"
packages=("$work"/packages/*)
case "$ID" in
debian|ubuntu)
    # The package list of the image can be old.
    apt-get -qq update
    apt-get install -y --no-install-recommends "${packages[@]}"
    upgrade() { dpkg -i "${packages[@]}"; }
    remove() { dpkg --remove --force-depends nimfx; }
    ;;
fedora|opensuse*)
    if [[ $ID == fedora ]]; then
        dnf install -y "${packages[@]}"
    else
        zypper --non-interactive --no-gpg-checks install --allow-unsigned-rpm "${packages[@]}"
    fi
    upgrade() { rpm -U --force --nosignature "${packages[@]}"; }
    remove() { rpm -e --nodeps nimfx nimfx-devel; }
    ;;
arch)
    # With --noconfirm, pacman refuses to remove nimf. Answer its question.
    pacman -U "${packages[@]}" < <(yes)
    upgrade() { pacman -U --noconfirm "${packages[@]}"; }
    remove() { pacman -Rdd --noconfirm nimfx; }
    ;;
esac
save_user_files install

# An upgrade must keep what the administrator changes in /etc.
mapfile -t configuration < <(find /etc -name '*nimfx*' -type f)
for file in "${configuration[@]}"; do echo '# Changed here' >> "$file"; done
upgrade
grep -L '^# Changed here$' "${configuration[@]}" > "$state/lost-changes" || true
sed -i '/^# Changed here$/d' "${configuration[@]}"
save_user_files upgrade

remove
save_user_files removal
upgrade
ldconfig
rm -rf "$work"

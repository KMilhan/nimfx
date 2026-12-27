# Nimfx 설치

[English](INSTALL.md) | **한국어**

설치는 세 단계입니다.

1. 배포판에 맞는 [패키지를 설치](#1-패키지-설치)합니다.
2. 프로그램이 Nimfx를 쓰도록 [데스크톱을 설정](#2-데스크톱-설정)합니다.
3. [다시 로그인해서 확인](#3-다시-로그인해서-확인)합니다.

이미 다른 입력기를 쓰고 있다면 해당하는 절부터 읽어 주세요. 미리 저장해 둘 설정과 마지막에 지울 패키지가 적혀 있습니다.

각 절마다 이동 순서를 적어 두었습니다. 먼저 해당 절을 읽어 주세요. 해당 절이 지시하기 전에 예전 입력기를 지우지 마세요.

- [Fcitx5에서 옮기기](#fcitx5에서-옮기기)
- [IBus에서 옮기기](#ibus에서-옮기기)
- [Nimf에서 옮기기](#nimf에서-옮기기)

## 1. 패키지 설치

아직 내려받을 수 있는 릴리스가 없으므로 패키지를 직접 빌드합니다. Ubuntu, Debian, Fedora, openSUSE에서는 스크립트가 Podman 컨테이너 안에서 빌드하고 결과를 `dist/<대상>/`에 저장합니다. 빌드 도구는 컨테이너 안에만 설치되므로 시스템에는 완성된 패키지만 들어갑니다. *대상*은 스크립트가 쓸 컨테이너와 결과 디렉터리를 고를 때 쓰는 이름입니다.

### Ubuntu, Debian

아래는 Ubuntu 24.04의 예입니다. 다른 버전에서는 두 곳의 `ubuntu.2404`를 표에 있는 대상 이름으로 바꿉니다. 첫 번째 `ubuntu.2404`는 빌드 대상입니다. 두 번째는 `dist/` 아래의 결과 디렉터리입니다.

```bash
sudo apt install git podman
git clone https://github.com/KMilhan/nimfx
cd nimfx
./scripts/build-docker.sh ubuntu.2404
sudo apt install ./dist/ubuntu.2404/nimfx_*.deb
```

| 버전 | x86_64 대상 | arm64 대상 |
|---|---|---|
| Ubuntu 22.04 | `ubuntu.2204` | |
| Ubuntu 24.04 | `ubuntu.2404` | `ubuntu.2404.arm64` |
| Ubuntu 26.04 | `ubuntu.2604` | `ubuntu.2604.arm64` |
| Debian 12 | `debian.bookworm` | `debian.bookworm.arm64` |
| Debian 13 | `debian.trixie` | `debian.trixie.arm64` |

x86_64 컴퓨터에서 arm64 대상을 빌드하려면 먼저 `./scripts/setup-multiarch.sh`를 한 번 실행합니다.

arm64 열에 빈 칸이 있으면, 그 버전에는 arm64 대상이 표에 없습니다.

### Fedora

```bash
sudo dnf install git podman
git clone https://github.com/KMilhan/nimfx
cd nimfx
./scripts/build-docker.sh fedora.latest
sudo dnf install ./dist/fedora.latest/nimfx-[0-9]*.x86_64.rpm
```

스크립트는 가장 최신 Fedora용으로 빌드합니다. 그보다 오래된 Fedora에서는 [BUILD.md](BUILD.md#rpm-package)의 `rpmbuild` 절차를 따릅니다.

arm64 컴퓨터에서는 대상을 `fedora.latest.arm64`로 씁니다. 설치 명령에서는 `fedora.latest`를 `fedora.latest.arm64`로, `.x86_64.rpm`을 `.aarch64.rpm`으로 바꿉니다.

### openSUSE Leap 16.1

```bash
sudo zypper install git podman
git clone https://github.com/KMilhan/nimfx
cd nimfx
./scripts/build-docker.sh opensuse
sudo zypper install --allow-unsigned-rpm ./dist/opensuse/nimfx-[0-9]*.x86_64.rpm
```

직접 빌드한 패키지에는 서명이 없습니다. `--allow-unsigned-rpm`을 빼면 `zypper`가 설치를 멈추고 어떻게 할지 묻습니다.

arm64 컴퓨터에서는 대상을 `opensuse.arm64`로 씁니다. 설치 명령에서는 `opensuse`를 `opensuse.arm64`로, `.x86_64.rpm`을 `.aarch64.rpm`으로 바꿉니다.

Tumbleweed에서는 [BUILD.md](BUILD.md#rpm-package)의 `rpmbuild` 절차를 따릅니다. Tumbleweed는 테스트하지 않았습니다.

### Arch Linux

`makepkg`로 빌드하므로 Podman이 필요 없습니다.

```bash
sudo pacman -S --needed base-devel git
mkdir -p nimfx-build/src
cd nimfx-build
git clone https://github.com/KMilhan/nimfx src/nimfx
cp src/nimfx/PKGBUILD .
makepkg --noextract -si
```

`PKGBUILD`는 원래 릴리스 태그를 내려받는데, 이 저장소에는 아직 태그가 없습니다. `--noextract`를 주면 방금 받은 소스로 빌드합니다.

복제한 소스는 `nimfx-build` 아래의 `src/nimfx`에 들어갑니다. `PKGBUILD`는 `nimfx-build` 자체에 들어갑니다. `makepkg`는 `nimfx-build`에서 실행합니다.

일본어를 입력하려면 AUR의 `emacs-mozc`도 설치합니다. Nimfx가 Mozc와 통신할 때 쓰는 `mozc_emacs_helper`가 들어 있습니다. 다른 배포판의 패키지는 이 프로그램을 함께 설치합니다.

### 그 밖의 배포판

Linux Mint, Pop!_OS, LMDE처럼 Ubuntu나 Debian을 바탕으로 만든 배포판에서는 바탕이 되는 버전의 대상을 씁니다. 다음 명령이 바탕이 되는 버전의 이름을 보여 줍니다. 예를 들어 Ubuntu 24.04라면 `noble`이 나옵니다.

```bash
. /etc/os-release; echo "${UBUNTU_CODENAME:-${DEBIAN_CODENAME:-$VERSION_CODENAME}}"
```

위 Ubuntu와 Debian 표에서 바탕이 되는 버전을 찾습니다. 그 행에 있는 대상을 씁니다.

이런 배포판에서는 테스트하지 않았습니다.

나머지 배포판에서는 [BUILD.md](BUILD.md#get-the-source-and-the-dependencies)에 적힌 의존성을 설치하고 소스에서 빌드합니다.

```bash
git clone https://github.com/KMilhan/nimfx
cd nimfx
NOCONFIGURE=1 ./autogen.sh
./configure --prefix=/usr/local
make -j "$(nproc)"
sudo make install
```

`./configure --help`에서 전체 옵션을 볼 수 있습니다. 예를 들어 `--disable-x11`은 Wayland 전용으로 빌드합니다.

### 중국어 입력 데이터

중국어를 입력하려면 병음 같은 입력 방식을 정의한 Rime 스키마가 필요합니다. Ubuntu, Debian, Arch에서는 Nimfx와 함께 설치됩니다. Fedora와 openSUSE에서는 1단계를 마친 뒤 직접 설치합니다. 아래 패키지는 각각 Rime 스키마를 제공합니다.

```bash
# Fedora
sudo dnf install brise

# openSUSE
sudo zypper install rime-schema-default
```

## 2. 데스크톱 설정

프로그램 목록에서 **입력기 설정**을 엽니다. 첫 화면인 **상태**에 아직 되어 있지 않은 설정이 나옵니다. **모두 고치기**를 누르거나, 문제마다 옆에 있는 버튼을 누릅니다.

터미널에서 하려면 데스크톱의 터미널 창에서 다음 명령을 실행합니다. 하는 일은 같습니다. `sudo`는 붙이지 않습니다.

```bash
nimfx-doctor --fix
```

내 파일에 직접 쓴 줄처럼 버튼으로 고칠 수 없는 문제도 있습니다. 그때는 화면에 할 일이 나오고, **파일 열기** 버튼이 그 파일을 엽니다. 터미널에서는 이런 문제 앞에 `[문제]`가 남습니다.

무엇을 왜 바꾸는지는 [`nimfx-doctor`가 바꾸는 것](#nimfx-doctor가-바꾸는-것)에 있습니다. 상태 화면과 명령은 같은 코드를 씁니다.

sway, labwc, Hyprland, Wayfire에서는 바로 다음에 설명하는 단계가 하나 더 필요합니다. 다른 데스크톱에는 필요 없습니다.

### sway, labwc, Hyprland, Wayfire

이 컴포지터들은 패키지가 자동 시작으로 등록한 프로그램을 시작하지 않습니다. 각자의 설정 파일에서 Nimfx를 시작합니다.

| 컴포지터 | 파일 | 추가할 내용 |
|---|---|---|
| sway | `~/.config/sway/config` | `exec nimfx` |
| labwc | `~/.config/labwc/autostart` | `nimfx &` |
| Hyprland | `~/.config/hypr/hyprland.lua` | 아래 Lua 코드 |
| Wayfire | `~/.config/wayfire.ini` | 아래 섹션, 그리고 `plugins` 목록에 `input-method-v1` |

Hyprland:

```lua
hl.on("hyprland.start", function ()
    hl.exec_cmd("nimfx")
end)
```

Hyprland 예전 버전은 `hyprland.conf`를 씁니다. 그 파일에는 `exec-once = nimfx`를 추가합니다.

Wayfire:

```ini
[autostart]
nimfx = nimfx
```

`input-method-v1` 플러그인이 있어야 Wayfire가 입력을 Nimfx에 전달합니다. 이 플러그인은 기본으로 꺼져 있습니다. Wayfire의 `enable_input_method_v2` 옵션은 시험해 보니 동작하지 않았습니다.

이 컴포지터들은 입력을 Nimfx에 직접 전달하므로 Wayland 프로그램 대부분은 이것으로 동작합니다. X11 프로그램과 Qt 5 프로그램에는 [환경 변수](#환경-변수)도 필요합니다. 세션이 변수를 불러오지 않으면 `nimfx-doctor`가 알려 줍니다.

### 트레이 아이콘

트레이 아이콘은 지금 선택된 언어를 보여 줍니다. StatusNotifierItem을 지원하는 패널에만 나타납니다. i3bar나 tint2처럼 지원하지 않는 패널에서도 입력은 되며, 설정은 `nimfx-settings`로 엽니다.

GNOME에는 AppIndicator 확장이 필요합니다. Ubuntu에는 이미 들어 있습니다. Debian, Fedora, Arch에서는 `gnome-shell-extension-appindicator`를 설치합니다. 다시 로그인한 뒤 GNOME 확장 앱에서 확장 기능을 켭니다. openSUSE Leap에는 이 패키지가 없습니다.

## 3. 다시 로그인해서 확인

로그아웃했다가 다시 로그인합니다. 그다음 **입력기 설정**의 **상태** 화면을 다시 엽니다. **Nimfx를 쓸 준비가 되었습니다.**라고 나와야 합니다. 문제가 남아 있으면 그 아래에 할 일이 나옵니다.

터미널에서는 `--fix` 없이 실행합니다. 결과만 보여 주고 아무것도 바꾸지 않습니다.

```bash
nimfx-doctor
```

텍스트 편집기를 열고 기본 단축키를 눌러 봅니다. 언어별 단축키는 해당 언어를 켰을 때만 동작합니다.

| 키 | 동작 |
|---|---|
| `Ctrl+Space`, `Shift+Space` | 최근에 쓴 두 언어를 오갑니다 |
| `Ctrl+Alt+Space` | 다음 언어로 넘어갑니다 |
| `한/영` | 한국어와 시스템 키보드를 오갑니다 |
| `半角/全角` (`Zenkaku_Hankaku`) 또는 `Ctrl+Alt+J` | 일본어와 시스템 키보드를 오갑니다 |
| 왼쪽 또는 오른쪽 `Shift` 단독, `Ctrl+Alt+R` | 중국어와 시스템 키보드를 오갑니다 |

다른 키를 누르지 않고 `Shift`만 눌렀다가 0.5초 안에 떼면 중국어와 시스템 키보드를 오갑니다.

일본어를 선택한 뒤 `한/영` 키를 눌러 한국어로 바꿉니다. 이때 `Shift+Space`를 누르면 일본어로 돌아갑니다. 한 번 더 누르면 다시 한국어로 바뀝니다.

**입력기 설정**의 **언어 엔진** 화면에서 언어를 켜거나 끕니다. 최근에 쓴 두 언어를 오가는 키와 다음 언어로 넘어가는 키는 **키보드** 화면에서 바꿉니다.

**키보드** 화면의 **언어별 전환 키**에는 켜 둔 언어마다 두 목록이 나옵니다. 하나는 해당 언어로 바꾸는 키이고, 다른 하나는 시스템 키보드로 돌아가는 키입니다.

언어 옆의 **설정...**을 누르면 단축키를 바꿀 수 있습니다. 예를 들어 중국어 전환에 `Shift`를 쓰고 싶지 않다면 중국어 설정의 두 목록에서 왼쪽과 오른쪽 `Shift`를 모두 지웁니다. 한국어 설정에서는 한글 자판도 고를 수 있습니다.

언어별 전환 키가 **최근에 쓴 두 언어를 오가는 키**에도 있으면 최근 두 언어를 오갑니다. 이때 `한/영` 키만은 언어별 설정을 따릅니다.

단축키가 겹치면 **상태** 화면과 `nimfx-doctor`가 어떤 키에 어떤 동작이 겹치는지 알려 줍니다. **모두 고치기**와 `nimfx-doctor --fix`는 단축키를 바꾸지 않습니다.

### 한자와 후보 창

`한자` 키를 누르면 입력하던 한글에 맞는 한자 목록이 나옵니다. 번호를 누르거나 마우스로 클릭해서 고릅니다. 일본어와 중국어를 입력할 때도 이런 후보 창이 나옵니다.

이미 입력을 마친 글자도 커서를 글자 바로 뒤에 두고 `한자` 키를 누르면 바꿀 수 있습니다. Ubuntu 22.04와 Debian 12에서는 `GTK_IM_MODULE`이 `nimfx`여야 합니다. 그렇지 않으면 Wayland의 GTK 프로그램에서 바꾸려는 글자보다 많은 글자가 지워질 수 있습니다. GTK 3은 3.24.36, GTK 4는 4.9.2보다 오래된 버전에 이 버그가 있습니다. 변수를 정하는 방법은 [환경 변수](#환경-변수)에 있습니다.

X11에서는 후보 창이 입력하는 글자 옆에 뜹니다. 다만 Ubuntu 22.04에서 X11의 입력기 규약인 XIM을 쓰는 프로그램은 다를 수 있습니다. Ubuntu 22.04의 libX11은 1.8.2보다 오래되어 글자 위치를 Nimfx에 알려 주지 못할 때가 있습니다. 이때는 후보 창이 입력란이나 창 아래에 뜹니다.

Wayland 프로그램은 자기 창이 화면 어디에 있는지 모릅니다. 그래서 Nimfx의 GTK 모듈이나 Qt 모듈을 쓰는 Wayland 프로그램에서는 후보 창이 화면 아래쪽에 뜹니다.

1.10보다 오래된 sway에서는 모든 Wayland 프로그램의 후보 창이 화면 아래쪽에 뜹니다. 이때는 Xwayland가 필요합니다. sway는 기본으로 Xwayland를 켭니다.

### 비밀번호 입력란

비밀번호 입력란에서는 시스템 키보드로 입력되고, 트레이 아이콘도 시스템 키보드로 바뀝니다. 이때 언어 전환 키는 동작하지 않습니다. 입력란을 벗어나면 쓰던 언어로 돌아옵니다.

GNOME 터미널, Ptyxis처럼 VTE 라이브러리를 쓰는 터미널에서는 `sudo`, `su`, `ssh`가 비밀번호를 물을 때도 똑같이 동작합니다. 이때 `GTK_IM_MODULE`이 `nimfx`여야 합니다. 트레이 아이콘은 비밀번호의 첫 글자를 누를 때 바뀝니다.

다음 경우에는 비밀번호를 입력하는 중인지 Nimfx가 알 수 없습니다. 직접 영어로 바꿔야 합니다.

- Konsole, kitty, foot, Alacritty 같은 다른 터미널
- tmux 안이나 `ssh`로 접속한 다른 컴퓨터에서 묻는 비밀번호
- `sudo passwd`처럼 `sudo`로 실행한 프로그램이 묻는 비밀번호 (`sudo` 자신의 비밀번호는 괜찮습니다)
- XIM을 쓰는 프로그램

## `nimfx-doctor`가 바꾸는 것

아래 내용은 직접 바꿔도 됩니다.

### 환경 변수

GTK, Qt, X11 프로그램은 환경 변수를 읽어 입력기를 찾습니다. 새 세션에서 `GTK_IM_MODULE`과 `QT_IM_MODULE`은 `nimfx`여야 하고, `XMODIFIERS`는 `@im=nimfx`여야 합니다. `nimfx-doctor --fix`는 홈 디렉터리의 다음 파일에 이 변수를 설정합니다.

| 파일 | 쓰이는 곳 |
|---|---|
| `~/.config/environment.d/50-input.conf` | Wayland 세션 |
| `~/.xprofile` | X11 세션 |
| `~/.config/imsettings/xinputrc` | Fedora의 X11 세션. 여기서는 `imsettings`라는 도구가 변수를 정합니다. 직접 작성한 파일이 있었다면 `xinputrc.bak`으로 남습니다. |
| `~/.xim` | openSUSE의 X11 세션 |
| `~/.xinputrc` | Ubuntu와 Debian. `im-config`라는 도구가 만듭니다. 직접 작성한 파일이 있었다면 `.xinputrc.bak`으로 남습니다. |

**입력기 설정**의 **새 세션에서 Nimfx 쓰기** 스위치도 같은 파일을 바꿉니다. 이 스위치는 **키보드** 화면에 있습니다. 되돌리려면 스위치를 끕니다.

### GNOME과 Cinnamon Wayland

일부 Wayland 프로그램은 환경 변수를 쓰지 않고 데스크톱에서만 입력을 받습니다. Chromium, Electron 프로그램, Wayland 모드의 JetBrains IDE가 그렇습니다. Qt 6.7 이상을 쓰는 프로그램도 그렇습니다. GNOME과 Cinnamon은 이런 프로그램의 입력을 IBus로 넘기고, Nimfx에는 자체 IBus 엔진이 있습니다.

`nimfx-doctor --fix`는 입력 소스를 이 엔진 하나로 지정합니다. 다른 소스가 선택된 동안에는 키가 Nimfx에 전달되지 않습니다. 다음 명령으로 직접 지정할 수도 있습니다.

```bash
# GNOME
gsettings set org.gnome.desktop.input-sources sources "[('ibus', 'nimfx')]"

# Cinnamon
gsettings set org.cinnamon.desktop.input-sources sources "[('ibus', 'nimfx')]"
```

GNOME에서는 **설정 → 키보드 → 입력 소스**에서 해도 됩니다. **기타 → Nimfx**를 추가하고 나머지 소스를 지웁니다.

`ibus` 패키지는 지우지 마세요. 두 데스크톱 모두 입력을 넘길 때 필요합니다.

### KDE Plasma Wayland

KDE에도 이런 프로그램이 있습니다. KDE의 창 관리자인 KWin은 이런 프로그램의 입력을 입력기 하나에만 전달하고, 그 입력기를 직접 실행합니다. `nimfx-doctor --fix`는 여기에서 Nimfx를 선택합니다. KDE 시스템 설정의 **가상 키보드** 화면에서 직접 선택할 수도 있습니다. 되돌리려면 그 화면에서 **없음**을 선택합니다.

### 다른 입력기

로그인할 때 다른 입력기가 시작되고 있으면 `nimfx-doctor --fix`가 끕니다.

- `~/.config/autostart`에 있는 파일은 이름 끝에 `.bak`을 붙입니다.
- `/etc/xdg/autostart`에 있는 파일은 모든 사용자가 쓰므로 바꾸지 않습니다. 대신 같은 이름의 파일을 `~/.config/autostart`에 만듭니다. 이 파일이 내 계정에서만 그 프로그램을 끕니다.

어느 파일을 바꿨는지, 어떻게 되돌리는지는 명령이 알려 줍니다.

## Fcitx5에서 옮기기

이 순서로 합니다.

1. 설정을 저장합니다.
2. 이 문서의 1단계와 2단계를 합니다.
3. Fcitx5를 제거합니다.
4. [예전 설정](#예전-설정)을 지우고, 3단계처럼 다시 로그인합니다.

Nimfx에는 한국어, 일본어(Mozc), 중국어(Rime) 엔진이 있습니다. Unikey나 Chewing처럼 다른 Fcitx5 엔진을 쓴다면 Nimfx로 대신할 수 없습니다.

### 설정 저장

Nimfx는 Fcitx5의 설정을 읽지 않습니다. 두벌식이 아닌 한글 자판을 쓴다면 이름을 확인해 둡니다.

```bash
grep Keyboard ~/.config/fcitx5/conf/hangul.conf
```

Mozc 사전은 어떤 입력기에서나 `~/.config/mozc`에 저장되므로 복사할 필요가 없습니다. Rime를 쓴다면 Fcitx5를 끄고 파일을 복사합니다. Fcitx5를 제거하기 전에 합니다.

```bash
fcitx5-remote -e
mkdir -p ~/.config/nimfx
cp -r ~/.local/share/fcitx5/rime ~/.config/nimfx/
```

### Nimfx 설치 후 Fcitx5 제거

먼저 이 문서의 1단계와 2단계를 따라 합니다. 그다음 Fcitx5를 제거합니다.

```bash
# Ubuntu, Debian
sudo apt purge 'fcitx5*'

# Fedora
sudo dnf remove 'fcitx5*'

# openSUSE
sudo zypper remove 'fcitx5*'

# Arch
sudo pacman -Rns $(pacman -Qq | grep '^fcitx5')
```

Fedora에서는 이 단계를 건너뛰지 마세요. `fcitx5-autostart` 패키지가 로그인할 때마다 모든 사용자의 변수를 `fcitx`로 설정합니다.

Arch에서는 `emacs-mozc`를 설치하기 전에 `fcitx5-mozc`를 제거합니다. 둘 다 Mozc를 포함하고 있어 함께 설치할 수 없습니다.

끝으로 [예전 설정](#예전-설정)을 지우고, 3단계처럼 다시 로그인합니다.

### 달라지는 점

- Fcitx5에서 `Ctrl+Space`는 입력기를 켜고 끕니다. Nimfx에서는 최근에 쓴 두 언어를 오갑니다. 영어 말고 한 언어만 쓴다면 차이가 없습니다.
- 한글 자판은 **입력기 설정**에서 고릅니다. 두 프로그램 모두 libhangul의 자판을 쓰므로 이름이 같습니다.

## IBus에서 옮기기

이 순서로 합니다.

1. 이 문서의 1단계와 2단계를 합니다.
2. 설정을 복사합니다. IBus 엔진을 지우기 전에 합니다.
3. IBus 엔진을 제거합니다.
4. [예전 설정](#예전-설정)을 지우고, 3단계처럼 다시 로그인합니다.

Nimfx에는 한국어, 일본어(Mozc), 중국어(Rime) 엔진이 있습니다. `ibus-table`이나 `ibus-unikey`처럼 다른 IBus 엔진을 쓴다면 Nimfx로 대신할 수 없습니다.

### Nimfx 설치와 설정 복사

먼저 이 문서의 1단계와 2단계를 따라 합니다. IBus 엔진은 아직 지우지 마세요. 다음 명령이 `ibus-hangul`의 설정을 읽어 한글 자판을 복사합니다.

```bash
gsettings set org.nimfx.engines.nimfx-libhangul get-method-infos \
    "$(gsettings get org.freedesktop.ibus.engine.hangul hangul-keyboard)"
```

이 명령은 `ibus-hangul`에서 자판을 읽어 Nimfx 한글 엔진에 같은 값을 씁니다.

Mozc 사전은 어떤 입력기에서나 `~/.config/mozc`에 저장되므로 복사할 필요가 없습니다. Rime를 쓴다면 파일을 복사합니다.

```bash
mkdir -p ~/.config/nimfx
cp -r ~/.config/ibus/rime ~/.config/nimfx/
```

### IBus 엔진 제거

더는 쓰지 않는 엔진을 제거합니다. 다음은 `ibus-hangul`의 예입니다.

```bash
# Ubuntu, Debian
sudo apt purge ibus-hangul

# Fedora
sudo dnf remove --no-autoremove ibus-hangul

# openSUSE
sudo zypper remove ibus-hangul

# Arch
sudo pacman -R ibus-hangul
```

이 명령들은 `ibus` 패키지를 남겨 둡니다. [GNOME과 Cinnamon](#gnome과-cinnamon-wayland)에는 `ibus`가 필요하므로 지우지 마세요. 다른 데스크톱에서는 `ibus`가 필요한 패키지가 없다면 함께 지워도 됩니다.

끝으로 [예전 설정](#예전-설정)을 지우고, 3단계처럼 다시 로그인합니다.

### 달라지는 점

- `ibus-hangul`에서 `Shift+Space`는 영어와 한국어를 오갑니다. Nimfx에서는 최근에 쓴 두 언어를 오갑니다. 세 번째 언어를 쓰지 않는다면 차이가 없습니다.
- GNOME에서는 입력 소스가 Nimfx 하나뿐이므로 `Super+Space`로 언어를 바꿀 수 없습니다. Nimfx 단축키나 트레이 아이콘을 씁니다.

## Nimf에서 옮기기

이 순서로 합니다.

1. Nimfx를 설치합니다. 아래 표는 기존 Nimf의 처리 방식을 보여 줍니다.
2. 설정과 Rime 파일을 복사합니다.
3. Nimf를 잘 쓰고 있었더라도 2단계를 다시 합니다.
4. 3단계처럼 다시 로그인합니다.

Nimf와 Nimfx는 함께 설치할 수 없습니다. 이미 설치된 Nimf는 Nimfx를 설치하는 방법에 따라 다음과 같이 처리됩니다.

| 설치 방법 | 기존 Nimf |
|---|---|
| `apt` | 제거합니다. 설정 파일은 `sudo apt purge nimf`를 실행할 때까지 `/etc`에 남습니다. |
| `dnf`, `zypper` | 제거합니다. |
| `pacman`, `makepkg -si` | `pacman`이 제거할지 묻습니다. `y`로 답하세요. 다르게 답하면 아무것도 설치하지 않습니다. |
| `make install` | 오류를 내고 멈춥니다. Nimf를 먼저 제거하세요. |

Nimfx는 Nimf의 설정을 읽지 않습니다. 1단계를 마친 뒤 쓰던 설정과 Rime 파일을 복사합니다. 첫 번째 명령은 dconf 설정을 `/org/nimf/`에서 `/org/nimfx/`로 복사하고 이름을 바꿉니다. 두 번째 명령은 `~/.config/nimf`가 있을 때만 Rime 파일을 복사합니다.

```bash
dconf dump /org/nimf/ | sed 's/nimf/nimfx/g' | dconf load /org/nimfx/
mkdir -p ~/.config/nimfx
test ! -d ~/.config/nimf || cp -r ~/.config/nimf/. ~/.config/nimfx/
```

명령과 입력 모듈의 이름도 바뀌었습니다. Nimf를 잘 쓰고 있었더라도 2단계를 다시 합니다. 그러면 Nimf를 선택하던 파일이 새 설정으로 바뀝니다.

하모니카의 `install` 스크립트는 기본으로 `ibus-daemon`을 끕니다. 그 스크립트를 실행했다면 `/usr/bin/ibus-daemon.bak`을 `/usr/bin/ibus-daemon`으로 되돌립니다. GNOME에는 `ibus-daemon`이 필요합니다.

## 예전 설정

패키지를 지운 뒤에도 내 설정 파일에 남은 줄이 Fcitx5, IBus, Nimf를 계속 선택할 수 있습니다. **상태** 화면과 `nimfx-doctor`가 이런 줄을 파일 이름, 줄 번호와 함께 보여 줍니다. 직접 쓴 줄이므로 대신 고치지는 않습니다.

이 줄들을 지웁니다. `/etc`에 있는 파일을 고치려면 `sudo`가 필요합니다.

`~/.config/environment.d`의 파일은 이름순으로 읽습니다. 마지막 파일의 값이 적용됩니다. 그래서 `fcitx5.conf` 같은 파일이 있으면 Nimfx의 `50-input.conf`보다 우선합니다.

## 테스트하지 않은 것

- Snap과 Flatpak 프로그램. 시스템에 설치된 Nimfx 입력 모듈을 볼 수 없습니다.
- Cinnamon, labwc, Hyprland, Wayfire. 회귀 테스트가 다루지 않습니다. 2026년 12월에 Arch Linux에서 직접 해 봤을 때는 설정 단계가 동작했습니다.
- arm64 패키지. 위 표에는 arm64 대상이 있지만, [회귀 테스트](tests/regression/README.md)는 x86_64만 다룹니다.

# Nimfx

[![Build](https://github.com/KMilhan/nimfx/actions/workflows/build.yml/badge.svg?branch=master)](https://github.com/KMilhan/nimfx/actions/workflows/build.yml)
[![Memory safety](https://github.com/KMilhan/nimfx/actions/workflows/memory.yml/badge.svg?branch=master)](https://github.com/KMilhan/nimfx/actions/workflows/memory.yml)
[![Distribution regression](https://github.com/KMilhan/nimfx/actions/workflows/regression.yml/badge.svg?branch=master)](https://github.com/KMilhan/nimfx/actions/workflows/regression.yml)
![version](https://img.shields.io/badge/version-1.4.19-blue)

[English](README.md) | **한국어**

Nimfx는 리눅스에서 한국어, 일본어, 중국어를 입력하는 입력기 프레임워크입니다.

이 프로젝트는 [하모니카팀](https://hamonikr.org)의 작업을 바탕으로 합니다. 하모니카팀은 김호동 님이 만든 원래 Nimf를 이어받아 개발해 왔습니다. 이 프로젝트는 [hamonikr/nimf](https://github.com/hamonikr/nimf) 1.4.19에서 출발해 다른 이름으로 따로 개발하며, 아래 변경사항은 하모니카 릴리스에 들어 있지 않습니다.

![입력기 설정의 상태 화면](docs/nimfx-ko.png)

## 하모니카 1.4.19 이후 변경사항

- 설정 창이 GTK4를 사용합니다.
- 후보 창도 GTK4를 사용하지만, KWin이나 1.10 이상의 sway 같은 컴포지터에서는 다릅니다. 컴포지터를 통해 입력을 받는 프로그램이면 Nimfx가 후보 창을 직접 그려 글자 옆에 띄웁니다. 그 밖의 경우에 후보 창이 뜨는 위치는 [INSTALL-ko.md](INSTALL-ko.md#한자와-후보-창)에 있습니다.
- 프로그램이 Nimfx를 쓰지 않는 이유를 **입력기 설정**에서 보고, 대부분 클릭 한 번으로 고칩니다. 터미널에서는 `nimfx-doctor` 명령이 같은 일을 합니다.
- `Ctrl+Space`나 `Shift+Space`를 누르면 최근에 쓴 두 언어를 오갑니다. `Ctrl+Alt+Space`를 누르면 다음 언어로 넘어갑니다.
- Wayland 서비스가 `zwp_input_method_v2`를 지원하고, 없으면 `zwp_input_method_v1`을 사용합니다.
- Wayland 모드의 JetBrains IDE처럼 GNOME을 통해서만 입력을 받는 앱을 위해 IBus 엔진을 추가했습니다.
- 일본어 엔진을 Anthy에서 Mozc로 바꿨습니다.
- 트레이 아이콘이 D-Bus의 StatusNotifierItem을 직접 사용하므로 `libayatana-appindicator`가 필요 없습니다.
- 비밀번호 입력란에서는 시스템 키보드로 입력되고, 벗어나면 쓰던 언어로 돌아옵니다. GNOME 터미널, Ptyxis처럼 VTE를 쓰는 터미널에서 `sudo`, `su`, `ssh`가 비밀번호를 물을 때도 똑같이 동작합니다. 동작하지 않는 경우는 [INSTALL-ko.md](INSTALL-ko.md#비밀번호-입력란)에 있습니다.
- GTK2 입력 모듈을 제거했습니다.

## 지원 범위

| 언어 | 엔진 | 기본 단축키 | 참고 |
|---|---|---|---|
| 한국어 | `libhangul` | `한/영` | 두벌식, 세벌식, 사용자 자판 |
| 일본어 | Mozc | `半角/全角` 또는 `Ctrl+Alt+J` | `mozc_emacs_helper`가 필요합니다. deb와 rpm 패키지는 함께 설치합니다. Arch에서는 AUR의 `emacs-mozc`를 설치하세요. |
| 중국어 | `librime` | 왼쪽 또는 오른쪽 `Shift` 단독, `Ctrl+Alt+R` | 번체, 간체 |

단축키를 누르면 해당 언어로 바뀝니다. 한 번 더 누르면 시스템 키보드로 돌아갑니다.

X11과 Wayland에서 동작합니다. GTK3, GTK4, Qt5, Qt6용 입력 모듈과 IBus 엔진이 있고, 그 밖의 X11 프로그램은 XIM 서버로 지원합니다.

그 밖의 60개 언어용 엔진은 별도 프로젝트인 `nimfx-m17n`에 있습니다.

## 설치

아직 내려받을 수 있는 릴리스가 없으므로 패키지를 직접 빌드합니다. Ubuntu 24.04에서는 다음과 같이 합니다.

```bash
sudo apt install git podman
git clone https://github.com/KMilhan/nimfx
cd nimfx
./scripts/build-docker.sh ubuntu.2404
sudo apt install ./dist/ubuntu.2404/nimfx_*.deb
```

**입력기 설정**을 열어 **상태** 화면에서 **모두 고치기**를 누르고 다시 로그인합니다. [단축키](INSTALL-ko.md#3-다시-로그인해서-확인), 언어, 자판도 **입력기 설정**에서 바꿉니다.

배포판과 데스크톱별 방법은 [INSTALL-ko.md](INSTALL-ko.md)에 있습니다.

- 패키지 설치: [Ubuntu, Debian](INSTALL-ko.md#ubuntu-debian), [Fedora](INSTALL-ko.md#fedora), [openSUSE](INSTALL-ko.md#opensuse-leap-161), [Arch Linux](INSTALL-ko.md#arch-linux), [그 밖의 배포판](INSTALL-ko.md#그-밖의-배포판)
- 데스크톱 설정: [GNOME, Cinnamon](INSTALL-ko.md#gnome과-cinnamon-wayland), [KDE](INSTALL-ko.md#kde-plasma-wayland), [sway, labwc, Hyprland, Wayfire](INSTALL-ko.md#sway-labwc-hyprland-wayfire)
- 다른 입력기에서 옮기기: [Fcitx5](INSTALL-ko.md#fcitx5에서-옮기기), [IBus](INSTALL-ko.md#ibus에서-옮기기), [Nimf](INSTALL-ko.md#nimf에서-옮기기)

하모니카 릴리스 페이지의 패키지는 위 변경사항이 없는 하모니카의 Nimf입니다.

## 한글 자판 배열 추가

libhangul에서 사용하는 한글 자판 배열은 다음 경로에 XML 파일로 정의됩니다:

- **시스템 전체**: `/usr/share/libhangul/keyboards`
- **사용자별**: `$HOME/.local/share/libhangul/keyboards` 또는 `$XDG_DATA_HOME/libhangul/keyboards`

기본 제공 예제를 참고하세요:
- `docs/hangul-keyboard-2.xml`
- `docs/hangul-combination-default.xml`

### 일반적인 구조

```xml
<?xml version="1.0" encoding="UTF-8"?>
<hangul-keyboard id="2" type="jamo">
  <name>Dubeolsik</name>
  <name xml:lang="ko">두벌식</name>

  <map id="0">
    <item key="0x41" value="0x1106"/>
    <item key="0x42" value="0x1172"/>
    ...
  </map>

  <combination id="0">
    <item first="0x1100" second="0x1100" result="0x1101"/>
    <item first="0x1169" second="0x1161" result="0x116a"/>
    ...
  </combination>
  <!-- 또는 -->
  <include file="hangul-combination-default.xml"/>
</hangul-keyboard>
```

### 요소 설명

- **`hangul-keyboard`**: 루트 요소
  - `id`: 입력기에서 사용하는 식별자
  - `type`: `jamo`, `jamo-yet`, `jaso`, `jaso-yet`, `ro`
- **`name`**: 표시 이름, `xml:lang`로 지역화 가능
- **`map`**: 키-유니코드 매핑(항상 id=0)
- **`combination`**: 연속 조합 규칙(항상 id=0)
- **`include`**: 다른 XML을 경로로 인라인 포함

## 문서

- [INSTALL-ko.md](INSTALL-ko.md): 설치, 설정, 다른 입력기에서 옮기기
- [BUILD.md](BUILD.md): 의존성, 빌드 옵션, 디버깅 (영어)
- [DOCKER-BUILD.md](DOCKER-BUILD.md): Podman으로 패키지 빌드
- [BENCHMARK.md](BENCHMARK.md): 하모니카 Nimf 및 다른 입력기와 비교한 입력 지연 시간 (영어)
- [docs/memory-safety.md](docs/memory-safety.md): 메모리 소유권 규칙과 sanitizer 검사 (영어)
- [tests/regression](tests/regression/README.md): sway와 KWin에서 하는 패키지 테스트 (영어)

## 기여

이 저장소의 `master` 브랜치로 Pull Request를 보내 주세요. 하모니카 릴리스에서도 같은 문제가 생기면 [hamonikr/nimf](https://github.com/hamonikr/nimf/issues)에도 알려 주세요.

## 만든 사람들과 라이선스

[하모니카팀](https://hamonikr.org)의 작업과 김호동 님의 원래 [Nimf](https://gitlab.com/nimf-i18n/nimf)를 바탕으로 합니다. 하모니카팀은 [Liberapay](https://liberapay.com/hamonikr/)에서 후원할 수 있습니다.

Nimfx는 GNU Lesser General Public License 버전 3 또는 그 이후 버전을 따릅니다. 전문은 [COPYING](COPYING)에 있습니다.

# Podman으로 패키지 빌드하기

이 문서는 `scripts/build-docker.sh`로 배포판별 패키지를 만드는 방법을 설명합니다. 패키지를 설치하고 설정하는 방법은 [INSTALL-ko.md](INSTALL-ko.md)에 있습니다.

## 빌드

Podman과 Git이 필요합니다. Podman은 일반 사용자로 실행하며 데몬은 필요 없습니다.

프로젝트 폴더에서 스크립트에 *타깃*을 넘깁니다. 타깃은 `.docker` 폴더에 있는 Dockerfile의 이름입니다.

```bash
./scripts/build-docker.sh ubuntu.2404
```

스크립트는 다음 순서로 일합니다.

1. `.docker/ubuntu.2404.Dockerfile`로 컨테이너 이미지를 만듭니다. 이미지에는 빌드 도구와 소스가 들어 있습니다.
2. 컨테이너에서 `scripts/build-package.sh`를 실행합니다. 이 스크립트가 배포판의 도구로 패키지를 만듭니다. [회귀 테스트](tests/regression/README.md)도 같은 스크립트를 씁니다.
3. 패키지를 `dist/ubuntu.2404`에 저장합니다. 이 폴더에 있던 이전 패키지는 지웁니다.

빌드에 실패하거나 패키지가 하나도 나오지 않으면 스크립트가 오류로 끝납니다.

## 타깃

| 배포판 | x86_64 | arm64 |
|---|---|---|
| Ubuntu 22.04 | `ubuntu.2204` | |
| Ubuntu 24.04 | `ubuntu.2404` | `ubuntu.2404.arm64` |
| Ubuntu 26.04 | `ubuntu.2604` | `ubuntu.2604.arm64` |
| Debian 12 | `debian.bookworm` | `debian.bookworm.arm64` |
| Debian 13 | `debian.trixie` | `debian.trixie.arm64` |
| Debian sid | `debian.sid` | |
| 최신 Fedora | `fedora.latest` | `fedora.latest.arm64` |
| openSUSE Leap 16.1 | `opensuse` | `opensuse.arm64` |
| Arch Linux | `arch` | |

타깃을 여러 개 넘길 수도 있고, `--all`로 전부 빌드할 수도 있습니다. 하나가 실패해도 나머지를 계속 빌드하고, 실패한 타깃을 마지막에 알려 줍니다. 다른 옵션은 `./scripts/build-docker.sh --help`에서 볼 수 있습니다.

### x86_64 컴퓨터에서 arm64 빌드하기

arm64 프로그램을 실행하는 QEMU를 먼저 등록합니다. 한 번만 하면 됩니다.

```bash
./scripts/setup-multiarch.sh
./scripts/build-docker.sh ubuntu.2404.arm64
```

QEMU는 느리므로 x86_64 빌드보다 훨씬 오래 걸립니다.

## 문제 해결

### UID 매핑 오류

일반 사용자로 실행할 때 UID 매핑 오류가 나면 subuid와 subgid 범위를 할당합니다.

```bash
sudo usermod --add-subuids 100000-165535 --add-subgids 100000-165535 $USER
podman system migrate
```

### 디스크 공간 부족

빌드한 이미지는 `nimfx-build-<타깃>`이라는 이름으로 남아 다음 빌드를 빠르게 합니다. 공간이 부족하면 지웁니다.

```bash
podman rmi nimfx-build-ubuntu.2404
```

## 새 배포판 추가하기

1. `.docker/`에 Dockerfile을 추가합니다.
2. `scripts/build-package.sh`가 그 배포판을 모르면 빌드 방법을 추가합니다.
3. `.github/workflows/release.yml`의 타깃 목록에 추가합니다.
4. 회귀 테스트를 실행하려면 `tests/regression/run.sh`와 `tests/regression/install-deps.sh`에도 추가합니다.

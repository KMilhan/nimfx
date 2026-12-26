FROM debian:bookworm AS builder

# Podman caches this step until debian/control changes. The update belongs to it,
# because the mirrors do not keep the versions of an old package list.
COPY debian/control /src/debian/control
RUN export DEBIAN_FRONTEND=noninteractive \
 && apt-get -qq update \
 && apt-get -qq upgrade \
 && apt-get build-dep --no-install-recommends -y /src

COPY . /src
WORKDIR /src

RUN NOCONFIGURE=1 ./autogen.sh \
 && ./configure --prefix=/usr \
 && make -j "$(nproc)"

ENTRYPOINT ["bash"]

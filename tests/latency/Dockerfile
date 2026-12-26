ARG BASE_IMAGE=nimfx-mozc-ubuntu:test
FROM ${BASE_IMAGE}
USER root
RUN make -C /src clean
COPY . /src
ENV CFLAGS="-g -O2" CXXFLAGS="-g -O2" LDFLAGS=""
ARG NIMFX_BUILD_PROFILING=0
RUN bash tests/mozc/build.sh && bash tests/latency/build.sh
USER tester
ENTRYPOINT ["bash", "/src/tests/latency/session.sh"]

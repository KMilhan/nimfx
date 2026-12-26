# The base is a build image from .docker, which holds a compiled source tree.
ARG BASE_IMAGE=nimfx-regression-ubuntu.2404:base
FROM ${BASE_IMAGE}
USER root
COPY tests/regression/install-deps.sh /tmp/install-deps.sh
RUN bash /tmp/install-deps.sh
COPY . /nimfx
RUN bash /nimfx/tests/regression/install-package.sh /nimfx
# im-config of Ubuntu 26.04 ends if systemd-cat finds no journal, as in a container.
# Without this program, it uses "logger", which does not mind.
RUN rm -f /usr/bin/systemd-cat
RUN bash /nimfx/tests/regression/migrate.sh
RUN bash /nimfx/tests/regression/probes/build.sh /nimfx /usr/local/bin
# The unit suite runs "make check" in the tree of the base image, which cannot
# move because it holds absolute paths.
RUN if [ -d /home/builduser/src ]; then \
      chmod 755 /home/builduser && ln -s /home/builduser/src /src; \
    fi \
 && make -C /src/ check TESTS= \
 && chown -R tester /src/
USER tester
WORKDIR /
ENTRYPOINT []
CMD ["bash", "/nimfx/tests/regression/run-suites.sh"]

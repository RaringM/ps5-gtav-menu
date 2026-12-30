FROM ubuntu:24.04

# The pinned toolchains: tools/ci/toolchains.env, installed by the same scripts CI and the release
# workflows run. The image builds the PS5 packages and the PS4 plugin; it cannot reach a console.
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
      binutils ca-certificates git libdigest-sha-perl make python3 unzip wget \
    && rm -rf /var/lib/apt/lists/*
COPY tools/ci/ /opt/gtavmenu-ci/
RUN /opt/gtavmenu-ci/install-llvm.sh && rm -rf /var/lib/apt/lists/*
RUN /opt/gtavmenu-ci/install-ps5-sdk.sh /opt && /opt/gtavmenu-ci/install-openorbis.sh /opt

ENV LLVM_CONFIG=/usr/lib/llvm-20/bin/llvm-config
ENV PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
ENV OO_PS4_TOOLCHAIN=/opt/OpenOrbis/PS4Toolchain

WORKDIR /workspace
ENTRYPOINT ["make"]
CMD ["all"]

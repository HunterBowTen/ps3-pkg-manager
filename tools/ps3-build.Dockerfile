FROM ubuntu:24.04

ARG PS3DEV_TAG=nightly-2026-07-24
ARG PS3DEV_SHA256=
ARG PSL1GHT_COMMIT=f649a08fd536a9e27c08c7db2d93a2d7ee4c3bbe
ARG PS3LIBRARIES_COMMIT=93c0200bb96ff571f80918a247e16a8a93e5e8ff

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      autoconf automake bison build-essential bzip2 ca-certificates cmake curl flex git libelf-dev \
      libgmp-dev libssl-dev libtool libtool-bin make patch pkg-config python3 python-is-python3 \
      texinfo wget xz-utils zlib1g-dev \
    && rm -rf /var/lib/apt/lists/*

ENV PS3DEV=/usr/local/ps3dev
ENV PSL1GHT=${PS3DEV}
ENV PATH=${PATH}:${PS3DEV}/bin:${PS3DEV}/ppu/bin:${PS3DEV}/spu/bin

RUN curl -fsSL -o /tmp/ps3dev.tar.gz \
      "https://github.com/ps3dev/ps3toolchain/releases/download/${PS3DEV_TAG}/ps3dev-linux-X64.tar.gz" \
    && sha256sum /tmp/ps3dev.tar.gz \
    && if [ -n "${PS3DEV_SHA256}" ]; then echo "${PS3DEV_SHA256}  /tmp/ps3dev.tar.gz" | sha256sum -c -; fi \
    && tar -xzf /tmp/ps3dev.tar.gz -C /usr/local \
    && rm /tmp/ps3dev.tar.gz

RUN git clone https://github.com/ps3dev/PSL1GHT.git /tmp/psl1ght \
    && cd /tmp/psl1ght && git checkout -q "${PSL1GHT_COMMIT}" \
    && make install-ctrl && make -j"$(nproc)" && make install \
    && rm -rf /tmp/psl1ght

RUN git clone https://github.com/ps3dev/ps3libraries.git /tmp/ps3libraries \
    && cd /tmp/ps3libraries && git checkout -q "${PS3LIBRARIES_COMMIT}" \
    && ./libraries.sh 32 \
    && rm -rf /tmp/ps3libraries
COPY ps3-portlibs /tmp/ps3-portlibs
RUN /tmp/ps3-portlibs/build.sh /tmp/portlibs-work \
    && rm -rf /tmp/portlibs-work /tmp/ps3-portlibs

RUN sed -i 's/^Components: main restricted$/Components: main restricted multiverse/' /etc/apt/sources.list.d/ubuntu.sources \
    && apt-get update && apt-get install -y --no-install-recommends libcg \
    && rm -rf /var/lib/apt/lists/* \
    && printf 'void main(float4 c : COLOR0, out float4 o : COLOR) { o = c; }\n' > /tmp/t.fcg \
    && cgcomp -f /tmp/t.fcg /tmp/t.fpo && rm -f /tmp/t.fcg /tmp/t.fpo

RUN apt-get update && apt-get install -y --no-install-recommends ccache \
    && rm -rf /var/lib/apt/lists/*
ENV CCACHE_DIR=/build/build/ccache \
    CCACHE_BASEDIR=/build \
    CCACHE_SLOPPINESS=include_file_mtime,include_file_ctime \
    CCACHE_MAXSIZE=500M

WORKDIR /build

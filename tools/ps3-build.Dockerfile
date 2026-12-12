FROM ubuntu:24.04 AS toolchain

ARG PS3DK_REF=ps3dk-b1801cc8
ARG PS3DK_COMMIT=b1801cc892443ef398923b072cbd63d3f6724c3f
ARG PS3DK_REPO=https://github.com/HunterBowTen/PS3DK.git

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      autoconf automake bison build-essential bzip2 ca-certificates ccache cmake curl file flex git \
      gcc-12 g++-12 libelf-dev libexpat1-dev libgmp-dev libisl-dev libmpc-dev libmpfr-dev \
      libncurses-dev libreadline-dev libssl-dev libtool libtool-bin make ninja-build patch pkg-config \
      python3 python3-dev python-is-python3 texinfo unzip wget xz-utils zip zlib1g-dev \
    && rm -rf /var/lib/apt/lists/*

ENV RUSTUP_HOME=/opt/rust CARGO_HOME=/opt/cargo
RUN curl --proto "=https" --tlsv1.2 -sSf https://sh.rustup.rs | sh -s -- -y --profile minimal --default-toolchain stable \
    && /opt/cargo/bin/rustc --version

ENV PS3DEV=/usr/local/ps3dev
ENV PPU_PREFIX=${PS3DEV}/ppu \
    SPU_PREFIX=${PS3DEV}/spu \
    PS3DK=${PS3DEV}/ps3dk \
    PSL1GHT=${PS3DEV}/ps3dk \
    PORTLIBS=${PS3DEV}/pkgm-portlibs \
    PS3_TOOLCHAIN_ROOT=/opt/ps3dk-src \
    PS3_BUILD_ROOT=/tmp/ps3tc-build \
    PATH=${PS3DEV}/bin:${PS3DEV}/ppu/bin:${PS3DEV}/spu/bin:/opt/cargo/bin:${PATH}

RUN apt-get update && apt-get install -y --no-install-recommends libasound2-dev \
    && rm -rf /var/lib/apt/lists/*

RUN git init -q "${PS3_TOOLCHAIN_ROOT}" \
    && git -C "${PS3_TOOLCHAIN_ROOT}" fetch -q --depth 1 "${PS3DK_REPO}" "${PS3DK_COMMIT}" \
    && git -C "${PS3_TOOLCHAIN_ROOT}" checkout -q FETCH_HEAD \
    && cd "${PS3_TOOLCHAIN_ROOT}" \
    && bash -c 'set -e; source scripts/env.sh \
         && ./scripts/bootstrap.sh \
         && ./scripts/build-spu-toolchain.sh \
         && ./scripts/build-ppu-toolchain.sh \
         && ./scripts/build-psl1ght.sh \
         && ./scripts/build-sdk.sh --headers-only \
         && ./scripts/build-cell-stub-archives.sh \
         && ./scripts/build-portlibs.sh \
         && ./scripts/build-sdk.sh' \
    && cd / && rm -rf "${PS3_BUILD_ROOT}" "${PS3_TOOLCHAIN_ROOT}" /root/.cargo /opt/cargo/registry \
    && find ${PS3DEV}/bin ${PS3DEV}/ppu/bin ${PS3DEV}/ppu/libexec ${PS3DEV}/spu/bin ${PS3DEV}/spu/libexec \
         ${PS3DEV}/ppu/powerpc64-ps3-elf/bin ${PS3DEV}/spu/spu-elf/bin -type f -perm -u+x \
         -exec sh -c 'file -b "$1" | grep -q "^ELF" && strip --strip-unneeded "$1" || true' _ {} \; \
    && ppu-gcc --version | head -1 && ls -l "${PS3DEV}/bin/sprxlinker" "${PS3DEV}/bin/make_self_npdrm" "${PS3DEV}/bin/pkg" \
    && du -sh ${PS3DEV}

COPY ps3-portlibs /tmp/ps3-portlibs
RUN /tmp/ps3-portlibs/build.sh /tmp/portlibs-work \
    && rm -rf /tmp/portlibs-work /tmp/ps3-portlibs \
    && printf '%s\n' "PS3DK ${PS3DK_REF} (${PS3DK_COMMIT})" "$(ppu-gcc --version | head -1)" > ${PS3DEV}/VERSIONS.txt

FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      build-essential ca-certificates ccache file git libelf1t64 libexpat1 libgmp10 libisl23 libmpc3 \
      libmpfr6 libncurses6 libreadline8t64 libssl3t64 libzstd1 make python3 python-is-python3 xz-utils zlib1g \
    && rm -rf /var/lib/apt/lists/*

ENV PS3DEV=/usr/local/ps3dev
ENV PPU_PREFIX=${PS3DEV}/ppu \
    SPU_PREFIX=${PS3DEV}/spu \
    PS3DK=${PS3DEV}/ps3dk \
    PSL1GHT=${PS3DEV}/ps3dk \
    PORTLIBS=${PS3DEV}/pkgm-portlibs \
    PATH=${PS3DEV}/bin:${PS3DEV}/ppu/bin:${PS3DEV}/spu/bin:${PATH}
COPY --from=toolchain ${PS3DEV} ${PS3DEV}
RUN ppu-gcc --version | head -1 && test -f ${PORTLIBS}/lib/libcurl.a

RUN if [ "$(dpkg --print-architecture)" = amd64 ]; then \
      sed -i 's/^Components: main restricted$/Components: main restricted multiverse/' /etc/apt/sources.list.d/ubuntu.sources \
      && apt-get update && apt-get install -y --no-install-recommends libcg \
      && rm -rf /var/lib/apt/lists/* \
      && printf 'void main(float4 c : COLOR0, out float4 o : COLOR) { o = c; }\n' > /tmp/t.fcg \
      && cgcomp -f /tmp/t.fcg /tmp/t.fpo && rm -f /tmp/t.fcg /tmp/t.fpo; \
    fi

ENV CCACHE_DIR=/build/build/ccache \
    CCACHE_BASEDIR=/build \
    CCACHE_SLOPPINESS=include_file_mtime,include_file_ctime \
    CCACHE_MAXSIZE=500M

WORKDIR /build

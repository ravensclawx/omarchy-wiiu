FROM docker.io/library/debian:trixie-slim

RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    build-essential \
    gcc-powerpc-linux-gnu \
    g++-powerpc-linux-gnu \
    binutils-powerpc-linux-gnu \
    gcc-arm-none-eabi \
    binutils-arm-none-eabi \
    libnewlib-arm-none-eabi \
    bc bison flex libssl-dev libelf-dev \
    python3 python3-pycryptodome \
    git xz-utils cpio device-tree-compiler kmod \
    u-boot-tools dosfstools mtools parted e2fsprogs \
    lzop zstd gzip bzip2 rsync file patch \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /work

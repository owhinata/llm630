# Host tools for building both kernels. The cross compilers are mounted from kernel/*/work.
# git: the 6.18 source is a git tree, and the kernel marks its version with "+" when it is changed.
FROM ubuntu:22.04
RUN apt-get update && apt-get install -y --no-install-recommends \
        bc bison build-essential cpio device-tree-compiler flex git kmod \
        libelf-dev libgmp-dev libmpc-dev libmpfr-dev libssl-dev \
        patch perl python3 rsync xz-utils \
    && rm -rf /var/lib/apt/lists/*

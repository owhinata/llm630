# Host tools for building the 4.19 kernel. The cross compiler is mounted from kernel/work.
FROM ubuntu:22.04
RUN apt-get update && apt-get install -y --no-install-recommends \
        bc bison build-essential cpio device-tree-compiler flex kmod \
        libelf-dev libgmp-dev libmpc-dev libmpfr-dev libssl-dev \
        patch perl python3 rsync xz-utils \
    && rm -rf /var/lib/apt/lists/*

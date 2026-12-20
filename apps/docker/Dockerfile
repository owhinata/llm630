# Builds the apps for the board's Debian 13: the same compiler and libraries as there.
FROM debian:trixie
RUN dpkg --add-architecture arm64 && apt-get update \
    && apt-get install -y --no-install-recommends \
        cmake g++-aarch64-linux-gnu ninja-build pkgconf \
        libgstreamer1.0-dev:arm64 libgstreamer-plugins-base1.0-dev:arm64 \
        libopencv-core-dev:arm64 libopencv-imgproc-dev:arm64 \
    && rm -rf /var/lib/apt/lists/*
ENV PKG_CONFIG_LIBDIR=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig

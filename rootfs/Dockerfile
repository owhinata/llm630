# Makes the arm64 root file system on a PC, and builds programs for it: the same compiler and
# libraries as on the board. adb is for the apps.
# Of plugins-bad only the WebRTC library: the whole development package needs 1 GB.
# patch and python3 are for the build of ONNX Runtime.
FROM debian:trixie
RUN dpkg --add-architecture arm64 && apt-get update \
    && apt-get install -y --no-install-recommends \
        adb arch-test ca-certificates mmdebstrap qemu-user-static uidmap \
        cmake g++-aarch64-linux-gnu ninja-build pkgconf \
        patch python3 \
        libgstreamer1.0-dev:arm64 libgstreamer-plugins-base1.0-dev:arm64 \
        libopencv-core-dev:arm64 libopencv-imgproc-dev:arm64 libsoup-3.0-dev:arm64 \
    && cd /tmp && apt-get download libgstreamer-plugins-bad1.0-dev:arm64 libgstreamer-plugins-bad1.0-0:arm64 \
    && for f in *.deb; do dpkg -x "$f" bad; done \
    && cp -r bad/usr/include/gstreamer-1.0/gst/webrtc /usr/include/gstreamer-1.0/gst/ \
    && cd bad/usr/lib/aarch64-linux-gnu && cp -P libgstwebrtc-1.0.so* /usr/lib/aarch64-linux-gnu/ \
    && cp pkgconfig/gstreamer-webrtc-1.0.pc /usr/lib/aarch64-linux-gnu/pkgconfig/ \
    && rm -rf /tmp/* \
    && rm -rf /var/lib/apt/lists/*
ENV PKG_CONFIG_LIBDIR=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig

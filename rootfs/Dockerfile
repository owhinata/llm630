# Makes the arm64 root file system on a PC.
FROM debian:trixie
RUN apt-get update && apt-get install -y --no-install-recommends \
        arch-test ca-certificates mmdebstrap qemu-user-static uidmap \
    && rm -rf /var/lib/apt/lists/*

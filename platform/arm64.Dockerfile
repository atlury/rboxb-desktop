FROM debian:bookworm-slim@sha256:8fc23199a66929a35c183c2592c022cd5a99f07fd512fc0e1b9cee4b7329fe2c
RUN dpkg --add-architecture arm64 && apt-get -qq update && \
    apt-get -y --no-install-recommends install \
      gcc-aarch64-linux-gnu=4:12.2.0-3 libc6-dev-arm64-cross=2.36-8cross1 \
      libdrm-dev:arm64=2.4.114-1+b1 libasound2-dev:arm64=1.2.8-1+b1 \
      qemu-user=1:7.2+dfsg-7+deb12u18+b3 && rm -rf /var/lib/apt/lists/*
USER 65534:65534

FROM ubuntu:jammy
# Optional: a TLS-intercepting proxy. Put its CA in ca-bundle.crt and pass --build-arg PROXY=http://host:port
ARG PROXY=
COPY ca-bundle.crt* /usr/local/share/ca-certificates/
RUN set -e; \
    if [ -n "$PROXY" ]; then \
      printf 'Acquire::https::Proxy "%s";\nAcquire::https::CaInfo "/usr/local/share/ca-certificates/ca-bundle.crt";\n' "$PROXY" > /etc/apt/apt.conf.d/99proxy; \
    fi; \
    host=$(dpkg --print-architecture); \
    if [ "$host" = amd64 ]; then mirror=http://archive.ubuntu.com/ubuntu; else mirror=http://ports.ubuntu.com/ubuntu-ports; fi; \
    printf 'deb [arch=%s] %s jammy main universe\ndeb [arch=%s] %s jammy-updates main universe\ndeb [arch=armhf] http://ports.ubuntu.com/ubuntu-ports jammy main universe\ndeb [arch=armhf] http://ports.ubuntu.com/ubuntu-ports jammy-updates main universe\n' \
      "$host" "$mirror" "$host" "$mirror" > /etc/apt/sources.list; \
    rm -f /etc/apt/sources.list.d/*; \
    dpkg --add-architecture armhf; \
    apt-get update; \
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends ca-certificates; \
    update-ca-certificates; \
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      g++-12-arm-linux-gnueabihf gcc-12-arm-linux-gnueabihf binutils-arm-linux-gnueabihf libc6-dev-armhf-cross \
      cmake ninja-build generate-ninja git python3 python-is-python3 pkg-config file curl \
      libasound2-dev:armhf libjack-jackd2-dev:armhf libfontconfig-dev:armhf libfreetype-dev:armhf libpng-dev:armhf zlib1g-dev:armhf \
      libgl-dev:armhf libegl-dev:armhf libgles-dev:armhf libx11-dev:armhf libxrandr-dev:armhf libxinerama-dev:armhf libxcursor-dev:armhf libxi-dev:armhf libxext-dev:armhf \
      libdrm-dev:armhf libgbm-dev:armhf libboost-dev; \
    rm -rf /var/lib/apt/lists/*
ENV SSL_CERT_FILE=/etc/ssl/certs/ca-certificates.crt GIT_SSL_CAINFO=/etc/ssl/certs/ca-certificates.crt

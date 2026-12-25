# syntax=docker/dockerfile:1
# Stage 1: Build image
ARG DEBIAN_SUITE=sid
ARG SQLITE_YEAR=2026
ARG SQLITE_AUTOCONF_VERSION=3550000
ARG SQLITE_TARBALL_SHA256=1d9c4569215c99f8e8e1c4a8aa405a89105de45bb1ce010a6bfba9dfa74049e8
ARG LIBUV_VERSION=1.53.0
ARG LIBUV_TARBALL_SHA256=279f3f67a24bb9921fe999ca6cd5e332fade8d515873ef9ba054b70e70a31d9e
ARG LLHTTP_VERSION=9.5.0
ARG LLHTTP_TARBALL_SHA256=956d68fbe263eecd774aadc4e8880fdb380526f712745ab4ee1402d251a3b362
ARG NODE_MAJOR=26
ARG DEB_BUILD=false

FROM debian:${DEBIAN_SUITE}-slim AS target-sysroot

ARG DEB_BUILD
ARG TARGETARCH
ARG TARGETVARIANT

ENV DEBIAN_FRONTEND=noninteractive

# Keep ARMv7 development packages in a native target sysroot. Installing them
# into the amd64 builder through Debian multiarch makes sid builds fail whenever
# the two architectures publish a Multi-Arch: same package at different times.
RUN mkdir -p /opt/sysroot-export && \
    if [ "$TARGETARCH/$TARGETVARIANT" = "arm/v7" ]; then \
      apt-get update && \
      apt-get install -y --no-install-recommends \
        systemd-standalone-sysusers ca-certificates && \
      GCC_MAJOR="$(apt-cache depends g++ | \
        sed -n 's/.*Depends: g++-\([0-9][0-9]*\)$/\1/p' | head -n 1)" && \
      test -n "$GCC_MAJOR" && \
      apt-get install -y --no-install-recommends \
        "libstdc++-${GCC_MAJOR}-dev" \
        libavcodec-dev libavformat-dev libavutil-dev libswscale-dev libavfilter-dev \
        libcurl4-openssl-dev libmbedtls-dev libcjson-dev \
        libmosquitto-dev libyaml-dev && \
      if [ "$DEB_BUILD" = "true" ]; then \
        apt-get install -y --no-install-recommends \
          libuv1-dev libsqlite3-dev libllhttp-dev sqlite3; \
      fi && \
      mkdir -p /opt/sysroot-export/usr /opt/sysroot-export/var/lib && \
      if [ -e /usr/include ]; then cp -a /usr/include /opt/sysroot-export/usr/; fi && \
      if [ -e /usr/lib ]; then cp -a /usr/lib /opt/sysroot-export/usr/; fi && \
      if [ -e /lib ]; then cp -a /lib /opt/sysroot-export/; fi && \
      if [ -e /lib32 ]; then cp -a /lib32 /opt/sysroot-export/; fi && \
      if [ -e /lib64 ]; then cp -a /lib64 /opt/sysroot-export/; fi && \
      if [ -e /usr/bin/sqlite3 ]; then mkdir -p /opt/sysroot-export/usr/bin && cp -a /usr/bin/sqlite3 /opt/sysroot-export/usr/bin/; fi && \
      cp -a /var/lib/dpkg /opt/sysroot-export/var/lib/ && \
      rm -rf /var/lib/apt/lists/*; \
    fi

FROM --platform=$BUILDPLATFORM debian:${DEBIAN_SUITE}-slim AS builder

ARG DEBIAN_SUITE
ARG SQLITE_YEAR
ARG SQLITE_AUTOCONF_VERSION
ARG SQLITE_TARBALL_SHA256
ARG LIBUV_VERSION
ARG LIBUV_TARBALL_SHA256
ARG LLHTTP_VERSION
ARG LLHTTP_TARBALL_SHA256
ARG NODE_MAJOR
ARG DEB_BUILD
ARG BUILDARCH
ARG TARGETARCH
ARG TARGETVARIANT

# Set non-interactive mode
ENV DEBIAN_FRONTEND=noninteractive

COPY --from=target-sysroot /opt/sysroot-export/ /opt/target-sysroot/

# Install build dependencies including Node.js and target FFmpeg dev libraries.
# Node.js comes from NodeSource so every Debian suite uses the Node 26 LTS
# baseline used by the web toolchain.
# The builder and runtime both require FFmpeg 9.x.
#
# ARMv7 is cross-compiled on the x86_64 runner. Compiling LiteRT/XNNPACK under
# QEMU accounted for nearly three hours of each release; the target sysroot
# gives the native compiler the armhf headers and libraries without emulation.
#
# Pre-install systemd-standalone-sysusers to satisfy the sysusers virtual
# dependency without pulling in the full systemd package.  The full systemd
# postinst crashes under QEMU ARM emulation (SIGSEGV in systemd 260.x),
# breaking all cross-architecture builds.
RUN if [ "$TARGETARCH/$TARGETVARIANT" = "arm/v7" ]; then \
      test "$BUILDARCH" = "amd64" || { \
        echo "linux/arm/v7 cross-compilation requires an amd64 builder"; exit 1; \
      }; \
    elif [ "$TARGETARCH" != "$BUILDARCH" ]; then \
      echo "Unsupported cross-build: $BUILDARCH -> $TARGETARCH/$TARGETVARIANT"; \
      exit 1; \
    fi && \
    apt-get update && \
    apt-get install -y --no-install-recommends \
      systemd-standalone-sysusers curl ca-certificates gpg && \
    mkdir -p /etc/apt/keyrings && \
    curl -fsSL https://deb.nodesource.com/gpgkey/nodesource-repo.gpg.key | \
      gpg --dearmor -o /etc/apt/keyrings/nodesource.gpg && \
    test "$(gpg --show-keys --with-colons /etc/apt/keyrings/nodesource.gpg | awk -F: '/^fpr:/ { print $10; exit }')" = "6F71F525282841EEDAF851B42F59B5F99B1BE0B4" && \
    echo "deb [signed-by=/etc/apt/keyrings/nodesource.gpg] https://deb.nodesource.com/node_${NODE_MAJOR}.x nodistro main" \
      > /etc/apt/sources.list.d/nodesource.list && \
    printf '%s\n' 'Package: nodejs' 'Pin: origin deb.nodesource.com' 'Pin-Priority: 600' \
      > /etc/apt/preferences.d/nodejs && \
    apt-get update && \
    apt-get install -y --no-install-recommends \
      git cmake build-essential pkg-config file wget nodejs golang-go tzdata && \
    if [ "$TARGETARCH/$TARGETVARIANT" = "arm/v7" ]; then \
      apt-get install -y --no-install-recommends \
        clang:amd64 binutils-arm-linux-gnueabihf:amd64 && \
      printf '%s\n' '#!/bin/sh' \
        'exec /usr/bin/clang --target=arm-linux-gnueabihf --sysroot=/opt/target-sysroot "$@"' \
        > /usr/local/bin/arm-linux-gnueabihf-gcc && \
      printf '%s\n' '#!/bin/sh' \
        'exec /usr/bin/clang++ --target=arm-linux-gnueabihf --sysroot=/opt/target-sysroot "$@"' \
        > /usr/local/bin/arm-linux-gnueabihf-g++ && \
      chmod +x /usr/local/bin/arm-linux-gnueabihf-gcc \
        /usr/local/bin/arm-linux-gnueabihf-g++ && \
      test "$(arm-linux-gnueabihf-gcc -print-target-triple)" = \
        arm-unknown-linux-gnueabihf && \
      printf '#include <iostream>\nint main() { std::cout << 42; }\n' | \
        arm-linux-gnueabihf-g++ -x c++ -o /tmp/armv7-toolchain-check - && \
      file /tmp/armv7-toolchain-check | grep -q 'ELF 32-bit.*ARM' && \
      rm /tmp/armv7-toolchain-check; \
    else \
      apt-get install -y --no-install-recommends \
        libavcodec-dev libavformat-dev libavutil-dev libswscale-dev libavfilter-dev \
        libcurl4-openssl-dev libmbedtls-dev libcjson-dev \
        libmosquitto-dev libyaml-dev; \
    fi && \
    # Verify installation
    node --version && \
    npm --version && \
    go version && \
    rm -rf /var/lib/apt/lists/*

# For .deb builds: use system dev packages instead of building from source.
# This ensures the binary links against system SONAMEs so that libuv, libsqlite3,
# and libllhttp can be proper package dependencies instead of bundled libraries.
RUN if [ "$DEB_BUILD" = "true" ]; then \
      if [ "$TARGETARCH/$TARGETVARIANT" = "arm/v7" ]; then \
        LIBDIR=/opt/target-sysroot/usr/lib/arm-linux-gnueabihf; \
        cp /opt/target-sysroot/usr/bin/sqlite3 /usr/bin/sqlite3; \
      else \
        case "$TARGETARCH" in \
          amd64) LIBDIR=/usr/lib/x86_64-linux-gnu ;; \
          arm64) LIBDIR=/usr/lib/aarch64-linux-gnu ;; \
          *) echo "Unsupported target architecture: $TARGETARCH/$TARGETVARIANT"; exit 1 ;; \
        esac && \
        apt-get update && apt-get install -y --no-install-recommends \
          libuv1-dev libsqlite3-dev libllhttp-dev sqlite3; \
      fi && \
      rm -rf /var/lib/apt/lists/* && \
      cp -a ${LIBDIR}/libuv.so* /usr/lib/ && \
      cp -a ${LIBDIR}/libsqlite3.so* /usr/lib/ && \
      cp -a ${LIBDIR}/libllhttp.so* /usr/lib/; \
    fi

# Build upstream SQLite (skipped for .deb builds which use system libsqlite3)
# Use Debian's SQLite SONAME so the runtime can load either compatible library.
RUN if [ "$DEB_BUILD" != "true" ]; then \
    cd /tmp && \
    wget -q "https://www.sqlite.org/${SQLITE_YEAR}/sqlite-autoconf-${SQLITE_AUTOCONF_VERSION}.tar.gz" && \
    echo "${SQLITE_TARBALL_SHA256}  sqlite-autoconf-${SQLITE_AUTOCONF_VERSION}.tar.gz" | sha256sum -c - && \
    tar -xzf "sqlite-autoconf-${SQLITE_AUTOCONF_VERSION}.tar.gz" && \
    cd "sqlite-autoconf-${SQLITE_AUTOCONF_VERSION}" && \
    if [ "$TARGETARCH/$TARGETVARIANT" = "arm/v7" ]; then \
      CONFIGURE_TARGET="--host=arm-linux-gnueabihf"; \
    else \
      CONFIGURE_TARGET=""; \
    fi && \
    ./configure $CONFIGURE_TARGET --prefix=/usr --libdir=/usr/lib \
      --disable-static --soname=legacy && \
    make -j"$(nproc)" && \
    make install && \
    if [ "$TARGETARCH/$TARGETVARIANT" = "arm/v7" ]; then \
      file /usr/bin/sqlite3 | grep -q "ARM"; \
    else \
      sqlite3 --version; \
    fi; \
    fi

# Build upstream libuv (skipped for .deb builds which use system libuv)
RUN if [ "$DEB_BUILD" != "true" ]; then \
    cd /tmp && \
    wget -q "https://github.com/libuv/libuv/archive/refs/tags/v${LIBUV_VERSION}.tar.gz" -O libuv.tar.gz && \
    echo "${LIBUV_TARBALL_SHA256}  libuv.tar.gz" | sha256sum -c - && \
    tar -xzf libuv.tar.gz && \
    cd "libuv-${LIBUV_VERSION}" && \
    if [ "$TARGETARCH/$TARGETVARIANT" = "arm/v7" ]; then \
      UV_CROSS_ARGS="-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=armv7 -DCMAKE_C_COMPILER=arm-linux-gnueabihf-gcc -DCMAKE_CXX_COMPILER=arm-linux-gnueabihf-g++"; \
    else \
      UV_CROSS_ARGS=""; \
    fi && \
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
      -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBDIR=lib $UV_CROSS_ARGS && \
    cmake --build build -j"$(nproc)" && \
    cmake --install build && \
    pkg-config --modversion libuv; \
    fi

# Build upstream llhttp (skipped for .deb builds which use system libllhttp)
RUN if [ "$DEB_BUILD" != "true" ]; then \
    mkdir -p /tmp/llhttp /usr/include && \
    wget -q "https://github.com/nodejs/llhttp/archive/refs/tags/release/v${LLHTTP_VERSION}.tar.gz" -O /tmp/llhttp.tar.gz && \
    echo "${LLHTTP_TARBALL_SHA256}  /tmp/llhttp.tar.gz" | sha256sum -c - && \
    tar -xzf /tmp/llhttp.tar.gz -C /tmp && \
    cp "/tmp/llhttp-release-v${LLHTTP_VERSION}/include/llhttp.h" /tmp/llhttp/llhttp.h && \
    cp "/tmp/llhttp-release-v${LLHTTP_VERSION}/src/llhttp.c" /tmp/llhttp/llhttp.c && \
    cp "/tmp/llhttp-release-v${LLHTTP_VERSION}/src/api.c" /tmp/llhttp/api.c && \
    cp "/tmp/llhttp-release-v${LLHTTP_VERSION}/src/http.c" /tmp/llhttp/http.c && \
    if [ "$TARGETARCH/$TARGETVARIANT" = "arm/v7" ]; then \
      TARGET_CC=arm-linux-gnueabihf-gcc; \
    else \
      TARGET_CC=cc; \
    fi && \
    "$TARGET_CC" -O2 -fPIC -I/tmp/llhttp -c /tmp/llhttp/llhttp.c -o /tmp/llhttp/llhttp.o && \
    "$TARGET_CC" -O2 -fPIC -I/tmp/llhttp -c /tmp/llhttp/api.c -o /tmp/llhttp/api.o && \
    "$TARGET_CC" -O2 -fPIC -I/tmp/llhttp -c /tmp/llhttp/http.c -o /tmp/llhttp/http.o && \
    "$TARGET_CC" -shared -Wl,-soname,libllhttp.so.9 -o /usr/lib/libllhttp.so.${LLHTTP_VERSION} /tmp/llhttp/llhttp.o /tmp/llhttp/api.o /tmp/llhttp/http.o && \
    ln -sf /usr/lib/libllhttp.so.${LLHTTP_VERSION} /usr/lib/libllhttp.so.9 && \
    ln -sf /usr/lib/libllhttp.so.${LLHTTP_VERSION} /usr/lib/libllhttp.so && \
    install -m 644 /tmp/llhttp/llhttp.h /usr/include/llhttp.h && \
    printf 'prefix=/usr\nexec_prefix=${prefix}\nlibdir=${prefix}/lib\nincludedir=${prefix}/include\n\nName: libllhttp\nDescription: llhttp parser\nVersion: %s\nLibs: -L${libdir} -lllhttp\nCflags: -I${includedir}\n' "$LLHTTP_VERSION" > /usr/lib/pkgconfig/libllhttp.pc && \
    pkg-config --modversion libllhttp; \
    fi

# Custom ARMv7 dependencies are built in the native builder for speed. Mirror
# their target headers and libraries into the sysroot before compiling LightNVR;
# CMAKE_SYSROOT intentionally prevents target code from using builder headers.
RUN if [ "$TARGETARCH/$TARGETVARIANT" = "arm/v7" ] && \
       [ "$DEB_BUILD" != "true" ]; then \
      mkdir -p /opt/target-sysroot/usr/include \
        /opt/target-sysroot/usr/lib/pkgconfig && \
      cp -a /usr/include/sqlite3.h /usr/include/sqlite3ext.h \
        /usr/include/uv.h /usr/include/uv /usr/include/llhttp.h \
        /opt/target-sysroot/usr/include/ && \
      cp -a /usr/lib/libsqlite3.so* /usr/lib/libuv.so* \
        /usr/lib/libllhttp.so* /opt/target-sysroot/usr/lib/ && \
      cp -a /usr/lib/pkgconfig/sqlite3.pc /usr/lib/pkgconfig/libuv.pc \
        /usr/lib/pkgconfig/libllhttp.pc \
        /opt/target-sysroot/usr/lib/pkgconfig/; \
    fi

# LiteRT requires a build-host flatc binary while cross-compiling. Build the
# exact FlatBuffers revision selected by LiteRT, in a layer that changes only
# when its CMake dependency definitions change.
COPY third_party/litert/tflite/tools/cmake /tmp/tflite-cmake
RUN if [ "$TARGETARCH/$TARGETVARIANT" = "arm/v7" ]; then \
      cmake -S /tmp/tflite-cmake/native_tools/flatbuffers \
        -B /tmp/flatc-build \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/opt/host-tools && \
      cmake --build /tmp/flatc-build -j"$(nproc)" && \
      test -x /opt/host-tools/bin/flatc && \
      /opt/host-tools/bin/flatc --version; \
    fi

# Fetch LiteRT's pinned TensorFlow headers before copying application sources.
# Each retry reuses only files that pass the upstream SHA-256 checks.
RUN cd /tmp/tflite-cmake && \
    for delay in 0 2 5 10; do \
      sleep "$delay"; \
      cmake -P modules/Findtensorflow_headers.cmake && exit 0; \
    done; exit 1

# Copy current directory contents into container
WORKDIR /opt
COPY . .
ARG GIT_COMMIT

# Create pkg-config files for MbedTLS with architecture-specific paths
RUN mkdir -p /usr/lib/pkgconfig && \
    case "$TARGETARCH/$TARGETVARIANT" in \
        amd64/) LIB_DIR="/usr/lib/x86_64-linux-gnu"; MBEDTLS_PACKAGE=libmbedtls-dev ;; \
        arm64/*) LIB_DIR="/usr/lib/aarch64-linux-gnu"; MBEDTLS_PACKAGE=libmbedtls-dev ;; \
        arm/v7) LIB_DIR="/usr/lib/arm-linux-gnueabihf"; MBEDTLS_PACKAGE=libmbedtls-dev; \
                DPKG_ADMINDIR="--admindir=/opt/target-sysroot/var/lib/dpkg" ;; \
        *) echo "Unsupported target architecture: $TARGETARCH/$TARGETVARIANT"; exit 1 ;; \
    esac && \
    MBEDTLS_VERSION=$(dpkg-query ${DPKG_ADMINDIR:-} -W -f='${Version}' "$MBEDTLS_PACKAGE" | cut -d- -f1) && \
    echo "prefix=/usr\nexec_prefix=\${prefix}\nlibdir=$LIB_DIR\nincludedir=\${prefix}/include\n\nName: mbedtls\nDescription: MbedTLS Library\nVersion: $MBEDTLS_VERSION\nLibs: -L\${libdir} -lmbedtls\nCflags: -I\${includedir}" > /usr/lib/pkgconfig/mbedtls.pc && \
    echo "prefix=/usr\nexec_prefix=\${prefix}\nlibdir=$LIB_DIR\nincludedir=\${prefix}/include\n\nName: mbedcrypto\nDescription: MbedTLS Crypto Library\nVersion: $MBEDTLS_VERSION\nLibs: -L\${libdir} -lmbedcrypto\nCflags: -I\${includedir}" > /usr/lib/pkgconfig/mbedcrypto.pc && \
    echo "prefix=/usr\nexec_prefix=\${prefix}\nlibdir=$LIB_DIR\nincludedir=\${prefix}/include\n\nName: mbedx509\nDescription: MbedTLS X509 Library\nVersion: $MBEDTLS_VERSION\nLibs: -L\${libdir} -lmbedx509\nCflags: -I\${includedir}" > /usr/lib/pkgconfig/mbedx509.pc && \
    chmod 644 /usr/lib/pkgconfig/mbedtls.pc /usr/lib/pkgconfig/mbedcrypto.pc /usr/lib/pkgconfig/mbedx509.pc

# Build go2rtc from the opensensor/go2rtc dev submodule, including AlexxIT/dev.
# GOTOOLCHAIN=auto selects the patched Go toolchain declared in the fork's go.mod.
RUN mkdir -p /bin /etc/lightnvr/go2rtc && \
    # Build go2rtc from local submodule (already copied by COPY . .)
    cd /opt/go2rtc && \
    GOTOOLCHAIN=auto go version && \
    GOTOOLCHAIN=auto go mod tidy && \
    case "$TARGETARCH/$TARGETVARIANT" in \
      amd64/) GOARCH=amd64; GOARM= ;; \
      arm64/*) GOARCH=arm64; GOARM= ;; \
      arm/v7) GOARCH=arm; GOARM=7 ;; \
      *) echo "Unsupported target architecture: $TARGETARCH/$TARGETVARIANT"; exit 1 ;; \
    esac && \
    GOTOOLCHAIN=auto CGO_ENABLED=0 GOOS=linux GOARCH="$GOARCH" GOARM="$GOARM" \
      go build -ldflags "-s -w" -trimpath -o /bin/go2rtc . && \
    chmod +x /bin/go2rtc && \
    # Create basic configuration file
    echo "# go2rtc configuration file" > /etc/lightnvr/go2rtc/go2rtc.yaml && \
    echo "api:" >> /etc/lightnvr/go2rtc/go2rtc.yaml && \
    echo "  listen: 127.0.0.1:1984" >> /etc/lightnvr/go2rtc/go2rtc.yaml && \
    echo "  base_path: /go2rtc" >> /etc/lightnvr/go2rtc/go2rtc.yaml && \
    echo "" >> /etc/lightnvr/go2rtc/go2rtc.yaml && \
    echo "webrtc:" >> /etc/lightnvr/go2rtc/go2rtc.yaml && \
    echo "  ice_servers:" >> /etc/lightnvr/go2rtc/go2rtc.yaml && \
    echo "    - urls: [stun:stun.l.google.com:19302]" >> /etc/lightnvr/go2rtc/go2rtc.yaml && \
    echo "" >> /etc/lightnvr/go2rtc/go2rtc.yaml && \
    echo "log:" >> /etc/lightnvr/go2rtc/go2rtc.yaml && \
    echo "  level: info" >> /etc/lightnvr/go2rtc/go2rtc.yaml && \
    echo "" >> /etc/lightnvr/go2rtc/go2rtc.yaml && \
    echo "streams:" >> /etc/lightnvr/go2rtc/go2rtc.yaml && \
    echo "  # Streams will be added dynamically by LightNVR" >> /etc/lightnvr/go2rtc/go2rtc.yaml

# Make a slight modification to the install script to skip systemd
RUN if grep -q "systemctl" scripts/install.sh; then \
        sed -i 's/systemctl/#systemctl/g' scripts/install.sh; \
    fi

# Generate version.js before building web assets (it is not checked into git)
RUN LIGHTNVR_GIT_COMMIT="$GIT_COMMIT" ./scripts/extract_version.sh

# OpenSensor hosted builds opt in; public/default images keep telemetry disabled.
ARG ENABLE_SENTRY=OFF
ARG SENTRY_RELEASE
ARG VITE_SENTRY_DSN
ENV ENABLE_SENTRY=${ENABLE_SENTRY} SENTRY_RELEASE=${SENTRY_RELEASE} VITE_SENTRY_RELEASE=${SENTRY_RELEASE} VITE_SENTRY_DSN=${VITE_SENTRY_DSN}

# Build web assets using Vite
RUN --mount=type=secret,id=sentry_auth_token,env=SENTRY_AUTH_TOKEN echo "Building web assets..." && \
    # Verify Node.js and npm are available
    node --version && \
    npm --version && \
    cd /opt/web && \
    # Install npm dependencies (use --ignore-scripts to skip chromedriver install which doesn't support ARM)
    npm ci --ignore-scripts && \
    # Build web assets
    npm run build && \
    # Verify build output exists
    ls -la dist/ && \
    echo "Web assets built successfully"

# Clean any existing build files and build the application with go2rtc support
RUN mkdir -p /etc/lightnvr /var/lib/lightnvr/data /var/log/lightnvr /var/run/lightnvr && \
    chmod -R 777 /var/lib/lightnvr /var/log/lightnvr /var/run/lightnvr && \
    # Seed LiteRT's download directory. Configure rechecks every hash.
    rm -rf build/ && mkdir -p build/Release && \
    cp -R /tmp/tflite-cmake/tensorflow_headers build/Release/ && \
    # Determine architecture-specific pkgconfig path
    case "$TARGETARCH/$TARGETVARIANT" in \
        amd64/) PKG_CONFIG_ARCH_PATH="/usr/lib/x86_64-linux-gnu/pkgconfig"; PKG_CONFIG_SYSROOT=""; TOOLCHAIN_FILE="" ;; \
        arm64/*) PKG_CONFIG_ARCH_PATH="/usr/lib/aarch64-linux-gnu/pkgconfig"; PKG_CONFIG_SYSROOT=""; TOOLCHAIN_FILE="" ;; \
        arm/v7) PKG_CONFIG_ARCH_PATH="/opt/target-sysroot/usr/lib/arm-linux-gnueabihf/pkgconfig"; \
                PKG_CONFIG_SYSROOT="/opt/target-sysroot"; \
                TOOLCHAIN_FILE="/opt/cmake/toolchains/armv7-linux-gnueabihf.cmake" ;; \
        *) echo "Unsupported target architecture: $TARGETARCH/$TARGETVARIANT"; exit 1 ;; \
    esac && \
    # Cross-installing armhf packages does not run the target ldconfig, so
    # recreate the SONAME link that libmosquitto needs for the final link.
    if [ "$TARGETARCH/$TARGETVARIANT" = "arm/v7" ]; then \
      PICOHTTP_LIB=$(find /opt/target-sysroot/usr/lib/arm-linux-gnueabihf -maxdepth 1 \
        -name 'libpicohttpparser.so.1.*' -print -quit) && \
      if [ -n "$PICOHTTP_LIB" ]; then \
        ln -sf "$(basename "$PICOHTTP_LIB")" \
          /opt/target-sysroot/usr/lib/arm-linux-gnueabihf/libpicohttpparser.so.1; \
      fi; \
    fi && \
    # Build the application with go2rtc and SOD dynamic linking
    LIGHTNVR_GIT_COMMIT="$GIT_COMMIT" \
    CMAKE_TOOLCHAIN_FILE="$TOOLCHAIN_FILE" \
    PKG_CONFIG_SYSROOT_DIR="$PKG_CONFIG_SYSROOT" \
    PKG_CONFIG_PATH=/usr/lib/pkgconfig:$PKG_CONFIG_ARCH_PATH:$PKG_CONFIG_PATH \
    PKG_CONFIG_LIBDIR=/usr/lib/pkgconfig:$PKG_CONFIG_ARCH_PATH:/usr/share/pkgconfig \
    ./scripts/build.sh --release --without-tests --with-sod --sod-dynamic --with-go2rtc --go2rtc-binary=/bin/go2rtc --go2rtc-config-dir=/etc/lightnvr/go2rtc --go2rtc-api-port=1984 && \
    if [ "$TARGETARCH/$TARGETVARIANT" = "arm/v7" ]; then \
      ./scripts/install.sh --prefix=/ --with-go2rtc --go2rtc-config-dir=/etc/lightnvr/go2rtc --without-systemd --without-ldconfig; \
    else \
      ./scripts/install.sh --prefix=/ --with-go2rtc --go2rtc-config-dir=/etc/lightnvr/go2rtc --without-systemd; \
    fi

# Fail the build if a cross-compiler silently produced host binaries.
RUN file /bin/lightnvr /bin/go2rtc && \
    if [ "$TARGETARCH/$TARGETVARIANT" = "arm/v7" ]; then \
      file /bin/lightnvr | grep -q "ELF 32-bit.*ARM" && \
      file /bin/go2rtc | grep -q "ELF 32-bit.*ARM"; \
    fi

# Stage 2: Minimal runtime image
# Build the security codec separately until Debian sid ships its fixed package.
# This target follows the final target architecture; no compiler enters runtime.
FROM debian:${DEBIAN_SUITE}-slim AS brotli-security
RUN apt-get update && apt-get install -y --no-install-recommends build-essential cmake curl ca-certificates
WORKDIR /brotli-build
RUN curl -fsSL https://github.com/google/brotli/archive/refs/tags/v1.2.1.tar.gz -o source.tar.gz \
 && echo '98d35d11a78dc453aebb7d10c3748f3f73ff78c8267c0dc697b8631f67bf7e8f  source.tar.gz' | sha256sum -c - \
 && tar xzf source.tar.gz \
 && multiarch="$(dpkg-architecture -qDEB_HOST_MULTIARCH)" \
 && cmake -S brotli-1.2.1 -B out -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON \
      -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBDIR="lib/$multiarch" \
 && cmake --build out -j2 \
 && ctest --test-dir out --output-on-failure -j2 \
 && DESTDIR=/stage cmake --install out \
 && mkdir -p /package/DEBIAN "/package/usr/lib/$multiarch" \
 && cp -a /stage/usr/lib/"$multiarch"/libbrotli*.so.* "/package/usr/lib/$multiarch/" \
 && printf '%s\n' 'Package: libbrotli1' 'Version: 1.2.1-0opensensor1' \
      "Architecture: $(dpkg --print-architecture)" 'Multi-Arch: same' 'Section: libs' \
      'Priority: optional' 'Maintainer: OpenSensor Operations' 'Depends: libc6 (>= 2.29)' \
      'Description: Brotli 1.2.1 security runtime' > /package/DEBIAN/control \
 && dpkg-deb --build --root-owner-group /package /brotli-security.deb

FROM scratch AS sentry-debug-files
COPY --from=builder /bin/lightnvr /lightnvr

FROM debian:${DEBIAN_SUITE}-slim AS runtime
ARG SENTRY_RELEASE
ENV SENTRY_RELEASE=${SENTRY_RELEASE}

ARG DEBIAN_SUITE
ARG SQLITE_AUTOCONF_VERSION

ENV DEBIAN_FRONTEND=noninteractive

# Install only necessary runtime dependencies
RUN apt-get update && apt-get install -y --no-install-recommends \
    ffmpeg \
    libcurl4t64 libmbedtls21 libmbedcrypto16 procps curl ca-certificates \
    libmosquitto1 \
    libyaml-0-2 tzdata sqlite3 && \
    ffmpeg -version | grep -E '^ffmpeg version 9[.]' && \
    rm -rf /var/lib/apt/lists/*

# Create directory structure
RUN mkdir -p \
    /usr/share/lightnvr/models \
    /etc/lightnvr \
    /etc/lightnvr/go2rtc \
    /var/lib/lightnvr \
    /var/lib/lightnvr/www \
    /var/log/lightnvr \
    /var/run/lightnvr && \
    chmod -R 755 /var/lib/lightnvr /var/log/lightnvr /var/run/lightnvr

# Copy binaries from builder
COPY --from=brotli-security /brotli-security.deb /tmp/brotli-security.deb
RUN dpkg -i /tmp/brotli-security.deb && ldconfig \
    && curl --version | grep 'brotli/1.2.1' \
    && rm /tmp/brotli-security.deb

COPY --from=builder /bin/lightnvr /bin/lightnvr
COPY --from=builder /bin/lightnvr-ffmpeg-guard /bin/lightnvr-ffmpeg-guard
COPY --from=builder /bin/go2rtc /bin/go2rtc
COPY --from=builder /usr/lib/libuv.so* /usr/lib/
COPY --from=builder /usr/lib/libllhttp.so* /usr/lib/

# Copy SOD libraries (use /usr/lib/ consistently; on usrmerge systems /lib → /usr/lib)
COPY --from=builder /usr/lib/libsod.so* /usr/lib/

# Keep Debian's CLI and library together when it meets the bundled SQLite version.
# Each CLI embeds SQLite, so install both upstream artifacts on older suites.
ARG DEB_BUILD
RUN --mount=type=bind,from=builder,source=/usr/lib,target=/mnt/builder-lib \
    --mount=type=bind,from=builder,source=/usr/bin/sqlite3,target=/mnt/builder-sqlite3 \
    set -eu; \
    case "$(dpkg --print-architecture)" in \
      amd64) multiarch=x86_64-linux-gnu ;; \
      arm64) multiarch=aarch64-linux-gnu ;; \
      armhf) multiarch=arm-linux-gnueabihf ;; \
      *) echo "Unsupported runtime architecture" >&2; exit 1 ;; \
    esac; \
    test "$(dpkg-query -W -f='${Version}' sqlite3)" = "$(dpkg-query -W -f='${Version}' libsqlite3-0)"; \
    expected_sqlite="$(/usr/bin/sqlite3 :memory: 'SELECT sqlite_version();')"; \
    expected_library="$(readlink -f "/usr/lib/$multiarch/libsqlite3.so.0")"; \
    bundled_sqlite="$((SQLITE_AUTOCONF_VERSION / 1000000)).$(((SQLITE_AUTOCONF_VERSION / 10000) % 100)).$(((SQLITE_AUTOCONF_VERSION / 100) % 100))"; \
    if [ "$DEB_BUILD" != "true" ] && dpkg --compare-versions "$expected_sqlite" lt "$bundled_sqlite"; then \
      expected_sqlite="$bundled_sqlite"; \
      expected_library="/usr/lib/$multiarch/libsqlite3.so.$bundled_sqlite"; \
      install -m 644 /mnt/builder-lib/libsqlite3.so.0 "$expected_library"; \
      install -m 755 /mnt/builder-sqlite3 /usr/local/bin/sqlite3; \
      ldconfig; \
    fi; \
    actual_sqlite="$(sqlite3 :memory: 'SELECT sqlite_version();')"; \
    sqlite_library="$(ldd /bin/lightnvr | awk '$1 == "libsqlite3.so.0" {print $3}')"; \
    test -n "$sqlite_library"; \
    actual_library="$(readlink -f "$sqlite_library")"; \
    echo "SQLite CLI: $actual_sqlite (expected $expected_sqlite)"; \
    echo "LightNVR SQLite library: $actual_library (expected $expected_library)"; \
    test "$actual_sqlite" = "$expected_sqlite"; \
    test "$actual_library" = "$expected_library"

# Copy web assets (copy CONTENTS of dist into /var/lib/lightnvr/www)
COPY --from=builder /opt/web/dist/ /var/lib/lightnvr/www/

# Copy database migrations
COPY --from=builder /opt/db/migrations/ /usr/share/lightnvr/migrations/

# Copy entrypoint script
COPY docker-entrypoint.sh /usr/local/bin/
RUN chmod +x /usr/local/bin/docker-entrypoint.sh

# Start LightNVR only. LightNVR owns the go2rtc process lifecycle so stream
# source overrides and config override changes can restart go2rtc in-place.
COPY docker-start.sh /bin/start.sh
RUN chmod +x /bin/start.sh

# Run the recorder and its managed go2rtc child without root privileges.
RUN groupadd --gid 10001 lightnvr && useradd --uid 10001 --gid 10001 --no-create-home --shell /usr/sbin/nologin lightnvr && \
    mkdir -p /var/lib/lightnvr/data/recordings /var/lib/lightnvr/data/database \
      /var/lib/lightnvr/data/models /var/log/lightnvr /var/run/lightnvr && \
    chmod -R go-w /var/lib/lightnvr /var/log/lightnvr /var/run/lightnvr && \
    chown -R 10001:10001 /etc/lightnvr /var/lib/lightnvr/data \
      /var/log/lightnvr /var/run/lightnvr

USER 10001:10001

# Define volumes for persistent data only
# Note: Do NOT mount /var/lib/lightnvr directly as it will overwrite web assets
# Keep the parent data volume for existing deployments. Declaring child volumes
# creates anonymous mounts that hide data inside an existing parent bind (#946).
# Compose can still explicitly mount database, recordings and models separately.
VOLUME ["/etc/lightnvr", "/var/lib/lightnvr/data"]

# Expose ports
EXPOSE 8080 8554 8555 8555/udp

# Environment variables for configuration
ENV GO2RTC_CONFIG_PERSIST=true \
    LIGHTNVR_AUTO_INIT=true \
    LIGHTNVR_WEB_ROOT=/var/lib/lightnvr/www

# Health check
HEALTHCHECK --interval=30s --timeout=3s --start-period=10s --retries=3 \
    CMD curl -f http://localhost:8080/ || exit 1

# Use entrypoint script for initialization
ENTRYPOINT ["/usr/local/bin/docker-entrypoint.sh"]

# Command to start the services
CMD ["/bin/start.sh"]

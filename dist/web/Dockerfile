FROM emscripten/emsdk:6.0.6 AS build

# Used to invalidate layer cache but not mount cache
# See https://github.com/moby/moby/issues/41715#issuecomment-733976493
ARG UNIQUEKEY=1

ARG APT_MIRROR
RUN [ -z "$APT_MIRROR" ] || sed -i -e "s|archive.ubuntu.com|${APT_MIRROR}|g" -e "s|security.ubuntu.com|${APT_MIRROR}|g" /etc/apt/sources.list.d/ubuntu.sources

RUN apt update
RUN apt install -y git ccache autoconf autoconf-archive automake libtool pkg-config ninja-build

RUN <<EOF
# Install vcpkg
# Note: we are a patch on the libmagic port
set -xe

git clone --depth 1 https://github.com/microsoft/vcpkg /vcpkg
/vcpkg/bootstrap-vcpkg.sh
sed -i 's/vcpkg_install_make(${EXTRA_ARGS})/vcpkg_install_make(${EXTRA_ARGS} SUBPATH src)/g' /vcpkg/ports/libmagic/portfile.cmake
# Nettle would otherwise assemble x86_64 .s files for wasm
sed -i 's/^set(disable_assembly OFF)/set(disable_assembly ON)/' /vcpkg/ports/nettle/portfile.cmake
EOF

# Patch vcpkg build instructions to add -pthread flag
# Even dependencies must be built with -pthread to be able to use USE_PTHREADS=1
RUN <<EOF
set -xe

echo '
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -pthread")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -pthread")
' >> /emsdk/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake
EOF

ENV VCPKG_DEFAULT_BINARY_CACHE=/cache/vcpkg
RUN --mount=type=cache,target=/cache <<EOF
# Install dependencies with vcpkg
set -xe

mkdir -p $VCPKG_DEFAULT_BINARY_CACHE

/vcpkg/vcpkg install --triplet=wasm32-emscripten --cmake-args=-DVCPKG_BUILD_TYPE=release libmagic
/vcpkg/vcpkg install --triplet=wasm32-emscripten --cmake-args=-DVCPKG_BUILD_TYPE=release freetype
# Print the build logs before Docker discards the failed layer.
/vcpkg/vcpkg install --triplet=wasm32-emscripten --cmake-args=-DVCPKG_BUILD_TYPE=release nettle || {
    tail -n 100 /vcpkg/buildtrees/nettle/build-wasm32-emscripten-rel-out.log \
        /vcpkg/buildtrees/nettle/build-wasm32-emscripten-rel-err.log || true
    grep -n -B3 -A8 -E 'error|Error [0-9]' /vcpkg/buildtrees/nettle/build-wasm32-emscripten-rel-*.log | head -80 || true
    exit 1
}
/vcpkg/vcpkg install --triplet=wasm32-emscripten --cmake-args=-DVCPKG_BUILD_TYPE=release zlib
/vcpkg/vcpkg install --triplet=wasm32-emscripten --cmake-args=-DVCPKG_BUILD_TYPE=release bzip2
/vcpkg/vcpkg install --triplet=wasm32-emscripten --cmake-args=-DVCPKG_BUILD_TYPE=release liblzma
/vcpkg/vcpkg install --triplet=wasm32-emscripten --cmake-args=-DVCPKG_BUILD_TYPE=release zstd
EOF

# Build ImHex
ARG JOBS=4
ENV CCACHE_DIR=/cache/ccache

RUN mkdir /build
WORKDIR /build
ARG BUILD_TYPE=Release
RUN --mount=type=cache,target=/cache \
    --mount=type=bind,source=.,target=/imhex <<EOF

set -xe
ccache -zs

/vcpkg/downloads/tools/cmake-*/cmake-*/bin/cmake /imhex                                                                                            \
    -G "Ninja"                                                                                          \
    -DIMHEX_OFFLINE_BUILD=ON                                                                            \
    -DIMHEX_STATIC_LINK_PLUGINS=ON                                                                      \
    -DIMHEX_EXCLUDE_PLUGINS="script_loader;remote"                                                      \
    -DIMHEX_COMPRESS_DEBUG_INFO=OFF                                                                     \
    -DNATIVE_CMAKE_C_COMPILER=gcc                                                                       \
    -DNATIVE_CMAKE_CXX_COMPILER=g++                                                                     \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache                                                                  \
    -DCMAKE_CXX_COMPILER_LAUNCHER=ccache                                                                \
    -DCMAKE_TOOLCHAIN_FILE=/vcpkg/scripts/buildsystems/vcpkg.cmake                                      \
    -DVCPKG_CHAINLOAD_TOOLCHAIN_FILE=/emsdk/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake \
    -DLIBROMFS_COMPRESS_RESOURCES=OFF                                                                   \
    -DIMHEX_ENABLE_PLUGIN_TESTS=OFF                                                                     \
    -DCMAKE_BUILD_TYPE=${BUILD_TYPE}

ninja -j $JOBS

cp /imhex/dist/web/source/* /build
ccache -s
EOF

# Create a file dedicated to store wasm size, because I know no way to get the wasm content length if the web server uses compression
# See https://stackoverflow.com/questions/41701849/cannot-modify-accept-encoding-with-fetch https://github.com/AnthumChris/fetch-progress-indicators/issues/13
RUN du -b /build/imhex.wasm | cut -f1 > imhex.wasm.size

FROM scratch AS raw
COPY --from=build [             \
    # ImHex                     \
    "/build/imhex.wasm",        \
    "/build/imhex.wasm.size",   \
    "/build/imhex.js",          \
                                \
    # Static files              \
    "/build/index.html",        \
    "/build/style.css",         \
    "/build/wasm-config.js",    \
    "/build/enable-threads.js", \
    "/build/favicon.ico",       \
    "/build/icon.svg",          \
    "/build/manifest.json",     \
    "/build/robots.txt",        \
    "/build/sitemap.xml",       \
                                \
    # Destination               \
    "./"                        \
]

FROM nginx
COPY --from=raw . /usr/share/nginx/html
RUN chmod -R 755 /usr/share/nginx/html

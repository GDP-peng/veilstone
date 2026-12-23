#!/bin/sh
# Build static Windows x64 libraries in a private macOS cross-build tree.
set -eu
cd "$(dirname "$0")/.."
mkdir -p .build/windows/tools .build/windows/deps .build/downloads
cd .build/windows
work="$PWD"
jobs="${JOBS:-5}"

fetch() {
    if [ ! -f "$1" ]; then
        curl -fsSL --retry 2 --max-time 300 --proto '=https' --proto-redir '=https' \
             -H "$4" "$2" -o "$1.part"
        mv "$1.part" "$1"
    fi
    echo "$3  $1" | shasum -a 256 -c -
}
cd tools
if [ ! -x llvm-mingw-20261215-ucrt-macos-universal/bin/x86_64-w64-mingw32-clang++ ]; then
    fetch llvm-mingw.tar.xz \
        https://github.com/mstorsjo/llvm-mingw/releases/download/20261215/llvm-mingw-20261215-ucrt-macos-universal.tar.xz \
        b4351e7d29b9b0a706802a29e9006b0c617e06608d8d781d521d463c783bf46c ''
    tar -xf llvm-mingw.tar.xz
fi
if [ ! -f libsodium-win64/lib/libsodium.a ]; then
    fetch sodium.tar.gz \
        https://github.com/jedisct1/libsodium/releases/download/1.0.23-RELEASE/libsodium-1.0.23-mingw.tar.gz \
        2a4a9b81c67d9a1a785a6f1120c893c2b641abb8fddd57f60d67600d9a73d097 ''
    tar -xf sodium.tar.gz
fi
if ! command -v cmake >/dev/null && [ ! -x cmake/4.5.2/bin/cmake ]; then
    fetch cmake.tar.gz \
        https://ghcr.io/v2/homebrew/core/cmake/blobs/sha256:5f4f1f9180382cc194ab7c3e4e8c21ada80b865aef14bac01f92a869cf31abbf \
        5f4f1f9180382cc194ab7c3e4e8c21ada80b865aef14bac01f92a869cf31abbf 'Authorization: Bearer QQ=='
    tar -xf cmake.tar.gz
fi
export PATH="$work/tools/llvm-mingw-20261215-ucrt-macos-universal/bin:$work/tools/cmake/4.5.2/bin:$PATH"
cd "$work/deps"
configure() {
    cmake -G 'Unix Makefiles' -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_VERSION=10.0 -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
        -DCMAKE_C_COMPILER=x86_64-w64-mingw32-clang -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-clang++ \
        -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres -DCMAKE_AR="$(command -v llvm-ar)" \
        -DCMAKE_RANLIB="$(command -v llvm-ranlib)" -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY \
        -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY -DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=ON \
        -DCMAKE_C_FLAGS="-D_WIN32_WINNT=0x0A00" "$@"
}
if [ ! -f zstd-build/lib/libzstd.a ]; then
    fetch ../../downloads/zstd-1.6.0.tar.gz https://github.com/meta/zstd/archive/refs/tags/v1.6.0.tar.gz \
        289bb207935e5b4f241239f9832e665fa6b9636c3f87f479e125371e13842b8e ''
    tar -xf ../../downloads/zstd-1.6.0.tar.gz
    configure -S zstd-1.6.0/build/cmake -B zstd-build -DZSTD_BUILD_PROGRAMS=OFF \
        -DZSTD_BUILD_SHARED=OFF -DZSTD_BUILD_TESTS=OFF -DZSTD_MULTITHREAD_SUPPORT=OFF
    cmake --build zstd-build -j "$jobs" --target libzstd_static
fi
if [ ! -f archive-build/libarchive/libarchive_static.a ]; then
    fetch ../../downloads/libarchive-3.8.12.tar.xz \
        https://github.com/libarchive/libarchive/releases/download/v3.8.12/libarchive-3.8.12.tar.xz \
        eee4c0cd98fd69ca77fa1d8aaca8fc5ecbb93551f3f577ab4fa81cee86faa950 ''
    tar -xf ../../downloads/libarchive-3.8.12.tar.xz
    configure -S libarchive-3.8.12 -B archive-build \
        -DENABLE_TEST=OFF -DENABLE_TAR=OFF -DENABLE_CPIO=OFF -DENABLE_CAT=OFF -DENABLE_UNZIP=OFF \
        -DENABLE_ICONV=OFF -DENABLE_ACL=OFF -DENABLE_XATTR=OFF -DENABLE_CNG=OFF -DPOSIX_REGEX_LIB=NONE \
        -DENABLE_OPENSSL=OFF -DENABLE_MD=OFF -DENABLE_LIBB2=OFF -DENABLE_LZ4=OFF -DENABLE_LZMA=OFF \
        -DENABLE_BZip2=OFF -DENABLE_ZLIB=OFF -DENABLE_LIBXML2=OFF -DENABLE_EXPAT=OFF -DENABLE_BSDXML=OFF \
        -DENABLE_WIN32_XMLLITE=OFF -DENABLE_PCREPOSIX=OFF -DENABLE_PCRE2POSIX=OFF -DENABLE_ZSTD=ON \
        -DZSTD_INCLUDE_DIR="$PWD/zstd-1.6.0/lib" -DZSTD_LIBRARY="$PWD/zstd-build/lib/libzstd.a"
    grep -q '^#define HAVE_LIBZSTD 1' archive-build/config.h
    cmake --build archive-build -j "$jobs" --target archive_static
fi
test -f archive-build/libarchive/libarchive_static.a
touch "$work/.ready"

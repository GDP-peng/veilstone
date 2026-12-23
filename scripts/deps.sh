#!/bin/sh
# Build only into this checkout. No package manager or system-wide installation.
set -eu
cd "$(dirname "$0")/.."
mkdir -p .build/downloads .build/local/include .build/local/lib
cd .build
prefix="$PWD/local"
jobs="${JOBS:-4}"
export MACOSX_DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-13.0}"
fetch() {
    file="downloads/$1"
    if [ ! -f "$file" ]; then
        curl -fLsS --retry 2 --max-time 180 --proto '=https' --proto-redir '=https' "$2" -o "$file.part"
        mv "$file.part" "$file"
    fi
    echo "$3  $file" | shasum -a 256 -c -
    tar -xf "$file"
}

if [ ! -f local/lib/libsodium.a ]; then
    fetch libsodium-1.0.23.tar.gz \
        https://github.com/jedisct1/libsodium/releases/download/1.0.23-RELEASE/libsodium-1.0.23.tar.gz \
        7a43b97568d3a6b6dbfe1ccef8f13a7a0a04d8ec06499c0353014d5bfe47adf4
    (cd libsodium-1.0.23
        ./configure --prefix="$prefix" --disable-shared --enable-static &&
        make -j"$jobs" &&
        make -j"$jobs" check &&
        make install
    ) > sodium.log 2>&1 || { tail -40 sodium.log; exit 1; }
fi

if [ ! -f local/lib/libzstd.a ]; then
    fetch zstd-1.6.0.tar.gz \
        https://github.com/meta/zstd/archive/refs/tags/v1.6.0.tar.gz \
        289bb207935e5b4f241239f9832e665fa6b9636c3f87f479e125371e13842b8e
    make -C zstd-1.6.0/lib -j"$jobs" libzstd.a > zstd.log 2>&1 || { tail -40 zstd.log; exit 1; }
    cp zstd-1.6.0/lib/zstd*.h local/include/
    cp zstd-1.6.0/lib/libzstd.a local/lib/
fi

if [ ! -f local/lib/libarchive.a ]; then
    fetch libarchive-3.8.12.tar.xz \
        https://github.com/libarchive/libarchive/releases/download/v3.8.12/libarchive-3.8.12.tar.xz \
        eee4c0cd98fd69ca77fa1d8aaca8fc5ecbb93551f3f577ab4fa81cee86faa950
    (cd libarchive-3.8.12
        CPPFLAGS="-I$prefix/include" LDFLAGS="-L$prefix/lib" ./configure \
            --prefix="$prefix" --disable-shared --enable-static \
            --disable-bsdtar --disable-bsdcat --disable-bsdcpio --disable-bsdunzip \
            --disable-xattr --disable-acl --with-zstd --without-zlib --without-bz2lib \
            --without-libb2 --without-lz4 --without-lzma --without-openssl --without-xml2 --without-expat &&
        make -j"$jobs" libarchive.la &&
        grep -q '^#define HAVE_LIBZSTD 1' config.h &&
        cp libarchive/archive.h libarchive/archive_entry.h "$prefix/include/" &&
        cp .libs/libarchive.a "$prefix/lib/"
    ) > archive.log 2>&1 || { tail -40 archive.log; exit 1; }
fi
touch local/.ready

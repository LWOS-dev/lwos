#!/bin/bash
set -euo pipefail
cd build/ssh
fetch() {
    local pkg=$1 tag=$2 hash=$3 archive=$4
    if [[ ! -f "$archive" ]]; then
        curl -fLsS --retry 2 "https://codeload.github.com/wolfSSL/$pkg/tar.gz/refs/tags/v$tag-stable" -o "$archive.tmp"
        mv "$archive.tmp" "$archive"
    fi
    printf '%s  %s\n' "$hash" "$archive" | sha256sum -c -
    tar -xzf "$archive"
}
fetch wolfssh 1.7.0 486ebf06cd142792c9251b9f7acef61c7009edfb6551288c2e43cb3573c8b5a2 ssh.tar.gz
fetch wolfssl 5.9.6 e22c032dd03c637f27907b56284d5f17cd3d811ec149fe25cefc6909179a56a2 ssl.tar.gz
touch .sources

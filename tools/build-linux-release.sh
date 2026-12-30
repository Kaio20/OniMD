#!/usr/bin/env bash
set -euo pipefail

if [[ $# != 1 || $(uname -m) != x86_64 ]]; then
    echo "Usage on Linux x86_64: bash $0 /absolute/path/to/OniMD-linux-x86_64.tar.gz" >&2
    exit 2
fi

source_dir=$(cd -- "$(dirname -- "$0")/.." && pwd)
work_dir=$(mktemp -d)
trap 'rm -rf -- "$work_dir"' EXIT

cmake -S "$source_dir" -B "$work_dir/build" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$work_dir/build"
cmake --install "$work_dir/build" --prefix "$work_dir/OniMD"
tar -C "$work_dir" -czf "$1" OniMD

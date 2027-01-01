#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 1 || $# -gt 2 || $(uname -m) != x86_64 ]]; then
    echo "Usage on Linux x86_64: bash $0 /absolute/path/to/OniMD-linux-x86_64.tar.gz [version]" >&2
    exit 2
fi

source_dir=$(cd -- "$(dirname -- "$0")/.." && pwd)
work_dir=$(mktemp -d)
trap 'rm -rf -- "$work_dir"' EXIT

version_arg=()
if [[ $# == 2 ]]; then version_arg+=("-DONIMD_VERSION=$2"); fi
cmake -S "$source_dir" -B "$work_dir/build" -G Ninja -DCMAKE_BUILD_TYPE=Release "${version_arg[@]}"
cmake --build "$work_dir/build"
cmake --install "$work_dir/build" --prefix "$work_dir/OniMD"
tar -C "$work_dir" -czf "$1" OniMD

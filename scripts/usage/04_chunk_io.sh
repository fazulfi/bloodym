#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")/../.."
case "$(uname)" in Linux|Darwin) ;; *) echo "skipped: it is a Linux check"; exit 0 ;; esac
mkdir -p out
dir=$(mktemp -d out/audio.XXXXXX)
trap 'rm -rf "$dir"' EXIT
clang -std=c17 -pthread -Ipackages/audio/c scripts/chunk_io_test.c \
  $(pkg-config --cflags --libs libavformat libavutil) -o "$dir/chunk_io_test"
"$dir/chunk_io_test"
echo "checked truncated stream retries, refill after stalls, interruptible reads and normal EOF"

#!/bin/sh
set -eu
. "$(dirname "$0")/env.sh"

fetch() {
  [ -d "$3/.git" ] || git init -q "$3"
  git -C "$3" cat-file -e "$2^{commit}" 2>/dev/null || git -C "$3" fetch -q --depth 1 "$1" "$2"
  git -C "$3" checkout -q -f --detach "$2"
}

mkdir -p "$WORK"
echo "Muse Gadget SDK"
fetch "$SDK_URL" "$SDK_COMMIT" "$SDK"
echo "R2P2-ESP32 and PicoRuby"
fetch "$R2P2_URL" "$R2P2_COMMIT" "$R2P2"
git -C "$R2P2" submodule --quiet update --init --recursive --depth 1 --jobs 8
echo "done"

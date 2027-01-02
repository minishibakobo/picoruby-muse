#!/bin/sh
# Builds the firmware in a container, with Docker or Apple's container. What it makes stays apart from a build without one:
# the tools that PicoRuby builds for itself are of another system.
set -eu
MUSE_BUILD=$(cd "$(dirname "$0")" && pwd)/build/container
export MUSE_BUILD
. "$(dirname "$0")/env.sh"

if [ -z "${CONTAINER:-}" ]; then
  if docker info >/dev/null 2>&1; then CONTAINER=docker; else CONTAINER=container; fi
fi
image=picoruby-muse-build:$IDF_VERSION
case $(basename "$CONTAINER") in
  container) room="--cpus 4 --memory 8g" ;;                          # its own default is 1 GB
  *) room="--user $(id -u):$(id -g)" ;;                              # so that the files are yours on Linux
esac

# IMAGE_FLAGS and RUN_FLAGS: more options for a network with a proxy.
# shellcheck disable=SC2086
"$CONTAINER" build --build-arg "IDF_IMAGE=$IDF_IMAGE" ${IMAGE_FLAGS:-} -t "$image" "$EXAMPLE/container"
"$EXAMPLE/setup.sh"
mkdir -p "$WORK/home"
inside=/muse/example/build/container
# shellcheck disable=SC2086
"$CONTAINER" run --rm $room ${RUN_FLAGS:-} -v "$(cd "$EXAMPLE/.." && pwd):/muse" \
  -e "MUSE_BUILD=$inside" -e "HOME=$inside/home" -e "GEM_HOME=$inside/gems" -e "APP=${APP:-app.rb}" \
  "$image" /muse/example/build.sh

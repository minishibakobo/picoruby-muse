#!/usr/bin/env bash
set -eu
. "$(dirname "$0")/env.sh"
picoruby=$R2P2/components/picoruby-esp32/picoruby
firmware=$EXAMPLE/firmware
out=$WORK/dualkey
[ -d "$picoruby" ] || { echo "run setup.sh first" >&2; exit 1; }
PATH=$(ruby -e 'print RbConfig::CONFIG["bindir"]'):$PATH
export PATH LC_ALL=C.UTF-8 R2P2 MUSE_SDK=$SDK MUSE_APP=$EXAMPLE/app.rb
if [ ! -x "$picoruby/bin/mrbc" ]; then
  (cd "$picoruby" && bundle install && rake)
fi

. "$IDF_EXPORT" >/dev/null
printf '%s\n' "CONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"$SDK/esp32/partitions_muse_8mb.csv\"" \
  "CONFIG_SECURE_BOOT_SIGNING_KEY=\"$SDK/esp32/dev_signing_key.pem\"" > "$WORK/sdkconfig.paths"
rm -f "$out/sdkconfig"
idf.py -C "$firmware" -B "$out" -DSDKCONFIG="$out/sdkconfig" -DIDF_TARGET=esp32s3 \
  -DSDKCONFIG_DEFAULTS="$SDK/esp32/sdkconfig.defaults;$firmware/sdkconfig.nopsram;$firmware/sdkconfig.dualkey;$WORK/sdkconfig.paths" build

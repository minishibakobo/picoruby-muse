EXAMPLE=$(cd "$(dirname "$0")" && pwd)
WORK=${MUSE_BUILD:-$EXAMPLE/build}
SDK_URL=https://github.com/meta/muse-gadget-sdk.git
SDK_COMMIT=ce40d732c8a7ba7da31df236a5d8372e81035efa
R2P2_URL=https://github.com/picoruby/R2P2-ESP32.git
R2P2_COMMIT=bdb575aeeb61292dfe5a0b007968599a63700b90
# The only place for the version of ESP-IDF. The digest is of the image for every kind of computer.
IDF_VERSION=v6.0.3
IDF_IMAGE=espressif/idf:$IDF_VERSION@sha256:54278f2c01e6e759502e2f04c9103589c17528923426f4d63193490c7a08f555
IDF_EXPORT=${IDF_EXPORT:-$HOME/esp/esp-idf-$IDF_VERSION/export.sh}
SDK=$WORK/muse-gadget-sdk
R2P2=$WORK/R2P2-ESP32

# A firmware with picoruby-muse for the Chain DualKey

This example builds [picoruby-muse](../README.md) into a firmware for the
[M5Stack Chain DualKey](https://docs.m5stack.com/en/chain/Chain_DualKey), a small board with an ESP32-S3 chip and two keys,
and pairs it with Muse.

The program is [`app.rb`](app.rb). It gives Muse two commands:

| | |
|---|---|
| `dualkey.key2` | whether KEY2 is held down now |
| `dualkey.count` | adds `by`, or 1, to a counter in RAM |

A second program, [`ask.rb`](ask.rb), goes the other way: KEY2 asks Muse something, and the answer is printed to the log.

## What you need

- A Chain DualKey and a USB cable that carries data.
- The Muse app on an iPhone, with your Muse account, and 2.4 GHz Wi-Fi.
- A Mac. The scripts that write to the board use macOS commands.
- [picorake](https://github.com/minishibakobo/picorake#installing), which runs every step below, and PicoRuby 4.1.0 or later
  to run it.
- CRuby 4 and Bundler, to build PicoRuby for the board.
- [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/get-started/), the compiler and libraries for the
  chip, in the version that [`env.sh`](env.sh) names. You install it once, in step 1. It is a large download. If you have it
  somewhere else, set the environment variable `IDF_EXPORT` to the path of its `export.sh`.

To build in a container, you need neither CRuby nor CMake: see [below](#build-in-a-container).

## 1. Build

```sh
git clone https://github.com/minishibakobo/picoruby-muse
cd picoruby-muse/example

brew install cmake ninja
IDF_VERSION=$(sh -c '. ./env.sh; echo "$IDF_VERSION"')
git clone -b "$IDF_VERSION" --recursive https://github.com/espressif/esp-idf.git ~/esp/esp-idf-"$IDF_VERSION"
~/esp/esp-idf-"$IDF_VERSION"/install.sh esp32s3

picorake setup    # downloads PicoRuby and the Muse Gadget SDK into build/
picorake build    # builds the firmware with app.rb in it
```

The build ends with a warning that there is no SDK token. That is right: the token goes to the board in step 3.

## 2. Write it to the board

**This removes everything on the board, including the program it came with.** To put that program back later, follow
M5Stack's [guide](https://docs.m5stack.com/en/guide/chain_dualkey/usage).

1. Put the board into its download mode: set the switch on its side to the middle, and hold KEY1, the key farther from the
   hole for the strap. Plug in the USB cable, then let go of the key.
2. Run:

   ```sh
   picorake flash:erase_all
   ```

It writes only to an ESP32-S3 with 8 MB of flash and no PSRAM, as the DualKey has. Unplug other boards of that kind first.

When it says that the images are written and verified, the LED breathes orange. If it does not, unplug the
board and plug it in again without holding a key.

## 3. Give it your SDK token

The SDK needs a token before a gadget can pair. Leave the board connected over USB.

1. Read Meta's [Gadget SDK Token Terms](https://gadgets.muse.ai/sdk-terms).
2. On [gadgets.muse.ai](https://gadgets.muse.ai/settings/sdk-tokens), sign in with your Muse account, generate a token and
   press **Copy**.
3. Run:

   ```sh
   picorake token:keep    # from the clipboard to your Mac's Keychain, as muse-gadget-sdk-token
   picorake token:give    # from the Keychain to the board
   ```

## 4. Pair it with Muse

1. In the Muse app, open **Settings > Devices** and turn on **Allow community devices** under **Developer mode**.
2. Tap **+** in **Settings > Devices** and choose the device whose name starts with `MuseGadget-`.
3. The LED now breathes blue. Press KEY1 briefly, within 60 seconds of that.
4. Choose your 2.4 GHz Wi-Fi in the app.

The LED turns green: Muse can call your Ruby. Ask it in the chat:

> Run dualkey.count with by=2, then with by=3, and then dualkey.key2. Show me the JSON.

With KEY2 up, the answers are `{"count":2,"ok":true}`, `{"count":5,"ok":true}` and `{"ok":true,"pressed":false}`.

**Do not hold KEY1 for 5 seconds unless you want to pair again.** That removes the pairing.

## Put your own program on it

Edit [`app.rb`](app.rb), then build it and write it again. This time you do not need the download mode, and the board
keeps its pairing, Wi-Fi and token:

```sh
picorake build
picorake flash
```

- Commands are described in the [README of picoruby-muse](../README.md#write-a-command).
- To build [`ask.rb`](ask.rb) instead, run `APP=ask.rb picorake build`. Its output is in the board's log on USB.
- KEY2 is on pin 17. KEY1 (pin 0), the LEDs (pin 21) and their power (pin 40) are used by the SDK.
- The VM has a heap of 64 KB for your program and its data.
- To use hardware other than `GPIO`, add its mrbgem to [`build_config.rb`](build_config.rb).
- If every command times out, look at the board's log on USB. An error that ended the program is on a line that starts with
  `muse_ruby: the program ended:`.

The Wi-Fi password and the token stay in the board's flash. Before you give the board away, erase them with
`picorake flash:erase_all`.

To check the answers of Muse on your board, follow [CHECK.md](CHECK.md).

## Build in a container

ESP-IDF has an image with everything to build for the chip. With it, a Mac and a Linux computer build with the same tools:

```sh
picorake container:build                       # APP=ask.rb for the other program
MUSE_BUILD=build/container picorake flash      # writes what the container built
```

- It uses Docker if that runs, and otherwise Apple's [container](https://github.com/apple/container) (`container system start`).
  `CONTAINER` names another one. The first time takes long: the image is a download of about 5.5 GB, and CRuby is built on it.
- It has its own copies in `build/container/`, apart from `picorake setup` and `picorake build`.
- Writing to the board and reading its log still need ESP-IDF on your Mac: a container does not reach USB there.

To move to another version of ESP-IDF, change `IDF_VERSION` and the digest after it in [`env.sh`](env.sh), and nothing else.
`docker buildx imagetools inspect espressif/idf:<version>` shows the digest: take the first one, which is for every kind of
computer.

## The change to the SDK

Without PSRAM, the SDK does not receive the longer answers of Muse, and it has no setting for it.
[`sdk-option.patch`](sdk-option.patch) adds one. `picorake build` applies it to a copy of the SDK in `build/` and builds from
the copy. If you move to another commit of the SDK in [`env.sh`](env.sh) and the patch no longer fits, the build stops there.

## Use another board

This example has run on the DualKey only. For another board, change these files:

| | |
|---|---|
| [`firmware/sdkconfig.dualkey`](firmware/sdkconfig.dualkey) | the pins of the setup button and the LEDs, and the memory settings that make room for the VM |
| [`firmware/sdkconfig.nopsram`](firmware/sdkconfig.nopsram) | the chip, 8 MB of flash, no PSRAM, and the setting of `sdk-option.patch`: leave it out on a board with PSRAM |
| [`board.rb`](board.rb) | the check in `dualkey?`, which refuses other boards |
| [`app.rb`](app.rb), [`ask.rb`](ask.rb) | the pin of KEY2 |

## Files from other projects

- [`firmware/sdkconfig.nopsram`](firmware/sdkconfig.nopsram) is adapted from the Muse Gadget SDK, and
  [`sdk-option.patch`](sdk-option.patch) changes two files of it, under the [Apache License 2.0](../LICENSES/muse-gadget-sdk.txt).
- [`build_config.rb`](build_config.rb) and [`components/muse_ruby/CMakeLists.txt`](components/muse_ruby/CMakeLists.txt) are
  adapted from [R2P2-ESP32](https://github.com/picoruby/R2P2-ESP32), under [its MIT License](../LICENSES/R2P2-ESP32.txt).

# Example: a firmware with picoruby-muse

A firmware with [picoruby-muse](../README.md) in it, for the
[M5Stack Chain DualKey](https://docs.m5stack.com/en/chain/Chain_DualKey), a small board with an ESP32-S3 chip and two keys.

The program is [`app.rb`](app.rb). It gives Muse two commands:

| | |
|---|---|
| `dualkey.key2` | whether KEY2 is held down now |
| `dualkey.count` | adds `by`, or 1, to a counter in RAM |

## What you need

- A Chain DualKey and a USB cable that carries data.
- The Muse app on an iPhone, with your Muse account, and 2.4 GHz Wi-Fi.
- A Mac. The scripts that write to the board use macOS commands.
- CRuby 4 and Bundler, to build PicoRuby.
- [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/v6.0.3/esp32s3/get-started/) v6.0.3, the compiler and libraries for
  the chip. You install it once. It is a large download:

  ```sh
  brew install cmake ninja
  git clone -b v6.0.3 --recursive https://github.com/espressif/esp-idf.git ~/esp/esp-idf-v6.0.3
  ~/esp/esp-idf-v6.0.3/install.sh esp32s3
  ```

  If you have it somewhere else, set the environment variable `IDF_EXPORT` to the path of its `export.sh`.

## 1. Build

```sh
git clone https://github.com/minishibakobo/picoruby-muse
cd picoruby-muse
example/setup.sh    # downloads PicoRuby and the Muse Gadget SDK into example/build
example/build.sh    # builds the firmware with example/app.rb in it
```

The build ends with a warning that there is no SDK token. That is right: the token goes to the board in step 3.

## 2. Write it to the board

**This removes everything on the board, including the program it came with.** To put that program back later, follow
M5Stack's [guide](https://docs.m5stack.com/en/guide/chain_dualkey/usage).

1. Put the board into its download mode: set the switch on its side to the middle, and hold KEY1, the key farther from the
   hole for the strap. Plug in the USB cable, then let go of the key.
2. Run:

   ```sh
   ruby example/board.rb flash --erase-all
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
   ruby example/board.rb keep-token    # from the clipboard to your Mac's Keychain, as muse-gadget-sdk-token
   ruby example/board.rb give-token    # from the Keychain to the board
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

Edit [`app.rb`](app.rb), then build it and write it again. This time you need neither `--erase-all` nor the download mode,
and the board keeps its pairing, Wi-Fi and token:

```sh
example/build.sh
ruby example/board.rb flash
```

- Commands are described in the [README of picoruby-muse](../README.md#write-a-command).
- KEY2 is on pin 17. KEY1 (pin 0), the LEDs (pin 21) and their power (pin 40) are used by the SDK.
- The VM has a heap of 64 KB for your program and its data.
- To use hardware other than `GPIO`, add its mrbgem to [`build_config.rb`](build_config.rb).
- If every command times out, look at the board's log on USB. An error that ended the program is on a line that starts with
  `muse_ruby: the program ended:`.

The Wi-Fi password and the token stay in the board's flash. Before you give the board away, erase them with
`ruby example/board.rb flash --erase-all`.

## Use another board

This example has run on the DualKey only. These are the files that know the board:

| | |
|---|---|
| [`firmware/sdkconfig.dualkey`](firmware/sdkconfig.dualkey) | the pins of the setup button and the LEDs, and the memory settings that make room for the VM |
| [`firmware/sdkconfig.nopsram`](firmware/sdkconfig.nopsram) | the chip, 8 MB of flash, no PSRAM |
| [`board.rb`](board.rb) | the check in `dualkey?`, which refuses other boards |
| [`app.rb`](app.rb) | the pin of KEY2 |

## Files from other projects

- [`firmware/sdkconfig.nopsram`](firmware/sdkconfig.nopsram) is adapted from the Muse Gadget SDK, under the
  [Apache License 2.0](../LICENSES/muse-gadget-sdk.txt).
- [`build_config.rb`](build_config.rb) and [`components/muse_ruby/CMakeLists.txt`](components/muse_ruby/CMakeLists.txt) are
  adapted from [R2P2-ESP32](https://github.com/picoruby/R2P2-ESP32), under [its MIT License](../LICENSES/R2P2-ESP32.txt).

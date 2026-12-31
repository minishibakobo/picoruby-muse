# Example: a firmware with picoruby-muse

One firmware that has [picoruby-muse](../README.md) in it, for one board: the
[M5Stack Chain DualKey](https://docs.m5stack.com/en/chain/Chain_DualKey), a small board with an ESP32-S3 chip and two keys.
Everything about that board, ESP-IDF, writing and pairing is here. How to write commands is in the
[README of the mrbgem](../README.md#write-a-command).

The program is [`app.rb`](app.rb). It gives Muse two commands:

| | |
|---|---|
| `dualkey.key2` | whether KEY2 is held down now |
| `dualkey.count` | adds `by`, or 1, to a counter in RAM |

## What you need

- A Chain DualKey and a USB cable that carries data.
- The Muse app on an iPhone, with your Muse account, and 2.4 GHz Wi-Fi.
- An SDK token from Meta, which you generate with the same account in step 3. It has [its own terms](#the-token).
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

1. On [gadgets.muse.ai](https://gadgets.muse.ai/settings/sdk-tokens), generate a token and press **Copy**.
2. Run:

   ```sh
   ruby example/board.rb keep-token    # from the clipboard to your Mac's Keychain, as muse-gadget-sdk-token
   ruby example/board.rb give-token    # from the Keychain to the board
   ```

The scripts do not show the token, and the firmware file does not contain it.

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

- On this board, KEY1 (pin 0), the LEDs (pin 21) and their power (pin 40) belong to the SDK. KEY2 (pin 17) is yours.
- The VM has a heap of 64 KB for your program and its data.
- `GPIO` is the only mrbgem for hardware in this firmware. The mrbgems are listed in [`build_config.rb`](build_config.rb).
- If an error ends your program, the board's log on USB has the reason, on a line that starts with
  `muse_ruby: the program ended:`.

## What is in here

| | |
|---|---|
| [`app.rb`](app.rb) | the Ruby program |
| [`build_config.rb`](build_config.rb) | the mrbgems of PicoRuby |
| [`components/muse_ruby`](components/muse_ruby) | the ESP-IDF component that starts the VM and connects picoruby-muse to the SDK |
| [`firmware/`](firmware) | the ESP-IDF project. `sdkconfig.dualkey` and `sdkconfig.nopsram` have the settings of the board |
| `setup.sh`, `build.sh`, `board.rb` | download, build, and write to the board |

For another board, the pins, the flash and the memory are in the two `sdkconfig` files, and `board.rb` refuses a board that is
not like the DualKey. This example has run on the DualKey only.

The DualKey has no PSRAM, so `sdkconfig.dualkey` makes room for the VM: Wi-Fi and Bluetooth run from flash, and Wi-Fi has
fewer buffers.

## The token

Meta's [Gadget SDK Token Terms](https://gadgets.muse.ai/sdk-terms) apply to your token, and no license here gives you one. In
short: it is for you, for personal and non-commercial use. Do not publish or share it, and do not put it in devices that you
sell or advertise. Read the terms before you give a device to someone else.

The board keeps the Wi-Fi password and the token unencrypted in its flash. Before you give it away, write it once more with
`ruby example/board.rb flash --erase-all`.

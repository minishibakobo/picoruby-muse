# picoruby-muse

Make your own [Muse](https://muse.ai/) gadgets in Ruby.

Write a few lines of Ruby, put them on a small Wi-Fi board, and Muse, Meta's AI agent, can use the board. Each command is a
Ruby block: Muse calls it with arguments, it runs on the board, and Muse gets the Hash that it returns.

```ruby
require "muse"
require "gpio"

key2 = GPIO.new(17, GPIO::IN | GPIO::PULL_UP)
count = 0

Muse.command("dualkey.key2", "Whether KEY2 of the Chain DualKey is held down now. Returns pressed.") do
  { "pressed" => key2.low? }
end

Muse.command("dualkey.count", "Add to a counter kept in the gadget's RAM. Returns count.",
             optional: { "by" => "integer" }) do |params|
  count += params["by"] || 1
  { "count" => count }
end

Muse.run
```

Ask in the Muse chat, and the blocks answer:

> **You:** Run dualkey.count on my MuseGadget with by=2, then with by=3, and then dualkey.key2. Show me the JSON.
>
> **Muse:** `{"count":2,"ok":true}` `{"count":5,"ok":true}` `{"ok":true,"pressed":false}`

You write no C, no server and no phone app. You need an
[M5Stack Chain DualKey](https://docs.m5stack.com/en/chain/Chain_DualKey), a small board with an ESP32-S3 chip, a Mac, and Muse
on an iPhone.

The Ruby is [PicoRuby](https://github.com/picoruby/picoruby), a small Ruby for microcontrollers. This repository is an
mrbgem, which is a library built into PicoRuby, with an example that is ready to build and write to the board. Underneath
is Meta's [Muse Gadget SDK](https://github.com/meta/muse-gadget-sdk), called "the SDK" below. This is an unofficial project, not made or endorsed by Meta.

## Write a command

Your program is one file, [`example/app.rb`](example/app.rb), which starts out as the program above. It sets up the pins and
variables, defines the commands, and ends with `Muse.run`, which waits for calls and never returns.

```
Muse.command(name, description, required: {}, optional: {}, timeout_ms: 10_000) { |params| ... }
```

| | |
|---|---|
| `name` | what Muse calls, such as `"dualkey.count"`. Two commands cannot share a name, and `device.` and `net.` are for the SDK's own |
| `description` | tells Muse what the command does and what it returns. Muse chooses commands by it, so write it for a reader |
| `required:`, `optional:` | the arguments that Muse must send and those it may send, as names and types: `{ "by" => "integer" }` |
| `timeout_ms:` | how long the block may take before Muse gets an error |

### Arguments

`params` is a Hash with String keys. An argument that Muse left out is `nil`, so give it a default: `params["by"] || 1`.
The types tell Muse what to send, and nothing checks what arrives. Check it yourself where it matters.

### Read a pin

`GPIO` is PicoRuby's class for the pins of the chip. The program above reads KEY2, which is on pin 17:

```
key2 = GPIO.new(17, GPIO::IN | GPIO::PULL_UP)
```

The key connects the pin to ground, and `PULL_UP` keeps the pin high while the key is up. So `key2.low?` is true while it is
held down. The block runs at the moment Muse calls, so Muse gets the state of that moment.

### The result

Return a Hash. Its keys are Strings or Symbols, and its values are `nil`, `true`, `false`, numbers, Strings, Symbols, Arrays
and Hashes. Muse receives it as JSON, with an `ok` that tells it that the block did its work.

### Keep state

Blocks see the variables around them, so a plain local variable like `count` keeps its value from call to call. It is in
RAM: a restart sets it back.

### When something goes wrong

| in your block | Muse gets |
|---|---|
| it raises | an error with the class and the message, such as `ArgumentError: by is negative` |
| it returns something other than a Hash | a `TypeError` |
| it takes longer than `timeout_ms` | an error that it did not answer in time |

The board goes on after all of these. Two things to keep in mind:

- **Keep blocks short.** Commands run one at a time, and the next call waits until your block returns.
- **A timeout does not stop your block.** It runs to its end, and only its answer is thrown away. A call that
  spent its whole `timeout_ms` waiting for another block is not started.

An error outside the blocks ends the program, and every command times out from then on.

### Limits

- 8 commands, with about 1,500 bytes of names, descriptions and types in all. One more raises `Muse::Error`.
- 8 calls at a time, waiting or running. Muse gets a "busy" error for more.
- 64 KB for your program and its data.

## Try it on a board

### What you need

- An M5Stack Chain DualKey and a USB cable that carries data.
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

### 1. Build

```sh
git clone https://github.com/minishibakobo/picoruby-muse
cd picoruby-muse
example/setup.sh    # downloads PicoRuby and the Muse Gadget SDK into example/build
example/build.sh    # builds the firmware with example/app.rb in it
```

The build ends with a warning that there is no SDK token. That is right: the token goes to the board in step 3.

### 2. Write it to the board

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

### 3. Give it your SDK token

A gadget cannot pair without one. Leave the board connected over USB.

1. On [gadgets.muse.ai](https://gadgets.muse.ai/settings/sdk-tokens), generate a token and press **Copy**.
2. Run:

   ```sh
   ruby example/board.rb keep-token    # from the clipboard to your Mac's Keychain, as muse-gadget-sdk-token
   ruby example/board.rb give-token    # from the Keychain to the board
   ```

The scripts do not show the token, and the firmware file does not contain it.

### 4. Pair it with Muse

1. In the Muse app, open **Settings > Devices** and turn on **Allow community devices** under **Developer mode**.
2. Tap **+** in **Settings > Devices** and choose the device whose name starts with `MuseGadget-`.
3. The LED now breathes blue. Press KEY1 briefly, within 60 seconds of that.
4. Choose your 2.4 GHz Wi-Fi in the app.

The LED turns green: Muse can call your Ruby. Ask it to run `dualkey.count`.

**Do not hold KEY1 for 5 seconds unless you want to pair again.** That removes the pairing.

## Put your own program on it

Edit [`example/app.rb`](example/app.rb), then build it and write it again. This time you need neither `--erase-all` nor the
download mode, and the board keeps its pairing, Wi-Fi and token:

```sh
example/build.sh
ruby example/board.rb flash
```

KEY1 (pin 0), the LEDs (pin 21) and their power (pin 40) belong to the SDK. KEY2 (pin 17) is yours.

## How it works

```
Muse
   |  encrypted session over your Wi-Fi and the internet
Muse Gadget SDK (C and C++)   runs on the task of its session
   |  "dualkey.count, by 2", in a FreeRTOS queue
Muse.run (Ruby)               runs on the task of the PicoRuby VM
   |
your block
```

The Muse Gadget SDK is a whole firmware, not a library: it has the main program, the Wi-Fi, the pairing and the encrypted
session. So Ruby goes into it, not the other way round. The SDK lets a product add commands of its own in
[a component](https://github.com/meta/muse-gadget-sdk/blob/main/esp32/docs/product-integration.md), without a change to the
SDK. Here that component, [`example/components/muse_ruby`](example/components/muse_ruby), starts the PicoRuby VM next to the
SDK and passes Muse's calls to it.

The SDK's session must not wait for your block, and the Ruby VM must not be entered from another task. So the SDK's side only
puts the call in a queue. `Muse.run` looks there every 20 milliseconds, on the VM's own task, calls your block, and hands the
answer back to the SDK.

| | |
|---|---|
| `mrblib/`, `src/` | `Muse.command` and `Muse.run`, and Hash to JSON and back |
| `ports/esp32/` | the queue, the timeouts and the answers to the SDK |
| `example/` | the firmware around it: the component, the settings of the board, the scripts |

## Good to know

- The DualKey is the only board it has run on. For another ESP32-S3 board with 8 MB of flash, change the pins of the LED and
  the button in [`example/firmware/sdkconfig.dualkey`](example/firmware/sdkconfig.dualkey), and the check for a DualKey in
  `dualkey?` in [`example/board.rb`](example/board.rb).
- The example has PicoRuby's GPIO only, so pins are what your Ruby can reach.
- It needs PicoRuby on the mruby VM, which the example uses, not on mruby/c.
- Muse decides when to call a command, and may call it when you did not expect it. Leave out what could do harm.
- The board keeps the Wi-Fi password and the token unencrypted in its flash. Before you give it away, write it once more with
  `ruby example/board.rb flash --erase-all`.

## License

The code in this repository is under the [MIT License](LICENSE), except for these files:

- [`example/firmware/sdkconfig.nopsram`](example/firmware/sdkconfig.nopsram) is adapted from the Muse Gadget SDK, under the
  [Apache License 2.0](LICENSES/muse-gadget-sdk.txt).
- [`example/build_config.rb`](example/build_config.rb) and `example/components/muse_ruby/CMakeLists.txt` are adapted from
  [R2P2-ESP32](https://github.com/picoruby/R2P2-ESP32), under [its MIT License](LICENSES/R2P2-ESP32.txt).

`setup.sh` downloads the [Muse Gadget SDK](https://github.com/meta/muse-gadget-sdk), which is under the Apache License 2.0 with
some files under other licenses. The firmware you build contains it, so its terms apply to that firmware too.

### The token

Meta's [Gadget SDK Token Terms](https://gadgets.muse.ai/sdk-terms) apply to your token, and no license here gives you one. In
short: it is for you, for personal and non-commercial use. Do not publish or share it, and do not put it in devices that you
sell or advertise. Read the terms before you give a device to someone else.

This project is not affiliated with Meta Platforms, Inc., whose names Muse and Meta are.

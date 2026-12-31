# picoruby-muse

Write the commands of your own [Muse](https://muse.ai/) gadget in Ruby.

picoruby-muse is an mrbgem, a library that is built into [PicoRuby](https://github.com/picoruby/picoruby), the Ruby for
microcontrollers. It adds `Muse.command`: you give a command a name, a description and a block, and Muse, Meta's AI agent,
can call the block on your device.

```ruby
require "muse"
require "gpio"

button = GPIO.new(BUTTON_PIN, GPIO::IN | GPIO::PULL_UP)
count = 0

Muse.command("demo.button", "Whether the button is held down now. Returns pressed.") do
  { "pressed" => button.low? }
end

Muse.command("demo.count", "Add to a counter. Returns count.", optional: { "by" => "integer" }) do |params|
  count += params["by"] || 1
  { "count" => count }
end

Muse.run
```

`BUTTON_PIN` stands for a pin of your board, with a button that connects it to ground. Ask Muse in the chat to add 2 with
`demo.count`, for the first time: Muse sends `{"by": 2}`, the block runs on your device, and Muse gets
`{"count": 2, "ok": true}`.

It works inside a firmware made with Meta's [Muse Gadget SDK](https://github.com/meta/muse-gadget-sdk), called "the SDK"
below. [`example/`](example/README.md) is one such firmware, ready to build. This is an unofficial project, not made or
endorsed by Meta.

## What it does, and what it leaves to others

| | |
|---|---|
| **picoruby-muse** | `Muse.command` and `Muse.run`, arguments and results between JSON and Ruby, the queue of calls, timeouts, and errors in your blocks |
| **the SDK** | Wi-Fi, pairing, the encrypted session with Muse, the SDK token, the setup button and the status LED |
| **other mrbgems** | the hardware your blocks use: `GPIO` above is from picoruby-gpio |
| **your firmware** | starting the PicoRuby VM and its memory, connecting this mrbgem to the SDK, and the settings of your board |

[`example/`](example/README.md) shows the last row for one board.

## Write a command

```
Muse.command(name, description, required: {}, optional: {}, timeout_ms: 10_000) { |params| ... }
```

| | |
|---|---|
| `name` | what Muse calls, such as `"demo.count"`. Each command needs its own name, different from those of the SDK's commands |
| `description` | tells Muse what the command does and what it returns. Muse chooses commands by it, so write it for a reader |
| `required:`, `optional:` | the arguments that Muse must send and those it may send, as names and types: `{ "by" => "integer" }` |
| `timeout_ms:` | how long the block may take before Muse gets an error |

Define your commands first and end the program with `Muse.run`. It waits for calls and never returns.

### Arguments

`params` is a Hash with String keys. An argument that Muse left out is `nil`, so give it a default: `params["by"] || 1`.
The types tell Muse what to send, and nothing checks what arrives. Check it yourself where it matters.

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

The program goes on after all of these. Two things to keep in mind:

- **Keep blocks short.** Commands run one at a time, and the next call waits until your block returns.
- **A timeout does not stop your block.** It runs to its end, and only its answer is thrown away. A call that
  spent its whole `timeout_ms` waiting for another block is not started.

An error outside the blocks ends the program, and its commands time out from then on. The component in `example/` writes
the reason to the log, on a line that starts with `muse_ruby: the program ended:`.

Muse decides when to call a command, and may call it when you did not expect it. Leave out what could do harm.

### Limits

- 8 commands, with 1,536 bytes of names, descriptions and types in all. One more raises `Muse::Error`.
- 8 calls at a time, waiting or running. Muse gets a "busy" error for more.
- A result can be nested 8 levels deep, with keys of up to 63 bytes.

The memory for your program is the heap that your firmware gives the VM.

## Put it into your firmware

The quickest start is a copy of [`example/`](example/README.md) with your own `app.rb` and the settings of your board. In a
firmware of your own, these are the parts to connect:

1. **PicoRuby.** Add this mrbgem to the build configuration with `conf.gem gemdir: "path/to/picoruby-muse"`. It needs the
   mruby VM, not mruby/c, and brings in `mruby-task` and `picoruby-machine`. Add `picoruby-require` for `require`, and the
   mrbgems of your hardware. Set the environment variable `MUSE_CJSON_DIR` to the directory of `cJSON.h` for this build.
2. **The port.** Compile [`ports/esp32/muse.c`](ports/esp32/muse.c) in an ESP-IDF component that can include the SDK's
   `esp32/main` and cJSON.
3. **The SDK.** Name that component in the SDK's
   [product extension](https://github.com/meta/muse-gadget-sdk/blob/main/esp32/docs/product-integration.md). When the SDK
   registers its commands, call `MUSE_each_command` and add each one to the SDK's list. When it gets a command, call
   `MUSE_invoke`, which returns false for a command that is not Ruby's. Both are in [`include/picoruby_muse.h`](include/picoruby_muse.h).
4. **The VM.** Start it in a FreeRTOS task of its own, and run your program there.

[`example/components/muse_ruby`](example/components/muse_ruby) does 2, 3 and 4, and
[`example/build_config.rb`](example/build_config.rb) does 1. The SDK itself stays unchanged.

## How it works

```
Muse
   |  encrypted session
the SDK                 runs on the task of its session
   |  "demo.count, by 2", in a FreeRTOS queue
Muse.run                runs on the task of the PicoRuby VM
   |
your block
```

The SDK's session must not wait for your block, and the Ruby VM must not be entered from another task. So `MUSE_invoke`
only puts the call in a queue. `Muse.run` looks there every 20 milliseconds, on the VM's own task, calls your block, and
hands the answer back to the SDK. A timer answers for a block that takes too long.

## Where it has run

On an M5Stack Chain DualKey, an ESP32-S3 board, with the firmware in [`example/`](example/README.md). It has not been tried
on other boards.

## License

The code in this repository is under the [MIT License](LICENSE), except for these files:

- [`example/firmware/sdkconfig.nopsram`](example/firmware/sdkconfig.nopsram) is adapted from the Muse Gadget SDK, under the
  [Apache License 2.0](LICENSES/muse-gadget-sdk.txt).
- [`example/build_config.rb`](example/build_config.rb) and `example/components/muse_ruby/CMakeLists.txt` are adapted from
  [R2P2-ESP32](https://github.com/picoruby/R2P2-ESP32), under [its MIT License](LICENSES/R2P2-ESP32.txt).

The Muse Gadget SDK is not in this repository. It is under the Apache License 2.0 with some files under other licenses, and
its terms apply to a firmware that contains it. Meta's [Gadget SDK Token Terms](https://gadgets.muse.ai/sdk-terms) apply to
the token that a gadget needs for pairing.

This project is not affiliated with Meta Platforms, Inc., whose names Muse and Meta are.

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
below. To try it, build [the example](example/README.md), a firmware for the M5Stack Chain DualKey, the one board it has run
on. This is an unofficial project, not made or endorsed by Meta.

## What it does, and what it leaves to others

| | |
|---|---|
| **picoruby-muse** | `Muse.command` and `Muse.run`, arguments and results between JSON and Ruby, the queue of calls, timeouts, and errors in your blocks |
| **the SDK** | Wi-Fi, pairing, the encrypted session with Muse, the SDK token, the setup button and the status LED |
| **other mrbgems** | the hardware your blocks use: `GPIO` above is from picoruby-gpio |
| **your firmware** | starting the PicoRuby VM and its memory, connecting this mrbgem to the SDK, and the settings of your board |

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
and Hashes. It can be nested 8 levels deep, with keys of up to 63 bytes. Muse receives it as JSON, with `"ok": true` added.

### Keep state

Blocks see the variables around them, so a plain local variable like `count` keeps its value from call to call. It is in
RAM: a restart sets it back.

### When something goes wrong

| in your block | Muse gets |
|---|---|
| it raises | an error with the class and the message, such as `ArgumentError: by is negative` |
| it returns something other than a Hash | a `TypeError` |
| it takes longer than `timeout_ms` | an error that it did not answer in time |

The program goes on after all of these. Commands run one at a time, so keep blocks short: the next call waits until your
block returns, and a timeout does not stop a block.

An error outside the blocks ends the program, and its commands time out from then on. The component in `example/` writes
the reason to the log, on a line that starts with `muse_ruby: the program ended:`.

### Limits

- 8 commands, with 1,536 bytes of names, descriptions and types in all. One more raises `Muse::Error`.
- 8 calls at a time, waiting or running. Muse gets a "busy" error for more.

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
   `MUSE_invoke`, which queues the call and returns at once, or returns false for a command that is not Ruby's. Both are in
   [`include/picoruby_muse.h`](include/picoruby_muse.h).
4. **The VM.** Start it in a FreeRTOS task of its own, and run your program there. The blocks run on that task.

[`example/components/muse_ruby`](example/components/muse_ruby) does 2, 3 and 4, and
[`example/build_config.rb`](example/build_config.rb) does 1.

## License

[MIT](LICENSE)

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

`BUTTON_PIN` stands for a pin of your board, with a button that connects it to ground. Ask Muse in the chat to add 2 to the
counter: Muse sends `{"by": 2}` to `demo.count`, the block runs on your device, and Muse gets `{"count": 2, "ok": true}`.

It works inside an ESP32 firmware made with Meta's [Muse Gadget SDK](https://github.com/meta/muse-gadget-sdk), called "the
SDK" below. To try it on a board, start with [the example](example/README.md). This is an unofficial project, not made or
endorsed by Meta.

## What it does, and what it leaves to others

| | |
|---|---|
| **picoruby-muse** | `Muse.command`, `Muse.run` and `Muse.say` with its answers, arguments and results between JSON and Ruby, the queue of calls, timeouts, and errors in your blocks |
| **the SDK** | Wi-Fi, pairing, the encrypted session with Muse, the SDK token, the setup button and the status LED |
| **other mrbgems** | the hardware your blocks use: `GPIO` above is from picoruby-gpio |
| **your firmware** | starting the PicoRuby VM and its memory, connecting this mrbgem to the SDK, and the settings of your board |

## Write a command

```
Muse.command(name, description, required: {}, optional: {}, timeout_ms: 10_000) { |params| ... }
```

| | |
|---|---|
| `name` | what Muse calls, such as `"demo.count"`. Start it with a prefix of your own: the SDK has commands too, such as `device.health`, and two commands cannot share a name |
| `description` | tells Muse what the command does and what it returns. Muse chooses commands by it, so write it for a reader |
| `required:`, `optional:` | the arguments that Muse must send and those it may send, as names and types: `{ "by" => "integer", "label" => "string" }` |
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

An error outside the blocks ends the program, and its commands time out from then on.

### Limits

- 8 commands, with 1,536 bytes of names, descriptions and types in all. One more raises `Muse::Error`.
- 8 calls at a time, waiting or running. Muse gets a "busy" error for more.

## Send a message to Muse

`Muse.say` puts a message into your Muse chat from the device, so a button, a sensor or anything else your program notices
can start the conversation:

```ruby
sleep_ms 100 until Muse.connected?
Muse.say("The watering can is empty.")
```

| | |
|---|---|
| `Muse.say(text)` | sends `text` to your chat with Muse. Returns `true` once the message is on its way, and `false` if it cannot be sent, for example while the device is not connected |
| `Muse.connected?` | whether the device is connected to Muse now |

Keep the text under 3 KB.

### Get the answer

Give `Muse.say` a block, and your program gets the answer of Muse:

```ruby
Muse.say("Is it going to rain today?") do |reply|
  if reply.done?
    puts reply.text
  else
    puts "no answer: #{reply.error}"
  end
end

Muse.run
```

The block is called once, when the answer is whole. What you do with the text is up to you: show it, print it, or have another
library speak it. No display or speaker is needed.

```
Muse.say(text, partial: false, timeout_ms: 120_000) { |reply| ... }
```

| | |
|---|---|
| `partial:` | with `true`, the block is also called with the answer so far while Muse writes it |
| `timeout_ms:` | how long to wait for the whole answer, from when Muse gets the message |

| | |
|---|---|
| `reply.text` | all of the answer up to now, as Muse wrote it, Markdown included. Several messages are joined with an empty line |
| `reply.done?` | `true` when the answer is whole |
| `reply.error` | why it will not become whole, or `nil` |
| `reply.cut?` | `true` if the answer was longer than 4,096 bytes. `text` is then its beginning |

With `partial: true`, a call with neither `done?` nor `error` is a part. Each has the text from the start, so show it in place
of the one before.

| `reply.error` | |
|---|---|
| `:timeout` | the answer was not whole within `timeout_ms` |
| `:disconnected` | the connection was lost |
| `:refused` | Muse did not take the message, or did not let the device read the answer |
| `:too_long` | Muse sent more at once than the device can receive |

After an error, `text` holds what had arrived, which may be empty. Your message may have reached Muse all the same, so the
answer can still be in the chat.

- The block runs in `Muse.run`, between the commands. `Muse.say` itself does not wait.
- Up to 4 messages with a block can wait. A fifth returns `false` and is not sent. A block may say the next thing.
- A message with a block goes to a side chat of the device, and the answer is there too, not in your main chat. So what you
  write in the main chat does not get in the way. A `Muse.say` without a block goes to the main chat.
- Muse gets them one at a time, each after the answer to the one before, so each answer comes to the block of its own message.
  `timeout_ms` counts from when Muse gets the message.
- After an error, the next one goes to another side chat, so that a late answer is not taken for its own. A device uses up to
  8 in turn. If the connection is lost, all that wait end in `:disconnected`.
- If somebody writes in the side chat while a message waits, its answer can be lost in `:timeout`.
- The block gets the whole answer about half a second after Muse is done. If Muse does not tell that it is done, that is after
  3 quiet seconds.

## Test your program

You can check your commands on your computer, without a board, without Muse and without changing your program. The tests are
for [Picotest](https://github.com/picoruby/picoruby/tree/master/mrbgems/picoruby-picotest), and
[`test/mock/muse.rb`](test/mock/muse.rb) plays Muse:

```ruby
class CounterTest < Picotest::Test
  def test_muse_adds_to_the_counter
    muse = Muse::Mock.run("/path/to/app.rb")
    assert_equal({ "count" => 2, "ok" => true }, muse.call("demo.count", "by" => 2))
  end
end
```

- `Muse::Mock.run` runs your program until it waits for Muse. With `connected: false`, `Muse.connected?` is false until the
  test calls `connect`.
- `call` calls a command and returns what Muse gets. After an error, that is a Hash with `"ok" => false` and `"error"`.
- `messages` holds what your program sent with `Muse.say`. `commands` holds the names of its commands.
- `reply` answers a `Muse.say` that has a block: `muse.reply("No rain today.")`. With `done: false`, the text is the answer so
  far, and with `cut: true` it is the beginning of a long one. `no_reply(:timeout)` ends the wait with an error. Both are for
  the oldest message that waits, or for the one you name: `muse.reply("Yes", to: "Is it going to rain today?")`. `waiting`
  holds the messages that wait, and `waiting?` tells whether there are any.
- `disconnect` ends the connection. Then `Muse.say` returns `false`, and the answers that were waited for end in
  `:disconnected`.

It does not check `timeout_ms`: a block that takes too long still answers, and a wait for an answer does not end by itself.
If your program starts a `Task` that runs for ever, end it in `teardown`, or the test does not end:
`Task.get("name").terminate`.

[`gpio.rb`](test/mock/gpio.rb) in the same directory lets a test set the level of a pin, such as `GPIO.pins[17] = 0`. It has
only the methods that the example uses. For other hardware, write a small class like it.

Save the test in `test`, with a name that ends in `_test.rb`. Then, in `example`, with the tools of
[the example](example/README.md):

```sh
picorake setup    # once
picorake test
```

On a Mac, `test` also needs OpenSSL from Homebrew: `brew install openssl`.

## Put it into your firmware

The quickest start is [`example/`](example/README.md), with your own `app.rb` and the settings of your board. In a firmware
of your own, these are the parts to connect:

1. **PicoRuby.** Add this mrbgem to the build configuration with `conf.gem gemdir: "path/to/picoruby-muse"`. It needs the
   mruby VM, not mruby/c, and brings in `mruby-task` and `picoruby-machine`. Add `picoruby-require` for `require`, and the
   mrbgems of your hardware. Set the environment variable `MUSE_CJSON_DIR` to the directory of `cJSON.h` for this build.
2. **The port.** Compile [`ports/esp32/muse.c`](ports/esp32/muse.c) in an ESP-IDF component that can include the SDK's
   `esp32/main` and cJSON.
3. **The SDK.** Name that component in the SDK's
   [product extension](https://github.com/meta/muse-gadget-sdk/blob/main/esp32/docs/product-integration.md). When the SDK
   registers its commands, call `MUSE_each_command` and add each one to the SDK's list. When it gets a command, call
   `MUSE_invoke`, which queues the call and returns at once, or returns false for a command that is not Ruby's. Both are in
   [`include/picoruby_muse.h`](include/picoruby_muse.h). `Muse.say` needs the SDK's `CONFIG_HOMEHUB_DAEMON_REQUESTS`, which is
   on by default. Without PSRAM, the SDK's session also needs larger buffers for the answers, or they end in `:too_long`, and
   the SDK has no setting for them: [`sdk-option.patch`](example/sdk-option.patch) of the example adds
   `CONFIG_HOMEHUB_SMALL_CONTROL_SESSION` to your copy of the SDK.
4. **The VM.** Start it in a FreeRTOS task of its own, and run your program there. The blocks run on that task.

[`example/components/muse_ruby`](example/components/muse_ruby) does 2, 3 and 4, and
[`example/build_config.rb`](example/build_config.rb) does 1.

## License

[MIT](LICENSE)

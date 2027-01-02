# Check the answers on a board

This takes about 15 minutes with a Chain DualKey that is paired with Muse. [README.md](README.md) tells how to get there. It
talks to your own Muse, in your own chat.

## Prepare

```sh
APP=ask.rb picorake build
picorake flash                      # keeps the pairing, Wi-Fi and the token
. "$(sh -c '. ./env.sh; echo "$IDF_EXPORT"')"
python -m esp_idf_monitor --port /dev/cu.usbmodem* build/dualkey/muse-picoruby.elf
```

`Ctrl+]` ends the log. Wait until the LED is green.

## Check

Note the time between the end of the answer in the chat and its line in the log.

| | do | in the log |
|---|---|---|
| 1 | press KEY2 once | `Muse: ` and the sentence that is in the side chat of the device, about half a second after it. About 3 seconds also works: Muse then did not say that it was at rest |
| 2 | press KEY2 twice, quickly | two answers, in order. The second message is in the side chat only after the answer to the first |
| 3 | press KEY2, and at once write something else in the main chat on your phone | the answer to the message of the key |
| 4 | press KEY2 and unplug the Wi-Fi router at once | `no answer: disconnected`, later a green LED again, and 1 works, in another side chat |
| 5 | press KEY2 four times, about 3 seconds apart, and then six times, each after the answer | ten answers. No `session buffer alloc failed`, no `WS frame too large`, no restart |
| 6 | put `Write a story of 1000 words.` into `ask.rb`, build, flash, press KEY2 | the beginning of the story, up to 4,096 bytes. No `too_long` and no `WS frame too large`: the setting of [`sdk-option.patch`](sdk-option.patch) works |
| 7 | `picorake build` and `picorake flash`, then the two commands of [step 4](README.md#4-pair-it-with-muse) | the same results as there |

## If something else comes

| in the log | what it means |
|---|---|
| `no answer: too_long` | Muse sent more at once than the board can receive. Keep the lines before it: `WS frame too large` has the size |
| `no answer: refused` | the line `Muse.say:` before it has the HTTP status |
| `no answer: timeout` | the answer was not recognized as ours or as whole. On the first question in a new side chat, it may have come before the board could listen. Note what was in the chat, and when |
| `session buffer alloc failed` | not enough memory for the session: make `CONFIG_MUSE_RUBY_HEAP_KB` smaller in `firmware/sdkconfig.dualkey` |

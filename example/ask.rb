# Chain DualKey: KEY2 asks Muse, and the answer goes to the board's log. Put your display or your speaker in its place.
require "muse"
require "gpio"

key2 = GPIO.new(17, GPIO::IN | GPIO::PULL_UP)

Task.new(name: "key2") do
  while true
    sleep_ms 20 until key2.low?
    said = Muse.say("Tell me something nice in one short sentence.") do |reply|
      if reply.done?
        puts "Muse: #{reply.text}"
      else
        puts "no answer: #{reply.error}"
      end
    end
    puts "not sent: no connection, or the last answer is still to come" unless said
    sleep_ms 20 until key2.high?
  end
end

Muse.run

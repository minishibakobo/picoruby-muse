class MuseTest < Picotest::Test
  def answer(&block)
    muse = Muse::Mock.new do
      Muse.command("test.it", "For the test", &block)
      Muse.run
    end
    muse.call("test.it")
  end

  def test_a_result_arrives_as_json
    assert_equal({ "list" => ["a", 1, nil], "ok" => true }, answer { { list: [:a, 1, nil] } })
  end

  def test_an_error_in_a_block_reaches_muse
    result = answer { raise ArgumentError, "by is negative" }
    assert_equal({ "ok" => false, "error" => { "code" => "ruby_error", "message" => "ArgumentError: by is negative" } }, result)
  end

  def test_a_result_that_json_cannot_hold_is_a_type_error
    assert_equal false, answer { 1 }["ok"]
    assert_equal false, answer { { "at" => Object.new } }["ok"]
  end

  def test_a_program_waits_for_the_connection_and_then_speaks
    said = nil
    muse = Muse::Mock.new(connected: false) do
      sleep_ms 1 until Muse.connected?
      said = Muse.say("The watering can is empty.")
      Muse.run
    end
    assert_equal [], muse.messages
    muse.connect
    assert_equal ["The watering can is empty."], muse.messages
    assert_equal true, said
  end

  def test_nothing_is_said_without_a_connection
    muse = Muse::Mock.new
    muse.disconnect
    assert_equal false, Muse.say("Hello")
    assert_equal [], muse.messages
  end

  def asking(**options)
    replies = []
    muse = Muse::Mock.new do
      Muse.say("Is it going to rain?", **options) { |reply| replies << reply }
      Muse.run
    end
    [muse, replies]
  end

  def test_a_reply_reaches_the_block_once_when_it_is_whole
    muse, replies = asking
    assert_equal ["Is it going to rain?"], muse.messages
    muse.reply("Let me", done: false)
    assert_equal 0, replies.size
    muse.reply("Let me see. No.")
    assert_equal ["Let me see. No."], replies.map { |reply| reply.text }
    assert_equal true, replies[0].done?
    assert_equal nil, replies[0].error
    assert_equal false, replies[0].cut?
    assert_equal false, muse.waiting?
  end

  def test_a_reply_comes_in_parts_when_asked_for
    muse, replies = asking(partial: true)
    muse.reply("Let me", done: false)
    muse.reply("Let me", done: false)
    muse.reply("Let me see.")
    assert_equal ["Let me", "Let me see."], replies.map { |reply| reply.text }
    assert_equal [false, true], replies.map { |reply| reply.done? }
    assert_equal [nil, nil], replies.map { |reply| reply.error }
  end

  def test_a_reply_that_does_not_come_is_an_error
    muse, replies = asking
    muse.no_reply
    assert_equal :timeout, replies[0].error
    assert_equal false, replies[0].done?
    assert_equal "", replies[0].text
    assert_raise(Muse::Error) { muse.reply("Too late") }
  end

  def test_a_lost_connection_ends_the_wait_with_the_text_so_far
    muse, replies = asking
    muse.reply("Let me", done: false)
    muse.disconnect
    assert_equal [["Let me", :disconnected]], replies.map { |reply| [reply.text, reply.error] }
  end

  def test_a_long_reply_is_cut
    muse, replies = asking
    muse.reply("Once upon a time", cut: true)
    assert_equal true, replies[0].cut?
    assert_equal true, replies[0].done?
  end

  def test_each_reply_reaches_the_block_of_its_own_question
    heard = []
    muse = Muse::Mock.new do
      ["One", "Two", "Three"].each do |text|
        Muse.say(text, partial: text == "Two") { |reply| heard << [text, reply.text, reply.error] }
      end
      Muse.run
    end
    assert_equal ["One", "Two", "Three"], muse.waiting
    muse.reply("2", to: "Two", done: false)
    muse.reply("3", to: "Three")
    muse.reply("2!", to: "Two")
    muse.no_reply(:timeout, to: "One")
    assert_equal [["Two", "2", nil], ["Three", "3", nil], ["Two", "2!", nil], ["One", "", :timeout]], heard
    assert_raise(Muse::Error) { muse.reply("3", to: "Three") }
  end

  def test_four_replies_are_waited_for_and_the_block_can_say_the_next_thing
    said = []
    muse = Muse::Mock.new do
      5.times do |number|
        said << Muse.say("Same") { |reply| Muse.say("After #{number}") { |next_reply| } }
      end
      said << Muse.say("Without a block")
      Muse.run
    end
    assert_equal [true, true, true, true, false, true], said
    muse.reply("1")
    assert_equal ["Same", "Same", "Same", "After 0"], muse.waiting
  end

  def test_a_lost_connection_ends_every_wait
    errors = []
    muse = Muse::Mock.new do
      2.times { |number| Muse.say("Hello") { |reply| errors << [number, reply.error] } }
      Muse.run
    end
    muse.disconnect
    assert_equal [[0, :disconnected], [1, :disconnected]], errors
    assert_equal [], muse.waiting
  end

  def test_a_block_is_not_called_for_what_was_not_said
    muse = Muse::Mock.new(connected: false) do
      said = Muse.say("One") { |reply| raise "heard" }
      raise "said" if said
      Muse.run
    end
    assert_equal false, muse.waiting?
    muse.connect
    assert_raise(TypeError) { Muse.say(1) { |reply| } }
    assert_equal true, Muse.say("Two") { |reply| }
  end

  def test_the_program_goes_on_after_an_error_in_the_block_of_a_reply
    muse = Muse::Mock.new do
      Muse.command("test.it", "") { { "fine" => true } }
      Muse.say("One") { |reply| raise "oops" }
      Muse.run
    end
    muse.reply("1")
    assert_equal({ "fine" => true, "ok" => true }, muse.call("test.it"))
  end

  def test_a_ninth_command_and_a_second_of_the_same_name_are_refused
    Muse::Mock.new
    8.times { |number| Muse.command("test.#{number}", "") { {} } }
    assert_raise(Muse::Error) { Muse.command("test.8", "") { {} } }
    Muse::Mock.new
    Muse.command("test.it", "") { {} }
    assert_raise(Muse::Error) { Muse.command("test.it", "") { {} } }
  end

  def test_a_program_without_run_cannot_be_called
    muse = Muse::Mock.new do
      Muse.command("test.it", "") { {} }
      while true
        Muse.process
        sleep_ms 1
      end
    end
    assert_raise(Muse::Error) { muse.call("test.it") }
  end

  def test_too_much_text_is_refused
    Muse::Mock.new
    assert_raise(Muse::Error) { Muse.command("test.it", "x" * 1536) { {} } }
  end
end

class ExampleAskTest < Picotest::Test
  # The task watches the key for ever, and the test would not end.
  def teardown
    Task.get("key2").terminate
  end

  def test_a_press_of_the_key_asks_once_and_the_answer_ends_the_wait
    GPIO.pins[17] = 1
    muse = Muse::Mock.run("example/ask.rb")
    sleep_ms 100
    assert_equal [], muse.messages
    GPIO.pins[17] = 0
    sleep_ms 100
    assert_equal 1, muse.messages.size
    assert_equal true, muse.waiting?
    muse.reply("You are doing fine.")
    assert_equal false, muse.waiting?
    GPIO.pins[17] = 1
    sleep_ms 100
    assert_equal 1, muse.messages.size
  end
end

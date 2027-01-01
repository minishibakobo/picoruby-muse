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

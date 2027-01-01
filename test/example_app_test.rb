class ExampleAppTest < Picotest::Test
  def setup
    GPIO.pins[17] = 1
    @muse = Muse::Mock.run("example/app.rb")
  end

  def test_muse_sees_whether_the_key_is_held_down
    assert_equal({ "pressed" => false, "ok" => true }, @muse.call("dualkey.key2"))
    GPIO.pins[17] = 0
    assert_equal({ "pressed" => true, "ok" => true }, @muse.call("dualkey.key2"))
  end

  def test_the_counter_keeps_its_value_from_call_to_call
    assert_equal 2, @muse.call("dualkey.count", "by" => 2)["count"]
    assert_equal 3, @muse.call("dualkey.count")["count"]
  end
end

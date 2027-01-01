class GPIO
  IN = 1
  PULL_UP = 8

  # The level of each input pin, 1 until a test sets it.
  def self.pins
    @pins ||= {}
  end

  def initialize(pin, flags)
    @pin = pin
  end

  def read
    GPIO.pins[@pin] || 1
  end

  def low?
    read == 0
  end

  def high?
    read == 1
  end
end

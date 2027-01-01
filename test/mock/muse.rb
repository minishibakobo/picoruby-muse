module Muse
  # Plays Muse for a program, without a board or a network.
  class Mock
    MAX_COMMANDS = 8
    MAX_TEXT = 1536
    MAX_DEPTH = 8
    MAX_KEY = 63
    MAX_TURNS = 10

    # Runs the program in the file until it waits for Muse.
    def self.run(path, connected: true)
      new(eval("Proc.new do\n#{File.read(path)}\nend", nil, path, 0), connected: connected)
    end

    attr_reader :commands

    # Without a program, it plays Muse for one that another mock runs.
    def initialize(program = nil, connected: true, &block)
      @connected = connected
      @messages = []
      @commands = []
      @text = 0
      Muse.mock = self
      program ||= block
      return unless program
      @program = Fiber.new(&program)
      go_on
    end

    # The connection comes up, and the program goes on.
    def connect
      @connected = true
      go_on if @program
      self
    end

    def disconnect
      @connected = false
      self
    end

    # What the program has said so far.
    def messages
      @messages.dup
    end

    # Calls the command as Muse does. Returns what Muse gets.
    def call(name, params = {})
      id = @commands.index(name) or raise ArgumentError, "no command #{name} in #{@commands.inspect}"
      @request = [0, id, Mock.json(params)]
      @idle = false
      @answer = nil
      turns = 0
      until @answer
        raise Error, "the program does not answer; does it call Muse.run?" if turns == MAX_TURNS || !@ready || !@program
          go_on
        turns += 1
      end
      @answer
    end

    # The value as it is on the other side of JSON.
    def self.json(value, depth = 0)
      raise TypeError, "nested too deep" if depth > MAX_DEPTH
      case value
      when nil, true, false, Integer, Float, String then value
      when Symbol then value.to_s
      when Array then value.map { |item| json(item, depth + 1) }
      when Hash
        copy = {}
        value.each do |key, item|
          raise TypeError, "a key is neither String nor Symbol" unless key.is_a?(String) || key.is_a?(Symbol)
          raise TypeError, "a key is longer than #{MAX_KEY} bytes" if key.to_s.bytesize > MAX_KEY
          copy[key.to_s] = json(item, depth + 1)
        end
        copy
      else raise TypeError, "a value is not nil, true, false, a number, String, Symbol, Array or Hash"
      end
    end

    # From here on, what the program calls through Muse.

    def add_command(name, description, required, optional)
      text = [name, description, JSON.generate(required), JSON.generate(optional)].join.bytesize
      return nil if @commands.include?(name) || @commands.size == MAX_COMMANDS || @text + text > MAX_TEXT
      @text += text
      @commands << name
      @commands.size - 1
    end

    def ready
      @ready = true
    end

    # The program gets nil once before it stops here, so that the rest of its loop runs too.
    def take
      stop if @idle
      request = @request
      @request = nil
      @idle = request.nil?
      request
    end

    def answer(result)
      @answer = result
      true
    end

    # A program that waits for the connection stops here when it asks again.
    def connected?
      stop if @asked && !@connected
      @asked = !@connected
      @connected
    end

    def say(text)
      raise TypeError, "#{text.class} cannot be converted to String" unless text.is_a?(String)
      @messages << text if @connected
      @connected
    end

    private

    def stop
      @program = Fiber.current
      Fiber.yield
    end

    def go_on
      @program.resume
      raise Error, "the program ended; Muse can call it only while it runs" unless @program.alive?
    end
  end

  class << self
    attr_accessor :mock

    def _add_command(name, description, required, optional, timeout_ms)
      mock.add_command(name, description, required, optional)
    end

    def _ready
      mock.ready
    end

    def _take
      mock.take
    end

    def _reply(slot, payload)
      result = Mock.json(payload)
      result["ok"] = true
      mock.answer(result)
    end

    def _fail(slot, code, message)
      mock.answer({ "ok" => false, "error" => { "code" => code, "message" => message } })
    end

    def connected?
      mock.connected?
    end

    def say(text)
      mock.say(text)
    end
  end
end

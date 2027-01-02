module Muse
  class Error < StandardError; end

  POLL_MS = 20
  TIMEOUT_MS = 10_000
  REPLY_TIMEOUT_MS = 120_000

  # What Muse answered to a Muse.say, up to now. It is whole if done?, and no more comes of it if there is an error.
  class Reply
    attr_reader :text, :error

    def initialize(text, state, cut)
      @text = text
      @done = state == :done
      @error = state unless @done
      @cut = cut
    end

    def done?
      @done
    end

    def cut?
      @cut
    end
  end

  def self.command(name, description, required: {}, optional: {}, timeout_ms: TIMEOUT_MS, &block)
    raise ArgumentError, "#{name}: no block" unless block
    id = _add_command(name, description, _types(required), _types(optional), timeout_ms)
    raise Error, "#{name}: a command of that name, too many commands or too much text" unless id
    (@blocks ||= {})[id] = block
    nil
  end

  def self.say(text, partial: false, timeout_ms: REPLY_TIMEOUT_MS, &block)
    return _say(text) unless block
    question = [block, nil]
    id = question.object_id
    sent = false
    begin
      # Before it is sent: the answer can come to another Task.
      (@questions ||= {})[id] = question
      sent = _ask(id, text, partial, timeout_ms)
    ensure
      @questions.delete(id) unless sent
    end
    sent
  end

  def self.process
    while request = _take
      slot, id, params = request
      _answer(slot, @blocks[id], params)
    end
    if answer = _take_answer
      _hear(*answer)
    end
  end

  def self.run
    _ready
    while true
      process
      sleep_ms POLL_MS
    end
  end

  def self._types(params)
    types = {}
    params.each { |name, type| types[name.to_s] = { "type" => type.to_s } }
    types
  end

  def self._hear(id, text, state, cut)
    block, heard = question = @questions[id]
    return if state.nil? && text == heard
    question[1] = text
    @questions.delete(id) if state
    block.call(Reply.new(text, state, cut))
  rescue Exception => e
    puts "muse: #{e.class}: #{e.message}"
  end

  def self._answer(slot, block, params)
    result = block.call(params)
    raise TypeError, "the block returned #{result.class}, not Hash" unless result.is_a?(Hash)
    _reply(slot, result)
  rescue Exception => e
    puts "muse: #{e.class}: #{e.message}"
    _fail(slot, "ruby_error", "#{e.class}: #{e.message}")
  end
end

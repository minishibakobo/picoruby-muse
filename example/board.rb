require "fileutils"
require "io/console"
require "open3"

ROOT = __dir__
BUILD = "#{ENV["MUSE_BUILD"] ? File.expand_path(ENV["MUSE_BUILD"]) : "#{ROOT}/build"}/dualkey"
LOGS = "#{ROOT}/build/board"
TOOLS = ENV["IDF_TOOLS_PATH"] || File.expand_path("~/.espressif")
IDF = File.read("#{ROOT}/env.sh")[/^IDF_VERSION=v(\d+\.\d+)/, 1]
PYTHON = Dir["#{TOOLS}/python_env/idf#{IDF}_*/bin/python"].first || abort("no ESP-IDF #{IDF} Python in #{TOOLS}")
TIOCMBIS = 0x8004746c
TIOCMBIC = 0x8004746b
DTR = [2].pack("i")
RTS = [4].pack("i")
SDK_TOKEN = /\Amgst_[A-Za-z0-9_-]+\z/
KEYCHAIN = %w[-a muse -s muse-gadget-sdk-token]
SETUP_READY = /advertising as |BLE advertising; press the button/

def esptool(name, *arguments, chdir: ROOT)
  output, status = Open3.capture2e(PYTHON, "-m", "esptool", "--chip", "esp32s3", *arguments, chdir: chdir, binmode: true)
  File.binwrite("#{LOGS}/#{name}.log", output, perm: 0o600)
  [output, status.success?]
end

def dualkey?(port)
  flash, read = esptool("flash-id", "--port", port, "flash-id")
  security, secured = esptool("security", "--port", port, "get-security-info")
  facts = {
    "chip ESP32-S3" => read && flash.match?(/^Chip type:\s+ESP32-S3/),
    "8 MB of flash in the chip" => flash.match?(/Embedded Flash 8MB/) && flash.match?(/^Detected flash size:\s+8MB/),
    "no PSRAM" => read && !flash.include?("PSRAM"),
    "secure boot off" => secured && security.match?(/^Secure Boot:\s+Disabled/i),
    "flash encryption off" => secured && security.match?(/^Flash Encryption:\s+Disabled/i)
  }
  facts.each { |fact, holds| puts "#{holds ? "ok  " : "FAIL"} #{port}: #{fact}" }
  facts.values.all?
end

def port
  found = Dir["/dev/cu.usbmodem*"].select { |candidate| dualkey?(candidate) }
  abort "FAIL #{found.size} boards like a Chain DualKey" unless found.size == 1
  found.first
end

def flash(erase)
  options = erase ? ["--erase-all"] : []
  output, written = esptool("write", "--port", port, "write-flash", *options, "@flash_args", chdir: BUILD)
  images = File.readlines("#{BUILD}/flash_args").count { |line| line.start_with?("0x") }
  verified = output.scan("Hash of data verified").size
  abort "FAIL #{verified} of #{images} images verified: #{LOGS}/write.log" unless written && verified == images
  puts "ok   #{images} images written and verified"
end

class Console
  def initialize(port)
    @port = port
    open
  end

  def reset
    @io.ioctl(TIOCMBIC, DTR)
    @io.ioctl(TIOCMBIS, RTS)
    sleep 0.2
    @io.ioctl(TIOCMBIC, RTS)
  end

  def write(line) = @io.write("#{line}\n")

  def read(seconds, path)
    log = "".b
    File.open(path, "wb", 0o600) do |file|
      finish = now + seconds
      while now < finish
        chunk = chunk(finish - now)
        next unless chunk
        file.write(chunk)
        file.flush
        log << chunk
        break if block_given? && yield(log)
      end
    end
    log
  end

  private

  def now = Process.clock_gettime(Process::CLOCK_MONOTONIC)

  def open
    @io = File.open(@port, File::RDWR | File::NOCTTY | File::NONBLOCK)
    @io.sync = true
    @io.raw!
  end

  def chunk(seconds)
    @io.read_nonblock(65_536) if @io.wait_readable([seconds, 0.5].min)
  rescue EOFError, Errno::EIO, Errno::ENXIO
    @io.close
    sleep 0.1 until File.exist?(@port)
    open
    nil
  end
end

def stored_token
  value, status = Open3.capture2("security", "find-generic-password", *KEYCHAIN, "-w")
  abort "FAIL no SDK token in the Keychain" unless status.success? && value.chomp.match?(SDK_TOKEN)
  value.chomp
end

def keep_token
  value, = Open3.capture2("pbpaste")
  abort "FAIL the clipboard holds no SDK token" unless value.strip.match?(SDK_TOKEN)
  Open3.capture2e("security", "-i", stdin_data: "add-generic-password -U #{KEYCHAIN.join(" ")} -w #{value.strip}\n")
  abort "FAIL the Keychain does not hold what was copied" unless stored_token == value.strip
  Open3.capture2("pbcopy", stdin_data: "")
  puts "ok   the SDK token is in the Keychain and the clipboard is empty"
end

def give_token
  value = stored_token
  console = Console.new(port)
  console.reset
  up = console.read(30, "#{LOGS}/token-boot.log") { |log| log.match?(SETUP_READY) }
  abort "FAIL the gadget did not come up: #{LOGS}/token-boot.log" unless up.match?(SETUP_READY)
  console.write(">sdk_token=#{value}")
  answer = console.read(10, "#{LOGS}/token.log") { |log| log.match?(/@sdk_token (ok|error \w+)\r?\n/) }[/@sdk_token (ok|error \w+)/]
  abort "FAIL #{answer || "no answer"}" unless answer == "@sdk_token ok"
  puts "ok   the gadget stored the SDK token"
end

FileUtils.mkdir_p(LOGS, mode: 0o700)
case ARGV
in ["identify"] then port
in ["flash"] then flash(false)
in ["flash", "--erase-all"] then flash(true)
in ["keep-token"] then keep_token
in ["give-token"] then give_token
end
